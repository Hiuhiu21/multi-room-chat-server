#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "network_utils.h"
#include "parser.h"

static void test_parse_command(void)
{
    assert(parse_command("") == CMD_INVALID);
    assert(parse_command("   \r\n") == CMD_INVALID);
    assert(parse_command("hello everyone") == CMD_NORMAL);
    assert(parse_command("Xin chao Viet Nam") == CMD_NORMAL);

    assert(parse_command("/nick alice") == CMD_NICK);
    assert(parse_command("/nick") == CMD_NICK);
    assert(parse_command("/join general") == CMD_JOIN);
    assert(parse_command("/join") == CMD_JOIN);
    assert(parse_command("/leave") == CMD_LEAVE);
    assert(parse_command("/list") == CMD_LIST);
    assert(parse_command("/who") == CMD_WHO);
    assert(parse_command("/msg bob hi there") == CMD_MSG);
    assert(parse_command("/msg") == CMD_MSG);
    assert(parse_command("/quit") == CMD_QUIT);
    assert(parse_command("/help") == CMD_HELP);
    assert(parse_command("/unknown") == CMD_INVALID);
}

static void test_validate_command(void)
{
    assert(validate_command("hello world") == 1);
    assert(validate_command("") == 0);
    assert(validate_command("   ") == 0);

    assert(validate_command("/nick alice") == 1);
    assert(validate_command("/nick") == 0);
    assert(validate_command("/nick   ") == 0);
    assert(validate_command("/nick two words") == 0);

    assert(validate_command("/join general") == 1);
    assert(validate_command("/join") == 0);
    assert(validate_command("/join room one") == 0);

    assert(validate_command("/msg bob hello there") == 1);
    assert(validate_command("/msg bob") == 0);
    assert(validate_command("/msg bob    ") == 0);
    assert(validate_command("/msg") == 0);

    assert(validate_command("/leave") == 1);
    assert(validate_command("/leave extra") == 0);
    assert(validate_command("/list") == 1);
    assert(validate_command("/who") == 1);
    assert(validate_command("/help") == 1);
    assert(validate_command("/quit") == 1);
    assert(validate_command("/badcmd") == 0);
}

static void test_network_helpers(void)
{
    char s1[] = "hello\r\n";
    trim_newline(s1);
    assert(strcmp(s1, "hello") == 0);

    char s2[] = "world\n\n";
    trim_newline(s2);
    assert(strcmp(s2, "world") == 0);

    trim_newline(NULL);

    assert(is_empty_string(NULL) == 1);
    assert(is_empty_string("") == 1);
    assert(is_empty_string("  \t\r\n ") == 1);
    assert(is_empty_string(" a ") == 0);
}

int main(void)
{
    test_parse_command();
    test_validate_command();
    test_network_helpers();
    printf("All C unit tests passed!\n");
    return 0;
}
