#include <iostream>
#include <unistd.h>
#include <arpa/inet.h>
#include <cstring>
#include <fstream>


ssize_t send_all(int sock, const void* data, size_t size) {
    size_t total = 0;
    const char* ptr = static_cast<const char*>(data);
    
    while (total < size) {
        ssize_t sent = send(sock, ptr + total, size - total, 0);
        if (sent < 0) {
            if (errno == EINTR) continue; 
            perror("send");
            return -1;
        }
        total += sent;
    }
    return total;
}


int main(int argc, char* argv[]) {
    // read arguments
    if (argc < 3) {
        std::cerr << "Usage: ./client <file> <port>\n";
        return 1;
    }
    std::string filename = argv[1];
    int port = std::stoi(argv[2]);

    // parse data file
    std::ifstream file(filename);
    if (!file) {
        perror("file");
        return 1;
    }

    // open socket
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (client_fd < 0) {
        perror("socket");
        return 1;
    }
    sockaddr_in serv_addr{};
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr) <= 0) {
        perror("inet_pton");
        close(client_fd);
        return 1;
    }

    // connect server
    if (connect(client_fd, (sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("connect");
        close(client_fd);
        return 1;
    }

    // send data
    char send_buffer[4096];
    while (file.read(send_buffer, sizeof(send_buffer)) || file.gcount() > 0) {
        std::streamsize bytes = file.gcount();
        if (send_all(client_fd, send_buffer, bytes) < 0) {
            break;
        }
    }
    shutdown(client_fd, SHUT_WR);

    // read response
    std::string response;
    char read_buffer[1024];
    while (true) {
        ssize_t bytes = read(client_fd, read_buffer, sizeof(read_buffer));
        if (bytes < 0) {
            perror("read");
            break;
        }
        if (bytes == 0) break;
        response.append(read_buffer, bytes);
    }
    std::cout << "Server says: " << response << std::endl;

    // close socket
    close(client_fd);
}