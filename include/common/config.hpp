#ifndef CONFIG_HPP
#define CONFIG_HPP

#include <cstddef>

// Parâmetros de rede, todos num só sítio

// DS por omissão (de fora do LT5; dentro do LT5 usar -n 192.168.1.1)
const char* const DEF_DSIP   = "193.136.138.142";
const char* const DEF_DSPORT = "59000";

// UDP: tempo de espera por cada resposta e nº de envios do mesmo pedido
const int UDP_TIMEOUT_SEC = 3;
const int UDP_MAX_TRIES   = 3;

// TCP: tempo máximo de cada connect/write/read e nº de tentativas da ligação inteira
const int TCP_TIMEOUT_SEC = 3;
const int TCP_MAX_TRIES   = 3;

// get: nº de tentativas de descarregar do mesmo peer antes de desistir
const int PEER_MAX_TRIES = 3;

// Servidor de peers: máximo de uploads em simultâneo (uma thread por ligação) e
// tamanho da fila do listen, onde os peers seguintes esperam por uma vaga
const int MAX_PEER_THREADS = 8;
const int LISTEN_BACKLOG   = 16;

// Fsize máximo (enunciado: 10 MB = 10 000 000 bytes)
const long long MAX_FSIZE = 10000000;

// Bytes de cada bloco ao transferir ficheiros: o ficheiro nunca precisa de caber
// todo em memória, e são poucas chamadas a read/send
const std::size_t FILE_CHUNK = 64 * 1024;

#endif
