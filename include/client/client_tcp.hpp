#ifndef CLIENT_TCP_HPP
#define CLIENT_TCP_HPP

#include "common/config.hpp"

#include <string>
#include <netdb.h>

// Cliente TCP do DS: só guarda o endereço; cada pedido usa uma ligação nova
class ClientTCP{
    public:
        // Só resolve o endereço. Lança std::runtime_error se o getaddrinfo falhar
        ClientTCP(const std::string& host, const std::string& port, int timeoutSec = TCP_TIMEOUT_SEC);
        ~ClientTCP();

        ClientTCP(const ClientTCP&)            = delete;
        ClientTCP& operator=(const ClientTCP&) = delete;

        // Envia o pedido e lê uma linha; se a ligação falhar, repete até TCP_MAX_TRIES vezes
        bool request(const std::string& msg, std::string& reply);

    private:
        // Limite de segurança para uma resposta mal formada sem '\n'
        static const size_t MAX_REPLY = 1 << 20;

        // Uma tentativa numa ligação nova; retry diz se vale a pena repetir
        bool attempt(const std::string& msg, std::string& reply, bool& retry);

        addrinfo* res;
        int       timeoutSec;
        std::string host, port;   // só para as mensagens de erro
};

#endif
