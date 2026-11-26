#include "common.h"
#include <netdb.h>
#include <poll.h>

/* What each step of the session returns */
#define SERVER_END	0	/* the server ended the session */
#define GO_ON		1	/* carry on */
#define USER_EXIT	2	/* the student chose to exit (or end of input) */

/**
 * struct client_s - The client's connection and the student using it
 *
 * @conn: The socket and its line buffer
 * @student: The student ID once authenticated
 */
typedef struct client_s
{
	conn_t	conn;
	char	student[ID_LEN];
} client_t;

/**
 * connect_to_server - opens a TCP connection to the server
 * @host: host name or IP address
 * @port: port number as text
 *
 * Description: getaddrinfo() turns the host and port into an address;
 * socket() + connect() perform the TCP three-way handshake.
 *
 * Return: the connected socket, or -1 on error
 */
static int connect_to_server(const char *host, const char *port)
{
	struct addrinfo hints, *res, *p;
	int fd = -1, rc;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	rc = getaddrinfo(host, port, &hints, &res);
	if (rc != 0)
	{
		fprintf(stderr, "%s: %s\n", host, gai_strerror(rc));
		return (-1);
	}
	for (p = res; p && fd < 0; p = p->ai_next)
	{
		fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) < 0)
		{
			close(fd);
			fd = -1;
		}
	}
	freeaddrinfo(res);
	if (fd < 0)
		perror("connect");
	return (fd);
}

/**
 * read_reply - reads one line from the server
 * @c: the client
 * @line: where to store it
 * @size: size of @line
 *
 * Description: handles the replies that end the session whatever the
 * request was: the server closing, a timeout, or a server shutdown.
 *
 * Return: 1 if a normal reply was read, 0 if the session is over
 */
static int read_reply(client_t *c, char *line, size_t size)
{
	int r = recv_line(&c->conn, line, size);

	if (r <= 0)
	{
		printf("\nConnection lost: the server closed the connection.\n");
		return (0);
	}
	if (strcmp(line, "ERR TIMEOUT") == 0)
	{
		printf("\nSession timed out: you were idle for too long.\n");
		return (0);
	}
	if (strcmp(line, "BYE SERVER_SHUTDOWN") == 0)
	{
		printf("\nThe server is shutting down. Please try again later.\n");
		return (0);
	}
	return (1);
}

/**
 * prompt - prints a prompt and waits for the keyboard OR the server
 * @c: the client
 * @text: the prompt
 * @buf: where to store the answer (without the newline)
 * @size: size of @buf
 *
 * Description: poll() waits on both the keyboard (stdin) and the socket.
 * So if the server ends the session while the student is thinking (idle
 * timeout, server shutdown, server crash), the message is shown at once
 * instead of at the next key press. stdin is unbuffered (see main), so
 * no typed line can hide in a stdio buffer where poll() cannot see it.
 *
 * Return: GO_ON with a line, USER_EXIT at end of input (Ctrl-D or end of
 * a script), SERVER_END if the server ended the session
 */
static int prompt(client_t *c, const char *text, char *buf, size_t size)
{
	struct pollfd fds[2];
	char line[LINE_LEN];

	printf("%s", text);
	fflush(stdout);
	fds[0].fd = STDIN_FILENO;
	fds[0].events = POLLIN;
	fds[1].fd = c->conn.fd;
	fds[1].events = POLLIN;
	while (poll(fds, 2, -1) < 0)
		if (errno != EINTR)
			return (SERVER_END);
	if (fds[1].revents)	/* the server spoke first: timeout/shutdown */
	{
		if (read_reply(c, line, sizeof(line)))
			printf("\nUnexpected message from the server: %s\n", line);
		return (SERVER_END);
	}
	if (!fgets(buf, (int)size, stdin))
		return (USER_EXIT);
	buf[strcspn(buf, "\r\n")] = '\0';
	return (GO_ON);
}

/**
 * authenticate - asks for the student ID until the server accepts it
 * @c: the client
 *
 * Return: GO_ON when authenticated, SERVER_END or USER_EXIT otherwise
 */
static int authenticate(client_t *c)
{
	char id[LINE_LEN], reply[LINE_LEN];
	int r;

	for (;;)
	{
		r = prompt(c, "Enter your student ID: ", id, sizeof(id));
		if (r != GO_ON)
			return (r);
		if (id[0] == '\0' || strchr(id, ' ') || strlen(id) >= ID_LEN)
		{
			printf("Invalid ID format.\n");
			continue;
		}
		send_line(c->conn.fd, "AUTH %s", id);
		if (!read_reply(c, reply, sizeof(reply)))
			return (SERVER_END);
		if (strncmp(reply, "OK AUTH ", 8) == 0)
		{
			snprintf(c->student, ID_LEN, "%.15s", id);
			printf("Authentication successful. Welcome, %s (%s).\n",
			       reply + 8, id);
			return (GO_ON);
		}
		if (strncmp(reply, "ERR AUTH_FAILED ", 16) == 0)
			printf("Authentication failed: '%s' is not a registered student ID. %s attempt(s) left.\n",
			       id, reply + 16);
		else
		{
			printf("Authentication failed: too many attempts. The server closed the connection.\n");
			return (SERVER_END);
		}
	}
}

/**
 * show_events - requests and displays the list of events
 * @c: the client
 *
 * Description: the server sends "EVENT id|name|capacity|registered"
 * lines and then "END".
 *
 * Return: GO_ON, or SERVER_END if the session is over
 */
static int show_events(client_t *c)
{
	char line[LINE_LEN], name[64], left[16];
	int id, cap, count;

	send_line(c->conn.fd, "LIST");
	printf("\nAvailable events:\n  %-4s %-24s %8s %11s %12s\n", "ID",
	       "Event", "Capacity", "Registered", "Places left");
	while (read_reply(c, line, sizeof(line)))
	{
		if (strcmp(line, "END") == 0)
			return (GO_ON);
		if (sscanf(line, "EVENT %d|%63[^|]|%d|%d", &id, name, &cap,
			   &count) != 4)
			continue;
		if (count >= cap)
			snprintf(left, sizeof(left), "FULL");
		else
			snprintf(left, sizeof(left), "%d", cap - count);
		printf("  %-4d %-24s %8d %11d %12s\n", id, name, cap, count,
		       left);
	}
	return (SERVER_END);
}

/**
 * register_event - asks for an event ID and sends the registration
 * @c: the client
 *
 * Return: GO_ON (whatever the answer), USER_EXIT or SERVER_END
 */
static int register_event(client_t *c)
{
	char buf[LINE_LEN], reply[LINE_LEN];
	long id;
	int left, r;
	char *end;

	r = prompt(c, "Event ID to register for: ", buf, sizeof(buf));
	if (r != GO_ON)
		return (r);
	id = strtol(buf, &end, 10);
	if (buf[0] == '\0' || *end != '\0')
	{
		printf("Please enter a numeric event ID.\n");
		return (GO_ON);
	}
	send_line(c->conn.fd, "REGISTER %ld", id);
	if (!read_reply(c, reply, sizeof(reply)))
		return (SERVER_END);
	if (sscanf(reply, "OK REGISTERED %ld %d", &id, &left) == 2)
		printf("Registration successful: you are registered for event %ld. Places left: %d.\n",
		       id, left);
	else if (strncmp(reply, "ERR FULL", 8) == 0)
		printf("Registration failed: event %ld is full.\n", id);
	else if (strncmp(reply, "ERR DUPLICATE", 13) == 0)
		printf("Registration failed: you are already registered for event %ld.\n",
		       id);
	else if (strncmp(reply, "ERR NO_SUCH_EVENT", 17) == 0)
		printf("Registration failed: event %ld does not exist.\n", id);
	else
		printf("Unexpected reply: %s\n", reply);
	return (GO_ON);
}

/**
 * show_mine - displays the events the student is registered for
 * @c: the client
 *
 * Return: GO_ON, or SERVER_END if the session is over
 */
static int show_mine(client_t *c)
{
	char line[LINE_LEN], name[64];
	int n = 0, id;

	send_line(c->conn.fd, "MY");
	while (read_reply(c, line, sizeof(line)))
	{
		if (strcmp(line, "END") == 0)
		{
			if (n == 0)
				printf("You are not registered for any event yet.\n");
			return (GO_ON);
		}
		if (sscanf(line, "MINE %d|%63[^\n]", &id, name) == 2)
			printf("  %s %d  %s\n", n++ == 0 ? "Your events:" :
			       "            ", id, name);
	}
	return (SERVER_END);
}

/**
 * menu_loop - the main menu, until the student exits
 * @c: the authenticated client
 *
 * Return: USER_EXIT if the student chose to exit (or input ended),
 * SERVER_END if the server ended the session
 */
static int menu_loop(client_t *c)
{
	char choice[LINE_LEN];
	int r = GO_ON;

	while (r == GO_ON)
	{
		printf("\n[1] View events  [2] Register for an event  [3] My registrations  [4] Exit\n");
		r = prompt(c, "Choice: ", choice, sizeof(choice));
		if (r != GO_ON)
			break;
		if (strcmp(choice, "1") == 0)
			r = show_events(c);
		else if (strcmp(choice, "2") == 0)
			r = register_event(c);
		else if (strcmp(choice, "3") == 0)
			r = show_mine(c);
		else if (strcmp(choice, "4") == 0)
			r = USER_EXIT;
		else
			printf("Please choose 1, 2, 3 or 4.\n");
	}
	return (r);
}

/**
 * main - Entry point: connect, authenticate, register, exit
 * @argc: number of arguments
 * @argv: [host] [port]  (default 127.0.0.1 9090)
 *
 * Return: EXIT_SUCCESS, or EXIT_FAILURE if the session ended abnormally
 */
int main(int argc, char **argv)
{
	char port[8], line[LINE_LEN] = "";
	client_t c;
	int fd, r = SERVER_END;

	setvbuf(stdin, NULL, _IONBF, 0);	/* see prompt() */
	snprintf(port, sizeof(port), "%d", DEFAULT_PORT);
	fd = connect_to_server(argc > 1 ? argv[1] : "127.0.0.1",
			       argc > 2 ? argv[2] : port);
	if (fd < 0)
		return (EXIT_FAILURE);
	memset(&c, 0, sizeof(c));
	conn_init(&c.conn, fd);
	if (recv_line(&c.conn, line, sizeof(line)) == 1 &&
	    strncmp(line, "HELLO ", 6) == 0)
	{
		printf("Connected to the %s.\n", line + 6);
		r = authenticate(&c);
		if (r == GO_ON)
			r = show_events(&c);
		if (r == GO_ON)
			r = menu_loop(&c);
	}
	else
		printf("Connection refused by the server: %s\n",
		       strcmp(line, "ERR SERVER_FULL") == 0 ? "too many clients"
		       : "no greeting received");
	if (r == USER_EXIT)	/* graceful exit: QUIT, wait for BYE, close */
	{
		send_line(fd, "QUIT");
		recv_line(&c.conn, line, sizeof(line));
	}
	close(fd);
	if (c.student[0])
		printf("Registration session closed. Goodbye, %s.\n", c.student);
	return (r == USER_EXIT ? EXIT_SUCCESS : EXIT_FAILURE);
}
