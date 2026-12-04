#ifndef LOG_HPP
#define LOG_HPP

// make VERBOSE=1: mostra em stderr cada mensagem trocada (o make normal não gera código)

#ifdef VERBOSE

#include <cstdio>
#include <iostream>
#include <string>

// Torna visíveis os caracteres invisíveis: '\n' -> "\n", outros -> "\xHH"
inline std::string logEscape(const std::string& s){
    std::string out;
    for (unsigned char c : s){
        if (c == '\n')                 out += "\\n";
        else if (c >= 32 && c < 127)   out += c;
        else{
            char hex[5];
            snprintf(hex, sizeof(hex), "\\x%02X", c);
            out += hex;
        }
    }
    return out;
}

#define LOG_MSG(tag, msg) (std::cerr << "[" << (tag) << "] " << logEscape(msg) << "\n")

#else

// Sem VERBOSE a macro desaparece: os argumentos nem chegam a ser avaliados
#define LOG_MSG(tag, msg) ((void)0)

#endif

#endif
