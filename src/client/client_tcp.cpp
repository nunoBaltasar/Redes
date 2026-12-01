#include "client/client_tcp.hpp"
#include "common/log.hpp"
#include "common/tcp_conn.hpp"

#include <iostream>
#include <stdexcept>

using namespace std;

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

// Mostra a causa da falha (exceto no Ctrl+C, que o main trata) e decide se vale a pena
// repetir: timeout, ligação cortada ou recusada sim; Ctrl+C, falha local ou resposta
// demasiado longa não
static bool failed(string what, IoStatus st, const TcpConn& conn, bool& retry){
    if (st != IoStatus::INTERRUPTED)
        cerr << what << ": " << ioStatusText(st, conn.lastErrno()) << "\n";
    retry = ioRetryable(st);
    return false;
}

bool ClientTCP::attempt(const string& msg, string& reply, bool& retry){
    TcpConn conn;     // uma ligação nova por tentativa; o destrutor fecha-a no fim

    IoStatus st = conn.connectTo(res->ai_addr, res->ai_addrlen, timeoutSec);
    if (st != IoStatus::OK) return failed("connect to DS " + host + ":" + port, st, conn, retry);

    st = conn.writeAll(msg);
    if (st != IoStatus::OK) return failed("write", st, conn, retry);
    LOG_MSG("TCP ->", msg);

    // A resposta pode chegar aos pedaços: readLine junta-os até ao '\n'
    st = conn.readLine(reply, MAX_REPLY);
    if (st != IoStatus::OK) return failed("read", st, conn, retry);
    LOG_MSG("TCP <-", reply);
    return true;
}
