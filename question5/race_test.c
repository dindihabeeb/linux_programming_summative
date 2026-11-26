#include "common.h"
#include <pthread.h>

/*
 * race_test - sends registration requests for the same event at the
 * same moment, from several simultaneous client connections.
 *
 *   ./race_test <host> <port> <event_id> <student_id> [student_id ...]
 *
 * Each student gets its own thread and its own TCP connection. Every
 * thread connects and authenticates first, then waits at a barrier.
 * When all are ready the barrier releases them together and they send
 * "REGISTER <event_id>" at the same time. The output shows each answer
 * and how many registrations succeeded.
 */

#define MAX_RACERS 32

/**
 * struct racer_s - One simulated student
 *
 * @student: Student ID
 * @reply: Server's answer to REGISTER
 */
typedef struct racer_s
{
	const char	*student;
	char		reply[LINE_LEN];
} racer_t;

static pthread_barrier_t start_line;
static struct sockaddr_in server;
static int event_id;

/**
 * open_session - connects and authenticates one student
 * @c: the line reader to set up
 * @student: the student ID
 *
 * Return: 0 on success, -1 on failure
 */
static int open_session(conn_t *c, const char *student)
{
	char line[LINE_LEN];
	int fd = socket(AF_INET, SOCK_STREAM, 0);

	if (fd < 0 || connect(fd, (struct sockaddr *)&server,
			      sizeof(server)) < 0)
	{
		perror("connect");
		if (fd >= 0)
			close(fd);
		return (-1);
	}
	conn_init(c, fd);
	if (recv_line(c, line, sizeof(line)) != 1 ||
	    send_line(fd, "AUTH %s", student) < 0 ||
	    recv_line(c, line, sizeof(line)) != 1 ||
	    strncmp(line, "OK AUTH", 7) != 0)
	{
		fprintf(stderr, "%s: authentication failed\n", student);
		close(fd);
		return (-1);
	}
	return (0);
}

/**
 * racer - thread: authenticate, wait for the others, register, quit
 * @arg: the racer_t
 *
 * Return: NULL
 */
static void *racer(void *arg)
{
	racer_t *r = arg;
	conn_t c;
	char line[LINE_LEN];
	int ok = open_session(&c, r->student) == 0;

	snprintf(r->reply, sizeof(r->reply), "(no connection)");
	pthread_barrier_wait(&start_line);	/* everyone starts together */
	if (!ok)
		return (NULL);
	send_line(c.fd, "REGISTER %d", event_id);
	if (recv_line(&c, line, sizeof(line)) == 1)
		snprintf(r->reply, sizeof(r->reply), "%s", line);
	send_line(c.fd, "QUIT");
	recv_line(&c, line, sizeof(line));
	close(c.fd);
	return (NULL);
}

/**
 * show_event - prints the server's LIST line for the event
 * @student: a student ID used to log in
 *
 * Return: nothing
 */
static void show_event(const char *student)
{
	char line[LINE_LEN], prefix[32];
	conn_t c;

	if (open_session(&c, student) < 0)
		return;
	snprintf(prefix, sizeof(prefix), "EVENT %d|", event_id);
	send_line(c.fd, "LIST");
	while (recv_line(&c, line, sizeof(line)) == 1 && strcmp(line, "END"))
		if (strncmp(line, prefix, strlen(prefix)) == 0)
			printf("Server now reports  %s  (id|name|capacity|registered)\n",
			       line);
	send_line(c.fd, "QUIT");
	close(c.fd);
}

/**
 * main - Entry point
 * @argc: number of arguments
 * @argv: host port event_id student...
 *
 * Return: EXIT_SUCCESS, or EXIT_FAILURE on bad arguments
 */
int main(int argc, char **argv)
{
	racer_t racers[MAX_RACERS];
	pthread_t tids[MAX_RACERS];
	int i, n = argc - 4, wins = 0;

	if (n < 1 || n > MAX_RACERS)
	{
		fprintf(stderr, "Usage: %s host port event_id student...\n", argv[0]);
		return (EXIT_FAILURE);
	}
	memset(&server, 0, sizeof(server));
	server.sin_family = AF_INET;
	server.sin_port = htons(atoi(argv[2]));
	inet_pton(AF_INET, argv[1], &server.sin_addr);
	event_id = atoi(argv[3]);
	pthread_barrier_init(&start_line, NULL, n);
	for (i = 0; i < n; i++)
	{
		racers[i].student = argv[4 + i];
		pthread_create(&tids[i], NULL, racer, &racers[i]);
	}
	for (i = 0; i < n; i++)
		pthread_join(tids[i], NULL);
	pthread_barrier_destroy(&start_line);
	printf("%d students sent REGISTER %d at the same moment:\n", n, event_id);
	for (i = 0; i < n; i++)
	{
		printf("  %-6s -> %s\n", racers[i].student, racers[i].reply);
		wins += strncmp(racers[i].reply, "OK REGISTERED", 13) == 0;
	}
	printf("Successful registrations: %d\n", wins);
	show_event(argv[4]);
	return (EXIT_SUCCESS);
}
