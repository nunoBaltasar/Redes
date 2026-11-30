#ifndef CONFIG_HPP
#define CONFIG_HPP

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

#endif
