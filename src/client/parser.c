#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "parser.h"

#define PARSER_BUF_SIZE 1024

static void clean_input(const char *input, char *output, size_t size)
{
    if (input == NULL || output == NULL || size == 0)
    {
        return;
    }

    size_t copy_len = strlen(input);
    if (copy_len >= size)
    {
        copy_len = size - 1;
    }
    memcpy(output, input, copy_len);
    output[copy_len] = '\0';

    output[strcspn(output, "\r\n")] = '\0';

    char *start = output;
    while (*start != '\0' && isspace((unsigned char)*start))
    {
        start++;
    }
    if (start != output)
    {
        memmove(output, start, strlen(start) + 1);
    }

    size_t len = strlen(output);
    while (len > 0 && isspace((unsigned char)output[len - 1]))
    {
        output[len - 1] = '\0';
        len--;
    }
}

static int matches_prefix(const char *input, const char *command)
{
    size_t len = strlen(command);
    if (strncmp(input, command, len) != 0)
    {
        return 0;
    }
    return input[len] == '\0' || isspace((unsigned char)input[len]);
}

static int is_ascii_token(const char *token)
{
    if (token == NULL || *token == '\0')
    {
        return 0;
    }
    for (size_t i = 0; token[i] != '\0'; i++)
    {
        unsigned char c = (unsigned char)token[i];
        if (c < 33 || c > 126)
        {
            return 0;
        }
    }
    return 1;
}

int parse_command(const char *input)
{
    char cmd_input[PARSER_BUF_SIZE];
    clean_input(input, cmd_input, sizeof(cmd_input));

    if (cmd_input[0] == '\0')
    {
        return CMD_INVALID;
    }

    if (cmd_input[0] != '/')
    {
        return CMD_NORMAL;
    }

    if (matches_prefix(cmd_input, "/nick"))
    {
        return CMD_NICK;
    }
    if (matches_prefix(cmd_input, "/join"))
    {
        return CMD_JOIN;
    }
    if (matches_prefix(cmd_input, "/leave"))
    {
        return CMD_LEAVE;
    }
    if (matches_prefix(cmd_input, "/list"))
    {
        return CMD_LIST;
    }
    if (matches_prefix(cmd_input, "/who"))
    {
        return CMD_WHO;
    }
    if (matches_prefix(cmd_input, "/msg"))
    {
        return CMD_MSG;
    }
    if (matches_prefix(cmd_input, "/quit"))
    {
        return CMD_QUIT;
    }
    if (matches_prefix(cmd_input, "/help"))
    {
        return CMD_HELP;
    }

    return CMD_INVALID;
}

int validate_command(const char *input)
{
    char cmd_input[PARSER_BUF_SIZE];
    clean_input(input, cmd_input, sizeof(cmd_input));

    int cmd = parse_command(cmd_input);

    if (cmd == CMD_INVALID)
    {
        return 0;
    }
    if (cmd == CMD_NORMAL)
    {
        return 1;
    }
    if (cmd == CMD_NICK || cmd == CMD_JOIN)
    {
        char arg[32];
        char extra[2];
        const char *rest = cmd_input + 5;
        return sscanf(rest, " %31s %1s", arg, extra) == 1 && is_ascii_token(arg);
    }
    if (cmd == CMD_MSG)
    {
        char user[32];
        char message[PARSER_BUF_SIZE];
        return sscanf(cmd_input + 4, " %31s %1023[^\n]", user, message) == 2 &&
               is_ascii_token(user);
    }
    if (cmd == CMD_LEAVE)
    {
        return strcmp(cmd_input, "/leave") == 0;
    }
    if (cmd == CMD_LIST)
    {
        return strcmp(cmd_input, "/list") == 0;
    }
    if (cmd == CMD_WHO)
    {
        return strcmp(cmd_input, "/who") == 0;
    }
    if (cmd == CMD_QUIT)
    {
        return strcmp(cmd_input, "/quit") == 0;
    }
    if (cmd == CMD_HELP)
    {
        return strcmp(cmd_input, "/help") == 0;
    }

    return 0;
}

const char *command_usage(int cmd)
{
    switch (cmd)
    {
    case CMD_NICK:
        return "Usage: /nick <name> (single ASCII word)";
    case CMD_JOIN:
        return "Usage: /join <room> (single ASCII word)";
    case CMD_MSG:
        return "Usage: /msg <user> <message>";
    case CMD_LEAVE:
        return "Usage: /leave";
    case CMD_LIST:
        return "Usage: /list";
    case CMD_WHO:
        return "Usage: /who";
    case CMD_QUIT:
        return "Usage: /quit";
    case CMD_HELP:
        return "Usage: /help";
    default:
        return "Type /help to see supported commands.";
    }
}
