#include "main.h"

/**
 * library_init - initializes the shared state, its mutex and conditions
 * @lib: the library state
 * @seed: seed for the book IDs
 *
 * Description: monitor_wake is set to CLOCK_MONOTONIC so the monitor's
 * timed wait is not disturbed if the wall clock is changed.
 *
 * Return: 0 on success, -1 on failure
 */
static int library_init(library_t *lib, unsigned int seed)
{
	pthread_condattr_t attr;

	memset(lib, 0, sizeof(*lib));
	queue_init(&lib->queue);
	lib->seed = seed;
	if (pthread_mutex_init(&lib->lock, NULL) != 0)
		return (-1);
	pthread_condattr_init(&attr);
	pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	if (pthread_cond_init(&lib->not_full, NULL) != 0 ||
	    pthread_cond_init(&lib->not_empty, NULL) != 0 ||
	    pthread_cond_init(&lib->monitor_wake, &attr) != 0)
	{
		pthread_condattr_destroy(&attr);
		return (-1);
	}
	pthread_condattr_destroy(&attr);
	return (0);
}

/**
 * library_destroy - destroys the mutex and condition variables
 * @lib: the library state (no thread uses it any more)
 *
 * Return: nothing
 */
static void library_destroy(library_t *lib)
{
	pthread_cond_destroy(&lib->monitor_wake);
	pthread_cond_destroy(&lib->not_empty);
	pthread_cond_destroy(&lib->not_full);
	pthread_mutex_destroy(&lib->lock);
}

/**
 * final_report - prints the final statistics and checks they add up
 * @lib: the library state (all threads have been joined)
 *
 * Return: 0 if every check passed, -1 otherwise
 */
static int final_report(const library_t *lib)
{
	const stats_t *s = &lib->stats;
	int ok;

	print_stats("Main", "final statistics", s, lib->queue.count);
	log_msg("Summary : student waited on a full queue %d time(s), staff waited on an empty queue %d time(s)",
		s->producer_waits, s->consumer_waits);
	log_msg("Summary : largest queue size %d/%d, average time in queue %.2f s",
		s->peak_queue, QUEUE_CAPACITY,
		s->processed ? s->total_wait / s->processed : 0.0);
	ok = s->submitted == TOTAL_RESERVATIONS &&
		s->processed == TOTAL_RESERVATIONS &&
		s->approved + s->rejected == s->processed &&
		lib->next_id == TOTAL_RESERVATIONS &&
		lib->queue.count == 0 && s->peak_queue <= QUEUE_CAPACITY;
	log_msg("Check   : %s", ok ? "all 15 submitted and processed, approved + rejected = processed, queue never above capacity: OK"
		: "FAILED");
	return (ok ? 0 : -1);
}

/**
 * stop_monitor - asks the monitor thread to finish and waits for it
 * @lib: the library state
 * @tid: the monitor thread
 *
 * Return: nothing
 */
static void stop_monitor(library_t *lib, pthread_t tid)
{
	pthread_mutex_lock(&lib->lock);
	lib->stop_monitor = 1;
	pthread_cond_signal(&lib->monitor_wake);
	pthread_mutex_unlock(&lib->lock);
	pthread_join(tid, NULL);
}

/**
 * main - Entry point, runs the student, staff and monitor threads
 * @argc: number of arguments
 * @argv: argv[1] is an optional seed for the book IDs
 *
 * Description: shutdown order. 1) join the student: it exits after
 * submitting 15 requests and setting producer_done. 2) join the staff:
 * it exits once the queue is empty and producer_done is set, so every
 * request has been processed. 3) stop and join the monitor. 4) only then
 * destroy the mutex and conditions, when no thread can use them.
 *
 * Return: EXIT_SUCCESS, or EXIT_FAILURE on error
 */
int main(int argc, char **argv)
{
	library_t lib;
	pthread_t student, staff, monitor;
	int rc;

	if (library_init(&lib, argc > 1 ? (unsigned int)atoi(argv[1])
			 : DEFAULT_SEED) != 0)
	{
		fprintf(stderr, "Error: could not initialize the mutex/conditions\n");
		return (EXIT_FAILURE);
	}
	log_open(LOG_FILE);
	log_msg("Main    : library opens. queue capacity %d, %d reservations to process",
		QUEUE_CAPACITY, TOTAL_RESERVATIONS);
	if (pthread_create(&monitor, NULL, monitor_thread, &lib) != 0 ||
	    pthread_create(&staff, NULL, staff_thread, &lib) != 0 ||
	    pthread_create(&student, NULL, student_thread, &lib) != 0)
	{
		fprintf(stderr, "Error: pthread_create failed\n");
		exit(EXIT_FAILURE);
	}
	pthread_join(student, NULL);
	pthread_join(staff, NULL);
	stop_monitor(&lib, monitor);
	rc = final_report(&lib);
	log_msg("Main    : all threads joined, resources released. Library closed.");
	log_close();
	library_destroy(&lib);
	return (rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
}
