#include "server.h"

/*
 * The event table. It is shared by all session threads.
 *
 * Shared resource protection: every event has its own mutex. The only
 * code that reads or changes an event's count or student list does so
 * between EVENT_LOCK and EVENT_UNLOCK. The fixed fields (id, name,
 * capacity) never change after events_init(), so they are read freely.
 *
 * Building with -DUNSAFE_NO_LOCK removes the locking. That build exists
 * only for the demonstration (server_unsafe): it shows the race the
 * mutex prevents. Never use it for real.
 */
#ifdef UNSAFE_NO_LOCK
#define EVENT_LOCK(e)	((void)(e))
#define EVENT_UNLOCK(e)	((void)(e))
#else
#define EVENT_LOCK(e)	pthread_mutex_lock(&(e)->lock)
#define EVENT_UNLOCK(e)	pthread_mutex_unlock(&(e)->lock)
#endif

static event_t events[] = {
	{101, "AI Workshop", 5, 0, {{0}}, PTHREAD_MUTEX_INITIALIZER},
	{102, "Cybersecurity Seminar", 4, 0, {{0}}, PTHREAD_MUTEX_INITIALIZER},
	{103, "Research Conference", 6, 0, {{0}}, PTHREAD_MUTEX_INITIALIZER},
};
#define NUM_EVENTS ((int)(sizeof(events) / sizeof(events[0])))

/* Persistent storage: one line "student,event,time" per registration */
static pthread_mutex_t storage_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *storage;

/**
 * find_event - finds an event by ID
 * @id: the event ID
 *
 * Return: the event, or NULL
 */
static event_t *find_event(int id)
{
	int i;

	for (i = 0; i < NUM_EVENTS; i++)
		if (events[i].id == id)
			return (&events[i]);
	return (NULL);
}

/**
 * add_student - records a registration in memory (caller holds the lock)
 * @e: the event, which has a free place
 * @student: the student ID
 *
 * Return: nothing
 */
static void add_student(event_t *e, const char *student)
{
	snprintf(e->students[e->count], ID_LEN, "%s", student);
	e->count++;
}

/**
 * events_init - restores saved registrations and opens the storage file
 *
 * Description: registrations survive a server restart: every successful
 * registration is appended to registrations.csv, and at start-up the
 * file is read back. Runs before any thread exists, so no locks needed.
 *
 * Return: number of registrations restored, or -1 on error
 */
int events_init(void)
{
	char line[LINE_LEN], student[ID_LEN];
	int event_id, restored = 0;
	event_t *e;
	FILE *fp = fopen(STORAGE_FILE, "r");

	while (fp && fgets(line, sizeof(line), fp))
	{
		if (sscanf(line, "%15[^,],%d", student, &event_id) != 2)
			continue;
		e = find_event(event_id);
		if (e && e->count < e->capacity &&
		    !is_registered((int)(e - events), student))
		{
			add_student(e, student);
			restored++;
		}
	}
	if (fp)
		fclose(fp);
	storage = fopen(STORAGE_FILE, "a");
	if (!storage)
	{
		perror(STORAGE_FILE);
		return (-1);
	}
	return (restored);
}

/**
 * events_destroy - closes the storage file and destroys the mutexes
 *
 * Return: nothing
 */
void events_destroy(void)
{
	int i;

	for (i = 0; i < NUM_EVENTS; i++)
		pthread_mutex_destroy(&events[i].lock);
	if (storage)
		fclose(storage);
	storage = NULL;
}

/**
 * events_count - number of events
 *
 * Return: the number of events
 */
int events_count(void)
{
	return (NUM_EVENTS);
}

/**
 * event_at - the i-th event (only its fixed fields may be read freely)
 * @i: index, 0 .. events_count() - 1
 *
 * Return: the event
 */
const event_t *event_at(int i)
{
	return (&events[i]);
}

/**
 * event_snapshot - reads an event's current count under its lock
 * @i: index of the event
 * @count: where to store the number of registered students
 *
 * Return: nothing
 */
void event_snapshot(int i, int *count)
{
	EVENT_LOCK(&events[i]);
	*count = events[i].count;
	EVENT_UNLOCK(&events[i]);
}

/**
 * is_registered - tells whether a student is registered for an event
 * @i: index of the event
 * @student: the student ID
 *
 * Description: reads the student list, so the caller must hold the
 * event's lock (or be the only thread, as in events_init).
 *
 * Return: 1 if registered, 0 if not
 */
int is_registered(int i, const char *student)
{
	int k;

	for (k = 0; k < events[i].count; k++)
		if (strcmp(events[i].students[k], student) == 0)
			return (1);
	return (0);
}

/**
 * student_has_event - is_registered() with the event's lock taken
 * @i: index of the event
 * @student: the student ID
 *
 * Return: 1 if registered, 0 if not
 */
int student_has_event(int i, const char *student)
{
	int found;

	EVENT_LOCK(&events[i]);
	found = is_registered(i, student);
	EVENT_UNLOCK(&events[i]);
	return (found);
}

/**
 * save_registration - appends one registration to registrations.csv
 * @student: the student ID
 * @event_id: the event ID
 *
 * Description: several events can register at the same moment, and they
 * share one FILE, so the file has its own lock. Lock order is always
 * "event lock, then storage lock", so the two cannot deadlock.
 *
 * Return: nothing
 */
static void save_registration(const char *student, int event_id)
{
	time_t now = time(NULL);

	pthread_mutex_lock(&storage_lock);
	if (storage)
	{
		fprintf(storage, "%s,%d,%ld\n", student, event_id, (long)now);
		fflush(storage);
	}
	pthread_mutex_unlock(&storage_lock);
}

/**
 * register_student - registers a student for an event, atomically
 * @event_id: the event requested
 * @student: the authenticated student ID
 * @places_left: where to store the places left after the request
 * @name: where to copy the event name (for the reply and the log)
 * @size: size of @name
 *
 * Description: this is the critical section of the whole server. The
 * three steps "is the student already registered?", "is there a place
 * left?" and "take the place" are done while holding the event's mutex.
 * Without the mutex two threads could both see count == capacity - 1,
 * both pass the check, and both take the last place (count would end up
 * above capacity). With the mutex the second thread waits until the first
 * has finished; it then sees count == capacity and gets REG_FULL. So for
 * the last place, exactly one registration succeeds.
 *
 * Return: REG_OK, REG_FULL, REG_DUPLICATE or REG_NO_EVENT
 */
reg_result_t register_student(int event_id, const char *student,
			      int *places_left, char *name, size_t size)
{
	event_t *e = find_event(event_id);
	reg_result_t result;
	int count;

	if (!e)
		return (REG_NO_EVENT);
	snprintf(name, size, "%s", e->name);

	EVENT_LOCK(e);
	count = e->count;			/* 1. read the state */
	if (is_registered((int)(e - events), student))
		result = REG_DUPLICATE;		/* 2. check duplicate */
	else if (count >= e->capacity)
		result = REG_FULL;		/* 3. check capacity */
	else
	{
		if (g_config.delay_ms > 0)	/* demo: widen the window */
			usleep(g_config.delay_ms * 1000);
		snprintf(e->students[count], ID_LEN, "%s", student);
		e->count = count + 1;		/* 4. take the place */
		save_registration(student, e->id);
		result = REG_OK;
	}
	*places_left = e->capacity - e->count;
	EVENT_UNLOCK(e);
	return (result);
}

/**
 * events_print_table - prints every event with its registrations
 *
 * Return: nothing
 */
void events_print_table(void)
{
	char list[MAX_CAPACITY * (ID_LEN + 1) + 1];
	int i, k;

	log_msg("%-4s %-22s %8s %10s  %s", "ID", "Event", "Capacity",
		"Registered", "Students");
	for (i = 0; i < NUM_EVENTS; i++)
	{
		EVENT_LOCK(&events[i]);
		list[0] = '\0';
		for (k = 0; k < events[i].count; k++)
		{
			strcat(list, events[i].students[k]);
			strcat(list, " ");
		}
		log_msg("%-4d %-22s %8d %10d  %s", events[i].id, events[i].name,
			events[i].capacity, events[i].count, list);
		EVENT_UNLOCK(&events[i]);
	}
}
