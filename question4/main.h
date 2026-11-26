#ifndef MAIN_H
#define MAIN_H

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>

#define QUEUE_CAPACITY 5	/* most pending reservations the library holds */
#define TOTAL_RESERVATIONS 15	/* the program stops after this many */
#define SUBMIT_SECONDS 1	/* time a student needs to submit one request */
#define PROCESS_SECONDS 3	/* time the staff needs to process one request */
#define MONITOR_SECONDS 4	/* the monitor reports this often */
#define FIRST_BOOK_ID 100	/* book IDs go from 100 ... */
#define BOOK_ID_RANGE 50	/* ... to 149 */
#define DEFAULT_SEED 13		/* seed for the book IDs, so runs repeat */
#define LOG_FILE "reservations.log"

/**
 * struct reservation_s - One book reservation request
 *
 * @id: Unique reservation ID, 1, 2, 3 ... in submission order
 * @book_id: The book the student wants
 * @queued_at: When the request entered the queue (to measure waiting)
 */
typedef struct reservation_s
{
	int		id;
	int		book_id;
	struct timespec	queued_at;
} reservation_t;

/**
 * struct queue_s - Fixed-size circular buffer of pending reservations
 *
 * @items: The slots. They are reused: after the last slot comes slot 0
 * @head: Index of the oldest request (the next one to remove)
 * @tail: Index of the free slot where the next request goes
 * @count: Number of requests in the queue, from 0 to QUEUE_CAPACITY
 *
 * Description: adding and removing are O(1) and nothing is ever moved
 * or allocated. The queue does no locking itself: every caller must
 * hold library_t.lock.
 */
typedef struct queue_s
{
	reservation_t	items[QUEUE_CAPACITY];
	int		head;
	int		tail;
	int		count;
} queue_t;

/**
 * struct stats_s - Statistics shared by the three threads
 *
 * @submitted: Reservations placed in the queue
 * @processed: Reservations the staff has finished
 * @approved: Processed reservations for an available (even) book
 * @rejected: Processed reservations for an unavailable (odd) book
 * @producer_waits: Times the student found the queue full and waited
 * @consumer_waits: Times the staff found the queue empty and waited
 * @peak_queue: Largest queue size seen (must never exceed the capacity)
 * @total_wait: Seconds all taken requests spent waiting in the queue
 */
typedef struct stats_s
{
	int	submitted;
	int	processed;
	int	approved;
	int	rejected;
	int	producer_waits;
	int	consumer_waits;
	int	peak_queue;
	double	total_wait;
} stats_t;

/**
 * struct library_s - Everything the threads share
 *
 * @queue: The pending reservations
 * @stats: The counters shown by the monitor
 * @next_id: Last reservation ID given out
 * @producer_done: Set to 1 when the student has submitted everything
 * @stop_monitor: Set to 1 by main to tell the monitor to finish
 * @seed: Seed for rand_r(), used only by the student thread
 * @lock: The one mutex protecting every field above
 * @not_full: Signalled when a slot is freed (the student waits on it)
 * @not_empty: Signalled when a request is added (the staff waits on it)
 * @monitor_wake: Signalled to wake the monitor early at shutdown
 *
 * Description: the queue and the counters are protected by the same
 * mutex, so the monitor always sees a consistent picture (for example
 * submitted == processed + queue size + requests being processed).
 */
typedef struct library_s
{
	queue_t		queue;
	stats_t		stats;
	int		next_id;
	int		producer_done;
	int		stop_monitor;
	unsigned int	seed;
	pthread_mutex_t	lock;
	pthread_cond_t	not_full;
	pthread_cond_t	not_empty;
	pthread_cond_t	monitor_wake;
} library_t;

/* queue.c */
void queue_init(queue_t *q);
int queue_push(queue_t *q, const reservation_t *r);
int queue_pop(queue_t *q, reservation_t *r);

/* student.c */
void *student_thread(void *arg);

/* staff.c */
int book_available(int book_id);
void *staff_thread(void *arg);

/* monitor.c */
void print_stats(const char *who, const char *title, const stats_t *s,
		 int queue_size);
void *monitor_thread(void *arg);

/* log.c */
int log_open(const char *filename);
void log_msg(const char *fmt, ...);
void log_close(void);
double seconds_since(const struct timespec *t);

#endif /* MAIN_H */
