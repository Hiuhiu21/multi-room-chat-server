#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "connection.h"
#include "logger.h"
#include "network_utils.h"
#include "server.h"
#include "thread_manager.h"

Client clients[MAX_CLIENTS];
pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
volatile sig_atomic_t server_running = 1;

static int active_threads = 0;
static int next_user_id = 1;
static pthread_cond_t threads_done_cond = PTHREAD_COND_INITIALIZER;

static void handle_signal(int signal_number)
{
    if (signal_number == SIGINT || signal_number == SIGTERM)
    {
        server_running = 0;
    }
}

static int nickname_in_use_locked(const char *nickname)
{
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active && strcmp(clients[i].nickname, nickname) == 0)
        {
            return 1;
        }
    }
    return 0;
}

int add_client(int client_fd, struct sockaddr_in client_addr,
               char *assigned_nick, size_t nick_size,
               char *assigned_room, size_t room_size)
{
    pthread_mutex_lock(&clients_mutex);

    int index = -1;
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (!clients[i].active)
        {
            index = i;
            break;
        }
    }

    if (index == -1)
    {
        pthread_mutex_unlock(&clients_mutex);
        return -1;
    }

    char candidate[MAX_NAME_LEN];
    do
    {
        snprintf(candidate, sizeof(candidate), "User%d", next_user_id++);
    } while (nickname_in_use_locked(candidate));

    clients[index].socket_fd = client_fd;
    clients[index].address = client_addr;
    clients[index].active = 1;
    snprintf(clients[index].nickname, MAX_NAME_LEN, "%s", candidate);
    snprintf(clients[index].room, MAX_ROOM_LEN, "lobby");

    if (assigned_nick != NULL && nick_size > 0)
    {
        snprintf(assigned_nick, nick_size, "%s", clients[index].nickname);
    }
    if (assigned_room != NULL && room_size > 0)
    {
        snprintf(assigned_room, room_size, "%s", clients[index].room);
    }

    active_threads++;
    pthread_mutex_unlock(&clients_mutex);

    return index;
}

void remove_client(Client *client)
{
    if (client == NULL)
    {
        return;
    }

    pthread_mutex_lock(&clients_mutex);

    if (client->active)
    {
        if (client->socket_fd >= 0)
        {
            close(client->socket_fd);
            client->socket_fd = -1;
        }
        client->active = 0;
    }

    pthread_mutex_unlock(&clients_mutex);
}

void notify_thread_exit(void)
{
    pthread_mutex_lock(&clients_mutex);
    if (active_threads > 0)
    {
        active_threads--;
    }
    if (active_threads == 0)
    {
        pthread_cond_signal(&threads_done_cond);
    }
    pthread_mutex_unlock(&clients_mutex);
}

void cleanup_server(int server_fd)
{
    log_info("Cleaning up server resources");

    pthread_mutex_lock(&clients_mutex);

    /* Wake all blocked recv() calls cleanly; each thread closes its own fd. */
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active && clients[i].socket_fd >= 0)
        {
            shutdown(clients[i].socket_fd, SHUT_RDWR);
        }
    }

    while (active_threads > 0)
    {
        pthread_cond_wait(&threads_done_cond, &clients_mutex);
    }

    pthread_mutex_unlock(&clients_mutex);

    if (server_fd >= 0)
    {
        close(server_fd);
    }

    pthread_cond_destroy(&threads_done_cond);
    pthread_mutex_destroy(&clients_mutex);

    log_info("Server stopped");
}

int start_server(int port)
{
    struct sockaddr_in client_addr;
    struct sigaction sa;

    memset(clients, 0, sizeof(clients));
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        clients[i].socket_fd = -1;
    }

    /* Prevent abrupt client disconnects during send() from terminating server. */
    signal(SIGPIPE, SIG_IGN);

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int server_fd = create_server_socket(port);
    if (server_fd < 0)
    {
        log_error("Failed to start server");
        return 1;
    }

    log_info("Multi-Room Chat Server started on port %d", port);
    log_info("Waiting for clients...");

    while (server_running)
    {
        struct pollfd pfd;
        pfd.fd = server_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;

        int ready = poll(&pfd, 1, 250);
        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            log_error("poll() failed: %s", strerror(errno));
            break;
        }
        if (ready == 0)
        {
            continue;
        }

        int client_fd = accept_client(server_fd, &client_addr);
        if (client_fd < 0)
        {
            continue;
        }

        char nick[MAX_NAME_LEN];
        char room[MAX_ROOM_LEN];
        int client_index = add_client(client_fd, client_addr,
                                      nick, sizeof(nick),
                                      room, sizeof(room));

        if (client_index < 0)
        {
            const char *full_msg = "Server is full. Please try again later.\n";
            send_all(client_fd, full_msg, strlen(full_msg));
            close(client_fd);
            log_error("Client rejected because server is full");
            continue;
        }

        if (pthread_create(&clients[client_index].thread,
                           NULL,
                           client_thread,
                           (void *)&clients[client_index]) != 0)
        {
            log_error("pthread_create() failed");
            remove_client(&clients[client_index]);
            notify_thread_exit();
            continue;
        }

        pthread_detach(clients[client_index].thread);
        log_info("Client accepted as %s in room %s", nick, room);
    }

    cleanup_server(server_fd);
    return 0;
}

int main(int argc, char *argv[])
{
    int port = DEFAULT_PORT;

    if (argc > 2)
    {
        fprintf(stderr, "Usage: %s [port]\n", argv[0]);
        return 1;
    }

    if (argc == 2)
    {
        char *endptr = NULL;
        long parsed = strtol(argv[1], &endptr, 10);

        if (endptr == argv[1] || *endptr != '\0' || parsed <= 0 || parsed > 65535)
        {
            fprintf(stderr, "Invalid port number: %s\n", argv[1]);
            return 1;
        }
        port = (int)parsed;
    }

    return start_server(port);
}
