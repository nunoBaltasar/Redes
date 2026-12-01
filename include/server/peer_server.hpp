#ifndef PEER_SERVER_HPP
#define PEER_SERVER_HPP

#include <string>
#include <sys/types.h>

// Servidor TCP de peers: escuta na porta do -m e responde a "GET filename".

// Cria o socket de escuta (socket -> SO_REUSEADDR -> bind -> listen).
// Chamada no PAI, antes do fork: se a porta estiver ocupada, o erro aparece logo
// ao arrancar. Lança std::runtime_error se falhar
int createListenSocket(std::string port);

// Corre no processo FILHO: aceita ligações e serve cada GET numa thread
// (no máximo MAX_PEER_THREADS ao mesmo tempo). Só volta quando receber SIGTERM/SIGINT,
// ou se o pai (parentPid) já tiver morrido
void runPeerServer(int listenFd, pid_t parentPid);

#endif
