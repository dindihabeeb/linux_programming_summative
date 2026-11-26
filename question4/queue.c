#include "main.h"

/**
 * queue_init - empties the circular buffer
 * @q: the queue
 *
 * Return: nothing
 */
void queue_init(queue_t *q)
{
	q->head = 0;
	q->tail = 0;
	q->count = 0;
}

/**
 * queue_push - adds a reservation at the tail of the circular buffer
 * @q: the queue (the caller holds library_t.lock)
 * @r: the reservation to copy in
 *
 * Description: the tail moves forward by one and wraps to 0 after the
 * last slot ((tail + 1) % QUEUE_CAPACITY). The caller waits on
 * not_full before calling, so the queue is never full here. The check
 * is kept as a safety net: a full queue is refused, never overwritten.
 *
 * Return: 0 on success, -1 if the queue is full
 */
int queue_push(queue_t *q, const reservation_t *r)
{
	if (q->count == QUEUE_CAPACITY)
		return (-1);
	q->items[q->tail] = *r;
	q->tail = (q->tail + 1) % QUEUE_CAPACITY;
	q->count++;
	return (0);
}

/**
 * queue_pop - removes the oldest reservation (first in, first out)
 * @q: the queue (the caller holds library_t.lock)
 * @r: where to copy the removed reservation
 *
 * Description: the caller waits on not_empty before calling, so the
 * queue is never empty here. An empty queue is refused all the same.
 *
 * Return: 0 on success, -1 if the queue is empty
 */
int queue_pop(queue_t *q, reservation_t *r)
{
	if (q->count == 0)
		return (-1);
	*r = q->items[q->head];
	q->head = (q->head + 1) % QUEUE_CAPACITY;
	q->count--;
	return (0);
}
