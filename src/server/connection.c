#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "connection.h"
#include "logger.h"
#include "server.h"

int create_server_socket(int port)
{
    int server_fd;
    int opt = 1;
    struct sockaddr_in server_addr;

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0)
    {
        log_error("socket() failed: %s", strerror(errno));
        return -1;
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0)
    {
        log_error("setsockopt() failed: %s", strerror(errno));
        close(server_fd);
        return -1;
    }

    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons((uint16_t)port);

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0)
    {
        log_error("bind() failed on port %d: %s", port, strerror(errno));
        close(server_fd);
        return -1;
    }

    if (listen(server_fd, SERVER_BACKLOG) < 0)
    {
        log_error("listen() failed: %s", strerror(errno));
        close(server_fd);
        return -1;
    }

    return server_fd;
}

int accept_client(int server_fd, struct sockaddr_in *client_addr)
{
    socklen_t client_len = sizeof(struct sockaddr_in);
    int client_fd = accept(server_fd, (struct sockaddr *)client_addr, &client_len);

    if (client_fd < 0)
    {
        if (errno != EINTR && server_running)
        {
            log_error("accept() failed: %s", strerror(errno));
        }
        return -1;
    }

    char ip_str[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &client_addr->sin_addr, ip_str, sizeof(ip_str)) == NULL)
    {
        snprintf(ip_str, sizeof(ip_str), "unknown");
    }

    log_info("New connection from %s:%d", ip_str, ntohs(client_addr->sin_port));
    return client_fd;
}
