# Linux Programming: Summative Project

## Demo
[![Video Title](https://img.youtube.com/vi/gOMSi0kAT0M/0.jpg)](https://www.youtube.com/watch?v=gOMSi0kAT0M)


Five projects: ELF analysis, x86-64 assembly, a Python C extension,
POSIX threads and TCP sockets. Each folder has the source code, a script
that builds and runs it, the saved output, and a report.

| Folder | Project | Run | Report |
|---|---|---|---|
| `question1/` | Reverse engineering an ELF executable | `./analyse.sh` | `report.md` |
| `question2/` | Sensor data validation in assembly | `./run.sh` | `README.md` |
| `question3/` | Python C extension `sensor_processor` | `./run.sh` | `report.md` |
| `question4/` | Multithreaded library reservation system | `./run.sh` | `report.md` |
| `question5/` | TCP event registration system | `./demo.sh` | `report.md` |

## Running

Everything runs on Linux. Run each script from inside its folder:

```sh
cd question1 && ./analyse.sh     # x86-64, needs gcc, binutils, strace, gdb
cd question2 && ./run.sh         # x86-64, needs nasm and ld
cd question3 && ./run.sh         # needs python3-dev and setuptools
cd question4 && ./run.sh         # about 2.5 min
cd question5 && ./demo.sh        # about 1.5 min
```

The C programs build with `-Wall -Wextra -Werror -pedantic -std=gnu89`
(plus `-pthread` for questions 4 and 5). Question 1 uses the commands
given in the brief.

## Test environment

- Questions 1 and 2: Ubuntu 24.04.5 in Docker on an x86-64 VM. GCC
  13.3.0, binutils 2.42, NASM 2.16.01, strace 6.8, GDB 15.1.
- Questions 3, 4 and 5: Ubuntu 24.04 in Docker on AArch64, 2 CPUs. GCC
  13.3.0, Python 3.12.3, Valgrind 3.22.

Times and addresses will be different on another machine.
