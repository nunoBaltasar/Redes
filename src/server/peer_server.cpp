#include "server/peer_server.hpp"

#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netdb.h>
#include <netinet/in.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <sstream>

using namespace std;

// Flag do Ctrl+C, definida em main.cpp. Temporário: o servidor passa a ter os seus
// próprios sinais quando for reescrito como processo filho
extern volatile sig_atomic_t stopped;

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
