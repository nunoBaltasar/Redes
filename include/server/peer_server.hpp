#ifndef PEER_SERVER_HPP
#define PEER_SERVER_HPP

#include <string>
#include <sys/types.h>

// Servidor TCP de peers: escuta na porta do -m e responde a "GET filename".

// Cria o socket de escuta. Chamada antes do fork: porta ocupada = erro no arranque
int createListenSocket(std::string port);

// Processo filho: serve cada GET numa thread (no máximo MAX_PEER_THREADS);
// volta com SIGTERM/SIGINT ou se o pai já tiver morrido
void runPeerServer(int listenFd, pid_t parentPid);

#endif
