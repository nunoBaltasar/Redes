#ifndef CLIENT_TCP_HPP
#define CLIENT_TCP_HPP

#include "common/config.hpp"

#include <string>
#include <netdb.h>

// Cliente TCP do DS. Guarda só o endereço; cada pedido abre e fecha a sua
// própria ligação (um socket TCP só pode fazer connect uma vez).
class ClientTCP{
    public:
        // Só resolve o endereço (não liga a nada).
        // Lança std::runtime_error se o getaddrinfo falhar
        ClientTCP(const std::string& host, const std::string& port, int timeoutSec = TCP_TIMEOUT_SEC);
        ~ClientTCP();

        ClientTCP(const ClientTCP&)            = delete;
        ClientTCP& operator=(const ClientTCP&) = delete;

        // Faz o pedido e lê a resposta (uma linha). Se a ligação falhar (connect, timeout,
        // DS fecha a meio), repete-o numa ligação nova até TCP_MAX_TRIES vezes (config.hpp).
        // Em caso de erro mostra a causa e devolve false
        bool request(const std::string& msg, std::string& reply);

    private:
        // Limite de segurança para uma resposta mal formada sem '\n'
        static const size_t MAX_REPLY = 1 << 20;

        // Uma tentativa numa TcpConn nova: connect -> envia msg -> lê até '\n' -> close.
        // Se falhar, retry diz se vale a pena tentar outra vez
        bool attempt(const std::string& msg, std::string& reply, bool& retry);

        addrinfo* res;
        int       timeoutSec;
        std::string host, port;   // só para as mensagens de erro
};

#endif
