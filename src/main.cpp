#include "client/client_tcp.hpp"
#include "client/client_udp.hpp"
#include "client/commands.hpp"
#include "client/session.hpp"
#include "common/config.hpp"
#include "common/validation.hpp"
#include "server/peer_server.hpp"

#include <sstream>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <cerrno>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>

using namespace std;

// Flag do Ctrl+C
static volatile sig_atomic_t stopped = 0;

static void signalHandler(int sig){
    (void)sig;
    stopped = 1;
}

// Se o servidor de peers terminou, avisa e recolhe-o (não fica zombie)
static void checkPeerServer(pid_t& serverPid){
    if (serverPid <= 0) return;
    if (waitpid(serverPid, nullptr, WNOHANG) == serverPid){
        cerr << "warning: the peer server stopped; other users cannot download from you\n";
        serverPid = -1;
    }
}

int main(int argc, char *argv[]){
    string peerport;
    string dsip   = DEF_DSIP;
    string dsport = DEF_DSPORT;
    bool hasPeerport = false;

    struct sigaction sa{};
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = signalHandler;
    sa.sa_flags   = 0;
    sigaction(SIGINT, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);

    for (int i = 1; i < argc; i++){
        string arg = argv[i];
        if (arg == "-m"){
            if (i + 1 >= argc){ cerr << "Missing value for -m\n"; exit(1); }
            peerport = argv[++i];
            hasPeerport = true;
        }else if (arg == "-n"){
            if (i + 1 >= argc){ cerr << "Missing value for -n\n"; exit(1); }
            dsip = argv[++i];
        }else if (arg == "-p"){
            if (i + 1 >= argc){ cerr << "Missing value for -p\n"; exit(1); }
            dsport = argv[++i];
        }else{
            cerr << "Unknown argument: " << arg << "\n";
            cerr << "Usage: " << argv[0] << " -m peerport [-n DSIP] [-p DSport]\n";
            exit(1);
        }
    }
    if (!hasPeerport){
        cerr << "Usage: " << argv[0] << " -m peerport [-n DSIP] [-p DSport]\n";
        exit(1);
    }
    if (!validate_port(peerport)){
        cerr << "Invalid peerport '" << peerport << "' (must be an integer from 1 to 65535)\n";
        exit(1);
    }
    if (!validate_port(dsport)){
        cerr << "Invalid DSport '" << dsport << "' (must be an integer from 1 to 65535)\n";
        exit(1);
    }

    // Criado antes do fork: se a porta estiver ocupada, o erro aparece já
    int listenFd;
    try{
        listenFd = createListenSocket(peerport);
    }catch (const exception& e){
        cerr << e.what() << "\n";
        exit(1);
    }

    // Filho: servidor de peers. Pai: comandos do utilizador
    cout.flush();                         // o filho não herda texto por escrever (sairia duplicado)
    cerr.flush();
    pid_t parentPid = getpid();
    pid_t serverPid = fork();
    if (serverPid == -1){
        cerr << "fork: " << strerror(errno) << "\n";
        close(listenFd);
        exit(1);
    }
    if (serverPid == 0){
        runPeerServer(listenFd, parentPid);
        _exit(0);                         // _exit: não corre os destrutores nem esvazia os buffers do pai
    }
    close(listenFd);

    unique_ptr<ClientUDP> ds;
    unique_ptr<ClientTCP> dsTCP;
    try{
        ds.reset(new ClientUDP(dsip, dsport));
        dsTCP.reset(new ClientTCP(dsip, dsport));
    }catch (const exception& e){
        cerr << e.what() << "\n";
        kill(serverPid, SIGTERM);         // o servidor já arrancou: não o deixar órfão
        waitpid(serverPid, nullptr, 0);
        exit(1);
    }

    string input, command;
    User user{};

    while (!stopped && getline(cin, input)){
        checkPeerServer(serverPid);
        stringstream ss(input);
        if (!(ss >> command)) continue;
        string w1, w2, extra;

        if (command == "login"){
            if (!(ss >> w1) || !(ss >> w2) || (ss >> extra)){
                cout << "login: expected 2 arguments (UID password)\n"; continue;
            }
            cmd_login(w1, w2, peerport, user, *ds);

        }else if (command == "logout"){
            if (ss >> extra){ cout << "logout: takes no arguments\n"; continue; }
            cmd_logout(user, *ds);

        }else if (command == "unregister"){
            if (ss >> extra){ cout << "unregister: takes no arguments\n"; continue; }
            cmd_unregister(user, *ds);

        }else if (command == "exit"){
            if (ss >> extra){ cout << "exit: takes no arguments\n"; continue; }
            if (user.getLIN()){ cout << "please logout before exiting\n"; continue; }
            break;

        }else if (command == "publish"){
            if (!(ss >> w1) || !(ss >> w2) || (ss >> extra)){
                cout << "publish: expected 2 arguments (filename label)\n"; continue;
            }
            cmd_publish(user, w1, w2, *ds);

        } else if (command == "remove"){
            if (!(ss >> w1) || (ss >> extra)){
                cout << "remove: expected 1 argument (filename)\n"; continue;
            }
            cmd_remove(user, w1, *ds);
        } else if (command == "list"){
            if (ss >> extra){ cout << "list: takes no arguments\n"; continue; }
            cmd_list(*ds);

        } else if (command == "versions"){
            if (!(ss >> w1) || (ss >> extra)){
                cout << "versions: expected 1 argument (filename)\n"; continue;
            }
            cmd_versions(w1, *dsTCP);

        }else if (command == "get"){
            if (!(ss >> w1) || (ss >> extra)){
                cout << "get: expected 1 argument (filename)\n"; continue;
            }
            cmd_get(w1, user, *ds, *dsTCP);

        }else{
            cout << "unknown command '" << command << "'\n";
        }
    }

    if (stopped){
        cout << "\nInterrupted.\n";
    }

    // Ctrl+C ou Ctrl+D com sessão aberta: fazer logout
    if ((stopped || cin.eof()) && user.getLIN()){
        cout << "logging out...\n";
        cmd_logout(user, *ds);
    }

    // Termina o servidor de peers e espera por ele
    if (serverPid > 0){
        kill(serverPid, SIGTERM);
        while (waitpid(serverPid, nullptr, 0) == -1 && errno == EINTR){}
    }
    return 0;
}
