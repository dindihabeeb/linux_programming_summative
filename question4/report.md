# Project 4: Multithreaded Library Book Reservation System

Build: `make` (`gcc -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread`)

Run: `./library` (optional argument: seed for the book IDs, default 13)

Environment: Ubuntu 24.04 (Docker), AArch64, 2 CPUs, GCC 13.3,
Valgrind 3.22. `./run.sh` builds and runs the program and saves the
output in `results/`.

| File | Content |
|---|---|
| `main.h` | Constants, structs, prototypes |
| `main.c` | Setup, starting the threads, shutdown, final report |
| `queue.c` | Circular buffer |
| `student.c` | Student thread (producer) |
| `staff.c` | Staff thread (consumer) |
| `monitor.c` | Monitor thread |
| `log.c` | Logging to the terminal and `reservations.log` |

## Design

```
  student thread ---> [ queue: 5 slots ] ---> staff thread
  (every 1 s)                                 (every 3 s)
                             ^
                             | every 4 s
                       monitor thread
```

- Student (`student.c`): makes 15 requests. Each one has a book ID from
  100 to 149, takes 1 s to prepare (`sleep(1)`) and gets a reservation ID
  `++next_id` (1 to 15). If the queue is full, the student waits.
- Staff (`staff.c`): takes the oldest request, processes it for 3 s
  (`sleep(3)`), then approves it if the book ID is even and rejects it if
  it is odd. If the queue is empty, the staff waits.
- Monitor (`monitor.c`): every 4 s prints submitted, processed,
  approved, rejected and the queue size.
- Queue (`queue.c`): a circular buffer with 5 slots, `head`, `tail` and
  `count`. Adding and removing are O(1).

The student is faster than the staff, so the queue fills up and the
student has to wait.

## Synchronisation

### Protecting shared memory

All shared data (queue, counters, `next_id`, `producer_done`,
`stop_monitor`) is in one struct, `library_t`, protected by one mutex,
`lock`. One mutex is used for both the queue and the counters so they
always change together.

### Locking and unlocking

The mutex is only held while touching shared data, never during
`sleep`:

```c
book_id = FIRST_BOOK_ID + rand_r(&lib->seed) % BOOK_ID_RANGE;
sleep(SUBMIT_SECONDS);
pthread_mutex_lock(&lib->lock);
/* wait while full, assign ID, push, update counters, signal */
pthread_mutex_unlock(&lib->lock);
```

The staff also does its 3 s of processing without the lock, so the
student can submit at the same time.

### Condition variables

| Condition variable | Waited on by | Waiting for | Signalled by |
|---|---|---|---|
| `not_full` | student | a free slot | staff, after removing a request |
| `not_empty` | staff | a request (or the end) | student, after adding a request |
| `monitor_wake` | monitor | next 4 s report, or shutdown | `main` at shutdown |

`pthread_cond_wait` releases the mutex while the thread sleeps and takes
it back when the thread wakes up.

### Full and empty queue

```c
/* student */
while (lib->queue.count == QUEUE_CAPACITY)
	pthread_cond_wait(&lib->not_full, &lib->lock);

/* staff */
while (lib->queue.count == 0 && !lib->producer_done)
	pthread_cond_wait(&lib->not_empty, &lib->lock);
```

A `while` is used instead of `if` so the condition is checked again
after waking up. The student never adds to a full queue and the staff
never removes from an empty one.

From `results/output.txt`:

```
[  0.00s] Staff   : queue EMPTY, waiting for requests
[  1.00s] Student : submitted reservation #1  (book 102)   queue 1/5
[  1.00s] Staff   : processing reservation #1  (book 102)  queue 0/5
...
[  8.03s] Student : submitted reservation #8  (book 134)   queue 5/5
[  9.04s] Student : queue FULL (5/5), waiting for space
[ 10.01s] Staff   : reservation #3  REJECTED (book 113 is unavailable)
[ 10.01s] Staff   : processing reservation #4  (book 104)  queue 4/5
[ 10.01s] Student : space available (4/5), continuing
[ 10.01s] Student : submitted reservation #9  (book 106)   queue 5/5
```

### Approving and rejecting

```c
int book_available(int book_id)
{
	return (book_id % 2 == 0);
}
```

```
[  4.00s] Staff   : reservation #1  APPROVED (book 102 is available)
[  7.01s] Staff   : reservation #2  REJECTED (book 119 is unavailable)
```

### Monitor

The monitor locks, copies the counters and queue size, unlocks, and then
prints, so it does not slow the other threads down:

```c
copy = lib->stats;
qsize = lib->queue.count;
pthread_mutex_unlock(&lib->lock);
print_stats("Monitor", "periodic report", &copy, qsize);
```

```
[ 12.01s] Monitor : ---- periodic report ----
[ 12.01s] Monitor :   submitted 9 | processed 3 | approved 1 | rejected 2 | queue size 5/5
```

The monitor waits with `pthread_cond_timedwait` instead of `sleep(4)`,
so `main` can wake it up at shutdown.

### Shutdown

```
[ 28.02s] Student : all 15 reservations submitted, thread exits
...
[ 46.07s] Staff   : reservation #15 REJECTED (book 127 is unavailable)
[ 46.07s] Staff   : queue empty and student done, thread exits
[ 46.07s] Monitor : stop requested, thread exits
[ 46.07s] Main    :   submitted 15 | processed 15 | approved 7 | rejected 8 | queue size 0/5
[ 46.07s] Check   : all 15 submitted and processed, approved + rejected = processed, queue never above capacity: OK
[ 46.07s] Main    : all threads joined, resources released. Library closed.
```

1. The student submits 15 requests, sets `producer_done = 1`, wakes the
   staff and exits.
2. The staff processes the remaining requests and exits when the queue
   is empty and `producer_done` is set.
3. `main` joins the student and the staff.
4. `main` sets `stop_monitor`, wakes the monitor and joins it.
5. `main` destroys the mutex and condition variables and closes the log.

### Extra features

- Circular buffer with O(1) add and remove.
- Logging with timestamps to the terminal and `reservations.log`, with
  its own mutex.
- Extra statistics in the final report: how many times the student and
  staff waited, the largest queue size and the average wait time.

## Testing

Helgrind (detects data races):

```
==30== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 493 from 83)
```

Memcheck (detects memory leaks):

```
==34==     in use at exit: 0 bytes in 0 blocks
==34==   total heap usage: 6 allocs, 6 frees, 9,480 bytes allocated
==34== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 0 from 0)
```

`results/output.txt` has the full run: 15 requests, 7 waits on a full
queue, 7 approvals, 8 rejections, the monitor reports and the shutdown.
