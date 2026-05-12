#include <iostream>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <cstring>
#include <fstream>
#include <sys/wait.h>
#include <vector>
#include <map>
#include <sys/stat.h>
#include <fcntl.h>
#include <sstream>
#include <csignal>
#include <atomic>
#include "../common.h"


std::atomic<bool> g_terminate(false);


// find patterns
size_t find_patterns(std::map<std::string, int> &found, const std::string &content, const std::vector<std::string> &patterns)
{
    size_t idx = 0;
    for (const auto& pattern : patterns) {
        size_t pos = 0;
        while ((pos = content.find(pattern, pos)) != std::string::npos) {
            found[pattern]++;
            idx = std::max(idx, pos + pattern.size());
            pos++;
        }
    }
    return idx;
}

// parse accumulated pipe buffer and updates stats
void parse_pipe_data(std::string &acc, int &total_files, std::map<std::string, int> &stats_patterns,
                                                         std::map<std::string, int> &stats_occurrences)
{
    std::istringstream iss(acc);
    std::string word;
    std::streampos last_good = 0;

    while (iss >> word) {
        if (word == "FILE") {
            total_files++;
            last_good = iss.tellg();
        } else {
            int count;
            if (!(iss >> count)) break;
            stats_patterns[word]++;
            stats_occurrences[word] += count;
            last_good = iss.tellg();
        }
    }
    acc = (last_good > 0) ? acc.substr(last_good) : acc;
}


bool read_stats_request(int fifo_fd)
{
    char buf[100] = {0};
    ssize_t n = read(fifo_fd, buf, sizeof(buf));
    if (n <= 0) return false; // writer disconnected
    return std::string(buf, n).find("GET_STATS") != std::string::npos;
}

void send_stats_response(int total_files, const std::map<std::string, int> &stats_patterns,
                                          const std::map<std::string, int> &stats_occurrences)
{
    std::ostringstream oss;
    oss << "Total files processed: " << total_files << "\n";
    oss << "Unique patterns found: " << stats_patterns.size() << "\n";
    for (auto& [pattern, count] : stats_patterns)
        oss << "  " << pattern << ": in " << count << " file(s)\n";
    oss << "Total occurrences:\n";
    for (auto& [pattern, count] : stats_occurrences)
        oss << "  " << pattern << ": " << count << " time(s)\n";
    std::string data = oss.str();

    int fd = open(RESPONSE_FIFO, O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("open response fifo"); return; }
    write(fd, data.c_str(), data.size());
    close(fd);
}


void handle_ipc(int pipe_fd)
{
    int total_files = 0;
    std::map<std::string, int> stats_occurrences;
    std::map<std::string, int> stats_patterns;
    std::string acc;

    int fifo_fd = open(REQUEST_FIFO, O_RDONLY | O_NONBLOCK);
    if (fifo_fd < 0) { perror("open request fifo"); return; }

    while (!g_terminate) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(pipe_fd, &read_fds);
        FD_SET(fifo_fd, &read_fds);
        int max_fd = std::max(pipe_fd, fifo_fd);

        timeval timeout = {0, 100000}; // 100ms timeout to check g_terminate periodically
        int ready = select(max_fd + 1, &read_fds, nullptr, nullptr, &timeout);

        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        if (ready == 0) continue;

        if (FD_ISSET(pipe_fd, &read_fds)) {
            char buffer[BUF_SIZE];
            ssize_t bytes = read(pipe_fd, buffer, sizeof(buffer));
            if (bytes > 0) {
                acc.append(buffer, bytes);
                parse_pipe_data(acc, total_files, stats_patterns, stats_occurrences);
            }
        }

        if (FD_ISSET(fifo_fd, &read_fds)) {
            if (read_stats_request(fifo_fd)) {
                send_stats_response(total_files, stats_patterns, stats_occurrences);
            } else {
                // writer closed FIFO — reopen to accept next request
                close(fifo_fd);
                fifo_fd = open(REQUEST_FIFO, O_RDONLY | O_NONBLOCK);
            }
        }
    }
    close(fifo_fd);
}

void sigchld_handler(int) {
    while (waitpid(-1, nullptr, WNOHANG) > 0);
}

void signal_handler(int signum)
{
    std::cout << "Shutting down. Signal: " << signum << std::endl;
    g_terminate = true;
}

// read file data from client socket, searches for patterns, reports stats and result
void client_handler(int client_socket, const std::vector<std::string> &patterns, size_t max_pattern_len, int stats_pipe)
{
    char buffer[BUF_SIZE];
    ssize_t bytes;
    std::map<std::string, int> patterns_found;
    std::string tail;

    while ((bytes = read(client_socket, buffer, BUF_SIZE)) > 0) {
        std::string str = tail + std::string(buffer, bytes);
        // keep tail to avoid missing patterns split across chunks
        size_t tail_len = str.size() - find_patterns(patterns_found, str, patterns);
        tail_len = std::min(tail_len, max_pattern_len - 1);
        if (str.size() > tail_len)
            tail = str.substr(str.size() - tail_len);
        else
            tail = str;
    }

    // send stats to IPC process via pipe
    std::ostringstream result_ss;
    result_ss << "FILE\n";
    for (auto& [pattern, count] : patterns_found) {
        result_ss << pattern << " " << count << "\n";
    }
    std::string result = result_ss.str();
    write(stats_pipe, result.c_str(), result.size());

    // send result to client
    std::string response;
    if (!patterns_found.empty()) {
        response = "FOUND " + std::to_string(patterns_found.size()) + " DIFFERENT PATTERN(S)\n";
    } else {
        response = "OK";
    }
    if (send(client_socket, response.c_str(), response.size(), 0) < 0) {
        perror("send");
    }

    close(client_socket);
}

// create TCP socket, binds to address, starts listening
int open_socket(sockaddr_in &address)
{
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        return -1;
    }
    int opt = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt");
    }
    if (bind(server_fd, (sockaddr*)&address, sizeof(address)) < 0) {
        perror("bind failed");
        close(server_fd);
        return -1;
    }
    if (listen(server_fd, SOMAXCONN) < 0) {
        perror("listen");
        close(server_fd);
        return -1;
    }
    std::cout << "Server listening...\n";
    return server_fd;
}

int main(int argc, char* argv[])
{
    // parse arguments
    if (argc < 3) {
        std::cerr << "Usage: ./server <config> <port>\n";
        return 1;
    }
    std::string config_path = argv[1];
    int port = std::stoi(argv[2]);

    // load patterns from config file
    std::ifstream config_file(config_path);
    if (!config_file) {
        perror("config_file");
        return 1;
    }
    std::vector<std::string> patterns;
    std::string pattern;
    size_t max_pattern_len = 0;
    while (config_file >> pattern) {
        patterns.push_back(pattern);
        max_pattern_len = std::max(max_pattern_len, pattern.size());
    }

    // create FIFOs for stats utility communication
    if (mkfifo(REQUEST_FIFO, 0666) < 0 && errno != EEXIST) {
        perror("mkfifo request");
        return 1;
    }
    if (mkfifo(RESPONSE_FIFO, 0666) < 0 && errno != EEXIST) {
        perror("mkfifo response");
        return 1;
    }

    // set up signal handlers
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    struct sigaction sa_chld{};
    sa_chld.sa_handler = sigchld_handler;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, nullptr);

    // create pipe for stats aggregation
    int stats_pipe[2];
    if (pipe(stats_pipe) < 0) {
        perror("pipe");
        return 1;
    }

    // fork IPC process to aggregate stats and handle stats_util requests
    pid_t ipc_pid = fork();
    if (ipc_pid < 0) {
        perror("fork");
        return 1;
    }
    if (ipc_pid == 0) {
        close(stats_pipe[1]);
        handle_ipc(stats_pipe[0]);
        exit(0);
    } else {
        close(stats_pipe[0]);

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = INADDR_ANY;
        address.sin_port = htons(port);

        int server_fd = open_socket(address);
        if (server_fd < 0) {
            return 1;
        }

        // accept and handle clients
        while (!g_terminate) {

            int addrlen = sizeof(address);
            int client_socket = accept(server_fd, (sockaddr*)&address, (socklen_t*)&addrlen);

            if (client_socket < 0) {
                if (errno == EINTR) {
                    if (g_terminate) break;
                    else continue;
                }
                perror("accept");
                continue;
            }
            pid_t pid = fork();
            if (pid < 0) {
                perror("fork");
                close(client_socket);
                continue;
            }
            if (pid == 0) {
                close(server_fd);
                close(stats_pipe[0]);
                client_handler(client_socket, patterns, max_pattern_len, stats_pipe[1]);
                exit(0);
            } else {
                close(client_socket);
            }
        }
    }
    while (wait(nullptr) > 0);
}
