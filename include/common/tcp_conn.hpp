#ifndef TCP_CONN_HPP
#define TCP_CONN_HPP

#include <cstddef>
#include <string>
#include <sys/socket.h>

// Porque é que uma operação numa ligação TCP terminou
enum class IoStatus{
    OK,            // correu bem
    CLOSED,        // o outro lado fechou a ligação antes de chegar o esperado (recv devolveu 0)
    TIMEOUT,       // passou o tempo de SO_RCVTIMEO/SO_SNDTIMEO (ou do connect) sem resposta
    ERROR,         // outro erro de rede: ligação recusada, reset, EPIPE...
    INTERRUPTED,   // interrompido por um sinal (Ctrl+C)
    TOO_LONG,      // mensagem maior do que o máximo permitido
    LOCAL          // falha local (criar/configurar o socket, escrever no disco): repetir não resolve
};

// Texto para mostrar ao utilizador (err é o errno guardado no momento do erro)
std::string ioStatusText(IoStatus st, int err);
// Falhas de rede em que vale a pena tentar outra vez numa ligação nova
bool ioRetryable(IoStatus st);


// Uma ligação TCP. Cada ligação tem a sua própria TcpConn:
//   - no cliente começa vazia e connectTo cria o socket e liga;
//   - no servidor "adota" o socket que o accept devolveu (já ligado).
// É dona do socket: o destrutor fecha-o, seja qual for o caminho por onde se sai.
//
// O TCP é um fluxo de bytes: um send pode enviar menos do que o pedido e uma mensagem
// pode chegar aos pedaços. Todas as funções repetem as chamadas até completar, todas
// respeitam os timeouts e nenhuma escrita gera SIGPIPE.
class TcpConn{
    public:
        TcpConn();                    // vazia (sem socket)
        explicit TcpConn(int fd);     // adota um socket já ligado
        ~TcpConn();                   // close(fd)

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
        // Lê uma palavra terminada por ' ' ou '\n'. O separador é consumido e
        // devolvido em delim (para se saber se a mensagem acabou ou continua)
        IoStatus readToken(std::string& token, char& delim, std::size_t maxLen);
        // Lê exatamente 1 byte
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
        // Bytes já recebidos mas ainda não consumidos: buf[start..].
        // Um recv pode trazer mais do que o pedido (ex.: o cabeçalho "RGT OK 1234 " e o
        // início do ficheiro juntos); o que sobra fica aqui para a leitura seguinte
        std::string buf;
        std::size_t start;
};

#endif
