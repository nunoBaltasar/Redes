#ifndef CLIENT_UDP_HPP
#define CLIENT_UDP_HPP

#include "common/config.hpp"

#include <string>
#include <netdb.h>
#include <netinet/in.h>

// Socket UDP ligado ao DS. Abre no construtor e fecha no destrutor (RAII).
class ClientUDP{
    public:
        // Lança std::runtime_error se não conseguir criar o socket ou resolver o DS
        ClientUDP(const std::string& host, const std::string& port, int timeoutSec = UDP_TIMEOUT_SEC);
        ~ClientUDP();

        ClientUDP(const ClientUDP&)            = delete;
        ClientUDP& operator=(const ClientUDP&) = delete;

        bool send(const std::string& request);
        // Só aceita datagramas vindos do DS. Em timeout devolve false com errno = EAGAIN
        bool receive(std::string& reply);
        // Envia e espera resposta; em timeout retransmite até UDP_MAX_TRIES vezes (config.h).
        // Repetir um pedido é seguro porque o user.cpp alinha o estado local com a
        // resposta (ex.: RLO NLG -> logout local)
        bool sendAndReceive(const std::string& request, std::string& reply);

    private:
        // Chega para a maior resposta UDP (RLS com 50 filenames ~ 1257 bytes)
        static const int BUFSIZE = 2048;

        // Descarta datagramas atrasados de pedidos anteriores
        void drain();
        bool fromDS(const sockaddr_in& addr) const;

        int       fd;
        addrinfo* res;
};

#endif
