CC = gcc
CFLAGS = -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread
SRC = main.c queue.c student.c staff.c monitor.c log.c
NAME = library

all: $(NAME)

$(NAME): $(SRC) main.h
	$(CC) $(CFLAGS) -o $(NAME) $(SRC)

clean:
	rm -f $(NAME) reservations.log

.PHONY: all clean
