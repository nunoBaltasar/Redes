#include "client/commands.hpp"
#include "client/peer_client.hpp"
#include "common/validation.hpp"

#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>

using namespace std;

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

void cmd_login(const string& uid, const string& pw, const string& peerport,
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

void cmd_logout(User& user, ClientUDP& ds){
    if (!user.getLIN()){ cout << "No user is currently logged in\n"; return; }

    string reply;
    string request = "LOU " + user.getUID() + " " + user.getPW() + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseLOU(reply, user);
}

void cmd_unregister(User& user, ClientUDP& ds){
    if (!user.getLIN()){ cout << "No user is currently logged in\n"; return; }

    string reply;
    string request = "UNR " + user.getUID() + " " + user.getPW() + '\n';
    if (!ds.sendAndReceive(request, reply)) return;
    checkResponseUNR(reply, user);
}

void cmd_publish(User& user, const string& filename, const string& label, 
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

void cmd_remove(User& user, const string& filename, ClientUDP& ds){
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

void cmd_list(ClientUDP& ds){
    string reply;
    if (!ds.sendAndReceive("LST\n", reply)) return;
    checkResponseLST(reply);
}

// Uma versão de um ficheiro = um peer que o publicou (uma entrada do RVR)
struct Version{ string uid, fsize, label, time, avail; };

// publication_time no formato YYYYMMDD-HHMMSS (ex.: 20261026-165704)
static bool validTime(string t){
    if (t.length() != 15 || t[8] != '-') return false;
    for (size_t i = 0; i < t.length(); i++)
        if (i != 8 && !isdigit((unsigned char)t[i])) return false;
    return true;
}

// RVR OK [UID Fsize label publication_time availability]*  -> lista de versões.
// Valida a resposta TODA antes de devolver (para nunca se mostrar meia tabela).
// Se não houver versões ou a resposta for inválida, mostra a mensagem e devolve false
static bool parseVRS(string reply, vector<Version>& versions){
    if (reply == "RVR NOK\n")                       { cout << "no peers available for this file\n"; return false; }
    if (reply == "RVR ERR\n" || reply == "ERR\n")   { printErr();                                    return false; }

    stringstream ss(reply);
    string code, status;
    if (!(ss >> code >> status) || code != "RVR" || status != "OK"){
        cout << "unexpected reply: " << reply;
        return false;
    }

    Version v;
    while (ss >> v.uid){
        // A data tem de ter o formato certo: o get compara-as como texto para
        // escolher a mais recente, o que só dá a ordem certa com YYYYMMDD-HHMMSS
        if (!(ss >> v.fsize >> v.label >> v.time >> v.avail) || !validate_uid(v.uid) ||
            !validTime(v.time) || (v.avail != "AVL" && v.avail != "NAV")){
            cout << "unexpected reply: " << reply;
            return false;
        }
        versions.push_back(v);              // push_back guarda uma CÓPIA do v
    }
    if (versions.empty()){ cout << "no peers available for this file\n"; return false; }
    return true;
}

static void printVersions(vector<Version> versions){
    cout << left << setw(8)  << "UID"   << setw(12) << "Size (B)" << setw(22) << "Label"
                 << setw(17) << "Published" << "Status\n";
    for (const Version& ver : versions)
        cout << left << setw(8)  << ver.uid  << setw(12) << ver.fsize << setw(22) << ver.label
                     << setw(17) << ver.time << (ver.avail == "AVL" ? "online" : "offline") << "\n";
}

void cmd_versions(const string& filename, ClientTCP& dsTCP){
    if (!validate_filename(filename)){
        cout << INVALID_FILENAME;
        return;
    }
    string reply;
    if (!dsTCP.request("VRS " + filename + '\n', reply)) return;   // o erro já foi mostrado
    vector<Version> versions;
    if (parseVRS(reply, versions)) printVersions(versions);
}


// WHR filename UID (UDP) -> RWH OK IP peerTCPport | RWH NOK | RWH ERR
// Onde está o peer uid (e confirma que continua disponível). ip e port são de saída
static bool locatePeer(string filename, string uid, ClientUDP& ds, string& ip, string& port){
    string reply;
    if (!ds.sendAndReceive("WHR " + filename + " " + uid + "\n", reply)) return false;

    if (reply == "RWH NOK\n"){
        cout << "peer " << uid << " is no longer available for this file\n";
        return false;
    }
    if (reply == "RWH ERR\n" || reply == "ERR\n"){ printErr(); return false; }

    // [IP peerTCPport]*: se viessem vários pares, usa-se o primeiro
    stringstream ss(reply);
    string code, status;
    if (reply.empty() || reply.back() != '\n' || !(ss >> code >> status >> ip >> port) ||
        code != "RWH" || status != "OK" || !validate_ipv4(ip) || !validate_port(port)){
        cout << "unexpected reply: " << reply;
        return false;
    }
    return true;
}

// Escolhe o nome local onde guardar o ficheiro, sem nunca sobrescrever:
// "a.txt", ou "a(1).txt", "a(2).txt"... se já existir. path é de saída.
// O ficheiro é criado VAZIO com O_CREAT | O_EXCL (só cria se não existir, numa só
// operação): o nome fica reservado e ninguém o apanha durante o download
static bool reserveLocalName(string filename, string& path){
    size_t dot  = filename.rfind('.');              // o filename já foi validado: tem '.'
    string base = filename.substr(0, dot);
    string ext  = filename.substr(dot);             // inclui o '.'

    for (int i = 0; i < 1000; i++){
        string candidate = (i == 0) ? filename : base + "(" + to_string(i) + ")" + ext;
        int fd = open(candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd != -1){
            close(fd);
            path = candidate;
            return true;
        }
        if (errno != EEXIST){
            cout << "cannot create '" << candidate << "': " << strerror(errno) << "\n";
            return false;
        }
    }
    cout << "too many copies of '" << filename << "' in this folder\n";
    return false;
}

// get filename:
//   1. VRS (TCP com o DS)    -> que peers têm o ficheiro (as versões)
//   2. escolhe a versão AVL (online) mais recente
//   3. WHR (UDP com o DS)    -> IP e porta desse peer (e confirma que está disponível)
//   4. GET (TCP com o PEER)  -> recebe o ficheiro e guarda-o no diretório atual
void cmd_get(string filename, User user, ClientUDP& ds, ClientTCP& dsTCP){
    if (!validate_filename(filename)){ cout << INVALID_FILENAME; return; }

    // 1. versões disponíveis
    string reply;
    if (!dsTCP.request("VRS " + filename + "\n", reply)) return;     // o erro já foi mostrado
    vector<Version> versions;
    if (!parseVRS(reply, versions)) return;

    // Se fui eu que publiquei este ficheiro, já o tenho
    if (user.getLIN()){
        for (const Version& v : versions)
            if (v.uid == user.getUID()){ cout << "you are the publisher of this file\n"; return; }
    }

    // 2. a versão online mais recente (YYYYMMDD-HHMMSS: comparar como texto = comparar datas)
    int chosen = -1;
    for (size_t i = 0; i < versions.size(); i++)
        if (versions[i].avail == "AVL" && (chosen == -1 || versions[i].time > versions[chosen].time))
            chosen = i;
    if (chosen == -1){ cout << "no peer is currently online with this file\n"; return; }
    string uid = versions[chosen].uid;

    // 3. onde está esse peer
    string ip, port;
    if (!locatePeer(filename, uid, ds, ip, port)) return;

    // 4. transferência direta entre os dois peers
    string savePath;
    if (!reserveLocalName(filename, savePath)) return;

    long long size = 0;
    GetResult result = downloadFromPeer(ip, port, filename, savePath, size);

    if (result == GetResult::OK){
        char cwd[PATH_MAX];
        string where = (getcwd(cwd, sizeof(cwd)) != nullptr) ? string(cwd) + "/" + savePath : savePath;
        cout << "successful transfer: '" << filename << "' (" << size << " bytes) from peer "
             << uid << ", saved as " << where << "\n";
        return;
    }
    unlink(savePath.c_str());               // não ficou nada: apagar o nome reservado (vazio)
    if (result == GetResult::NOT_AVAILABLE)
        cout << "file not available at peer " << uid << "\n";
}
