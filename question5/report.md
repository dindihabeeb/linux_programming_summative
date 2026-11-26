# Project 5: Concurrent TCP-Based University Event Registration System

**Build:** `make` (`gcc -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread`)
builds `server`, `client`, `race_test` and `server_unsafe`.
**Environment:** Ubuntu 24.04 (Docker), AArch64, 2 CPUs, GCC 13.3,
Valgrind 3.22. **Evidence:** `./demo.sh` runs every scenario of Part D
automatically (about 1 minute) and saves each client's terminal and the
server logs in `results/`.

```sh
./server [-p port] [-t idle_timeout_s]      # default port 9090, timeout 120 s
./client [host] [port]                      # default 127.0.0.1 9090
```

| File | Content |
|---|---|
| `server.c` | Socket creation, `bind`/`listen`/`accept` loop, one thread per client, signal thread, graceful shutdown |
| `session.c` | One client session: the protocol, authentication, the commands, disconnection handling |
| `events.c` | The event table, **the atomic registration**, persistent storage |
| `clients.c` | The list of connected clients |
| `students.c` | The registered student IDs (`students.txt`) |
| `log.c` | Thread-safe server log (terminal + `server.log`) |
| `common.c/.h` | The protocol definition; line-based `send_line` / `recv_line` used by both sides |
| `client.c` | The student client |
| `race_test.c` | Test tool: N clients register for the same event at the same moment |
| `students.txt` | 12 registered students, `S1001` to `S1012` |

## Part A: The server

### TCP communication between client and server

**Server** (`open_listener`): `socket(AF_INET, SOCK_STREAM, 0)` creates a
TCP/IPv4 socket. `SO_REUSEADDR` lets it restart on the same port at once.
`bind()` attaches it to `INADDR_ANY:9090` (every network interface), and
`listen(fd, 16)` makes it a passive socket that queues incoming
connections. The main thread then loops on `accept()`, which returns a
**new socket for each client**. **Client** (`connect_to_server`):
`getaddrinfo()` resolves the host and port, `socket()` + `connect()` do
the TCP three-way handshake.

**A text protocol, one message per line.** TCP delivers a stream of
bytes, not messages: one `recv()` may return half a line or two lines.
`recv_line()` therefore keeps the received bytes in a buffer and returns
exactly one line (up to `\n`; a `\r\n` is accepted too). `send_line()`
loops until `send()` has sent every byte, and uses `MSG_NOSIGNAL` so that
writing to a client that has vanished returns `EPIPE` instead of killing
the server with `SIGPIPE`.

| Client sends | Server answers |
|---|---|
| *(on connect)* | `HELLO University Event Registration Server` |
| `AUTH <student_id>` | `OK AUTH <name>` / `ERR AUTH_FAILED <attempts left>` / `ERR TOO_MANY_ATTEMPTS` (closes) |
| `LIST` | `EVENT <id>\|<name>\|<capacity>\|<registered>` per event, then `END` |
| `REGISTER <event_id>` | `OK REGISTERED <id> <places left>` / `ERR FULL <id>` / `ERR DUPLICATE <id>` / `ERR NO_SUCH_EVENT <id>` |
| `MY` | `MINE <id>\|<name>` per registration, then `END` |
| `QUIT` | `BYE` |
| anything before a successful `AUTH` | `ERR NOT_AUTHENTICATED` |
| *(idle too long)* | `ERR TIMEOUT` (closes) |
| *(server stopped)* | `BYE SERVER_SHUTDOWN` (closes) |
| *(32 clients already connected)* | `ERR SERVER_FULL` (closes) |

Every answer starts with `OK`/`ERR`/a keyword, so the client can always
tell success from failure, and the error codes are machine-readable. The
full specification is in the comment at the top of `common.h`.

### Client connection management and the concurrency approach

**One POSIX thread per client.** After `accept()`, `start_session()`
adds the client to the connected-clients list and starts a **detached**
thread (`session_thread`) that serves that client from connection to
disconnection. The main thread goes straight back to `accept()`. So:

- clients are served **at the same time and independently**: a client
  thinking at the prompt, or a slow one, never blocks the others, because
  it only blocks its own thread in `recv()`;
- the code of a session reads like a simple sequential conversation
  (read a command, answer it);
- with a few dozen clients the cost of a thread each is negligible
  (`MAX_CLIENTS = 32`; client number 33 receives `ERR SERVER_FULL`).

`select()`/`poll()` multiplexing in a single thread would also work. It
uses less memory per client and is better for thousands of connections,
but every session's state must then be kept in a table by hand. Threads
were chosen for clarity, and because the registration logic then really
runs in parallel, which is what the synchronisation must handle.

**The list of connected clients** (`clients.c`) holds each client's
socket, address and student ID once authenticated. It is protected by
`clients_lock`, and the server logs it at every change:

```
[02:55:58.438] Connected clients: 6 [ S1007 S1008 S1009 S1012 S1011 S1010 ]
```

### Student authentication

- `students.txt` lists the registered student IDs and names. It is loaded
  once before any thread starts and is then only read, so the threads
  can read it at the same time without a lock.
- A session starts **unauthenticated**. `AUTH <id>` is checked with
  `student_find()`. Success stores the student in the session and in the
  client list.
- Until then, every command except `AUTH` and `QUIT` gets
  `ERR NOT_AUTHENTICATED`: an unauthenticated client can neither **see**
  the events (`LIST`) nor **register** (`REGISTER`, `MY`). This is checked
  in one place, `handle_command()`, before the commands are dispatched.
- After **3 failed attempts** the server answers `ERR TOO_MANY_ATTEMPTS`
  and closes the connection, so IDs cannot be guessed endlessly on one
  connection.

### Event management and registration

The three events of the brief are in `events.c`. Each `event_t` has an
ID, a name, a capacity, the current count, **the list of the IDs of the
registered students**, and its own mutex:

| ID | Event | Capacity |
|---|---|---|
| 101 | AI Workshop | 5 |
| 102 | Cybersecurity Seminar | 4 |
| 103 | Research Conference | 6 |

`REGISTER <id>` calls `register_student()`, which checks, in this order:
the event exists (`ERR NO_SUCH_EVENT`), the student is not already
registered (`ERR DUPLICATE`), a place is left (`ERR FULL`). Only then is
the student added (`OK REGISTERED <id> <places left>`).

### Shared resource protection and event capacity

`register_student()` is the critical section of the whole system:

```c
EVENT_LOCK(e);                                   /* pthread_mutex_lock(&e->lock) */
count = e->count;                                /* 1. read the state */
if (is_registered(e, student))  result = REG_DUPLICATE;   /* 2. duplicate? */
else if (count >= e->capacity)  result = REG_FULL;        /* 3. full? */
else {
	e->students[count] = student;                    /* 4. take the place */
	e->count = count + 1;
	save_registration(student, e->id);
	result = REG_OK;
}
*places_left = e->capacity - e->count;
EVENT_UNLOCK(e);
```

**Two students, one last place.** Without the lock, two threads could
both read `count == capacity - 1`, both pass the capacity check, and both
take the place: the event would end up over capacity, or one student's
write would overwrite the other's (a *lost update*), and both would be
told "registered". With the mutex, the check and the update form **one
indivisible step**. The second thread blocks in `pthread_mutex_lock`
until the first has finished, then reads `count == capacity` and gets
`ERR FULL`. **Exactly one registration succeeds**, and the capacity
can never be exceeded. The duplicate check is inside the same lock, so
the same student registering twice at the same moment (from two
connections) also succeeds only once.

**One mutex per event**, not one for the whole table: registrations for
*different* events never wait for each other, only registrations for the
same event are serialised. `LIST` reads each count under its event's lock
(`event_snapshot`), so it never sees a half-done update.

Other shared data and its lock:

| Shared data | Protected by | Notes |
|---|---|---|
| each event's count and student list | that event's `lock` | the registration critical section |
| connected-clients list | `clients_lock` | + condition `all_gone` used at shutdown |
| `registrations.csv` (the `FILE`) | `storage_lock` | lock order is always event → storage, so no deadlock |
| the log | `log_lock` | each line is written whole |
| the "stopping" flag | `stopping_lock` | see the Helgrind section |
| student list, event names/capacities | none needed | written once before any thread exists, then read-only |

### Prevention of duplicate registrations

Each event keeps the list of registered student IDs, and `REGISTER`
searches it (inside the lock) before adding the student. The same student
can register for *different* events (`MY` lists them), but not twice for
the same one, even in a new session later (scenario 6) or after a server
restart (the list is restored from storage).

### Handling of unexpected client disconnections

A session ends in one of five ways, and `session_thread()` logs which one:

| How it ends | How the server sees it | Log line |
|---|---|---|
| Client sends `QUIT` | the command | `S1001 sent QUIT: session closed normally` |
| Client killed, network cut, window closed | `recv()` returns 0 (FIN) or −1 (`ECONNRESET`) without a `QUIT` | `S1011 disconnected unexpectedly (connection closed without QUIT)` |
| Client idle for `-t` seconds | `recv()` fails with `EAGAIN` because of `SO_RCVTIMEO` | `S1002 idle for 3 s: disconnected (timeout)` |
| 3 failed logins | the counter | `unauthenticated client disconnected after 3 failed logins` |
| Server shutting down | `recv()` returns 0 after `shutdown(SHUT_RD)` | `S1003: session closed for server shutdown` |

In **every** case the same clean-up runs: the client is removed from the
list and its socket is closed. Nothing else needs undoing: the session
holds no lock while waiting for the client, and a registration is
complete before its answer is sent. The registrations a student made stay
valid after the student disconnects. A crashed client can therefore
never leave an event locked or half-updated, and `SIGPIPE` is avoided
with `MSG_NOSIGNAL`, so a client vanishing while the server writes to it
cannot crash the server.

### Additional improvements

- **Structured protocol** with explicit `OK`/`ERR <CODE>` answers
  (above).
- **Server-side logging** with millisecond timestamps of every
  connection, login, registration, rejection and disconnection, to the
  terminal and `server.log`.
- **Timeout handling:** `SO_RCVTIMEO` disconnects a client idle for
  `-t` seconds (default 120), so abandoned sessions do not hold slots
  forever.
- **Graceful server shutdown:** `SIGINT`/`SIGTERM` are blocked in every
  thread and received by one dedicated thread with `sigwait()`, as
  ordinary code instead of an asynchronous handler. It sets the stopping
  flag and calls `shutdown()` on the listening socket, which makes the
  blocked `accept()` return. `main` then calls `shutdown(SHUT_RD)` on
  every client socket. Each session's `recv()` returns 0, and the session
  sends `BYE SERVER_SHUTDOWN` and closes **itself**, so only the session
  thread ever writes to its socket. `main` waits on the `all_gone`
  condition until the list is empty, then prints the final registrations
  and destroys the mutexes.
- **Persistent registration storage:** every successful registration is
  appended to `registrations.csv` (`student,event,unix_time`) inside the
  critical section. At start-up the file is read back, so registrations
  survive a restart (scenario 10).

## Part B: The client

`client.c` connects, prints the server's greeting, asks for the student
ID, and shows the result of authentication. After success it shows the
events, then a menu: **[1]** view events, **[2]** register for an event,
**[3]** my registrations, **[4]** exit. Every server answer is turned into
a clear message:

| Server answer | Client shows |
|---|---|
| `ERR AUTH_FAILED 2` | `Authentication failed: 'X9999' is not a registered student ID. 2 attempt(s) left.` |
| `ERR TOO_MANY_ATTEMPTS` | `Authentication failed: too many attempts. The server closed the connection.` |
| `OK REGISTERED 101 4` | `Registration successful: you are registered for event 101. Places left: 4.` |
| `ERR FULL 102` | `Registration failed: event 102 is full.` |
| `ERR DUPLICATE 101` | `Registration failed: you are already registered for event 101.` |
| `ERR NO_SUCH_EVENT 999` | `Registration failed: event 999 does not exist.` |
| `ERR TIMEOUT` | `Session timed out: you were idle for too long.` |
| `BYE SERVER_SHUTDOWN` | `The server is shutting down. Please try again later.` |
| connection closed | `Connection lost: the server closed the connection.` |

The event ID typed by the student is checked locally (it must be a
number) before anything is sent.

**Waiting on the keyboard and the server at the same time.** At every
prompt the client uses `poll()` on both standard input and the socket.
If the server ends the session while the student is thinking (timeout,
shutdown), the message appears **immediately**, not at the next key
press. Standard input is unbuffered (`setvbuf(stdin, NULL, _IONBF, 0)`) so
that no typed line can hide in a stdio buffer where `poll()` cannot see
it.

**Graceful exit:** choosing [4] (or end of input) sends `QUIT`, waits for
`BYE`, closes the socket and prints:

```
Registration session closed. Goodbye, S1001.
```

## Part C/D: Testing and demonstration

All files referenced are in `results/`. The client output files show
exactly what each student saw.

### 1, 3, 4. Successful authentication, the events, a successful registration

`results/01_auth_list_register.txt`:

```
Connected to the University Event Registration Server.
Enter your student ID: Authentication successful. Welcome, Amina Uwase (S1001).

Available events:
  ID   Event                    Capacity  Registered  Places left
  101  AI Workshop                     5           0            5
  102  Cybersecurity Seminar           4           0            4
  103  Research Conference             6           0            6

[1] View events  [2] Register for an event  [3] My registrations  [4] Exit
Choice: Event ID to register for: Registration successful: you are registered for event 101. Places left: 4.

[1] View events  [2] Register for an event  [3] My registrations  [4] Exit
Choice:   Your events: 101  AI Workshop

[1] View events  [2] Register for an event  [3] My registrations  [4] Exit
Choice: Registration session closed. Goodbye, S1001.
```

### 2. Unsuccessful authentication

`results/02_auth_failure.txt`. A wrong ID followed by a correct one, then
three wrong IDs:

```
Enter your student ID: Authentication failed: 'X9999' is not a registered student ID. 2 attempt(s) left.
Enter your student ID: Authentication successful. Welcome, Brian Otieno (S1002).
...
Enter your student ID: Authentication failed: 'BAD1' is not a registered student ID. 2 attempt(s) left.
Enter your student ID: Authentication failed: 'BAD2' is not a registered student ID. 1 attempt(s) left.
Enter your student ID: Authentication failed: too many attempts. The server closed the connection.
```

Server log:

```
[02:55:58.061] AUTH FAILED: unknown student ID 'BAD1' (attempt 1 of 3)
[02:55:58.061] AUTH FAILED: unknown student ID 'BAD2' (attempt 2 of 3)
[02:55:58.062] AUTH FAILED: unknown student ID 'BAD3' (attempt 3 of 3)
[02:55:58.062] unauthenticated client disconnected after 3 failed logins
```

### 5. Registering for a full event

`results/05_event_full.txt`. S1002 to S1005 fill event 102 (capacity 4),
then S1006 tries:

```
  102  Cybersecurity Seminar           4           4         FULL
Choice: Event ID to register for: Registration failed: event 102 is full.
```

### 6. The same student registering twice

`results/06_duplicate.txt`. S1001 logs in again (a new session) and
tries 101 again:

```
Choice: Event ID to register for: Registration failed: you are already registered for event 101.
Choice:   Your events: 101  AI Workshop
```

### 7. Six simultaneous client connections

`results/07_simultaneous_clients.txt`: six clients (S1007 to S1012) are
started together and each stays connected for 3 seconds. The server
serves them all at once:

```
--- server log while the six sessions are open:
[02:55:58.438] Connected clients: 6 [ S1007 S1008 S1009 S1012 S1011 S1010 ]
```

All six sessions complete (6 × `Registration session closed. Goodbye, ...`).

### 8. Simultaneous registrations never exceed the capacity

`race_test` opens one TCP connection per student, authenticates them all,
and makes them wait at a `pthread_barrier`. When the last one arrives,
all are released together and send `REGISTER` at the same moment.

**Two students, the last place** (`results/08_last_place_race.txt`;
event 101 already had 4/5):

```
2 students sent REGISTER 101 at the same moment:
  S1005  -> ERR FULL 101
  S1006  -> OK REGISTERED 101 0
Successful registrations: 1
Server now reports  EVENT 101|AI Workshop|5|5  (id|name|capacity|registered)
```

**Ten students, six places:**

```
10 students sent REGISTER 103 at the same moment:
  S1001  -> ERR FULL 103
  S1002  -> OK REGISTERED 103 5
  ...
Successful registrations: 6
Server now reports  EVENT 103|Research Conference|6|6
```

**Repeated** (`results/race_repeat.txt`): the last-place race was run 20
times, each time on a freshly started server:

```
run 1: registered for 101 = 5/5, winners of the last place = 1
...
run 20: registered for 101 = 5/5, winners of the last place = 1
runs with exactly one winner: 20 / 20
```

**Proof that the lock is what makes this work.** A real race window is
only a few microseconds wide, so a lucky run could pass even without a
lock. To prove the mutex is what guarantees the result, the server was
started with `-d 200`, which adds a 200 ms delay between the checks and
the update (like a slow database). The same 10-student test was then run
against the normal server and against `server_unsafe`, the same code
compiled with `-DUNSAFE_NO_LOCK`, which removes the event mutex:

| | `server -d 200` (with the mutex) | `server_unsafe -d 200` (no mutex) |
|---|---|---|
| Students told "registered" | **6** | **10** |
| Count stored for event 103 (capacity 6) | **6/6** | **1/6** |
| Result | correct | 10 students believe they have a place; 9 registrations were lost because every thread read `count = 0` and wrote slot 0 |

(`results/race_server.txt`, `results/race_server_unsafe.txt`.) Without the
lock, the check-then-act sequence breaks as described above. With it,
the result is correct even when the critical section is slow.

**Helgrind** (Valgrind's data-race detector) on the server while 10
clients register at the same moment (`results/helgrind.txt`):

```
==771== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 782 from 120)
```

During development Helgrind found one real race: a `volatile
sig_atomic_t` stop flag written by the signal thread and read by the
other threads. `sig_atomic_t` is only safe between a signal handler and
the code it interrupts, not between threads, so the flag is now behind
its own mutex. It also reported a false alarm inside glibc's time-zone
code (`localtime_r` uses an internal lock Helgrind cannot see), which was
removed by reading the time zone once at start-up and using `gmtime_r`
in the threads.

### 9. Graceful handling of a client disconnection

`results/09_unexpected_disconnect.txt`: S1011 logs in, then its client
process is killed with `kill -9`. It cannot send `QUIT`, but the kernel
closes its socket:

```
[client process 151 killed with SIGKILL]
--- server log:
[02:56:02.632] S1011 disconnected unexpectedly (connection closed without QUIT)
[02:56:02.633] Connected clients: 0 [ ]
```

The server frees the slot and carries on: the next client (S1012) is
served normally in the same file.

### 10. Timeout, server shutdown and restart (extras)

`results/10_timeout_shutdown_restart.txt` and `results/server_end.txt`.
The server is restarted with `-t 3`:

```
[02:56:13.858] Server listening on port 9090 (idle timeout 3 s, 15 registration(s) restored from registrations.csv)
[02:56:13.858] 101  AI Workshop                   5          5  S1001 S1002 S1003 S1004 S1005
```

- **Persistence:** all 15 registrations made before the restart are
  back (5 + 4 + 6: every event is full), and `MY` for S1001 still lists
  101 AI Workshop.
- **Idle timeout:** S1002 does nothing for 3 s:
  `Session timed out: you were idle for too long.` (server:
  `S1002 idle for 3 s: disconnected (timeout)`).
- **Ctrl-C on the server** while S1003 is connected: the client
  immediately shows `The server is shutting down. Please try again later.`
  The server logs `Signal 2 received: shutting down`, closes the session,
  waits for all sessions, prints the final table and stops.

## Summary

| Requirement | Where |
|---|---|
| TCP socket, bind, listen, accept | `server.c: open_listener, main` |
| ≥ 5 simultaneous clients, handled independently | thread per client (`start_session`, `session_thread`); scenario 7 |
| List of connected clients | `clients.c`; logged at every change |
| Authentication, rejection, no access before login | `session.c: do_auth, handle_command`; scenario 2 |
| ≥ 3 events with ID, name, capacity, count | `events.c` |
| List, select, register, duplicate and capacity checks, replies | `session.c`, `events.c: register_student`; scenarios 1, 5, 6 |
| No over-registration under concurrency | per-event mutex; scenario 8, 20/20 repeated races, unsafe-build comparison, Helgrind |
| Unexpected disconnections | `session_thread` end cases; scenario 9 |
| Client: connect, ID, results, events, register, goodbye | `client.c`; all client output files |
