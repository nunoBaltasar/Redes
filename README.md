# Redes
Projeto de redes


Redes/
├── makefile  .gitignore
├── include/
│   ├── common/   config.hpp  log.hpp  validation.hpp
│   ├── client/   client_udp.hpp  client_tcp.hpp  commands.hpp  session.hpp
│   └── server/   peer_server.hpp
├── src/
│   ├── main.cpp
│   ├── common/   validation.cpp
│   ├── client/   client_udp.cpp  client_tcp.cpp  commands.cpp
│   └── server/   peer_server.cpp
└── build/        (gerado pelo make; ignorado pelo git)



 cmd_versions("a.txt")
      │
      ▼
 ClientTCP::request ── até 3 tentativas ──┐
      │                                    │
      ▼                                    │
 ClientTCP::attempt                        │
      │                                    │
      │  TcpConn conn;                     (vazia: fd = -1)
      │  conn.connectTo(DS) ──► socket() → setTimeouts(3 s) → connect()   ═══ ligação ao DS ═══
      │  conn.writeAll("VRS a.txt\n") ──► send(MSG_NOSIGNAL) até enviar tudo  ───────► DS
      │  conn.readLine(reply) ─┐
      │                        │  buf vazio → fill() → recv  ◄─────── "RVR OK 113414 0 la"
      │                        │  sem '\n'  → fill() → recv  ◄─────── "bel 20261026-165704 AVL\n"
      │                        └► encontrou '\n' → reply = "RVR OK 113414 0 label ... AVL\n"
      │  return true
      ▼
 }  ← fim do attempt: o destrutor da conn faz close(fd)              ═══ ligação fechada ═══
      │
      ▼
 checkResponseVRS(reply) → tabela no ecrã

 Se alguma operação falhar:
   IoStatus = TIMEOUT / CLOSED / ERROR       → failed(): mensagem + retry = true  → nova tentativa
   IoStatus = INTERRUPTED / TOO_LONG / LOCAL → failed(): mensagem + retry = false → desiste