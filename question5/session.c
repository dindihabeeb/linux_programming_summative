#include "server.h"

/**
 * struct session_s - State of one client session (owned by its thread)
 *
 * @slot: The client's slot in the connected-clients list
 * @conn: The socket and its line buffer
 * @student: The authenticated student, or NULL before AUTH
 * @failed_auth: Number of failed AUTH attempts
 * @done: Set to 1 when the session must end
 */
typedef struct session_s
{
	int			slot;
	conn_t			conn;
	const student_t		*student;
	int			failed_auth;
	int			done;
} session_t;

/**
 * do_auth - handles "AUTH <student_id>"
 * @s: the session
 * @id: the ID sent by the client
 *
 * Description: the ID must be in students.txt. After MAX_AUTH_TRIES
 * failures the connection is closed, so IDs cannot be guessed forever.
 *
 * Return: nothing
 */
static void do_auth(session_t *s, const char *id)
{
	const student_t *st;

	if (s->student)
	{
		send_line(s->conn.fd, "ERR ALREADY_AUTHENTICATED");
		return;
	}
	st = student_find(id);
	if (st)
	{
		s->student = st;
		log_msg("AUTH ok: %s (%s)", st->id, st->name);
		clients_set_student(s->slot, st->id);
		send_line(s->conn.fd, "OK AUTH %s", st->name);
		return;
	}
	s->failed_auth++;
	log_msg("AUTH FAILED: unknown student ID '%s' (attempt %d of %d)",
		id, s->failed_auth, MAX_AUTH_TRIES);
	if (s->failed_auth >= MAX_AUTH_TRIES)
	{
		send_line(s->conn.fd, "ERR TOO_MANY_ATTEMPTS");
		s->done = 1;
	}
	else
		send_line(s->conn.fd, "ERR AUTH_FAILED %d",
			  MAX_AUTH_TRIES - s->failed_auth);
}

/**
 * do_list - handles "LIST": one EVENT line per event, then END
 * @s: the session
 *
 * Return: nothing
 */
static void do_list(session_t *s)
{
	const event_t *e;
	int i, count;

	for (i = 0; i < events_count(); i++)
	{
		e = event_at(i);
		event_snapshot(i, &count);
		send_line(s->conn.fd, "EVENT %d|%s|%d|%d", e->id, e->name,
			  e->capacity, count);
	}
	send_line(s->conn.fd, "END");
}

/**
 * do_register - handles "REGISTER <event_id>"
 * @s: the session
 * @arg: the event ID as text
 *
 * Return: nothing
 */
static void do_register(session_t *s, const char *arg)
{
	char name[NAME_LEN] = "?", *end;
	long id = strtol(arg, &end, 10);
	int left = 0;

	if (*arg == '\0' || *end != '\0')
		id = -1;
	switch (register_student((int)id, s->student->id, &left, name,
				 sizeof(name)))
	{
	case REG_OK:
		log_msg("REGISTER %s -> %ld %s: OK, %d place(s) left",
			s->student->id, id, name, left);
		send_line(s->conn.fd, "OK REGISTERED %ld %d", id, left);
		break;
	case REG_FULL:
		log_msg("REGISTER %s -> %ld %s: REJECTED, event full",
			s->student->id, id, name);
		send_line(s->conn.fd, "ERR FULL %ld", id);
		break;
	case REG_DUPLICATE:
		log_msg("REGISTER %s -> %ld %s: REJECTED, already registered",
			s->student->id, id, name);
		send_line(s->conn.fd, "ERR DUPLICATE %ld", id);
		break;
	default:
		log_msg("REGISTER %s -> '%s': REJECTED, no such event",
			s->student->id, arg);
		send_line(s->conn.fd, "ERR NO_SUCH_EVENT %s", arg);
	}
}

/**
 * do_mine - handles "MY": the events the student is registered for
 * @s: the session
 *
 * Return: nothing
 */
static void do_mine(session_t *s)
{
	const event_t *e;
	int i;

	for (i = 0; i < events_count(); i++)
	{
		e = event_at(i);
		if (student_has_event(i, s->student->id))
			send_line(s->conn.fd, "MINE %d|%s", e->id, e->name);
	}
	send_line(s->conn.fd, "END");
}

/**
 * handle_command - runs one protocol line
 * @s: the session
 * @line: the line received
 *
 * Description: only AUTH and QUIT are allowed before authentication;
 * every other command is refused with ERR NOT_AUTHENTICATED, so an
 * unauthenticated client can neither see nor register for events.
 *
 * Return: nothing
 */
static void handle_command(session_t *s, char *line)
{
	char *cmd = line, *arg = strchr(line, ' ');

	if (arg)
		*arg++ = '\0';
	else
		arg = "";
	if (strcmp(cmd, "QUIT") == 0)
	{
		send_line(s->conn.fd, "BYE");
		s->done = 2;
	}
	else if (strcmp(cmd, "AUTH") == 0)
		do_auth(s, arg);
	else if (!s->student)
		send_line(s->conn.fd, "ERR NOT_AUTHENTICATED");
	else if (strcmp(cmd, "LIST") == 0)
		do_list(s);
	else if (strcmp(cmd, "REGISTER") == 0)
		do_register(s, arg);
	else if (strcmp(cmd, "MY") == 0)
		do_mine(s);
	else
		send_line(s->conn.fd, "ERR BAD_COMMAND");
}

/**
 * session_thread - serves one client from connection to disconnection
 * @arg: a session_start_t (slot and socket), freed here
 *
 * Description: each client has its own thread, so a slow or idle client
 * never blocks the others. The loop ends when:
 *  - the client sends QUIT (normal end),
 *  - recv() returns 0 or an error: the client closed or vanished without
 *    QUIT (unexpected disconnection, e.g. the client was killed),
 *  - no line arrives for g_config.timeout seconds (SO_RCVTIMEO),
 *  - the server shuts down (recv() returns 0 and server_stopping() is true).
 * In every case the slot is freed and the socket closed. Registrations
 * already made are kept: they are stored in the event table, not in the
 * session.
 *
 * Return: NULL
 */
void *session_thread(void *arg)
{
	session_start_t *start = arg;
	session_t s;
	char line[LINE_LEN], who[32];
	struct timeval tv;
	int r = 1;

	memset(&s, 0, sizeof(s));
	s.slot = start->slot;
	conn_init(&s.conn, start->fd);
	free(start);
	tv.tv_sec = g_config.timeout;
	tv.tv_usec = 0;
	setsockopt(s.conn.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	send_line(s.conn.fd, "HELLO University Event Registration Server");
	while (!s.done && (r = recv_line(&s.conn, line, sizeof(line))) == 1)
		handle_command(&s, line);
	snprintf(who, sizeof(who), "%s", s.student ? s.student->id : "unauthenticated client");
	if (s.done == 2)
		log_msg("%s sent QUIT: session closed normally", who);
	else if (s.done)
		log_msg("%s disconnected after %d failed logins", who, MAX_AUTH_TRIES);
	else if (server_stopping())
	{
		send_line(s.conn.fd, "BYE SERVER_SHUTDOWN");
		log_msg("%s: session closed for server shutdown", who);
	}
	else if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
	{
		send_line(s.conn.fd, "ERR TIMEOUT");
		log_msg("%s idle for %d s: disconnected (timeout)", who,
			g_config.timeout);
	}
	else
		log_msg("%s disconnected unexpectedly (%s)", who,
			r == 0 ? "connection closed without QUIT" : strerror(errno));
	clients_remove(s.slot);
	return (NULL);
}
