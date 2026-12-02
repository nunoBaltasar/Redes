#include "client/peer_client.hpp"
#include "common/config.hpp"
#include "common/log.hpp"
#include "common/tcp_conn.hpp"
#include "common/validation.hpp"

#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iostream>

using namespace std;

namespace {
    // O ficheiro temporário (.part) de uma tentativa. O destrutor apaga-o, a não ser
    // que keep() tenha sido chamado: assim, em QUALQUER falha, o .part desaparece
    struct TempFile{
        string path;
        int    fd;
        bool   kept;

        TempFile(string p) : path(p), kept(false){
            // O_TRUNC: se sobrou um .part de uma tentativa anterior, começa vazio
            fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        }
        ~TempFile(){
            if (fd != -1) close(fd);
            if (!kept) unlink(path.c_str());
        }
        void keep(){ kept = true; }
    };
}

// Resposta que não segue o protocolo: mostra-a e não repete (daria o mesmo resultado)
static GetResult protocolError(string what, bool& retry){
    cerr << "unexpected reply from peer: " << what << "\n";
    retry = false;
    return GetResult::FAILED;
}

// Falha de rede/local: mostra a causa (exceto Ctrl+C) e decide se vale a pena repetir
static GetResult ioFailed(string what, IoStatus st, const TcpConn& conn, bool& retry){
    if (st != IoStatus::INTERRUPTED)
        cerr << what << ": " << ioStatusText(st, conn.lastErrno()) << "\n";
    retry = ioRetryable(st);
    return GetResult::FAILED;
}

// Uma tentativa numa ligação nova. Respostas possíveis do peer:
//   "RGT OK Fsize " + Fsize bytes + "\n"  |  "RGT NOK\n"  |  "RGT ERR\n"  |  "ERR\n"
static GetResult attemptGet(const addrinfo* peer, string peerName, string filename,
                            string savePath, long long& size, bool& retry){
    retry = false;
    TcpConn conn;                          // o destrutor fecha a ligação no fim

    IoStatus st = conn.connectTo(peer->ai_addr, peer->ai_addrlen, TCP_TIMEOUT_SEC);
    if (st != IoStatus::OK) return ioFailed("connect to peer " + peerName, st, conn, retry);

    string request = "GET " + filename + "\n";
    st = conn.writeAll(request);
    if (st != IoStatus::OK) return ioFailed("write", st, conn, retry);
    LOG_MSG("PEER ->", request);

    string code, status, sizeText;
    char   delim;

    st = conn.readToken(code, delim, 16);
    if (st != IoStatus::OK) return ioFailed("read", st, conn, retry);
    if (code == "ERR" && delim == '\n') return protocolError("ERR (request rejected)", retry);
    if (code != "RGT" || delim != ' ')  return protocolError(code, retry);

    st = conn.readToken(status, delim, 16);
    if (st != IoStatus::OK) return ioFailed("read", st, conn, retry);
    if (status == "NOK" && delim == '\n'){
        LOG_MSG("PEER <-", "RGT NOK\n");
        return GetResult::NOT_AVAILABLE;
    }
    if (status == "ERR" && delim == '\n') return protocolError("RGT ERR (request rejected)", retry);
    if (status != "OK"  || delim != ' ')  return protocolError("RGT " + status, retry);

    st = conn.readToken(sizeText, delim, 16);
    if (st != IoStatus::OK) return ioFailed("read", st, conn, retry);
    if (!parse_fsize(sizeText, size)) return protocolError("invalid Fsize '" + sizeText + "'", retry);

    // Os bytes vão para o .part: um download incompleto nunca fica com o nome final
    TempFile tmp(savePath + ".part");
    if (tmp.fd == -1){
        cerr << "cannot create '" << tmp.path << "': " << strerror(errno) << "\n";
        return GetResult::FAILED;
    }

    if (delim == ' '){                     // "RGT OK Fsize " + dados + "\n"
        st = conn.readToFile(tmp.fd, size);
        if (st != IoStatus::OK) return ioFailed("receiving file", st, conn, retry);

        char end;
        st = conn.readByte(end);
        if (st != IoStatus::OK) return ioFailed("receiving file", st, conn, retry);
        if (end != '\n') return protocolError("file data longer than Fsize", retry);
    }
    else if (size != 0){                   // "RGT OK Fsize\n" só faz sentido com Fsize = 0
        return protocolError("missing file data", retry);
    }
    LOG_MSG("PEER <-", "RGT OK " + sizeText + " [" + sizeText + " bytes of data]\n");

    // O ficheiro chegou completo: fechá-lo e dar-lhe o nome final
    int fd = tmp.fd;
    tmp.fd = -1;                           // o destrutor do TempFile já não o fecha
    if (close(fd) == -1 || rename(tmp.path.c_str(), savePath.c_str()) == -1){
        cerr << "cannot save '" << savePath << "': " << strerror(errno) << "\n";
        return GetResult::FAILED;
    }
    tmp.keep();
    return GetResult::OK;
}

GetResult downloadFromPeer(string ip, string port, string filename, string savePath, long long& size){
    addrinfo hints{};
    addrinfo* res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int errcode = getaddrinfo(ip.c_str(), port.c_str(), &hints, &res);
    if (errcode != 0){
        cerr << "getaddrinfo: " << gai_strerror(errcode) << "\n";
        return GetResult::FAILED;
    }

    string peerName = ip + ":" + port;
    GetResult result = GetResult::FAILED;
    bool retry = false;
    for (int n = 1; n <= PEER_MAX_TRIES; n++){
        result = attemptGet(res, peerName, filename, savePath, size, retry);
        if (result != GetResult::FAILED || !retry) break;
        if (n < PEER_MAX_TRIES)
            cerr << "retrying (" << n + 1 << "/" << PEER_MAX_TRIES << ")\n";
    }
    if (result == GetResult::FAILED && retry)
        cerr << "could not get the file from the peer after " << PEER_MAX_TRIES << " attempts\n";

    freeaddrinfo(res);
    return result;
}
