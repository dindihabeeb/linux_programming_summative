#include "main.h"

/**
 * book_available - decides whether a book can be reserved
 * @book_id: the book
 *
 * Description: for this simulation even-numbered books are available
 * and odd-numbered books are not.
 *
 * Return: 1 if available, 0 if not
 */
int book_available(int book_id)
{
	return (book_id % 2 == 0);
}

/**
 * take_next - removes the next reservation from the queue (consumer step)
 * @lib: the shared library state
 * @r: where to store the reservation
 *
 * Description: runs with lib->lock held. If the queue is empty the
 * staff waits on not_empty; pthread_cond_wait() releases the mutex while
 * waiting so the student can add a request. The loop also stops when
 * the student is done, so the staff does not wait forever at the end.
 * After removing a request a slot is free, so not_full is signalled to
 * wake the student if it is waiting on a full queue.
 *
 * Return: 1 if a reservation was taken, 0 if there is nothing left
 */
static int take_next(library_t *lib, reservation_t *r)
{
	pthread_mutex_lock(&lib->lock);
	if (lib->queue.count == 0 && !lib->producer_done)
	{
		lib->stats.consumer_waits++;
		log_msg("Staff   : queue EMPTY, waiting for requests");
	}
	while (lib->queue.count == 0 && !lib->producer_done)
		pthread_cond_wait(&lib->not_empty, &lib->lock);
	if (lib->queue.count == 0)	/* empty and the student is done */
	{
		pthread_mutex_unlock(&lib->lock);
		return (0);
	}
	queue_pop(&lib->queue, r);	/* cannot fail: count > 0 */
	lib->stats.total_wait += seconds_since(&r->queued_at);
	log_msg("Staff   : processing reservation #%-2d (book %d)  queue %d/%d",
		r->id, r->book_id, lib->queue.count, QUEUE_CAPACITY);
	pthread_cond_signal(&lib->not_full);
	pthread_mutex_unlock(&lib->lock);
	return (1);
}

/**
 * staff_thread - the consumer: processes reservations until none is left
 * @arg: pointer to the library_t
 *
 * Description: processing takes PROCESS_SECONDS and is done without
 * holding the mutex, so the student can keep submitting meanwhile. The
 * decision (approve an even book, reject an odd one) is then recorded
 * in the counters under the mutex. The thread exits when the queue is
 * empty and the student has submitted all its requests.
 *
 * Return: NULL
 */
void *staff_thread(void *arg)
{
	library_t *lib = arg;
	reservation_t r;
	int ok;

	while (take_next(lib, &r))
	{
		sleep(PROCESS_SECONDS);
		ok = book_available(r.book_id);
		pthread_mutex_lock(&lib->lock);
		lib->stats.processed++;
		if (ok)
			lib->stats.approved++;
		else
			lib->stats.rejected++;
		pthread_mutex_unlock(&lib->lock);
		if (ok)
			log_msg("Staff   : reservation #%-2d APPROVED (book %d is available)",
				r.id, r.book_id);
		else
			log_msg("Staff   : reservation #%-2d REJECTED (book %d is unavailable)",
				r.id, r.book_id);
	}
	log_msg("Staff   : queue empty and student done, thread exits");
	return (NULL);
}
