#ifndef COMMANDS_HPP
#define COMMANDS_HPP

#include "client/client_tcp.hpp"
#include "client/client_udp.hpp"
#include "client/session.hpp"

#include <string>

// Um comando do utilizador = validar localmente -> montar o pedido -> enviar/receber
// -> interpretar a resposta (mostrar o resultado e atualizar o User).
// Os erros são todos mostrados aqui dentro; nenhum termina o programa.

void cmd_login(const std::string& uid, const std::string& pw, const std::string& peerport, User& user, ClientUDP& ds);
void cmd_logout(User& user, ClientUDP& ds);
void cmd_unregister(User& user, ClientUDP& ds);
void cmd_publish(User& user, const std::string& filename, const std::string& label, ClientUDP& ds);
void cmd_remove(User& user, const std::string& filename, ClientUDP& ds);
void cmd_list(ClientUDP& ds);
void cmd_versions(const std::string& filename, ClientTCP& dsTCP);
void cmd_where(const std::string& filename, ClientTCP& dsTCP, ClientUDP& ds, std::string& peerIP, std::string& peerTCPport);
void cmd_get(const std::string& filename, ClientTCP& dsTCP);

#endif
