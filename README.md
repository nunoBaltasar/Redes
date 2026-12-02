# Redes
Projeto de redes: **NetBoX** (Redes de Computadores 2026/2027, LEIC Alameda), Fase III.

Grupo XX: `<número> <nome>`, `<número> <nome>`

Partilha de ficheiros entre utilizadores (peers). Um Directory Server (DS), fornecido pelos docentes, guarda quem está registado, quem tem login feito e quem publicou cada ficheiro. Os ficheiros em si passam **diretamente de um user para outro**.


## Compilar e executar

```bash
make            # compila e cria o executável ./user nesta pasta
make clean      # apaga o executável e os ficheiros de compilação (build/)

./user -m peerport [-n DSIP] [-p DSport]
```

| Opção | Significado |
|---|---|
| `-m peerport` | **obrigatória**: porta TCP onde este user recebe pedidos de outros peers |
| `-n DSIP` | IP do DS (por omissão `193.136.138.142`; no LT5 usar `192.168.1.1`) |
| `-p DSport` | porta do DS (por omissão `59000`) |


## Comandos

| Comando | O que faz |
|---|---|
| `login UID password` | entra (ou regista, se o UID for novo) |
| `logout` | sai da sessão |
| `unregister` | apaga o registo do utilizador |
| `publish filename label` | anuncia ao DS um ficheiro desta pasta |
| `remove filename` | deixa de anunciar um ficheiro publicado |
| `list` | lista os ficheiros conhecidos pelo DS |
| `versions filename` | mostra quem publicou o ficheiro (tamanho, label, data, online/offline) |
| `get filename` | descarrega o ficheiro diretamente de outro peer |
| `exit` | termina (é preciso fazer logout antes) |


## Estrutura

```
Redes/
├── makefile  .gitignore  README.md
├── include/        headers (.hpp), com a mesma organização de src/
│   ├── common/     config.hpp  log.hpp  validation.hpp  tcp_conn.hpp
│   ├── client/     client_udp.hpp  client_tcp.hpp  peer_client.hpp  commands.hpp  session.hpp
│   └── server/     peer_server.hpp
├── src/
│   ├── main.cpp    argumentos, arranque do servidor de peers e leitura dos comandos
│   ├── common/     validation.cpp  tcp_conn.cpp
│   ├── client/     client_udp.cpp  client_tcp.cpp  peer_client.cpp  commands.cpp
│   └── server/     peer_server.cpp
└── build/          (gerado pelo make; ignorado pelo git)
```

| Pasta | Papel | Ficheiros |
|---|---|---|
| `client/` | tudo o que o user **pede** | `client_udp`: comunicação UDP com o DS (login, publish, list, ...) · `client_tcp`: comunicação TCP com o DS (versions) · `peer_client`: descarregar de outro peer (get) · `commands`: cada comando (validar, enviar, mostrar a resposta) · `session`: estado da sessão (UID, password, login) |
| `server/` | tudo o que o user **serve** | `peer_server`: servidor TCP que envia ficheiros a outros peers |
| `common/` | partilhado pelos dois | `tcp_conn`: uma ligação TCP (envio/receção completos, timeouts) · `validation`: regras do enunciado (UID, password, filename, label, ...) · `config`: constantes (timeouts, tentativas, limites) · `log`: mensagens do protocolo com `make VERBOSE=1` |


## Como funciona

### Dois processos

Ao arrancar, o programa divide-se em 2 processos (`fork`), que correm ao mesmo tempo:

```
                         ./user -m 58000
                                │
                              fork()
               ┌────────────────┴─────────────────┐
     processo principal                     processo filho
     lê os comandos do teclado              servidor de peers (porta -m)
     fala com o DS (UDP e TCP)              cada pedido de outro peer é atendido
     faz o download no get                  numa thread própria (máximo 8 ao mesmo tempo)
```

O user pode escrever comandos enquanto outros peers descarregam ficheiros dele.

### Um comando normal (ex.: `login`, `list`, `versions`)

```
 comando ──► validar os argumentos ──► enviar o pedido ao DS ──► mostrar a resposta
                (nada é enviado              (UDP, ou TCP            (ou o erro, sem
                 se for inválido)             no versions)            terminar o programa)
```

### O comando `get filename`

```
 get grupo.txt
      │
      ├─ 1. VRS grupo.txt ───────────► DS (TCP)     "quem tem este ficheiro?"
      │      ◄── RVR OK 113414 ... AVL ...
      ├─ 2. escolhe a versão mais recente de um peer online (AVL)
      ├─ 3. WHR grupo.txt 113414 ────► DS (UDP)     "onde está esse peer?"
      │      ◄── RWH OK 192.168.1.20 58000
      ├─ 4. GET grupo.txt ───────────► peer (TCP)   ligação direta ao outro user
      │      ◄── RGT OK 1234 <bytes do ficheiro>
      └─ 5. guarda o ficheiro nesta pasta
```

Do outro lado, o servidor de peers recebe o `GET`, confirma que o ficheiro existe na pasta dele e envia-o (ou responde que não está disponível).


## Decisões

- **get:** escolhe a versão online mais recente. Se o ficheiro já existir localmente, guarda como `nome(1).ext`, `nome(2).ext`, ... (nunca sobrescreve).
- O ficheiro é recebido para `nome.part` e só fica com o nome final quando chega completo; se a transferência falhar, o `.part` é apagado.
- Pedir um ficheiro publicado pelo próprio user: `you are the publisher of this file`.
- O servidor fecha a ligação depois de enviar o ficheiro. Respostas: `RGT OK` (ficheiro), `RGT NOK` (não existe), `RGT ERR` (pedido inválido), `ERR` (mensagem desconhecida).
- Falhas de rede: timeout de 3 s e até 3 tentativas (UDP, TCP com o DS e get).
- Nenhum erro de rede termina o programa; `SIGPIPE` é ignorado.
- Ctrl+C ou Ctrl+D com sessão aberta: faz logout antes de sair.
- Se o processo principal terminar, o servidor de peers termina também.


## Limitações

- Fora da rede do LT5, o NAT pode impedir outros peers de se ligarem a este user.
- O arranque do servidor usa `prctl` (específico de Linux).
