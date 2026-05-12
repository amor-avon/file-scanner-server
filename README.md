# file-scanner-server

A TCP client-server application that scans files for suspicious text patterns. Built as a systems programming project in C++17 on Linux.

## What it does

- **Client** sends a file to the server over TCP
- **Server** scans the file for patterns defined in a config file and replies `OK` or `FOUND N DIFFERENT PATTERN(S)`
- Multiple clients are handled in parallel via `fork()`
- **Stats utility** can query the server at any time for aggregated scan statistics

## Architecture

Three processes, three IPC mechanisms:

- **TCP socket** — client sends a file to the server
- **Anonymous pipe** — each client process reports results to a dedicated IPC process for stats aggregation
- **Named pipes (FIFO)** — `stats_util` queries the IPC process on demand via `REQUEST_FIFO` / `RESPONSE_FIFO`

Each incoming connection is handled in a separate child process via `fork()`. The IPC process runs independently and uses `select()` to monitor both the pipe and the FIFO without blocking.

## Key implementation details

- Pattern search is chunk-aware: a sliding **tail** is kept between reads to detect patterns split across buffer boundaries
- The IPC process uses `select()` with a non-blocking FIFO to avoid busy-waiting
- `atomic<bool>` is used for signal-safe termination flag
- `SIGCHLD` is handled with `SA_NOCLDSTOP` + `waitpid(WNOHANG)` to reap zombie processes

## Requirements

- Linux
- GCC or Clang with C++17 support
- CMake 3.10+

## Build

```bash
mkdir build && cd build
cmake ..
cmake --build .
```

## Usage

**1. Start the server** (patterns file + port):
```bash
./build/server/server input/config.txt 9090
```

**2. Send a file from the client** (file + port):
```bash
./build/client/client input/test.txt 9090
# Server says: FOUND 1 DIFFERENT PATTERN(S)
```

**3. Query statistics** (while server is running):
```bash
./build/server/stats_util
# Total files processed: 1
# Unique patterns found: 1
#   test: in 1 file(s)
# Total occurrences:
#   test: 3 time(s)
```

**Pattern config format** — one pattern per line:
```
virus
hack
test
```

## Run tests

```bash
chmod +x test.sh
./test.sh
```
