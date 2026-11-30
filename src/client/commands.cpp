#include "client/commands.hpp"
#include "common/validation.hpp"

#include <sys/stat.h>

#include <fstream>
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

void cmd_versions(const string& filename, ClientTCP& dsTCP){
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

void cmd_where(const string& filename,  ClientTCP& dsTCP, ClientUDP& ds, string& peerIP, string& peerTCPport){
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

void cmd_get(const string& filename, ClientTCP& dsTCP){
    if (!validate_filename(filename)){
        cout << INVALID_FILENAME;
        return;
    }
    string reply;
    if (!dsTCP.request("GET " + filename + '\n', reply)) return;   // o erro já foi mostrado
    checkResponseGET(reply, filename);
}
