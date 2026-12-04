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

// serverStop: posto a 1 pelo SIGTERM (do pai) ou SIGINT (Ctrl+C)
static volatile sig_atomic_t serverStop = 0;
// activeThreads: uploads em curso (protegido pelo mutex)
static mutex              slotsMutex;
static condition_variable slotFreed;
static int                activeThreads = 0;

static void serverSignalHandler(int sig){
    (void)sig;
    serverStop = 1;
}

namespace {
    // Liberta a vaga da thread e acorda o accept, seja qual for o return por onde sai
    struct SlotGuard{
        ~SlotGuard(){
            lock_guard<mutex> lock(slotsMutex);
            activeThreads--;
            slotFreed.notify_one();
        }
    };
}


// Trata um pedido (numa thread): RGT OK Fsize data | RGT NOK | RGT ERR | ERR.
// No fim o servidor fecha a ligação (destrutor da TcpConn)
static void handleConnection(int fd){
    SlotGuard slot;

    TcpConn conn(fd);

    conn.setTimeouts(TCP_TIMEOUT_SEC);    // um peer calado não prende a thread para sempre

    string request;
    IoStatus st = conn.readLine(request, MAX_REQUEST);
    if (st == IoStatus::TOO_LONG){
        conn.writeAll("ERR\n");
        // Fecha só o envio e descarta o resto: um close agora mandava RST e o peer podia perder o ERR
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

    // Exatamente "GET <nome>\n" (a validação também impede "../x.txt")
    if (ss >> extra || !validate_filename(filename) || request != "GET " + filename + "\n"){
        conn.writeAll("RGT ERR\n");
        return;
    }

    // fstat do ficheiro já aberto (é o mesmo que se envia); O_NONBLOCK: um FIFO não bloqueia o open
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

    char chunk[FILE_CHUNK];
    off_t left = info.st_size;
    while (left > 0){
        ssize_t n = read(file, chunk, min((off_t)FILE_CHUNK, left));
        if (n <= 0) break;                                          // o ficheiro encolheu
        if (conn.writeAll(chunk, n) != IoStatus::OK) break;         // o peer desligou a meio
        left -= n;
    }
    close(file);

    // '\n' só se enviou tudo: o peer deteta envios incompletos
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
    hints.ai_flags    = AI_PASSIVE;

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
        string msg = strerror(errno);
        freeaddrinfo(res);
        close(fd);
        throw runtime_error("cannot listen on port " + port + ": " + msg);
    }
    freeaddrinfo(res);
    return fd;
}

void runPeerServer(int listenFd, pid_t parentPid){
    // Morre com o pai (até com kill -9); o getppid apanha o caso de o pai já ter morrido
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parentPid) return;

    // sa_flags = 0 (sem SA_RESTART): o accept é interrompido e o ciclo vê o serverStop
    struct sigaction sa{};
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = serverSignalHandler;
    sa.sa_flags   = 0;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT,  &sa, nullptr);

    // O accept acorda a cada 1 s: um sinal entre o while e o accept não o bloqueia para sempre
    timeval tick{};
    tick.tv_sec = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_RCVTIMEO, &tick, sizeof(tick));

    // As threads de upload nascem com estes sinais bloqueados: só a do accept os recebe
    sigset_t workerMask;
    sigemptyset(&workerMask);
    sigaddset(&workerMask, SIGINT);
    sigaddset(&workerMask, SIGTERM);

    while (!serverStop){
        // 1. Esperar por uma vaga (acorda a cada 1 s para ver o serverStop)
        {
            unique_lock<mutex> lock(slotsMutex);
            while (activeThreads >= MAX_PEER_THREADS && !serverStop)
                slotFreed.wait_for(lock, chrono::seconds(1));
        }
        if (serverStop) break;

        // 2. Aceitar um peer (sem vaga, os seguintes esperam na fila do listen)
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
        pthread_sigmask(SIG_BLOCK, &workerMask, &oldMask);
        try{
            thread(handleConnection, fd).detach();
        }catch (const system_error& e){
            cerr << "[peer server] cannot create thread: " << e.what() << "\n";
            close(fd);
            lock_guard<mutex> lock(slotsMutex);
            activeThreads--;
        }
        pthread_sigmask(SIG_SETMASK, &oldMask, nullptr);
    }

    // Já não se aceitam peers novos; os uploads em curso têm até TCP_TIMEOUT_SEC + 1 s
    close(listenFd);
    unique_lock<mutex> lock(slotsMutex);
    slotFreed.wait_for(lock, chrono::seconds(TCP_TIMEOUT_SEC + 1),
                       []{ return activeThreads == 0; });
}
