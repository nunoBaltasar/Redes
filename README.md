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