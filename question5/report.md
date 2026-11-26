# Project 5: Concurrent TCP-Based University Event Registration System

Build: `make` (`gcc -Wall -Wextra -Werror -pedantic -std=gnu89 -pthread`).
This builds `server`, `client`, `race_test` and `server_unsafe`.

Environment: Ubuntu 24.04 (Docker), AArch64, 2 CPUs, GCC 13.3,
Valgrind 3.22. `./demo.sh` runs all the test scenarios and saves the
output in `results/`.

```sh
./server [-p port] [-t idle_timeout_s]      # default port 9090, timeout 120 s
./client [host] [port]                      # default 127.0.0.1 9090
```

| File | Content |
|---|---|
| `server.c` | Socket setup, `accept` loop, one thread per client, shutdown |
| `session.c` | One client session: authentication and commands |
| `events.c` | Events, registration, saving to file |
| `clients.c` | List of connected clients |
| `students.c` | Loads `students.txt` |
| `log.c` | Server log (terminal and `server.log`) |
| `common.c/.h` | Protocol, `send_line` / `recv_line` |
| `client.c` | Student client |
| `race_test.c` | Test: many clients register at the same moment |
| `students.txt` | 12 students, `S1001` to `S1012` |

## Part A: The server

### TCP communication

Server: `socket(AF_INET, SOCK_STREAM, 0)`, `bind()` to port 9090,
`listen()`, then a loop on `accept()`, which gives a new socket for each
client. Client: `getaddrinfo()`, `socket()`, `connect()`.

Messages are text lines. `recv_line()` reads until `\n`, and
`send_line()` keeps calling `send()` until all bytes are sent.

| Client sends | Server answers |
|---|---|
| (on connect) | `HELLO University Event Registration Server` |
| `AUTH <student_id>` | `OK AUTH <name>` / `ERR AUTH_FAILED <attempts left>` / `ERR TOO_MANY_ATTEMPTS` |
| `LIST` | one `EVENT <id>\|<name>\|<capacity>\|<registered>` per event, then `END` |
| `REGISTER <event_id>` | `OK REGISTERED <id> <places left>` / `ERR FULL <id>` / `ERR DUPLICATE <id>` / `ERR NO_SUCH_EVENT <id>` |
| `MY` | one `MINE <id>\|<name>` per registration, then `END` |
| `QUIT` | `BYE` |
| anything before `AUTH` | `ERR NOT_AUTHENTICATED` |
| (idle too long) | `ERR TIMEOUT` |
| (server stopping) | `BYE SERVER_SHUTDOWN` |
| (32 clients connected) | `ERR SERVER_FULL` |

### Handling many clients

The server creates one thread per client. After `accept()`, the client
is added to the connected list and a new thread handles it, while the
main thread goes back to `accept()`. Each client only blocks its own
thread, so clients are served at the same time. Up to 32 clients are
allowed.

The connected clients list (`clients.c`) is protected by `clients_lock`
and logged whenever it changes:

```
[02:55:58.438] Connected clients: 6 [ S1007 S1008 S1009 S1012 S1011 S1010 ]
```

### Authentication

- `students.txt` is loaded once at start-up.
- `AUTH <id>` is checked against that list.
- Before a successful `AUTH`, every command except `AUTH` and `QUIT`
  gets `ERR NOT_AUTHENTICATED`, so the client cannot see or register for
  events.
- After 3 failed attempts the server closes the connection.

### Events and registration

| ID | Event | Capacity |
|---|---|---|
| 101 | AI Workshop | 5 |
| 102 | Cybersecurity Seminar | 4 |
| 103 | Research Conference | 6 |

Each event has an ID, name, capacity, count, the list of registered
students and its own mutex. `REGISTER <id>` checks that the event exists,
that the student is not already registered and that there is a free
place, then adds the student.

### Protecting shared data

```c
EVENT_LOCK(e);
count = e->count;
if (is_registered((int)(e - events), student))
	result = REG_DUPLICATE;
else if (count >= e->capacity)
	result = REG_FULL;
else
{
	snprintf(e->students[count], ID_LEN, "%s", student);
	e->count = count + 1;
	save_registration(student, e->id);
	result = REG_OK;
}
*places_left = e->capacity - e->count;
EVENT_UNLOCK(e);
```

Without the lock, two students could both see one free place and both
register, going over capacity. With the lock, the check and the update
happen together. The second student waits, then sees the event is full.

Each event has its own mutex, so registrations for different events do
not block each other.

| Shared data | Lock |
|---|---|
| event count and student list | the event's `lock` |
| connected clients list | `clients_lock` |
| `registrations.csv` | `storage_lock` |
| server log | `log_lock` |
| stopping flag | `stopping_lock` |

### Duplicate registrations

Each event keeps the list of registered students. `REGISTER` checks this
list under the lock before adding a student, so the same student cannot
register twice for the same event.

### Unexpected disconnections

| How the session ends | How the server sees it |
|---|---|
| Client sends `QUIT` | the command |
| Client killed or connection lost | `recv()` returns 0 or -1 |
| Client idle too long | `recv()` times out (`SO_RCVTIMEO`) |
| 3 failed logins | attempt counter |
| Server shutting down | `recv()` returns 0 after `shutdown()` |

In every case the client is removed from the list and its socket is
closed. The session holds no lock while waiting for the client, so a
crashed client cannot leave an event locked. `send()` uses
`MSG_NOSIGNAL` so writing to a closed client does not crash the server.

### Extra features

- Clear `OK` / `ERR <CODE>` protocol.
- Server log with timestamps, to the terminal and `server.log`.
- Idle timeout (`-t`, default 120 s).
- Clean shutdown on Ctrl-C: clients get `BYE SERVER_SHUTDOWN`, the
  server waits for all sessions to end, then prints the final table.
- Registrations are saved to `registrations.csv` and loaded again when
  the server restarts.

## Part B: The client

`client.c` connects, asks for the student ID and shows whether login
worked. Then it shows the events and a menu: [1] view events, [2]
register, [3] my registrations, [4] exit.

| Server answer | Client shows |
|---|---|
| `ERR AUTH_FAILED 2` | `Authentication failed: 'X9999' is not a registered student ID. 2 attempt(s) left.` |
| `OK REGISTERED 101 4` | `Registration successful: you are registered for event 101. Places left: 4.` |
| `ERR FULL 102` | `Registration failed: event 102 is full.` |
| `ERR DUPLICATE 101` | `Registration failed: you are already registered for event 101.` |
| `ERR NO_SUCH_EVENT 999` | `Registration failed: event 999 does not exist.` |
| `ERR TIMEOUT` | `Session timed out: you were idle for too long.` |
| `BYE SERVER_SHUTDOWN` | `The server is shutting down. Please try again later.` |

The client uses `poll()` on both the keyboard and the socket, so a
message from the server (timeout, shutdown) shows up right away.

Choosing [4] sends `QUIT` and prints:

```
Registration session closed. Goodbye, S1001.
```

## Part C/D: Testing

All output files are in `results/`.

### 1. Login, view events, register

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

### 2. Failed login

`results/02_auth_failure.txt`:

```
Enter your student ID: Authentication failed: 'X9999' is not a registered student ID. 2 attempt(s) left.
Enter your student ID: Authentication successful. Welcome, Brian Otieno (S1002).
...
Enter your student ID: Authentication failed: 'BAD1' is not a registered student ID. 2 attempt(s) left.
Enter your student ID: Authentication failed: 'BAD2' is not a registered student ID. 1 attempt(s) left.
Enter your student ID: Authentication failed: too many attempts. The server closed the connection.
```

### 3. Full event

`results/05_event_full.txt`. Event 102 is full, then S1006 tries:

```
  102  Cybersecurity Seminar           4           4         FULL
Choice: Event ID to register for: Registration failed: event 102 is full.
```

### 4. Duplicate registration

`results/06_duplicate.txt`. S1001 logs in again and tries 101 again:

```
Choice: Event ID to register for: Registration failed: you are already registered for event 101.
```

### 5. Six clients at the same time

`results/07_simultaneous_clients.txt`:

```
[02:55:58.438] Connected clients: 6 [ S1007 S1008 S1009 S1012 S1011 S1010 ]
```

All six sessions finish normally.

### 6. Simultaneous registrations

`race_test` connects several students, logs them in, and sends
`REGISTER` from all of them at the same moment.

Two students, one place left (`results/08_last_place_race.txt`):

```
2 students sent REGISTER 101 at the same moment:
  S1005  -> ERR FULL 101
  S1006  -> OK REGISTERED 101 0
Successful registrations: 1
Server now reports  EVENT 101|AI Workshop|5|5
```

Ten students, six places:

```
10 students sent REGISTER 103 at the same moment:
  S1001  -> ERR FULL 103
  S1002  -> OK REGISTERED 103 5
  ...
Successful registrations: 6
Server now reports  EVENT 103|Research Conference|6|6
```

Run 20 times (`results/race_repeat.txt`):

```
runs with exactly one winner: 20 / 20
```

To show the lock matters, the same 10-student test was run with a
200 ms delay inside the registration (`-d 200`), once with the normal
server and once with `server_unsafe` (built without the event mutex):

| | `server` (with mutex) | `server_unsafe` (no mutex) |
|---|---|---|
| Students told "registered" | 6 | 10 |
| Count stored for event 103 | 6/6 | 1/6 |

(`results/race_server.txt`, `results/race_server_unsafe.txt`)

Helgrind on the server while 10 clients register (`results/helgrind.txt`):

```
==771== ERROR SUMMARY: 0 errors from 0 contexts (suppressed: 782 from 120)
```

### 7. Client killed

`results/09_unexpected_disconnect.txt`. S1011's client is killed with
`kill -9`:

```
[client process 151 killed with SIGKILL]
--- server log:
[02:56:02.632] S1011 disconnected unexpectedly (connection closed without QUIT)
[02:56:02.633] Connected clients: 0 [ ]
```

The server keeps running and serves the next client normally.

### 8. Timeout, shutdown and restart

`results/10_timeout_shutdown_restart.txt`. The server is restarted with
`-t 3`:

```
[02:56:13.858] Server listening on port 9090 (idle timeout 3 s, 15 registration(s) restored from registrations.csv)
```

- All 15 registrations are loaded back from the file.
- A client idle for 3 s gets `Session timed out: you were idle for too long.`
- Ctrl-C on the server: the connected client shows
  `The server is shutting down. Please try again later.` and the server
  stops cleanly.

## Summary

| Requirement | Where |
|---|---|
| TCP socket, bind, listen, accept | `server.c` |
| 5+ clients at the same time | one thread per client; test 5 |
| Connected clients list | `clients.c` |
| Authentication | `session.c`; test 2 |
| 3+ events | `events.c` |
| Register, duplicate and capacity checks | `events.c: register_student`; tests 1, 3, 4 |
| No over-registration | per-event mutex; test 6 |
| Unexpected disconnections | `session.c`; test 7 |
| Client | `client.c` |
