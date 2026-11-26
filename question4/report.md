# Project 4: Multithreaded Library Book Reservation System

**Build:** `make` (`gcc -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread`).
**Run:** `./library` (the optional argument is the seed for the book
IDs; the default 13 gives the output below).
**Environment:** Ubuntu 24.04 (Docker), AArch64, 2 CPUs, GCC 13.3,
Valgrind 3.22. **Evidence:** `./run.sh` builds, runs the program and
saves `results/output.txt` (the terminal), `results/reservations.log`
(the same lines, written by the logger), `results/helgrind.txt` (race
detector) and `results/memcheck.txt` (memory checker).

| File | Content |
|---|---|
| `main.h` | Constants, the shared structures, prototypes |
| `main.c` | Initialisation, thread creation, shutdown order, final report and checks |
| `queue.c` | The circular buffer |
| `student.c` | Producer thread (student) |
| `staff.c` | Consumer thread (library staff), approval rule |
| `monitor.c` | Monitoring thread |
| `log.c` | Thread-safe, timestamped logging to the terminal and `reservations.log` |

## Design

```
                       library_t (shared, one mutex: lock)
  student thread  ┌──────────────────────────────────────────────┐  staff thread
  (producer)      │ queue: circular buffer, 5 slots              │  (consumer)
  every 1 s  ───► │  head ─► [#9][#10][#11][#12][#13] ◄─ tail    │ ───► every 3 s
  waits on        │ stats: submitted, processed, approved, ...   │  waits on
  not_full        │ next_id, producer_done, stop_monitor         │  not_empty
                  └──────────────────────────────────────────────┘
                                    ▲ snapshot every 4 s
                             monitor thread (waits on monitor_wake with a timeout)
```

- **Student (producer), `student.c`:** for each of the 15 requests it
  picks a book ID from 100 to 149 (`rand_r` with a fixed seed, so runs
  can be repeated), takes 1 s to prepare it (`sleep(1)`), then submits
  it. The reservation ID is `++next_id`, assigned under the mutex, so the
  IDs are unique and incremental (1 to 15) even if more producers were
  added. If the queue is full, the student waits.
- **Staff (consumer), `staff.c`:** takes the oldest request (FIFO),
  processes it for 3 s (`sleep(3)`), then **approves** it if the book ID
  is **even** (available) and **rejects** it if it is **odd**
  (unavailable), as the brief specifies (`book_available()`). If the queue
  is empty, the staff waits.
- **Monitor, `monitor.c`:** every 4 s prints submitted, processed,
  approved, rejected and the current queue size.
- **Queue, `queue.c`:** a circular buffer of 5 slots with `head`, `tail`
  and `count`. Adding writes at `tail` and moves it with
  `tail = (tail + 1) % 5`; removing reads at `head` the same way. Both are
  O(1) and nothing is shifted or allocated: the 5 slots are reused
  forever. `queue_push` refuses a full queue and `queue_pop` an empty one,
  as a safety net behind the condition variables.

Because the producer (1 s) is three times faster than the consumer (3 s),
the queue fills up after about 8 s, and the student then has to wait for
space, which is the situation the brief asks to show.

## Synchronisation

### How shared memory is protected

All shared data is in one structure, `library_t`: the queue, the
counters, `next_id`, `producer_done` and `stop_monitor`. It is protected
by **one mutex, `lock`**. Every read or write of these fields happens
between `pthread_mutex_lock(&lib->lock)` and
`pthread_mutex_unlock(&lib->lock)`. One mutex for the queue *and* the
counters is deliberate: the counters describe the queue
(`submitted = processed + in queue + being processed`), so they must
change together and the monitor must read them together. A separate
mutex for each would let the monitor see a request counted as submitted
but not yet in the queue.

### How locking and unlocking are applied

The rule is: **hold the mutex only while touching shared data, never
while sleeping.** For example, the student:

```c
book_id = FIRST_BOOK_ID + rand_r(&lib->seed) % BOOK_ID_RANGE;  /* own data, no lock */
sleep(SUBMIT_SECONDS);                                        /* slow work, no lock */
pthread_mutex_lock(&lib->lock);
...wait while full, give the ID, push, count, signal...
pthread_mutex_unlock(&lib->lock);
```

The staff does the same: it locks only to take a request and to record
the decision, and the 3 s of processing happen **unlocked**. So the
student can submit while the staff is busy (see `[7.03s] submitted #7`
while #3 is being processed). If the 3 s sleep were inside the lock, the
threads would simply take turns and nothing would run in parallel.

### How condition variables coordinate the threads

| Condition variable | Waited on by | Waiting for | Signalled by |
|---|---|---|---|
| `not_full` | student | a free slot | staff, after removing a request |
| `not_empty` | staff | a request to process (or the end) | student, after adding a request; `broadcast` when done |
| `monitor_wake` | monitor | the next 4 s tick, or shutdown | `main`, at shutdown |

`pthread_cond_wait(&cond, &lock)` does two things **atomically**: it
releases the mutex and puts the thread to sleep. When the thread is woken
up, it takes the mutex back before returning. Releasing the mutex is what
lets the other thread change the queue. Doing it atomically means a
signal sent between "check the queue" and "go to sleep" cannot be missed.

### How full and empty queues are handled

```c
/* student: full queue */                    /* staff: empty queue */
while (lib->queue.count == QUEUE_CAPACITY)    while (lib->queue.count == 0 && !lib->producer_done)
	pthread_cond_wait(&lib->not_full,              pthread_cond_wait(&lib->not_empty,
			  &lib->lock);                                       &lib->lock);
```

- The condition is tested in a **`while`, not an `if`**. A thread can wake
  up without its condition being true (a spurious wake-up, or another
  thread got there first). The `while` tests again after every wake-up,
  so the student **never adds to a full queue** and the staff **never
  removes from an empty queue**. This is requirements 1, 2, 5 and 6.
- The staff's condition also checks `producer_done`. Without it, the
  staff would wait forever for a 16th request that never comes.

From the run (`results/output.txt`):

```
[  0.00s] Staff   : queue EMPTY, waiting for requests              <- consumer waits on empty
[  1.00s] Student : submitted reservation #1  (book 102)   queue 1/5
[  1.00s] Staff   : processing reservation #1  (book 102)  queue 0/5  <- woken by not_empty
...
[  8.03s] Student : submitted reservation #8  (book 134)   queue 5/5
[  9.04s] Student : queue FULL (5/5), waiting for space             <- producer waits on full
[ 10.01s] Staff   : reservation #3  REJECTED (book 113 is unavailable)
[ 10.01s] Staff   : processing reservation #4  (book 104)  queue 4/5
[ 10.01s] Student : space available (4/5), continuing              <- woken by not_full
[ 10.01s] Student : submitted reservation #9  (book 106)   queue 5/5
```

The student is woken in the same millisecond that the staff frees a slot,
and the queue goes 5 → 4 → 5: it never goes above its capacity.

### How reservations are approved or rejected

```c
int book_available(int book_id)
{
	return (book_id % 2 == 0);   /* even = available, odd = unavailable */
}
```

The decision is made after the 3 s of processing, without the lock (it
only uses the staff's private copy of the request). Then the counters
`processed` and `approved` or `rejected` are updated together under the
lock:

```
[  4.00s] Staff   : reservation #1  APPROVED (book 102 is available)
[  7.01s] Staff   : reservation #2  REJECTED (book 119 is unavailable)
```

### How the monitor reads shared data safely

The monitor locks, **copies** the counters and the queue size into local
variables, unlocks, and only then prints:

```c
copy = lib->stats;          /* snapshot under the lock */
qsize = lib->queue.count;
pthread_mutex_unlock(&lib->lock);
print_stats("Monitor", "periodic report", &copy, qsize);   /* slow printing, unlocked */
```

The lock is held for a few instructions, so the student and the staff
are barely delayed: the monitor does not interfere with submission or
processing. All fields come from the same instant, so the report is
always consistent:

```
[ 12.01s] Monitor : ---- periodic report ----
[ 12.01s] Monitor :   submitted 9 | processed 3 | approved 1 | rejected 2 | queue size 5/5
```

Check: 9 submitted = 3 processed + 5 in the queue + 1 being processed (#4).

Instead of `sleep(4)`, the monitor waits with
`pthread_cond_timedwait(&monitor_wake, &lock, &deadline)`. It returns
`ETIMEDOUT` every 4 s for a report, and `main` can signal it to stop at
once. The deadline is absolute and moves forward by exactly 4 s each
time, so the reports do not drift (4.00, 8.00, 12.01 … 44.00 s). The
condition variable uses `CLOCK_MONOTONIC`, so a change of the system
clock cannot disturb it.

### How the program terminates safely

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

1. The **student** submits its 15 requests, then sets `producer_done = 1`
   and `pthread_cond_broadcast(&not_empty)` under the lock, and returns.
2. The **staff** keeps processing. When the queue is empty *and*
   `producer_done` is set, it leaves its loop and returns. Every request
   is processed; none is dropped.
3. `main` waits for both with `pthread_join` (student first, then staff).
4. `main` sets `stop_monitor = 1` and signals `monitor_wake`. The
   monitor wakes at once (it does not finish a 4 s sleep), sees the flag
   and returns. `main` joins it.
5. Only then, when no thread can use them any more, does `main` destroy
   the mutex and the three condition variables
   (`pthread_mutex_destroy`, `pthread_cond_destroy`) and close the log.

No thread is cancelled or killed: each one finishes its own loop, so no
thread can die while holding the mutex. `final_report()` then checks the
invariants: 15 submitted, 15 processed, approved + rejected = processed,
the last ID is 15, the queue is empty and its peak never exceeded 5.

### Additional improvements

- **Efficient circular buffer:** O(1) push and pop, no allocation.
- **Thread-safe logging (`log.c`):** each line is timestamped (seconds
  since start) and written to the terminal **and** `reservations.log`.
  The logger has its own mutex, so lines from different threads never
  mix. Threads may log while holding `lib->lock` (so the log order matches
  the real order of events), but the logger never takes `lib->lock`. The
  lock order is always "library lock, then log lock", so the two locks
  cannot deadlock.
- **Enhanced statistics** in the final report: how many times the student
  waited on a full queue (7) and the staff on an empty queue (1), the
  largest queue size (5/5), and the average time a request spent waiting
  in the queue (10.74 s).
- **Initialisation and clean-up are checked:** `pthread_mutex_init` and
  `pthread_cond_init` results are tested; everything is destroyed at the
  end.

## Correctness evidence

**Helgrind** (a Valgrind tool that reports any shared memory accessed by
two threads without a common lock, lock-order problems and misuse of
condition variables), on a complete run:

```
==30== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 493 from 83)
```

(The suppressed entries are Valgrind's standard suppressions for the C
library's own internals.)

**Memcheck**, on a complete run:

```
==34==     in use at exit: 0 bytes in 0 blocks
==34==   total heap usage: 6 allocs, 6 frees, 9,480 bytes allocated
==34== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 0 from 0)
```

The 6 allocations are made by the C library: the log file's `FILE`
(472 bytes) and its 4 KiB buffer, `stdout`'s 4 KiB buffer, and one
272-byte thread-local-storage table for each of the 3 threads. The
program itself allocates nothing, since the queue is a fixed array, and
everything is freed.

**Full output:** `results/output.txt` shows the 15 requests being
generated, 7 waits on a full queue, processing, 7 approvals and 8
rejections, 11 monitor reports, and the clean shutdown.
