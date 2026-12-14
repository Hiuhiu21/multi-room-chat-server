# Multi-Room Chat Server (C / POSIX Sockets / pthreads)

An IRC-style multi-room TCP chat server and interactive CLI client written in C using POSIX sockets, `pthreads`, mutex synchronization, and Linux system programming APIs.

## Architecture

```text
                    +--------------------------+
                    |   Interactive Clients    |
                    |  (client.c + parser.c)   |
                    +------------+-------------+
                                 |
                   TCP Stream (\n-delimited frames)
                                 |
                                 v
+-------------------------------------------------------------------+
|                   Multi-Room Chat Server (server.c)               |
|-------------------------------------------------------------------|
|  connection.c      : TCP socket setup (SO_REUSEADDR) & accept     |
|  server.c          : poll() accept loop, SIGINT/SIGTERM/SIGPIPE,  |
|                      graceful thread teardown                     |
|  thread_manager.c  : per-client thread, line framing, atomic      |
|                      commands, room broadcast & private messaging |
|  network_utils.c   : partial-send loop (send_all) & string utils  |
|  shared/logger.c   : thread-safe timestamped logger (localtime_r) |
+-------------------------------------------------------------------+
```

## Key Features

- **Concurrent multi-client TCP server:** Handles up to 100 concurrent clients using detached POSIX threads (`pthread`) with mutex-protected shared state and non-blocking I/O outside critical sections.
- **Multi-room chat & private messaging:** Supports room creation/switching (`/join`), returning to lobby (`/leave`), room directory with live user counts (`/list`), room member lookup (`/who`), cross-room direct messages (`/msg`), and UTF-8 chat messages.
- **Protocol & fault tolerance:**
  - Newline-delimited TCP stream framing on both server and client so coalesced or fragmented packets never drop or merge commands.
  - Ignores `SIGPIPE` (`SIG_IGN` + `MSG_NOSIGNAL`) so abrupt client disconnects never crash the server.
  - Atomic nickname uniqueness checks under `clients_mutex`.
  - Graceful shutdown on `SIGINT`/`SIGTERM` using `poll()`, `shutdown(SHUT_RDWR)`, and condition-variable wait for active client threads to finish cleanly.
- **Client-side command validation:** Interactive client validates slash commands locally via `parser.c` before sending to the server and shows immediate usage hints.
- **Automated testing & CI:** C unit tests (`tests/test_unit.c`), Python multi-client TCP integration tests (`tests/test_integration.py`), and GitHub Actions CI building with `-Wall -Wextra -Werror`.

## Supported Commands

| Command | Description |
| :--- | :--- |
| `/nick <name>` | Change nickname (single ASCII word, must be unique) |
| `/join <room>` | Join or create a chat room |
| `/leave` | Leave current room and return to `lobby` |
| `/list` | List active rooms and user counts |
| `/who` | Show users in your current room |
| `/msg <user> <text>` | Send a private message to a user in any room |
| `/help` | Show available commands |
| `/quit` | Disconnect cleanly |

## Requirements

- Linux (or WSL on Windows) / macOS with POSIX sockets
- `gcc`, `make`, and `python3` (for integration tests)

```bash
sudo apt update && sudo apt install -y build-essential python3
```

## Build & Run

```bash
make
```

Start the server (default port `8080`):

```bash
./server 8080
```

Connect from two or more terminals:

```bash
./client 127.0.0.1 8080
```

Example session:

```text
# Terminal 1
> /nick alice
[SERVER] Nickname changed to alice.
> /join general
[SERVER] You joined room [general].
> Hello everyone!

# Terminal 2
> /nick bob
[SERVER] Nickname changed to bob.
> /join general
[SERVER] You joined room [general].
> /msg alice Hi Alice!
```

## Running Tests

```bash
make test
```

This compiles `server`, `client`, and `test_unit`, runs the C unit tests for command parsing and string utilities, and executes the multi-client integration suite (nickname uniqueness, room broadcast isolation, UTF-8 chat, TCP framing, private messaging, abrupt disconnect survival, and graceful `SIGINT` shutdown).

## Project Structure

```text
.
├── .github/
│   └── workflows/
│       └── ci.yml           # Ubuntu CI build (-Werror) & test pipeline
├── include/
│   ├── connection.h
│   ├── logger.h
│   ├── network_utils.h
│   ├── parser.h
│   ├── server.h
│   └── thread_manager.h
├── shared/
│   └── logger.c             # Thread-safe timestamped logger
├── src/
│   ├── client/
│   │   ├── client.c         # Interactive multi-threaded TCP client
│   │   └── parser.c         # Local command parser & validator
│   └── server/
│       ├── connection.c     # Socket creation & client accept
│       ├── network_utils.c  # send_all & input helpers
│       ├── server.c         # Main poll loop, signal handling, cleanup
│       └── thread_manager.c # Client threads, TCP framing, commands
├── tests/
│   ├── test_unit.c          # C unit tests (parser & network utils)
│   └── test_integration.py  # Multi-client TCP integration test suite
├── Makefile
├── .gitignore
└── README.md
```

## Team & Contributions

Built originally as a System Programming course project and subsequently hardened for reliability and automated testing:

- **Do Huy Hieu** — Interactive CLI client (`client.c`), command parser & validation (`parser.c`), test suite, CI pipeline, documentation, and post-course concurrency/protocol fixes.
- **Vu Xuan Bac** — Initial TCP socket server, connection lifecycle, and threading foundation.
- **Tong Trung An** — Initial multi-room messaging and command handlers.
