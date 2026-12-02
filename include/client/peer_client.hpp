#ifndef PEER_CLIENT_HPP
#define PEER_CLIENT_HPP

#include <string>

// Cliente TCP de outro peer (o lado que descarrega no comando get)

enum class GetResult{
    OK,              // ficheiro recebido completo e guardado em savePath
    NOT_AVAILABLE,   // o peer respondeu "RGT NOK"
    FAILED           // erro (a mensagem já foi mostrada) ou Ctrl+C
};

// Liga-se a ip:port, envia "GET filename" e guarda o ficheiro recebido em savePath.
// Os bytes vão primeiro para savePath + ".part", que só passa a savePath se o ficheiro
// chegar completo; se falhar, o .part é apagado.
// Em falhas de rede repete numa ligação nova, até PEER_MAX_TRIES vezes (config.hpp).
// size (saída): o tamanho do ficheiro recebido
GetResult downloadFromPeer(std::string ip, std::string port, std::string filename, std::string savePath, long long& size);

#endif
