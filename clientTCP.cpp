#include "clientTCP.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace std;

// Fecha o socket ao sair do âmbito, seja qual for o return
namespace {
    struct FdGuard{
        int fd;
        explicit FdGuard(int fd) : fd(fd){}
        ~FdGuard(){ if (fd != -1) close(fd); }
    };
}

// Mensagem de erro de uma system call; EAGAIN/EINPROGRESS aqui significam timeout
static void sysError(const string& what){
    if (errno == EINTR) return;    // interrompido por SIGINT: o main trata disso
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS)
        cerr << what << ": timeout, DS did not reply\n";
    else
        cerr << what << ": " << strerror(errno) << "\n";
}


ClientTCP::ClientTCP(const string& host, const string& port, int timeoutSec)
    : res(nullptr), timeoutSec(timeoutSec), host(host), port(port){
    addrinfo hints{};
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int errcode = getaddrinfo(host.c_str(), port.c_str(), &hints, &res);
    if (errcode != 0) throw runtime_error(string("getaddrinfo: ") + gai_strerror(errcode));
}

ClientTCP::~ClientTCP(){
    if (res) freeaddrinfo(res);
}


bool ClientTCP::request(const string& msg, string& reply){
    FdGuard sock(socket(AF_INET, SOCK_STREAM, 0));
    if (sock.fd == -1){ sysError("socket"); return false; }

    // SO_SNDTIMEO também limita o connect (Linux); SO_RCVTIMEO limita os read
    timeval tmout{};
    tmout.tv_sec = timeoutSec;
    if (setsockopt(sock.fd, SOL_SOCKET, SO_RCVTIMEO, &tmout, sizeof(tmout)) < 0 ||
        setsockopt(sock.fd, SOL_SOCKET, SO_SNDTIMEO, &tmout, sizeof(tmout)) < 0){
        sysError("setsockopt");
        return false;
    }

    if (connect(sock.fd, res->ai_addr, res->ai_addrlen) == -1){
        sysError("connect to DS " + host + ":" + port);
        return false;
    }

    // write pode escrever menos do que o pedido: repetir até enviar tudo
    size_t sent = 0;
    while (sent < msg.length()){
        ssize_t n = write(sock.fd, msg.c_str() + sent, msg.length() - sent);
        if (n == -1){ sysError("write"); return false; }
        sent += n;
    }

    // read pode devolver a resposta aos pedaços: acumular até ao '\n' final
    reply.clear();
    char buffer[1024];
    while (reply.empty() || reply.back() != '\n'){
        ssize_t n = read(sock.fd, buffer, sizeof(buffer));
        if (n == -1){ sysError("read"); return false; }
        if (n == 0){
            cerr << "read: DS closed the connection before the end of the reply\n";
            return false;
        }
        reply.append(buffer, n);
        if (reply.length() > MAX_REPLY){
            cerr << "read: reply from DS is too long\n";
            return false;
        }
    }
    return true;
}
