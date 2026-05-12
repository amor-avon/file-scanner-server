#include <iostream>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include "../common.h"



int get_stats(std::string &result)
{
    // write request
    int req_fd = open(REQUEST_FIFO, O_WRONLY);
    if (req_fd < 0) {
        perror("open request_fifo");
        return 1;
    }
    const char* msg = "GET_STATS";
    if (write(req_fd, msg, strlen(msg)) < 0) {
        perror("write request");
        close(req_fd);
        return 1;
    }
    close(req_fd);

    // read response
    int resp_fd = open(RESPONSE_FIFO, O_RDONLY);
    if (resp_fd < 0) {
        perror("open response_fifo");
        return 1;
    }
    char buffer[1024] = {0};
    ssize_t message_size = 0;
    while ((message_size = read(resp_fd, buffer, sizeof(buffer))) > 0) {
        result.append(buffer, message_size);
    }
    if (message_size < 0) {
        if (errno == EINTR) { /* could retry */ }
        perror("read response");
    }
    close(resp_fd);
    return 0;
}

int main() {
    std::string result;
    if (get_stats(result)) {
        return 1;
    }
    if (result.size() > 0) {
        std::cout << result << std::endl;
    } else {
        std::cout << "No data received\n";
    }
}