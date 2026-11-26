#include "main.h"

/*
 * Thread-safe logging. Every line goes to the terminal and to a log
 * file, prefixed with the time since the program started. The three
 * threads print at the same time, so the writing is protected by its
 * own mutex: one whole line is written before another thread can write.
 *
 * Lock order: a thread may call log_msg() while it holds library_t.lock,
 * but log_msg() never takes library_t.lock. The order is always
 * "library lock, then log lock", so the two mutexes cannot deadlock.
 */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_fp;
static struct timespec start;

/**
 * seconds_since - time elapsed since a moment
 * @t: the moment (read with CLOCK_MONOTONIC)
 *
 * Return: the elapsed time in seconds
 */
double seconds_since(const struct timespec *t)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return ((now.tv_sec - t->tv_sec) + (now.tv_nsec - t->tv_nsec) / 1e9);
}

/**
 * log_open - starts the clock and opens the log file
 * @filename: the log file (truncated)
 *
 * Return: 0 on success, -1 if the file could not be opened (the
 * messages still go to the terminal)
 */
int log_open(const char *filename)
{
	clock_gettime(CLOCK_MONOTONIC, &start);
	log_fp = fopen(filename, "w");
	if (!log_fp)
	{
		perror(filename);
		return (-1);
	}
	return (0);
}

/**
 * log_msg - prints one timestamped line, like printf()
 * @fmt: printf-style format
 *
 * Return: nothing
 */
void log_msg(const char *fmt, ...)
{
	va_list ap;
	double t = seconds_since(&start);

	pthread_mutex_lock(&log_lock);
	printf("[%6.2fs] ", t);
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
	fflush(stdout);
	if (log_fp)
	{
		fprintf(log_fp, "[%6.2fs] ", t);
		va_start(ap, fmt);
		vfprintf(log_fp, fmt, ap);
		va_end(ap);
		fputc('\n', log_fp);
	}
	pthread_mutex_unlock(&log_lock);
}

/**
 * log_close - closes the log file
 *
 * Return: nothing
 */
void log_close(void)
{
	pthread_mutex_lock(&log_lock);
	if (log_fp)
		fclose(log_fp);
	log_fp = NULL;
	pthread_mutex_unlock(&log_lock);
}
