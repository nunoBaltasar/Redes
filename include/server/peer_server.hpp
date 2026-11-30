#ifndef PEER_SERVER_HPP
#define PEER_SERVER_HPP

#include <string>

// Servidor TCP de peers: escuta na porta do -m e responde a "GET filename".
// Corre no processo filho criado pelo main (fork) e atende um peer de cada vez.
// Só volta quando o processo receber SIGINT/SIGTERM, ou se não conseguir escutar na porta
void tcpPeerServer(const std::string& peerPort);

#endif
