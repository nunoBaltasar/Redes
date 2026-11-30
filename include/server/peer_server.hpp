#ifndef PEER_SERVER_HPP
#define PEER_SERVER_HPP

#include <string>

// Servidor TCP de peers, versão inicial (esqueleto): ainda não é arrancado pelo main.
// É reescrito como processo filho, com uma thread por ligação, no commit do servidor
void tcpPeerServer(const std::string& peerPort);

#endif
