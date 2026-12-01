#include "server/peer_server.hpp"
#include "common/config.hpp"
#include "common/log.hpp"
#include "common/tcp_conn.hpp"
#include "common/validation.hpp"

#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstring>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

using namespace std;

// O pedido ("GET " + filename de 24 chars + "\n") cabe com folga em 128 bytes
static const size_t MAX_REQUEST = 128;

// ---- Estado partilhado pelo ciclo do accept e pelas threads ----
// serverStop: posta a 1 pelo SIGTERM (do pai) ou SIGINT (Ctrl+C)
static volatile sig_atomic_t serverStop = 0;
// activeThreads: uploads em curso. Protegido pelo mutex; o accept espera na
// condition_variable enquanto houver MAX_PEER_THREADS ocupadas
static mutex              slotsMutex;
static condition_variable slotFreed;
static int                activeThreads = 0;

static void serverSignalHandler(int sig){
    (void)sig;
    serverStop = 1;
}

namespace {
    // Uma vaga ocupada por uma thread. O destrutor liberta-a e acorda o accept,
    // seja qual for o return por onde a thread sai
    struct SlotGuard{
        ~SlotGuard(){
            lock_guard<mutex> lock(slotsMutex);
            activeThreads--;
            slotFreed.notify_one();
        }
    };
}


// Trata UM pedido de um peer (corre numa thread):
//   ficheiro existe     -> "RGT OK Fsize " + bytes do ficheiro + "\n"
//   ficheiro não existe -> "RGT NOK\n"
//   pedido GET inválido -> "RGT ERR\n"
//   outra mensagem      -> "ERR\n"
// No fim o servidor fecha a ligação (indicação do professor): o destrutor da TcpConn
static void handleConnection(int fd){
    SlotGuard slot;

    TcpConn conn(fd);                     // adota o socket do accept; fecha-o ao sair

    conn.setTimeouts(TCP_TIMEOUT_SEC);    // um peer calado não prende a thread para sempre

    string request;
    IoStatus st = conn.readLine(request, MAX_REQUEST);
    if (st == IoStatus::TOO_LONG){
        conn.writeAll("ERR\n");
        // Ainda há bytes do pedido por ler: fechar já faria o sistema enviar um RST,
        // que pode apagar o ERR antes de o peer o ler. Por isso fecha-se só o envio
        // (FIN normal) e descarta-se o resto até o peer fechar (ou dar timeout)
        shutdown(fd, SHUT_WR);
        char trash[MAX_REQUEST];
        while (recv(fd, trash, sizeof(trash), 0) > 0){}
        return;
    }
    if (st != IoStatus::OK) return;       // timeout ou o peer fechou: nada a responder
    LOG_MSG("SERVER <-", request);

    string status, filename, extra;
    stringstream ss(request);
    ss >> status >> filename;

    if (status != "GET"){ conn.writeAll("ERR\n"); return; }

    // Tem de ser exatamente "GET <nome>\n": um só espaço e um nome válido
    // (a validação também impede pedir ficheiros fora desta pasta, ex. "../x.txt")
    if (ss >> extra || !validate_filename(filename) || request != "GET " + filename + "\n"){
        conn.writeAll("RGT ERR\n");
        return;
    }

    // open + fstat: verifica-se o ficheiro JÁ ABERTO, que é o mesmo que vai ser enviado
    // (com stat + open, o ficheiro podia ser trocado entre os dois).
    // O_NONBLOCK: se o nome for um pipe (FIFO), o open não fica à espera
    int file = open(filename.c_str(), O_RDONLY | O_NONBLOCK);
    if (file == -1){ conn.writeAll("RGT NOK\n"); return; }
    struct stat info;
    if (fstat(file, &info) == -1 || !S_ISREG(info.st_mode) || !validate_fsize(info.st_size)){
        close(file);
        conn.writeAll("RGT NOK\n");
        return;
    }

    string header = "RGT OK " + to_string(info.st_size) + " ";
    if (conn.writeAll(header) != IoStatus::OK){ close(file); return; }

    // O ficheiro vai aos blocos: nunca precisa de caber todo em memória
    char chunk[FILE_CHUNK];
    off_t left = info.st_size;
    while (left > 0){
        ssize_t n = read(file, chunk, min((off_t)FILE_CHUNK, left));
        if (n <= 0) break;                                          // o ficheiro encolheu
        if (conn.writeAll(chunk, n) != IoStatus::OK) break;         // o peer desligou a meio
        left -= n;
    }
    close(file);

    // Só termina com '\n' se enviou o ficheiro todo: assim o peer deteta envios incompletos
    if (left == 0){
        conn.writeAll("\n");
        LOG_MSG("SERVER ->", header + "[" + to_string(info.st_size) + " bytes of data]\n");
    }
}


int createListenSocket(string port){
    addrinfo hints{};
    addrinfo* res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;        // com NULL: escutar em todas as interfaces

    int errcode = getaddrinfo(NULL, port.c_str(), &hints, &res);
    if (errcode != 0) throw runtime_error(string("getaddrinfo: ") + gai_strerror(errcode));

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1){
        string msg = strerror(errno);
        freeaddrinfo(res);
        throw runtime_error("socket: " + msg);
    }

    // Sem isto, reiniciar o user logo a seguir dá "Address already in use"
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    if (bind(fd, res->ai_addr, res->ai_addrlen) == -1 || listen(fd, LISTEN_BACKLOG) == -1){
        string msg = strerror(errno);      // guardado antes de close/freeaddrinfo o alterarem
        freeaddrinfo(res);
        close(fd);
        throw runtime_error("cannot listen on port " + port + ": " + msg);
    }
    freeaddrinfo(res);
    return fd;
}

void runPeerServer(int listenFd, pid_t parentPid){
    // Se o pai morrer (até com kill -9), o sistema envia SIGTERM a este processo.
    // O getppid apanha o caso de o pai ter morrido antes de esta linha correr
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parentPid) return;

    // Sinais próprios do servidor. sa_flags = 0 (sem SA_RESTART): o accept é
    // interrompido (EINTR) e o ciclo volta a testar o serverStop
    struct sigaction sa{};
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = serverSignalHandler;
    sa.sa_flags   = 0;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT,  &sa, nullptr);

    // O accept acorda de segundo a segundo mesmo sem ligações: assim um sinal que chegue
    // entre o teste do while e a chamada ao accept nunca o deixa bloqueado para sempre
    timeval tick{};
    tick.tv_sec = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_RCVTIMEO, &tick, sizeof(tick));

    // As threads de upload nascem com estes sinais bloqueados: o SIGTERM/SIGINT é sempre
    // entregue a esta thread (a do accept), que é a única que precisa de o ver
    sigset_t workerMask;
    sigemptyset(&workerMask);
    sigaddset(&workerMask, SIGINT);
    sigaddset(&workerMask, SIGTERM);

    while (!serverStop){
        // 1. Esperar por uma vaga. Acorda de segundo a segundo para testar o serverStop
        //    (um handler de sinal não pode chamar notify numa condition_variable)
        {
            unique_lock<mutex> lock(slotsMutex);
            while (activeThreads >= MAX_PEER_THREADS && !serverStop)
                slotFreed.wait_for(lock, chrono::seconds(1));
        }
        if (serverStop) break;

        // 2. Aceitar um peer (os que chegam enquanto não há vaga esperam na fila do listen)
        int fd = accept(listenFd, nullptr, nullptr);
        if (fd == -1){
            int err = errno;
            if (err == EINTR || err == EAGAIN || err == EWOULDBLOCK) continue;
            cerr << "[peer server] accept: " << strerror(err) << "\n";
            if (err == EMFILE || err == ENFILE) sleep(1);     // sem descritores: dar tempo
            continue;
        }

        // 3. Uma thread para este peer
        {
            lock_guard<mutex> lock(slotsMutex);
            activeThreads++;
        }
        sigset_t oldMask;
        pthread_sigmask(SIG_BLOCK, &workerMask, &oldMask);    // a thread herda esta máscara
        try{
            thread(handleConnection, fd).detach();
        }catch (const system_error& e){
            cerr << "[peer server] cannot create thread: " << e.what() << "\n";
            close(fd);
            lock_guard<mutex> lock(slotsMutex);
            activeThreads--;
        }
        pthread_sigmask(SIG_SETMASK, &oldMask, nullptr);       // esta thread volta a recebê-los
    }

    // Já não se aceitam peers novos; os uploads em curso têm até TCP_TIMEOUT_SEC + 1 s
    close(listenFd);
    unique_lock<mutex> lock(slotsMutex);
    slotFreed.wait_for(lock, chrono::seconds(TCP_TIMEOUT_SEC + 1),
                       []{ return activeThreads == 0; });
}
