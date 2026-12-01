#include "common/tcp_conn.hpp"
#include "common/config.hpp"

#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

using namespace std;

string ioStatusText(IoStatus st, int err){
    switch (st){
        case IoStatus::OK:          return "ok";
        case IoStatus::CLOSED:      return "connection closed by the other side";
        case IoStatus::TIMEOUT:     return "timeout, no reply";
        case IoStatus::INTERRUPTED: return "interrupted";
        case IoStatus::TOO_LONG:    return "message too long";
        case IoStatus::ERROR:
        case IoStatus::LOCAL:       return strerror(err);
    }
    return "unknown error";
}

bool ioRetryable(IoStatus st){
    return st == IoStatus::CLOSED || st == IoStatus::TIMEOUT || st == IoStatus::ERROR;
}


TcpConn::TcpConn() : fd(-1), err(0), start(0){}

TcpConn::TcpConn(int fd) : fd(fd), err(0), start(0){}

TcpConn::~TcpConn(){
    if (fd != -1) close(fd);
}

int TcpConn::lastErrno() const{
    return err;
}

IoStatus TcpConn::fail(){
    err = errno;                    // guardado já: escrever no cerr depois pode alterá-lo
    if (err == EINTR) return IoStatus::INTERRUPTED;
    // EAGAIN/EWOULDBLOCK: expirou o SO_RCVTIMEO/SO_SNDTIMEO; EINPROGRESS: expirou no connect
    if (err == EAGAIN || err == EWOULDBLOCK || err == EINPROGRESS) return IoStatus::TIMEOUT;
    return IoStatus::ERROR;
}


IoStatus TcpConn::setTimeouts(int timeoutSec){
    timeval tmout{};
    tmout.tv_sec = timeoutSec;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tmout, sizeof(tmout)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tmout, sizeof(tmout)) < 0){
        err = errno;
        return IoStatus::LOCAL;
    }
    return IoStatus::OK;
}

IoStatus TcpConn::connectTo(const sockaddr* addr, socklen_t len, int timeoutSec){
    // Se esta TcpConn já tinha uma ligação, fecha-a e começa do zero
    if (fd != -1) close(fd);
    buf.clear();
    start = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1){ err = errno; return IoStatus::LOCAL; }

    IoStatus st = setTimeouts(timeoutSec);
    if (st != IoStatus::OK) return st;

    if (connect(fd, addr, len) == -1) return fail();
    return IoStatus::OK;
}


IoStatus TcpConn::writeAll(const char* data, size_t len){
    size_t sent = 0;
    while (sent < len){
        // MSG_NOSIGNAL: escrever numa ligação que o outro lado já fechou dá -1 (EPIPE)
        // em vez do sinal SIGPIPE, que mataria o processo
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n == -1) return fail();
        sent += n;
    }
    return IoStatus::OK;
}

IoStatus TcpConn::writeAll(string s){
    return writeAll(s.data(), s.length());
}


IoStatus TcpConn::fill(){
    // Descarta o que já foi consumido, para o buffer não crescer sem fim
    if (start > 0){
        buf.erase(0, start);
        start = 0;
    }
    char chunk[FILE_CHUNK];
    ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
    if (n == -1) return fail();
    if (n == 0)  return IoStatus::CLOSED;
    buf.append(chunk, n);
    return IoStatus::OK;
}

IoStatus TcpConn::readLine(string& line, size_t maxLen){
    while (true){
        size_t nl = buf.find('\n', start);
        if (nl != string::npos){ //npos == não encontrado
            if (nl - start + 1 > maxLen) return IoStatus::TOO_LONG;
            line.assign(buf, start, nl - start + 1);       // inclui o '\n'
            start = nl + 1;
            return IoStatus::OK;
        }
        if (buf.size() - start > maxLen) return IoStatus::TOO_LONG;
        IoStatus st = fill();                               // ainda não chegou o '\n'
        if (st != IoStatus::OK) return st;
    }
} 

IoStatus TcpConn::readToken(string& token, char& delim, size_t maxLen){
    while (true){
        size_t end = buf.find_first_of(" \n", start);
        if (end != string::npos){
            if (end - start > maxLen) return IoStatus::TOO_LONG;
            token.assign(buf, start, end - start);          // sem o separador
            delim = buf[end];
            start = end + 1;
            return IoStatus::OK;
        }
        if (buf.size() - start > maxLen) return IoStatus::TOO_LONG;
        IoStatus st = fill();
        if (st != IoStatus::OK) return st;
    }
}

IoStatus TcpConn::readByte(char& c){
    if (start == buf.size()){
        IoStatus st = fill();
        if (st != IoStatus::OK) return st;
    }
    c = buf[start];
    start++;
    return IoStatus::OK;
}

// write() num ficheiro também pode escrever menos do que o pedido: repetir até acabar
static bool writeFile(int outFd, const char* data, size_t len){
    while (len > 0){
        ssize_t n = write(outFd, data, len);
        if (n == -1){
            if (errno == EINTR) continue;
            return false;
        }
        data += n;
        len  -= n;
    }
    return true;
}

IoStatus TcpConn::readToFile(int outFd, size_t n){
    // 1.º os bytes que já estavam no buffer (chegaram junto com o que se leu antes)
    size_t fromBuf = min(n, buf.size() - start);
    if (fromBuf > 0){
        if (!writeFile(outFd, buf.data() + start, fromBuf)){ err = errno; return IoStatus::LOCAL; }
        start += fromBuf;
        n -= fromBuf;
    }

    // 2.º o resto vem diretamente da rede para o ficheiro, aos blocos
    char chunk[FILE_CHUNK];
    while (n > 0){
        ssize_t got = recv(fd, chunk, min(n, sizeof(chunk)), 0);
        if (got == -1) return fail();
        if (got == 0)  return IoStatus::CLOSED;     // a ligação acabou antes dos n bytes
        if (!writeFile(outFd, chunk, got)){ err = errno; return IoStatus::LOCAL; }
        n -= got;
    }
    return IoStatus::OK;
}
