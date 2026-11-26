#include "main.h"

/**
 * print_stats - prints a statistics report
 * @who: label of the thread printing ("Monitor" or "Main")
 * @title: heading of the report
 * @s: the statistics (a private copy, no lock needed)
 * @queue_size: the queue size at the time of the copy
 *
 * Return: nothing
 */
void print_stats(const char *who, const char *title, const stats_t *s,
		 int queue_size)
{
	log_msg("%-7s : ---- %s ----", who, title);
	log_msg("%-7s :   submitted %d | processed %d | approved %d | rejected %d | queue size %d/%d",
		who, s->submitted, s->processed, s->approved, s->rejected,
		queue_size, QUEUE_CAPACITY);
}

/**
 * monitor_thread - reports the statistics every MONITOR_SECONDS
 * @arg: pointer to the library_t
 *
 * Description: the monitor never reads the shared data without the
 * mutex. It locks, copies the counters and the queue size into local
 * variables, unlocks, and only then prints. The lock is held for a few
 * instructions, so the student and the staff are barely delayed, and
 * the copy is consistent because all fields are read under one lock.
 *
 * The wait between reports is pthread_cond_timedwait() on monitor_wake
 * rather than sleep(). It returns ETIMEDOUT every MONITOR_SECONDS, but
 * main can also signal monitor_wake at shutdown, so the monitor stops at
 * once instead of finishing a 4-second sleep. The deadline is absolute
 * on CLOCK_MONOTONIC, so reports stay every 4 s even after a wake-up.
 *
 * Return: NULL
 */
void *monitor_thread(void *arg)
{
	library_t *lib = arg;
	struct timespec deadline;
	stats_t copy;
	int qsize, rc;

	clock_gettime(CLOCK_MONOTONIC, &deadline);
	pthread_mutex_lock(&lib->lock);
	while (!lib->stop_monitor)
	{
		deadline.tv_sec += MONITOR_SECONDS;
		rc = 0;
		while (!lib->stop_monitor && rc != ETIMEDOUT)
			rc = pthread_cond_timedwait(&lib->monitor_wake,
						    &lib->lock, &deadline);
		if (lib->stop_monitor)
			break;
		copy = lib->stats;		/* snapshot under the lock */
		qsize = lib->queue.count;
		pthread_mutex_unlock(&lib->lock);
		print_stats("Monitor", "periodic report", &copy, qsize);
		pthread_mutex_lock(&lib->lock);
	}
	pthread_mutex_unlock(&lib->lock);
	log_msg("Monitor : stop requested, thread exits");
	return (NULL);
}
