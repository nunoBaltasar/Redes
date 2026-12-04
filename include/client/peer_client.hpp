#ifndef PEER_CLIENT_HPP
#define PEER_CLIENT_HPP

#include <string>

// Cliente TCP de outro peer (o lado que descarrega no comando get)

enum class GetResult{
    OK,
    NOT_AVAILABLE,   // o peer respondeu "RGT NOK"
    FAILED           // erro (a mensagem já foi mostrada) ou Ctrl+C
};

// Pede o ficheiro a ip:port e guarda-o em savePath (via .part, só renomeado se chegar completo).
// Em falhas de rede repete até PEER_MAX_TRIES vezes. size (saída): tamanho recebido
GetResult downloadFromPeer(std::string ip, std::string port, std::string filename, std::string savePath, long long& size);

#endif
