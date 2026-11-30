#include "client/client_tcp.hpp"
#include "common/log.hpp"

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

// Mensagem de erro de uma system call; EAGAIN/EINPROGRESS aqui significam timeout.
// Devolve true se o erro for de rede (vale a pena tentar outra vez)
static bool sysError(const string& what){
    int err = errno;               // guardado antes de o cerr o poder alterar
    if (err == EINTR) return false;    // interrompido por SIGINT: o main trata disso
    if (err == EAGAIN || err == EWOULDBLOCK || err == EINPROGRESS)
        cerr << what << ": timeout, DS did not reply\n";
    else
        cerr << what << ": " << strerror(err) << "\n";
    return true;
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
    for (int n = 1; n <= TCP_MAX_TRIES; n++){
        bool retry = false;
        if (attempt(msg, reply, retry)) return true;
        if (!retry) return false;
        if (n < TCP_MAX_TRIES)
            cerr << "retrying (" << n + 1 << "/" << TCP_MAX_TRIES << ")\n";
    }
    cerr << "could not get a reply from DS after " << TCP_MAX_TRIES << " attempts\n";
    return false;
}

bool ClientTCP::attempt(const string& msg, string& reply, bool& retry){
    retry = false;   // falhas locais (socket, setsockopt) não se resolvem a repetir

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

    // A partir daqui as falhas são de rede: repetir pode resolver (exceto SIGINT)
    if (connect(sock.fd, res->ai_addr, res->ai_addrlen) == -1){
        retry = sysError("connect to DS " + host + ":" + port);
        return false;
    }

    // send pode escrever menos do que o pedido: repetir até enviar tudo.
    // MSG_NOSIGNAL: escrever numa ligação que o DS já fechou não gera o sinal SIGPIPE
    // (que mataria o programa); o send devolve -1 com errno = EPIPE, tratado como erro de rede
    size_t sent = 0;
    while (sent < msg.length()){
        ssize_t n = send(sock.fd, msg.c_str() + sent, msg.length() - sent, MSG_NOSIGNAL);
        if (n == -1){ retry = sysError("write"); return false; }
        sent += n;
    }
    LOG_MSG("TCP ->", msg);

    // read pode devolver a resposta aos pedaços: acumular até ao '\n' final
    reply.clear();
    char buffer[1024];
    while (reply.empty() || reply.back() != '\n'){
        ssize_t n = read(sock.fd, buffer, sizeof(buffer));
        if (n == -1){ retry = sysError("read"); return false; }
        if (n == 0){
            cerr << "read: DS closed the connection before the end of the reply\n";
            retry = true;
            return false;
        }
        reply.append(buffer, n);
        if (reply.length() > MAX_REPLY){
            cerr << "read: reply from DS is too long\n";   // erro de protocolo: não se repete
            return false;
        }
    }
    LOG_MSG("TCP <-", reply);
    return true;
}
