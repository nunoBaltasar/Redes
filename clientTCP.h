#ifndef CLIENTTCP_H
#define CLIENTTCP_H

#include <string>
#include <netdb.h>

// Cliente TCP do DS. Guarda só o endereço; cada pedido abre e fecha a sua
// própria ligação (um socket TCP só pode fazer connect uma vez).
class ClientTCP{
    public:
        // Só resolve o endereço (não liga a nada).
        // Lança std::runtime_error se o getaddrinfo falhar
        ClientTCP(const std::string& host, const std::string& port, int timeoutSec = 6);
        ~ClientTCP();

        ClientTCP(const ClientTCP&)            = delete;
        ClientTCP& operator=(const ClientTCP&) = delete;

        // socket -> connect -> envia msg -> lê até '\n' -> close.
        // Em caso de erro mostra a causa e devolve false
        bool request(const std::string& msg, std::string& reply);

    private:
        // Limite de segurança para uma resposta mal formada sem '\n'
        static const size_t MAX_REPLY = 1 << 20;

        addrinfo* res;
        int       timeoutSec;
        std::string host, port;   // só para as mensagens de erro
};

#endif
