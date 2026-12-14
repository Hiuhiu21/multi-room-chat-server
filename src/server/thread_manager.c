#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "logger.h"
#include "network_utils.h"
#include "server.h"
#include "thread_manager.h"

static void send_to_fd(int fd, const char *format, ...)
{
    char buffer[BUFFER_SIZE];
    va_list args;

    if (fd < 0)
    {
        return;
    }

    va_start(args, format);
    int written = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (written <= 0)
    {
        return;
    }

    size_t len = (size_t)written < sizeof(buffer) ? (size_t)written : sizeof(buffer) - 1;
    send_all(fd, buffer, len);
}

static void get_client_snapshot(Client *client,
                                int *fd_out,
                                char *nick_out, size_t nick_size,
                                char *room_out, size_t room_size)
{
    pthread_mutex_lock(&clients_mutex);

    if (fd_out != NULL)
    {
        *fd_out = client->active ? client->socket_fd : -1;
    }
    if (nick_out != NULL && nick_size > 0)
    {
        snprintf(nick_out, nick_size, "%s", client->nickname);
    }
    if (room_out != NULL && room_size > 0)
    {
        snprintf(room_out, room_size, "%s", client->room);
    }

    pthread_mutex_unlock(&clients_mutex);
}

static void normalize_message(char *str)
{
    if (str == NULL)
    {
        return;
    }

    trim_newline(str);

    /* Strip ASCII control chars while preserving UTF-8 bytes (>= 128). */
    size_t write_idx = 0;
    for (size_t read_idx = 0; str[read_idx] != '\0'; read_idx++)
    {
        unsigned char c = (unsigned char)str[read_idx];
        if (c >= 32 && c != 127)
        {
            str[write_idx++] = str[read_idx];
        }
    }
    str[write_idx] = '\0';

    char *start = str;
    while (*start != '\0' && isspace((unsigned char)*start))
    {
        start++;
    }
    if (start != str)
    {
        memmove(str, start, strlen(start) + 1);
    }

    size_t len = strlen(str);
    while (len > 0 && isspace((unsigned char)str[len - 1]))
    {
        str[len - 1] = '\0';
        len--;
    }
}

static int is_valid_identifier(const char *str)
{
    if (str == NULL || *str == '\0')
    {
        return 0;
    }
    for (size_t i = 0; str[i] != '\0'; i++)
    {
        unsigned char c = (unsigned char)str[i];
        if (c < 33 || c > 126)
        {
            return 0;
        }
    }
    return 1;
}

static int match_command(const char *buffer, const char *command)
{
    size_t len = strlen(command);
    if (strncmp(buffer, command, len) != 0)
    {
        return 0;
    }
    return buffer[len] == '\0' || isspace((unsigned char)buffer[len]);
}

static char *skip_spaces(char *str)
{
    while (str != NULL && *str != '\0' && isspace((unsigned char)*str))
    {
        str++;
    }
    return str;
}

static void send_help(int client_fd)
{
    send_to_fd(client_fd,
               "Commands:\n"
               "  /nick <name>          - Change nickname\n"
               "  /join <room>          - Join or create a room\n"
               "  /leave                - Return to lobby\n"
               "  /list                 - List active rooms\n"
               "  /who                  - Show users in current room\n"
               "  /msg <user> <message> - Send a private message\n"
               "  /help                 - Show this command list\n"
               "  /quit                 - Disconnect\n");
}

static void broadcast_to_room_name(const char *room, int exclude_fd, const char *formatted)
{
    int targets[MAX_CLIENTS];
    int target_count = 0;

    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active &&
            clients[i].socket_fd >= 0 &&
            clients[i].socket_fd != exclude_fd &&
            strcmp(clients[i].room, room) == 0)
        {
            targets[target_count++] = clients[i].socket_fd;
        }
    }
    pthread_mutex_unlock(&clients_mutex);

    size_t len = strlen(formatted);
    for (int i = 0; i < target_count; i++)
    {
        send_all(targets[i], formatted, len);
    }
}

static void broadcast_chat(Client *sender, int sender_fd, const char *message)
{
    char nick[MAX_NAME_LEN];
    char room[MAX_ROOM_LEN];
    char formatted[BUFFER_SIZE + MAX_NAME_LEN + MAX_ROOM_LEN + 32];

    get_client_snapshot(sender, NULL, nick, sizeof(nick), room, sizeof(room));
    snprintf(formatted, sizeof(formatted), "[%s][%s]: %s\n", room, nick, message);
    broadcast_to_room_name(room, sender_fd, formatted);
}

static void broadcast_system(const char *room, int exclude_fd, const char *message)
{
    char formatted[BUFFER_SIZE + MAX_ROOM_LEN + 32];
    snprintf(formatted, sizeof(formatted), "[SERVER][%s]: %s\n", room, message);
    broadcast_to_room_name(room, exclude_fd, formatted);
}

static void list_rooms(int client_fd)
{
    char rooms[MAX_CLIENTS][MAX_ROOM_LEN];
    int counts[MAX_CLIENTS];
    int room_count = 0;

    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (!clients[i].active)
        {
            continue;
        }

        int found = -1;
        for (int j = 0; j < room_count; j++)
        {
            if (strcmp(rooms[j], clients[i].room) == 0)
            {
                found = j;
                break;
            }
        }

        if (found >= 0)
        {
            counts[found]++;
        }
        else
        {
            snprintf(rooms[room_count], MAX_ROOM_LEN, "%s", clients[i].room);
            counts[room_count] = 1;
            room_count++;
        }
    }
    pthread_mutex_unlock(&clients_mutex);

    send_to_fd(client_fd, "Available rooms:\n");
    for (int i = 0; i < room_count; i++)
    {
        send_to_fd(client_fd, "- %s (%d %s)\n",
                   rooms[i],
                   counts[i],
                   counts[i] == 1 ? "user" : "users");
    }
}

static void show_users_in_room(Client *client, int client_fd)
{
    char room[MAX_ROOM_LEN];
    char users[MAX_CLIENTS][MAX_NAME_LEN];
    int user_count = 0;

    pthread_mutex_lock(&clients_mutex);
    snprintf(room, sizeof(room), "%s", client->room);
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active && strcmp(clients[i].room, room) == 0)
        {
            snprintf(users[user_count], MAX_NAME_LEN, "%s", clients[i].nickname);
            user_count++;
        }
    }
    pthread_mutex_unlock(&clients_mutex);

    send_to_fd(client_fd, "Users in room [%s]:\n", room);
    for (int i = 0; i < user_count; i++)
    {
        send_to_fd(client_fd, "- %s\n", users[i]);
    }
}

static void private_message(Client *sender, int sender_fd,
                            const char *target_name, const char *text)
{
    char sender_nick[MAX_NAME_LEN];
    int target_fd = -1;

    pthread_mutex_lock(&clients_mutex);
    snprintf(sender_nick, sizeof(sender_nick), "%s", sender->nickname);
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active && strcmp(clients[i].nickname, target_name) == 0)
        {
            target_fd = clients[i].socket_fd;
            break;
        }
    }
    pthread_mutex_unlock(&clients_mutex);

    if (target_fd < 0)
    {
        send_to_fd(sender_fd, "[ERROR] User '%s' not found.\n", target_name);
        return;
    }

    send_to_fd(target_fd, "[Private from %s]: %s\n", sender_nick, text);
    send_to_fd(sender_fd, "[SERVER] Private message sent to %s.\n", target_name);
}

static int handle_nick(Client *client, int client_fd, char *argument)
{
    char new_name[MAX_NAME_LEN];
    char extra[2];

    if (sscanf(argument, "%31s %1s", new_name, extra) != 1 || !is_valid_identifier(new_name))
    {
        send_to_fd(client_fd, "[ERROR] Usage: /nick <name> (single ASCII word, max 31 chars)\n");
        return 1;
    }

    int duplicate = 0;
    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].active &&
            &clients[i] != client &&
            strcmp(clients[i].nickname, new_name) == 0)
        {
            duplicate = 1;
            break;
        }
    }
    if (!duplicate)
    {
        snprintf(client->nickname, MAX_NAME_LEN, "%s", new_name);
    }
    pthread_mutex_unlock(&clients_mutex);

    if (duplicate)
    {
        send_to_fd(client_fd, "[ERROR] Nickname already exists.\n");
        return 1;
    }

    send_to_fd(client_fd, "[SERVER] Nickname changed to %s.\n", new_name);
    return 1;
}

static int handle_join(Client *client, int client_fd, char *argument)
{
    char new_room[MAX_ROOM_LEN];
    char extra[2];

    if (sscanf(argument, "%31s %1s", new_room, extra) != 1 || !is_valid_identifier(new_room))
    {
        send_to_fd(client_fd, "[ERROR] Usage: /join <room> (single ASCII word, max 31 chars)\n");
        return 1;
    }

    char old_room[MAX_ROOM_LEN];
    char nick[MAX_NAME_LEN];

    pthread_mutex_lock(&clients_mutex);
    snprintf(old_room, sizeof(old_room), "%s", client->room);
    snprintf(nick, sizeof(nick), "%s", client->nickname);

    if (strcmp(old_room, new_room) == 0)
    {
        pthread_mutex_unlock(&clients_mutex);
        send_to_fd(client_fd, "[SERVER] You are already in room [%s].\n", new_room);
        return 1;
    }

    snprintf(client->room, MAX_ROOM_LEN, "%s", new_room);
    pthread_mutex_unlock(&clients_mutex);

    char notice[BUFFER_SIZE];
    snprintf(notice, sizeof(notice), "%s has left room [%s].", nick, old_room);
    broadcast_system(old_room, client_fd, notice);

    send_to_fd(client_fd, "[SERVER] You joined room [%s].\n", new_room);

    snprintf(notice, sizeof(notice), "%s has joined room [%s].", nick, new_room);
    broadcast_system(new_room, client_fd, notice);
    return 1;
}

static int handle_leave(Client *client, int client_fd)
{
    char old_room[MAX_ROOM_LEN];
    char nick[MAX_NAME_LEN];

    pthread_mutex_lock(&clients_mutex);
    snprintf(old_room, sizeof(old_room), "%s", client->room);
    snprintf(nick, sizeof(nick), "%s", client->nickname);

    if (strcmp(old_room, "lobby") == 0)
    {
        pthread_mutex_unlock(&clients_mutex);
        send_to_fd(client_fd, "[SERVER] You are already in lobby.\n");
        return 1;
    }

    snprintf(client->room, MAX_ROOM_LEN, "lobby");
    pthread_mutex_unlock(&clients_mutex);

    char notice[BUFFER_SIZE];
    snprintf(notice, sizeof(notice), "%s has left room [%s].", nick, old_room);
    broadcast_system(old_room, client_fd, notice);

    send_to_fd(client_fd, "[SERVER] You returned to lobby.\n");

    snprintf(notice, sizeof(notice), "%s has joined room [lobby].", nick);
    broadcast_system("lobby", client_fd, notice);
    return 1;
}

static int process_command(Client *client, int client_fd, char *buffer)
{
    normalize_message(buffer);

    if (is_empty_string(buffer))
    {
        return 1;
    }

    if (match_command(buffer, "/nick"))
    {
        return handle_nick(client, client_fd, skip_spaces(buffer + 5));
    }

    if (match_command(buffer, "/join"))
    {
        return handle_join(client, client_fd, skip_spaces(buffer + 5));
    }

    if (match_command(buffer, "/leave"))
    {
        return handle_leave(client, client_fd);
    }

    if (match_command(buffer, "/list"))
    {
        list_rooms(client_fd);
        return 1;
    }

    if (match_command(buffer, "/who"))
    {
        show_users_in_room(client, client_fd);
        return 1;
    }

    if (match_command(buffer, "/help"))
    {
        send_help(client_fd);
        return 1;
    }

    if (match_command(buffer, "/msg"))
    {
        char *content = skip_spaces(buffer + 4);
        char *space = strchr(content, ' ');

        if (space == NULL)
        {
            send_to_fd(client_fd, "[ERROR] Usage: /msg <user> <message>\n");
            return 1;
        }

        *space = '\0';
        char *target_name = content;
        char *message_text = skip_spaces(space + 1);

        if (!is_valid_identifier(target_name) || is_empty_string(message_text))
        {
            send_to_fd(client_fd, "[ERROR] Usage: /msg <user> <message>\n");
            return 1;
        }

        private_message(client, client_fd, target_name, message_text);
        return 1;
    }

    if (match_command(buffer, "/quit"))
    {
        send_to_fd(client_fd, "[SERVER] Goodbye!\n");
        return 0;
    }

    if (buffer[0] == '/')
    {
        send_to_fd(client_fd, "[ERROR] Unknown command: %s. Type /help for commands.\n", buffer);
        return 1;
    }

    broadcast_chat(client, client_fd, buffer);
    return 1;
}

void *client_thread(void *arg)
{
    Client *client = (Client *)arg;
    int client_fd = -1;
    char nick[MAX_NAME_LEN];
    char room[MAX_ROOM_LEN];

    get_client_snapshot(client, &client_fd, nick, sizeof(nick), room, sizeof(room));

    send_to_fd(client_fd,
               "Welcome to Multi-Room Chat Server!\n"
               "Your nickname is %s.\n"
               "You are currently in room [%s].\n",
               nick, room);
    send_help(client_fd);

    log_info("Thread started for client %s", nick);

    char recv_buf[BUFFER_SIZE * 2];
    size_t recv_len = 0;
    int keep_running = 1;

    while (server_running && keep_running)
    {
        ssize_t bytes_received = recv(
            client_fd,
            recv_buf + recv_len,
            sizeof(recv_buf) - 1 - recv_len,
            0);

        if (bytes_received < 0)
        {
            if (errno == EINTR && server_running)
            {
                continue;
            }
            break;
        }

        if (bytes_received == 0)
        {
            break;
        }

        recv_len += (size_t)bytes_received;
        recv_buf[recv_len] = '\0';

        /* Process every complete newline-delimited message in the TCP stream. */
        char *newline = NULL;
        while (keep_running && (newline = memchr(recv_buf, '\n', recv_len)) != NULL)
        {
            size_t line_len = (size_t)(newline - recv_buf);
            char line[BUFFER_SIZE];
            size_t copy_len = line_len < sizeof(line) - 1 ? line_len : sizeof(line) - 1;

            memcpy(line, recv_buf, copy_len);
            line[copy_len] = '\0';

            size_t consumed = line_len + 1;
            memmove(recv_buf, recv_buf + consumed, recv_len - consumed);
            recv_len -= consumed;

            keep_running = process_command(client, client_fd, line);
        }

        /* Flush overlong payload without newline so buffer never stalls. */
        if (keep_running && recv_len >= sizeof(recv_buf) - 1)
        {
            char line[BUFFER_SIZE];
            memcpy(line, recv_buf, sizeof(line) - 1);
            line[sizeof(line) - 1] = '\0';
            memmove(recv_buf, recv_buf + sizeof(line) - 1, recv_len - (sizeof(line) - 1));
            recv_len -= (sizeof(line) - 1);
            keep_running = process_command(client, client_fd, line);
        }
    }

    get_client_snapshot(client, NULL, nick, sizeof(nick), room, sizeof(room));
    log_info("Client disconnected: %s", nick);

    char notice[BUFFER_SIZE];
    snprintf(notice, sizeof(notice), "%s has disconnected.", nick);
    broadcast_system(room, client_fd, notice);

    remove_client(client);
    notify_thread_exit();
    return NULL;
}
