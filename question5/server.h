#ifndef SERVER_H
#define SERVER_H

#include "common.h"
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <sys/time.h>

#define MAX_CLIENTS	32	/* connections served at the same time */
#define MAX_STUDENTS	64	/* registered student IDs */
#define MAX_CAPACITY	32	/* largest event capacity */
#define NAME_LEN	48
#define MAX_AUTH_TRIES	3
#define DEFAULT_TIMEOUT	120	/* seconds a client may stay idle */
#define STUDENTS_FILE	"students.txt"
#define STORAGE_FILE	"registrations.csv"
#define LOG_FILE	"server.log"

/**
 * struct student_s - A student allowed to use the system
 *
 * @id: Student ID, used to authenticate
 * @name: Full name
 */
typedef struct student_s
{
	char	id[ID_LEN];
	char	name[NAME_LEN];
} student_t;

/**
 * struct event_s - A university event and its registrations
 *
 * @id: Event ID (101, 102, ...)
 * @name: Event name
 * @capacity: Maximum number of participants
 * @count: Number of students registered (0 .. capacity)
 * @students: IDs of the registered students, @count of them
 * @lock: Protects @count and @students of this event only
 *
 * Description: each event has its own mutex, so registrations for
 * different events run in parallel, while registrations for the same
 * event are done one at a time.
 */
typedef struct event_s
{
	int		id;
	char		name[NAME_LEN];
	int		capacity;
	int		count;
	char		students[MAX_CAPACITY][ID_LEN];
	pthread_mutex_t	lock;
} event_t;

/**
 * enum reg_result - Outcome of a registration request
 *
 * @REG_OK: Registered; one place was taken
 * @REG_FULL: The event has no place left
 * @REG_DUPLICATE: The student is already registered for this event
 * @REG_NO_EVENT: No event has this ID
 */
typedef enum reg_result
{
	REG_OK,
	REG_FULL,
	REG_DUPLICATE,
	REG_NO_EVENT
} reg_result_t;

/**
 * struct client_s - One connected client, in the list of connections
 *
 * @used: 1 if this slot holds a connection
 * @fd: The client's socket
 * @addr: "ip:port" of the client
 * @student: The authenticated student ID, or "" before AUTH
 */
typedef struct client_s
{
	int	used;
	int	fd;
	char	addr[32];
	char	student[ID_LEN];
} client_t;

/**
 * struct session_start_s - What the accept loop hands to a new thread
 *
 * @slot: The client's slot in the connected-clients list
 * @fd: The client's socket
 *
 * Description: allocated by the accept loop, freed by the thread.
 */
typedef struct session_start_s
{
	int	slot;
	int	fd;
} session_start_t;

/**
 * struct config_s - Server settings from the command line
 *
 * @port: TCP port to listen on
 * @timeout: Seconds of inactivity before a client is disconnected
 * @delay_ms: Artificial delay inside a registration, between the checks
 *            and the update (0 normally). Used by the demo to widen the
 *            race window and show that the lock still prevents
 *            over-registration.
 */
typedef struct config_s
{
	int	port;
	int	timeout;
	int	delay_ms;
} config_t;

extern config_t g_config;
int server_stopping(void);

/* events.c */
int events_init(void);
void events_destroy(void);
int events_count(void);
const event_t *event_at(int i);
reg_result_t register_student(int event_id, const char *student,
			      int *places_left, char *name, size_t size);
void event_snapshot(int i, int *count);
int is_registered(int i, const char *student);
int student_has_event(int i, const char *student);
void events_print_table(void);

/* students.c */
int students_load(const char *filename);
const student_t *student_find(const char *id);

/* clients.c */
int clients_add(int fd, const struct sockaddr_in *addr);
void clients_set_student(int slot, const char *student);
void clients_remove(int slot);
void clients_stop_all(void);
void clients_wait_empty(void);

/* session.c */
void *session_thread(void *arg);

/* log.c */
int log_open(const char *filename);
void log_msg(const char *fmt, ...);
void log_close(void);

#endif /* SERVER_H */
