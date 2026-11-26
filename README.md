# Linux Programming: Summative Project

Five projects on ELF executables, x86-64 assembly, Python C extensions,
POSIX threads and TCP sockets. Each folder has the source, a script that
builds the program and produces the evidence, the saved evidence, and a
report.

| Folder | Project | Main files | Run | Evidence | Report |
|---|---|---|---|---|---|
| `question1/` | Investigating and reverse engineering an ELF executable | `program.c`, `program` (stripped), `program_debug`, `gdb_commands.gdb` | `./analyse.sh` | `outputs/` (readelf, objdump, strace, gdb) | `report.md` |
| `question2/` | Assembly-based sensor data validation | `sensor.asm`, `sensor_readings.txt`, `tests/` | `./run.sh` | `results/` | `README.md` |
| `question3/` | Python C extension `sensor_processor` | `src/*.c`, `setup.py`, `test_sensor_processor.py` | `./run.sh` | `results/` | `report.md` |
| `question4/` | Multithreaded library book reservation system | `*.c`, `main.h`, `Makefile` | `./run.sh` | `results/` | `report.md` |
| `question5/` | Concurrent TCP event registration system | `server.c` …, `client.c`, `race_test.c`, `Makefile` | `./demo.sh` | `results/` | `report.md` |

## Building and running

Everything needs GNU/Linux. Run each script from inside its folder:

```sh
cd question1 && ./analyse.sh     # x86-64; needs gcc, binutils, strace, gdb (ptrace allowed)
cd question2 && ./run.sh         # x86-64; needs nasm, ld (and strace)
cd question3 && ./run.sh         # needs python3-dev and setuptools
cd question4 && ./run.sh         # about 2.5 min: normal run, helgrind, memcheck
cd question5 && ./demo.sh        # about 1.5 min: every test scenario
```

The C programs build with `-Wall -Wextra -Werror -pedantic -std=gnu89`
(plus `-pthread` for questions 4 and 5). Question 1 uses exactly the
commands of the brief: `gcc -Wall -O0 -fno-inline` and `strip`, and `-g`
for the debug build.

## Test environment

- **Questions 1 and 2** need a real x86-64 machine: the brief asks for
  x86 assembly, and strace and gdb do not work under user-mode emulation.
  They ran in Ubuntu 24.04.5 in Docker on an x86-64 VM (Colima/QEMU):
  GCC 13.3.0, binutils 2.42, NASM 2.16.01, strace 6.8, GDB 15.1.
- **Questions 3, 4 and 5** ran in Ubuntu 24.04 in Docker on AArch64,
  2 CPUs: GCC 13.3.0, Python 3.12.3, Valgrind 3.22.

Times and addresses will differ on another machine.

## Notes

- **Question 2:** the brief's sample output for its example input
  (sum 70, maximum 30) does not match its own data. The valid values 25,
  30, 18 and 42 give sum **115**, minimum 18 and maximum **42**. The counts
  6/4/2 are as in the brief. See `question2/README.md`.
- **Question 5:** `server_unsafe` is the same server compiled without the
  event mutex. It exists only to show the race that the mutex prevents
  (`results/race_server_unsafe.txt`).
