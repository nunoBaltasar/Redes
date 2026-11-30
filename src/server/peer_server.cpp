#include "server/peer_server.hpp"
#include "common/config.hpp"
#include "common/log.hpp"
#include "common/validation.hpp"

#include <sys/socket.h>
#include <sys/stat.h>
#include <netdb.h>
#include <netinet/in.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

using namespace std;

// Flag do Ctrl+C/SIGTERM, definida em main.cpp. Depois do fork o processo filho tem a sua
// própria cópia: o sinal põe-na a 1 e interrompe o accept, e o ciclo termina
extern volatile sig_atomic_t stopped;

// Bytes lidos do ficheiro e enviados de cada vez
static const size_t CHUNK = 64 * 1024;

// O pedido ("GET " + filename de 24 chars + "\n") cabe com folga em 128 bytes
static const size_t MAX_REQUEST = 128;

// send pode enviar menos do que o pedido: repetir até enviar tudo.
// MSG_NOSIGNAL: se o peer já tiver fechado a ligação, devolve -1 (EPIPE) em vez do SIGPIPE
static bool sendAll(int fd, const char* data, size_t len){
    size_t sent = 0;
    while (sent < len){
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n == -1) return false;
        sent += n;
    }
    return true;
}

static bool sendAll(int fd, const string& s){
    return sendAll(fd, s.c_str(), s.length());
}

// Lê o pedido até ao '\n' (o read pode trazer o pedido aos pedaços).
// Devolve false se o peer fechar, der timeout, ou mandar mais de MAX_REQUEST bytes sem '\n'
static bool readRequest(int fd, string& request){
    char buffer[MAX_REQUEST];
    request.clear();
    while (request.find('\n') == string::npos){
        if (request.length() >= MAX_REQUEST) return false;
        ssize_t n = read(fd, buffer, MAX_REQUEST - request.length());
        if (n <= 0) return false;                   // erro, timeout ou o peer fechou
        request.append(buffer, n);
    }
    return true;
}

// Trata UM pedido de um peer: "GET filename\n"
//   ficheiro existe     -> "RGT OK Fsize " + bytes do ficheiro + "\n"
//   ficheiro não existe -> "RGT NOK\n"
//   pedido GET inválido -> "RGT ERR\n"
//   outra mensagem      -> "ERR\n"
static void handleRequest(int newfd){
    string buffer;
    if (!readRequest(newfd, buffer)){
        if (buffer.length() >= MAX_REQUEST){        // pedido demasiado longo
            sendAll(newfd, "ERR\n");
            // Ainda há bytes do pedido por ler: fechar já faria o sistema enviar um RST,
            // que pode apagar o ERR antes de o peer o ler. Por isso fecha-se só o envio
            // (FIN normal) e descarta-se o resto até o peer fechar (ou dar timeout)
            shutdown(newfd, SHUT_WR);
            char trash[MAX_REQUEST];
            while (read(newfd, trash, sizeof(trash)) > 0){}
        }
        return;
    }
    LOG_MSG("SERVER <-", buffer);

    string status, filename, extra;
    stringstream ss(buffer);
    ss >> status >> filename;

    if (status != "GET"){ sendAll(newfd, "ERR\n"); return; }

    // Tem de ser exatamente "GET <nome>\n": um só espaço e um nome válido
    // (a validação também impede pedir ficheiros fora desta pasta, ex. "../x.txt")
    if (ss >> extra || !validate_filename(filename) || buffer != "GET " + filename + "\n"){
        sendAll(newfd, "RGT ERR\n");
        return;
    }

    struct stat st;
    if (stat(filename.c_str(), &st) == -1 || !S_ISREG(st.st_mode) || !validate_fsize(st.st_size)){
        sendAll(newfd, "RGT NOK\n");
        return;
    }
    FILE *file = fopen(filename.c_str(), "rb");
    if (file == NULL){ sendAll(newfd, "RGT NOK\n"); return; }

    off_t file_size = st.st_size;
    string header = "RGT OK " + to_string(file_size) + " ";
    if (!sendAll(newfd, header)){ fclose(file); return; }

    // O ficheiro vai aos blocos: não precisa de caber todo em memória
    char chunk[CHUNK];
    off_t left = file_size;
    while (left > 0){
        size_t n = fread(chunk, 1, min((off_t)CHUNK, left), file);
        if (n == 0) break;                          // o ficheiro encolheu entretanto
        if (!sendAll(newfd, chunk, n)) break;       // o peer desligou a meio
        left -= n;
    }
    fclose(file);

    // Só termina com '\n' se enviou o ficheiro todo: assim o peer deteta envios incompletos
    if (left == 0){
        sendAll(newfd, "\n");
        LOG_MSG("SERVER ->", header + "[" + to_string(file_size) + " bytes of data]\n");
    }
}

void tcpPeerServer(const string& peerPort){
    int fd, newfd;
    socklen_t addrlen;
    sockaddr_in addr{};
    addrinfo hints{};
    addrinfo* res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;        // com NULL: escutar em todas as interfaces

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1){ cerr << "[peer server] socket: " << strerror(errno) << "\n"; return; }

    // Sem isto, reiniciar o user logo a seguir dá "Address already in use"
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    int errcode = getaddrinfo(NULL, peerPort.c_str(), &hints, &res);
    if (errcode != 0){
        cerr << "[peer server] getaddrinfo: " << gai_strerror(errcode) << "\n";
        close(fd);
        return;
    }
    if (bind(fd, res->ai_addr, res->ai_addrlen) == -1 || listen(fd, 5) == -1){
        cerr << "[peer server] cannot listen on port " << peerPort << ": " << strerror(errno) << "\n";
        freeaddrinfo(res);
        close(fd);
        return;
    }

    while(!stopped){
        addrlen = sizeof(addr);
        newfd = accept(fd, (struct sockaddr*) &addr, &addrlen);
        if (newfd == -1){
            // EINTR: Ctrl+C ou SIGTERM do pai -> o while volta a testar o stopped e sai
            if (errno != EINTR) cerr << "[peer server] accept: " << strerror(errno) << "\n";
            continue;
        }

        // Timeouts: um peer que se liga e não envia nada não prende o servidor para sempre
        timeval tmout{};
        tmout.tv_sec = TCP_TIMEOUT_SEC;
        setsockopt(newfd, SOL_SOCKET, SO_RCVTIMEO, &tmout, sizeof(tmout));
        setsockopt(newfd, SOL_SOCKET, SO_SNDTIMEO, &tmout, sizeof(tmout));

        handleRequest(newfd);
        close(newfd);                      // o servidor fecha a ligação (indicação do professor)
    }

    freeaddrinfo(res);
    close(fd);
}
