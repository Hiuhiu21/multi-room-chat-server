CC = gcc
CFLAGS = -Wall -Wextra -pthread -Iinclude -D_POSIX_C_SOURCE=200809L

HEADERS = $(wildcard include/*.h)

SERVER_SRC = \
	src/server/server.c \
	src/server/connection.c \
	src/server/network_utils.c \
	src/server/thread_manager.c \
	shared/logger.c

SERVER_BIN = server

CLIENT_SRC = \
	src/client/client.c \
	src/client/parser.c \
	src/server/network_utils.c

CLIENT_BIN = client

TEST_UNIT_SRC = \
	tests/test_unit.c \
	src/client/parser.c \
	src/server/network_utils.c

TEST_UNIT_BIN = test_unit

.PHONY: all clean test

all: $(SERVER_BIN) $(CLIENT_BIN)

$(SERVER_BIN): $(SERVER_SRC) $(HEADERS)
	$(CC) $(CFLAGS) $(SERVER_SRC) -o $(SERVER_BIN)

$(CLIENT_BIN): $(CLIENT_SRC) $(HEADERS)
	$(CC) $(CFLAGS) $(CLIENT_SRC) -o $(CLIENT_BIN)

$(TEST_UNIT_BIN): $(TEST_UNIT_SRC) $(HEADERS)
	$(CC) $(CFLAGS) $(TEST_UNIT_SRC) -o $(TEST_UNIT_BIN)

test: all $(TEST_UNIT_BIN)
	./$(TEST_UNIT_BIN)
	python3 -m unittest discover -s tests -v

clean:
	rm -f $(SERVER_BIN) $(CLIENT_BIN) $(TEST_UNIT_BIN)
