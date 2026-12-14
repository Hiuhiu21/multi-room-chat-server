#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "network_utils.h"
#include "parser.h"

#define BUFFER_SIZE 1024

static int client_socket = -1;
static volatile sig_atomic_t connected = 1;

static void *receive_messages(void *arg)
{
    (void)arg;
    char buffer[BUFFER_SIZE];

    while (connected)
    {
        ssize_t bytes_received = recv(client_socket, buffer, sizeof(buffer) - 1, 0);

        if (bytes_received < 0 && errno == EINTR)
        {
            continue;
        }

        if (bytes_received <= 0)
        {
            if (connected)
            {
                printf("\rDisconnected from server.\n");
                fflush(stdout);
                connected = 0;
            }
            break;
        }

        buffer[bytes_received] = '\0';
        printf("\r%s", buffer);
        if (buffer[bytes_received - 1] != '\n')
        {
            printf("\n");
        }
        if (connected)
        {
            printf("> ");
        }
        fflush(stdout);
    }

    return NULL;
}

int main(int argc, char *argv[])
{
    if (argc != 3)
    {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        return 1;
    }

    const char *server_ip = argv[1];
    char *endptr = NULL;
    long parsed_port = strtol(argv[2], &endptr, 10);

    if (endptr == argv[2] || *endptr != '\0' || parsed_port <= 0 || parsed_port > 65535)
    {
        fprintf(stderr, "Invalid port number: %s\n", argv[2]);
        return 1;
    }

    int port = (int)parsed_port;
    struct sockaddr_in server_addr;
    pthread_t recv_thread;
    char input[BUFFER_SIZE];
    char outgoing[BUFFER_SIZE + 2];

    signal(SIGPIPE, SIG_IGN);

    client_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (client_socket < 0)
    {
        perror("Socket creation failed");
        return 1;
    }

    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0)
    {
        fprintf(stderr, "Invalid IPv4 address: %s\n", server_ip);
        close(client_socket);
        return 1;
    }

    if (connect(client_socket, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0)
    {
        perror("Connection failed");
        close(client_socket);
        return 1;
    }

    printf("Connected to server %s:%d\n", server_ip, port);

    if (pthread_create(&recv_thread, NULL, receive_messages, NULL) != 0)
    {
        perror("Failed to create receive thread");
        close(client_socket);
        return 1;
    }

    while (connected)
    {
        printf("> ");
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL)
        {
            break;
        }

        trim_newline(input);
        if (is_empty_string(input))
        {
            continue;
        }

        int cmd = parse_command(input);
        if (!validate_command(input))
        {
            printf("[CLIENT] Invalid command. %s\n", command_usage(cmd));
            continue;
        }

        /* Append '\n' as the TCP message delimiter expected by the server. */
        int n = snprintf(outgoing, sizeof(outgoing), "%s\n", input);
        if (n <= 0 || send_all(client_socket, outgoing, (size_t)n) < 0)
        {
            printf("[CLIENT] Failed to send message.\n");
            break;
        }

        if (cmd == CMD_QUIT)
        {
            break;
        }
    }

    connected = 0;
    shutdown(client_socket, SHUT_WR);
    pthread_join(recv_thread, NULL);
    close(client_socket);
    return 0;
}
