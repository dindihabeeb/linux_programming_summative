CC = gcc
CFLAGS = -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread
SERVER_SRC = server.c session.c events.c clients.c students.c log.c common.c

all: server client race_test server_unsafe

server: $(SERVER_SRC) server.h common.h
	$(CC) $(CFLAGS) -o $@ $(SERVER_SRC)

# Same server without the event mutexes, only to demonstrate the race
server_unsafe: $(SERVER_SRC) server.h common.h
	$(CC) $(CFLAGS) -DUNSAFE_NO_LOCK -o $@ $(SERVER_SRC)

client: client.c common.c common.h
	$(CC) $(CFLAGS) -o $@ client.c common.c

race_test: race_test.c common.c common.h
	$(CC) $(CFLAGS) -o $@ race_test.c common.c

clean:
	rm -f server server_unsafe client race_test server.log registrations.csv

.PHONY: all clean
