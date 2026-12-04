#ifndef TCP_CONN_HPP
#define TCP_CONN_HPP

#include <cstddef>
#include <string>
#include <sys/socket.h>

// Porque é que uma operação numa ligação TCP terminou
enum class IoStatus{
    OK,
    CLOSED,        // o outro lado fechou a ligação (recv devolveu 0)
    TIMEOUT,       // expirou o SO_RCVTIMEO/SO_SNDTIMEO ou o connect
    ERROR,         // outro erro de rede: ligação recusada, reset, EPIPE...
    INTERRUPTED,   // interrompido por um sinal (Ctrl+C)
    TOO_LONG,
    LOCAL          // falha local (socket, disco): repetir não resolve
};

// Texto para mostrar ao utilizador (err é o errno guardado no momento do erro)
std::string ioStatusText(IoStatus st, int err);
// Falhas de rede em que vale a pena tentar outra vez numa ligação nova
bool ioRetryable(IoStatus st);


// Uma ligação TCP (RAII: o destrutor fecha o socket). Envia e lê mensagens completas,
// com timeouts e sem SIGPIPE
class TcpConn{
    public:
        TcpConn();
        explicit TcpConn(int fd);     // adota o socket devolvido pelo accept
        ~TcpConn();

        // Copiar faria duas TcpConn fechar o mesmo socket
        TcpConn(const TcpConn&) = delete;
        TcpConn& operator=(const TcpConn&) = delete;

        // socket -> timeouts -> connect. O SO_SNDTIMEO também limita o connect (Linux)
        IoStatus connectTo(const sockaddr* addr, socklen_t len, int timeoutSec);
        // SO_RCVTIMEO e SO_SNDTIMEO: nenhum recv/send espera mais do que timeoutSec
        IoStatus setTimeouts(int timeoutSec);

        // Envia tudo, repetindo o send até acabar
        IoStatus writeAll(const char* data, std::size_t len);
        IoStatus writeAll(std::string s);

        // Lê até ao '\n' (incluído em line). Mais de maxLen bytes sem '\n' -> TOO_LONG
        IoStatus readLine(std::string& line, std::size_t maxLen);
        // Lê uma palavra até ' ' ou '\n'; o separador vai em delim
        IoStatus readToken(std::string& token, char& delim, std::size_t maxLen);
        IoStatus readByte(char& c);
        // Lê exatamente n bytes e escreve-os no ficheiro aberto outFd (dados binários)
        IoStatus readToFile(int outFd, std::size_t n);

        int lastErrno() const;

    private:
        // Traz da rede mais bytes para o buffer (um recv)
        IoStatus fill();
        // Classifica o errno atual e guarda-o em err
        IoStatus fail();

        int         fd;
        int         err;
        // Bytes recebidos mas ainda não lidos (buf[start..]): um recv pode trazer mais do que o pedido
        std::string buf;
        std::size_t start;
};

#endif
