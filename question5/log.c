#include "server.h"

/*
 * Server-side logging. Every thread logs, so a mutex makes each line
 * a single, whole write: two threads' lines never mix. Each line has the
 * wall-clock time and goes to the terminal and to server.log.
 *
 * The local time zone offset is read once in log_open(), before any
 * thread starts. The threads then only call gmtime_r(), which never
 * touches glibc's time zone data, so no thread reads that data while
 * another one is loading it.
 */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_fp;
static long utc_offset;		/* seconds east of UTC */

/**
 * log_open - opens (appends to) the log file, reads the time zone
 * @filename: the log file
 *
 * Return: 0 on success, -1 if it cannot be opened (terminal only)
 */
int log_open(const char *filename)
{
	time_t now = time(NULL);
	struct tm tm;

	localtime_r(&now, &tm);
	utc_offset = tm.tm_gmtoff;
	log_fp = fopen(filename, "a");
	if (!log_fp)
	{
		perror(filename);
		return (-1);
	}
	return (0);
}

/**
 * log_msg - writes one timestamped line, like printf()
 * @fmt: printf-style format
 *
 * Return: nothing
 */
void log_msg(const char *fmt, ...)
{
	char stamp[16], text[512];
	struct timeval tv;
	struct tm tm;
	va_list ap;

	gettimeofday(&tv, NULL);
	tv.tv_sec += utc_offset;	/* local time without the tz code */
	gmtime_r(&tv.tv_sec, &tm);
	strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
	va_start(ap, fmt);
	vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);

	pthread_mutex_lock(&log_lock);
	printf("[%s.%03ld] %s\n", stamp, (long)tv.tv_usec / 1000, text);
	fflush(stdout);
	if (log_fp)
	{
		fprintf(log_fp, "[%s.%03ld] %s\n", stamp,
			(long)tv.tv_usec / 1000, text);
		fflush(log_fp);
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
