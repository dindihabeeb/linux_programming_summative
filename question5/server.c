#include "server.h"

config_t g_config = {DEFAULT_PORT, DEFAULT_TIMEOUT, 0};
static int listen_fd = -1;

/*
 * The "server is stopping" flag is written by the signal thread and read
 * by the main thread and every session thread, so it is shared data and
 * is protected by a mutex like everything else. (volatile sig_atomic_t
 * is only enough for a signal handler, not between threads; helgrind
 * reported exactly that race on an earlier version.)
 */
static int stopping;
static pthread_mutex_t stopping_lock = PTHREAD_MUTEX_INITIALIZER;

/**
 * server_stopping - tells whether the server is shutting down
 *
 * Return: 1 if shutting down, 0 otherwise
 */
int server_stopping(void)
{
	int s;

	pthread_mutex_lock(&stopping_lock);
	s = stopping;
	pthread_mutex_unlock(&stopping_lock);
	return (s);
}

/**
 * set_stopping - marks the server as shutting down
 *
 * Return: nothing
 */
static void set_stopping(void)
{
	pthread_mutex_lock(&stopping_lock);
	stopping = 1;
	pthread_mutex_unlock(&stopping_lock);
}

/**
 * signal_thread - waits for Ctrl-C (SIGINT) or SIGTERM and stops the server
 * @arg: the signal set to wait for
 *
 * Description: SIGINT and SIGTERM are blocked in every thread and
 * received here with sigwait(), as ordinary code rather than in an
 * asynchronous signal handler, so it is safe to log and call shutdown().
 * shutdown() on the listening socket makes the main thread's blocked
 * accept() return with an error, which ends the accept loop.
 *
 * Return: NULL
 */
static void *signal_thread(void *arg)
{
	sigset_t *set = arg;
	int sig;

	if (sigwait(set, &sig) == 0)
	{
		set_stopping();
		log_msg("Signal %d received: shutting down", sig);
		shutdown(listen_fd, SHUT_RDWR);
	}
	return (NULL);
}

/**
 * open_listener - creates the TCP socket, binds it to the port, listens
 * @port: the TCP port
 *
 * Description: socket(AF_INET, SOCK_STREAM) is a TCP/IPv4 socket.
 * SO_REUSEADDR lets the server restart at once on the same port.
 * INADDR_ANY accepts connections on every network interface. listen()
 * turns it into a passive socket with a queue of 16 pending connections.
 *
 * Return: the listening socket, or -1 on error
 */
static int open_listener(int port)
{
	struct sockaddr_in addr;
	int fd, one = 1;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
	{
		perror("socket");
		return (-1);
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(port);
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    listen(fd, 16) < 0)
	{
		perror("bind/listen");
		close(fd);
		return (-1);
	}
	return (fd);
}

/**
 * start_session - registers a new connection and starts its thread
 * @fd: the accepted socket
 * @addr: the client's address
 *
 * Description: the thread is detached: it cleans up after itself, and
 * the server waits for sessions through the client list instead of
 * pthread_join (clients_wait_empty).
 *
 * Return: nothing
 */
static void start_session(int fd, const struct sockaddr_in *addr)
{
	session_start_t *start;
	pthread_attr_t attr;
	pthread_t tid;
	int slot = clients_add(fd, addr);

	if (slot < 0)
	{
		log_msg("Refused %s: %d clients already connected",
			inet_ntoa(addr->sin_addr), MAX_CLIENTS);
		send_line(fd, "ERR SERVER_FULL");
		close(fd);
		return;
	}
	start = malloc(sizeof(*start));
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (start)
	{
		start->slot = slot;
		start->fd = fd;
	}
	if (!start || pthread_create(&tid, &attr, session_thread, start) != 0)
	{
		log_msg("Could not start a thread for %s",
			inet_ntoa(addr->sin_addr));
		free(start);
		clients_remove(slot);
	}
	pthread_attr_destroy(&attr);
}

/**
 * parse_args - reads -p port, -t timeout and -d delay_ms
 * @argc: number of arguments
 * @argv: the arguments
 *
 * Return: 0 on success, -1 on a bad argument
 */
static int parse_args(int argc, char **argv)
{
	int opt;

	while ((opt = getopt(argc, argv, "p:t:d:")) != -1)
	{
		if (opt == 'p')
			g_config.port = atoi(optarg);
		else if (opt == 't')
			g_config.timeout = atoi(optarg);
		else if (opt == 'd')
			g_config.delay_ms = atoi(optarg);
		else
			return (-1);
	}
	if (g_config.port < 1 || g_config.port > 65535 ||
	    g_config.timeout < 1 || g_config.delay_ms < 0)
		return (-1);
	return (0);
}

/**
 * main - Entry point: loads the data and serves clients until Ctrl-C
 * @argc: number of arguments
 * @argv: [-p port] [-t idle_timeout_s] [-d registration_delay_ms]
 *
 * Description: the main thread only accepts connections. Every client
 * gets its own thread (session_thread), so clients are served
 * concurrently and independently. On Ctrl-C: stop accepting, ask every
 * session to end, wait until all have, print the final registrations.
 *
 * Return: EXIT_SUCCESS, or EXIT_FAILURE on a start-up error
 */
int main(int argc, char **argv)
{
	struct sockaddr_in addr;
	socklen_t len;
	pthread_t sig_tid;
	sigset_t set;
	int fd, restored;

	if (parse_args(argc, argv) < 0)
	{
		fprintf(stderr, "Usage: %s [-p port] [-t idle_timeout_s] [-d delay_ms]\n",
			argv[0]);
		return (EXIT_FAILURE);
	}
	sigemptyset(&set);
	sigaddset(&set, SIGINT);
	sigaddset(&set, SIGTERM);
	pthread_sigmask(SIG_BLOCK, &set, NULL);	/* inherited by all threads */
	log_open(LOG_FILE);
	if (students_load(STUDENTS_FILE) <= 0 || (restored = events_init()) < 0)
		return (EXIT_FAILURE);
	listen_fd = open_listener(g_config.port);
	if (listen_fd < 0)
		return (EXIT_FAILURE);
	pthread_create(&sig_tid, NULL, signal_thread, &set);
	log_msg("Server listening on port %d (idle timeout %d s, %d registration(s) restored from %s)%s",
		g_config.port, g_config.timeout, restored, STORAGE_FILE,
#ifdef UNSAFE_NO_LOCK
		"  ** UNSAFE BUILD: NO EVENT LOCKS **"
#else
		""
#endif
		);
	events_print_table();
	while (!server_stopping())
	{
		len = sizeof(addr);
		fd = accept(listen_fd, (struct sockaddr *)&addr, &len);
		if (fd < 0)
		{
			if (!server_stopping() && errno != EINTR)
				perror("accept");
			continue;
		}
		start_session(fd, &addr);
	}
	close(listen_fd);
	clients_stop_all();
	clients_wait_empty();
	pthread_join(sig_tid, NULL);
	log_msg("All sessions closed. Final registrations:");
	events_print_table();
	events_destroy();
	log_msg("Server stopped.");
	log_close();
	return (EXIT_SUCCESS);
}
