#include "main.h"

/**
 * submit - places one reservation in the shared queue (the producer step)
 * @lib: the shared library state
 * @book_id: the book requested
 *
 * Description: the whole step runs with lib->lock held, so the ID,
 * the queue and the counters change together. If the queue holds
 * QUEUE_CAPACITY requests the student waits on not_full.
 * pthread_cond_wait() releases the mutex while it sleeps (so the staff
 * can take a request) and takes it back before returning. The wait is
 * in a while loop: on waking, the condition is tested again, because a
 * wake-up does not guarantee there is room (spurious wake-ups).
 *
 * Return: the reservation ID given to the request
 */
static int submit(library_t *lib, int book_id)
{
	reservation_t r;

	pthread_mutex_lock(&lib->lock);
	if (lib->queue.count == QUEUE_CAPACITY)
	{
		lib->stats.producer_waits++;
		log_msg("Student : queue FULL (%d/%d), waiting for space",
			lib->queue.count, QUEUE_CAPACITY);
		while (lib->queue.count == QUEUE_CAPACITY)
			pthread_cond_wait(&lib->not_full, &lib->lock);
		log_msg("Student : space available (%d/%d), continuing",
			lib->queue.count, QUEUE_CAPACITY);
	}
	r.id = ++lib->next_id;		/* unique and incremental */
	r.book_id = book_id;
	clock_gettime(CLOCK_MONOTONIC, &r.queued_at);
	queue_push(&lib->queue, &r);	/* cannot fail: count < capacity */
	lib->stats.submitted++;
	if (lib->queue.count > lib->stats.peak_queue)
		lib->stats.peak_queue = lib->queue.count;
	log_msg("Student : submitted reservation #%-2d (book %d)   queue %d/%d",
		r.id, r.book_id, lib->queue.count, QUEUE_CAPACITY);
	/* a request is available: wake the staff if it waits on empty */
	pthread_cond_signal(&lib->not_empty);
	pthread_mutex_unlock(&lib->lock);
	return (r.id);
}

/**
 * student_thread -  the producer: generates TOTAL_RESERVATIONS requests
 * @arg: pointer to the library_t
 *
 * Description: preparing a request takes SUBMIT_SECONDS. The sleep is
 * done without holding the mutex, so the other threads are not blocked
 * meanwhile. When everything is submitted, producer_done is set and
 * not_empty is broadcast, so a staff thread waiting on an empty queue
 * wakes up, sees there is nothing more to come, and finishes.
 *
 * Return: NULL
 */
void *student_thread(void *arg)
{
	library_t *lib = arg;
	int i, book_id;

	for (i = 0; i < TOTAL_RESERVATIONS; i++)
	{
		/* only this thread uses lib->seed, so rand_r() needs no lock */
		book_id = FIRST_BOOK_ID + rand_r(&lib->seed) % BOOK_ID_RANGE;
		sleep(SUBMIT_SECONDS);
		submit(lib, book_id);
	}
	pthread_mutex_lock(&lib->lock);
	lib->producer_done = 1;
	pthread_cond_broadcast(&lib->not_empty);
	pthread_mutex_unlock(&lib->lock);
	log_msg("Student : all %d reservations submitted, thread exits",
		TOTAL_RESERVATIONS);
	return (NULL);
}
