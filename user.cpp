#include "clientUDP.h"
#include "clientTCP.h"
#include "config.h"
#include "validation.h"

#include <sstream>
#include <iostream>
#include <iomanip>
#include <vector>
#include <memory>
#include <stdexcept>
#include <fstream> 

#include <cstdlib>
#include <csignal>
#include <sys/stat.h>
#include <thread>

using namespace std;

static volatile sig_atomic_t stopped = 0;

static void signalHandler(int sig){
    (void)sig;
    stopped = 1;
}

class User{
    private:
        string pw;
        string uid;
        int isLIN;
    public:
        User(){
            this->pw    = "\0";
            this->uid   = "\0";
            this->isLIN = 0;
        }
        void setPW(string pw){
            this->pw = pw;
        }
        void setUID(string uid){
            this->uid = uid;
        }
        void setLIN(){
            this->isLIN = 1;
        }
        void setLOUT(){
            this->isLIN = 0;
        }
        string getPW(){
            return this->pw;
        }
        string getUID(){
            return this->uid;
        }
        int getLIN(){
            return this->isLIN;
        }
};

// Mensagens de validação local partilhadas por vários comandos
static const char* INVALID_FILENAME =
    "Invalid filename (max 24 chars: name of letters, digits, '-' or '_', a '.' and a 3-char extension)\n";
static const char* INVALID_LABEL =
    "Invalid label (1 to 20 chars: letters, digits, '-' or '_')\n";

static void printErr(){
    cout << "request rejected by DS (invalid syntax or values)\n";
}

static void checkResponseLogin(const string& reply, User& user, const string& uid, const string& pw){
    if      (reply == "RLI OK\n")  { cout << "successful login\n";    user.setUID(uid); user.setPW(pw); user.setLIN(); }
    else if (reply == "RLI NOK\n") { cout << "incorrect login attempt\n";                                              }
    else if (reply == "RLI REG\n") { cout << "new user registered\n"; user.setUID(uid); user.setPW(pw); user.setLIN(); }
    else if (reply == "RLI ERR\n" || reply == "ERR\n") { printErr();                                                  }
    else                           { cout << "unexpected reply: " << reply;                                            }
}

static void checkResponseLOU(const string& reply, User& user){
    if      (reply == "RLO OK\n")  { cout << "successful logout\n";    user.setLOUT(); }
    // NLG/UNR: para o DS já não há sessão (ex.: o RLO OK perdeu-se e isto é a retransmissão),
    // por isso o estado local também passa a logout
    else if (reply == "RLO NLG\n") { cout << "user not logged in\n";   user.setLOUT(); }
    else if (reply == "RLO WRP\n") { cout << "incorrect password\n";                  }
    else if (reply == "RLO UNR\n") { cout << "unknown user\n";         user.setLOUT(); }
    else if (reply == "RLO ERR\n" || reply == "ERR\n") { printErr();                 }
    else                           { cout << "unexpected reply: " << reply;           }
}

static void checkResponseUNR(const string& reply, User& user){
    if      (reply == "RUR OK\n")  { cout << "successful unregister\n";         user.setLOUT(); }
    // NOK/UNR: para o DS já não há sessão, por isso o estado local também passa a logout
    else if (reply == "RUR NOK\n") { cout << "user not logged in\n";            user.setLOUT(); }
    else if (reply == "RUR WRP\n") { cout << "incorrect unregister attempt\n";                  }
    else if (reply == "RUR UNR\n") { cout << "unknown user\n";                  user.setLOUT(); }
    else if (reply == "RUR ERR\n" || reply == "ERR\n") { printErr();                          }
    else                           { cout << "unexpected reply: " << reply;                     }
}

static void checkResponsePUB(const string& reply){
    if (reply == "RPB OK\n") { cout << "successful publication\n";}
    else if (reply == "RPB NOK\n") { cout << "unsuccessful publication\n";}
    else if (reply == "RPB NLG\n") { cout << "user not logged in\n";}
    else if (reply == "RPB WRP\n") { cout << "incorrect password\n";}
    else if (reply == "RPB UNR\n") {cout << "user not registered\n";}
    else if (reply == "RPB ERR\n" || reply == "ERR\n") { printErr(); }
    else                           { cout << "unexpected reply: " << reply; }
}

static void checkResponseREM(const string& reply){
    if (reply == "RRM OK\n") { cout << "successful removal\n";}
    else if (reply == "RRM NOK\n") { cout << "resource not found\n";} // NOK: não foi publicado por ESTE user (não se removem publicações de outros)
    else if (reply == "RRM UNR\n") {cout << "user not registered\n";}
    else if (reply == "RRM WRP\n") {cout << "incorrect password\n";}
    else if (reply == "RRM NLG\n") {cout << "user not logged in\n";}
    else if (reply == "RRM ERR\n" || reply == "ERR\n") { printErr(); }
    else                           { cout << "unexpected reply: " << reply; }
}

static void cmd_login(const string& uid, const string& pw, const string& peerport,
                      User& user, ClientUDP& ds){
    if (user.getLIN()){
        cout << "Already logged in as " << user.getUID() << "\n";
        return;
    }
    if (!validate_uid(uid)){
        cout << "Invalid UID (must be exactly 6 numeric digits)\n";
        return;
    }
    if (!validate_password(pw)){
        cout << "Invalid password (must be exactly 8 alphanumeric characters)\n";
        return;
    }

    string reply;
    string request = "LIN " + uid + " " + pw + " " + peerport + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseLogin(reply, user, uid, pw);
}

static void cmd_logout(User& user, ClientUDP& ds){
    if (!user.getLIN()){ cout << "No user is currently logged in\n"; return; }

    string reply;
    string request = "LOU " + user.getUID() + " " + user.getPW() + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseLOU(reply, user);
}

static void cmd_unregister(User& user, ClientUDP& ds){
    if (!user.getLIN()){ cout << "No user is currently logged in\n"; return; }

    string reply;
    string request = "UNR " + user.getUID() + " " + user.getPW() + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseUNR(reply, user);
}

static void cmd_publish(User& user, const string& filename, const string& label, 
                        ClientUDP& ds){
    if (!user.getLIN()){
        cout << "User not logged in\n";
        return;
    }
    // Validações locais: se alguma falhar, não se envia nada ao DS
    if (!validate_filename(filename)){ cout << INVALID_FILENAME; return; }
    if (!validate_label(label))      { cout << INVALID_LABEL;    return; }

    // stat dá o tamanho sem abrir o ficheiro e distingue ficheiros de diretórios
    struct stat st;
    if (stat(filename.c_str(), &st) == -1){
        cout << "Error: file '" << filename << "' doesn't exist in the current directory\n";
        return;
    }
    if (!S_ISREG(st.st_mode)){
        cout << "Error: '" << filename << "' is not a regular file\n";
        return;
    }
    if (!validate_fsize(st.st_size)){
        cout << "Error: file is too large (max 10000000 bytes)\n";
        return;
    }

    string reply;
    string request = "PUB " + user.getUID() + " " + user.getPW() + " " + filename + " "
                   + to_string(st.st_size) + " " + label + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponsePUB(reply);
}

static void cmd_remove(User& user, const string& filename, ClientUDP& ds){
    if (!user.getLIN()){
        cout << "User not logged in\n";
        return;
    }
    if (!validate_filename(filename)){ cout << INVALID_FILENAME; return; }

    string reply;
    string request = "REM " + user.getUID() + " " + user.getPW() +" "+ filename +'\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseREM(reply);
}

// RLS OK filename1 ... filenameN (N <= 50) -> lista numerada
static void checkResponseLST(const string& reply){
    if (reply == "RLS NOK\n")                        { cout << "no resources published yet\n"; return; }
    if (reply == "RLS ERR\n" || reply == "ERR\n")    { printErr();                             return; }

    stringstream ss(reply);
    string code, status;
    if (reply.empty() || reply.back() != '\n' ||
        !(ss >> code >> status) || code != "RLS" || status != "OK"){
        cout << "unexpected reply: " << reply;
        return;
    }

    // Validar a resposta toda antes de imprimir, para não mostrar meia lista
    vector<string> files;
    string name;
    while (ss >> name){
        if (!validate_filename(name) || files.size() == 50){
            cout << "unexpected reply: " << reply;
            return;
        }
        files.push_back(name);
    }
    if (files.empty()){ cout << "unexpected reply: " << reply; return; }   // OK sem nenhum nome

    cout << files.size() << " file(s) available:\n";
    for (size_t i = 0; i < files.size(); i++)
        cout << right << setw(4) << i + 1 << ". " << files[i] << "\n";
}

static void cmd_list(ClientUDP& ds){
    string reply;
    if (!ds.sendAndReceive("LST\n", reply)) return;
    checkResponseLST(reply);
}

// RVR OK [UID Fsize label publication_time availability]* -> tabela legível
static void checkResponseVRS(const string& reply){
    if (reply == "RVR NOK\n")                         { cout << "no peers available for this file\n"; return; }
    if (reply == "RVR ERR\n" || reply == "ERR\n")    { printErr();                                    return; }

    stringstream ss(reply);
    string code, status;
    if (!(ss >> code >> status) || code != "RVR" || status != "OK"){
        cout << "unexpected reply: " << reply;
        return;
    }

    // Validar a resposta toda antes de imprimir, para não mostrar meia tabela
    struct Version{ string uid, fsize, label, time, avail; };
    vector<Version> versions;
    Version v;
    while (ss >> v.uid){
        if (!(ss >> v.fsize >> v.label >> v.time >> v.avail) ||
            (v.avail != "AVL" && v.avail != "NAV")){
            cout << "unexpected reply: " << reply;
            return;
        }
        versions.push_back(v);
    }
    if (versions.empty()){ cout << "no peers available for this file\n"; return; }

    cout << left << setw(8)  << "UID"   << setw(12) << "Size (B)" << setw(22) << "Label"
                 << setw(17) << "Published" << "Status\n";
    for (const Version& ver : versions)
        cout << left << setw(8)  << ver.uid  << setw(12) << ver.fsize << setw(22) << ver.label
                     << setw(17) << ver.time << (ver.avail == "AVL" ? "online" : "offline") << "\n";
}

static void cmd_versions(const string& filename, ClientTCP& dsTCP){
    if (!validate_filename(filename)){
        cout << INVALID_FILENAME;
        return;
    }
    string reply;
    if (!dsTCP.request("VRS " + filename + '\n', reply)) return;   // o erro já foi mostrado
    checkResponseVRS(reply);
}


static void checkResponseWHR(const string& reply, string& peerIP, string& peerTCPport){
    if (reply == "RWH NOK\n") {
        cout << "Publication or active session unavailable" <<endl;
        peerIP = "";
        peerTCPport = "";
        return;
    }

    string buffer;
    stringstream ss(reply);
    ss >> buffer >> buffer >> peerIP >> peerTCPport;
    cout << "The requested file has an online user with IP: " + peerIP + " and port: " + peerTCPport << endl;

}

static void cmd_where(const string& filename,  ClientTCP& dsTCP, ClientUDP& ds, string& peerIP, string& peerTCPport){
    if (!validate_filename(filename)){
        cout << INVALID_FILENAME;
        return;
    }
    string reply;
    if (!dsTCP.request("VRS " + filename + '\n', reply)) return;   // o erro já foi mostrado

    if (reply == "RVR NOK\n")                         { cout << "no peers available for this file\n"; return; }
    if (reply == "RVR ERR\n" || reply == "ERR\n")    { printErr();                                    return; }

    stringstream ss(reply);
    string code, status;
    if (!(ss >> code >> status) || code != "RVR" || status != "OK"){
        cout << "unexpected reply: " << reply;
        return;
    }

    // Validar a resposta toda antes de imprimir, para não mostrar meia tabela
    struct Version{ string uid, fsize, label, time, avail; };
    Version v;
    while (ss >> v.uid){
        if (!(ss >> v.fsize >> v.label >> v.time >> v.avail) ||
            (v.avail != "AVL" && v.avail != "NAV")){
            cout << "unexpected reply: " << reply;
            return;
        }
        if (v.avail == "AVL"){
            break;
        }
    }
    if (v.uid == ""){ cout << "no peers available for this file\n"; return; }
    

    if (!ds.sendAndReceive("WHR " + filename + " " + v.uid + '\n', reply)) return;

    checkResponseWHR(reply, peerIP, peerTCPport);

}

static void checkResponseGET(const string& reply, const string& filename){
    if (reply == "RVR NOK\n")                         { cout << "no files available\n"; return; }
    stringstream ss(reply);
    string code, status;
    if (!(ss >> code >> status) || code != "RVR" || status != "OK"){
        cout << "unexpected reply: " << reply;
        return;
    }
    int fSize;
    if (!(ss >> fSize)){
        cout << "unexpected reply: " << reply;
        return;
    }
    string fData;
    ofstream outfile(filename);
    while(1){
        if (!(ss >> fData)){
            cout << "unexpected reply: " << reply;
            break;
        }
        outfile << fData;
    }
    outfile << endl;
    outfile.close();

}

static void cmd_get(const string& filename, ClientTCP& dsTCP){
    if (!validate_filename(filename)){
        cout << INVALID_FILENAME;
        return;
    }
    string reply;
    if (!dsTCP.request("GET " + filename + '\n', reply)) return;   // o erro já foi mostrado
    checkResponseGET(reply, filename);
}

void tcpPeerServer(const string& peerPort){
    int fd, newfd;
    string buffer;
    ssize_t n;
    socklen_t addrlen;
    sockaddr_in addr{};
    addrinfo hints{};
    addrinfo* res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) exit(1);
    int errcode = getaddrinfo(NULL, peerPort.c_str(), &hints, &res);
    if ((errcode) != 0) exit(1);
    n = bind(fd, res->ai_addr, res->ai_addrlen);
    if (n==-1) exit(1);
    if (listen(fd, 5) == -1) exit(1);

    fd_set rdfs;
    string status, filename;
    while(!stopped){

        addrlen = sizeof(addr);
        if ((newfd = accept(fd, (struct sockaddr*) &addr, &addrlen)) == -1) exit(1);
        n = read(newfd, &buffer, 128);
        if (n==-1) exit(1);
        stringstream ss(buffer);
        ss >>  status >> filename;
        if (status == "GET"){

            struct stat st;
            if (stat(filename.c_str(), &st) == -1){
                write(1, "RGT ERR\n", 8);
                close(newfd);
                continue;
            }
            if (!S_ISREG(st.st_mode)){
                write(1, "RGT ERR\n", 8);
                close(newfd);
                continue;
            }
            off_t file_size = st.st_size;
            FILE *file = fopen(filename.c_str(), "r");
            if (file == NULL) {
                write(1, "RGT ERR\n", 8);
                close(newfd);
                continue;
            }
            string fData;
            fread(&buffer, 1, file_size, file);
            n = write(newfd, buffer.c_str(), n);
            if (n==-1) {
                exit(1);
                close(newfd);
                continue;            
            }

        }else{
            buffer = "RGT NOK\n";
            size_t len = buffer.length();
            write(1, buffer.c_str(), len);
        }
        
        close(newfd);

    }

    freeaddrinfo(res);
    close(fd);

    return;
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

    // Nenhum dos dois liga ao DS aqui: o TCP só liga dentro de cada pedido
    unique_ptr<ClientUDP> ds;
    unique_ptr<ClientTCP> dsTCP;
    try{
        ds.reset(new ClientUDP(dsip, dsport));
        dsTCP.reset(new ClientTCP(dsip, dsport));
    }catch (const exception& e){
        cerr << e.what() << "\n";
        exit(1);
    }

    string input, command;
    User user{};

    string peerIP, peerTCPport;

    //thread t(tcpPeerServer, peerport);

    while (!stopped && getline(cin, input)){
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
        }else if(command  == "where"){
            if (!(ss >> w1) ||  (ss >> extra)){
                cout << "versions: expected 1 arguments (filename)\n"; continue;
            }
            cmd_where(w1, *dsTCP, *ds, peerIP, peerTCPport);
        }else if (command == "get"){ 
            if (!(ss >> w1) || (ss >> extra)){
                cout << "versions: expected 1 argument (filename)\n"; continue;
            }
            if (peerIP == "" || peerTCPport == ""){
                cout << "no ip or port provided." << endl;
                continue;
            }
            unique_ptr<ClientTCP> dsPeer;
            try{
                dsPeer.reset(new ClientTCP(peerIP, peerTCPport));
            }catch (const exception& e){
                cerr << e.what() << "\n";
                exit(1);
            }
            cmd_get(w1, *dsTCP);
        }else{
            cout << "unknown command '" << command << "'\n";
        }
    }

    if (stopped){ 
        //t.join();
        cout << "\nInterrupted.\n";
    }
    //t.join();
    return 0;
}
