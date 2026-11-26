# Project 2: Assembly-Based Sensor Data Validation and Analysis

`sensor.asm` is an x86-64 assembly program that reads
`sensor_readings.txt`, checks each line, and prints statistics for the
valid readings (whole numbers from 0 to 100).

## Assembler and environment

- Assembler: NASM 2.16.01 (ELF64, Intel syntax)
- Linker: GNU ld 2.42
- Platform: Linux x86-64 (Ubuntu 24.04.5 in Docker on an x86-64 VM)
- No C library: the program uses Linux system calls directly (`open`,
  `read`, `close`, `write`, `exit`).

## Build and run

```sh
nasm -f elf64 -g -F dwarf sensor.asm -o sensor.o
ld -o sensor sensor.o
./sensor                     # reads sensor_readings.txt
./sensor tests/crlf.txt      # or another file
```

`./run.sh` builds the program, runs all the test files below and saves
the output in `results/`.

## Files

| File | Content |
|---|---|
| `sensor.asm` | The program |
| `sensor_readings.txt` | Main test input |
| `tests/example.txt` | The example from the brief |
| `tests/crlf.txt` | Same as the main input, with Windows (CRLF) line endings |
| `tests/empty.txt` | Empty file |
| `tests/no_valid.txt` | Only invalid lines |
| `tests/no_newline.txt` | Last line has no newline |
| `tests/edge_cases.txt` | Unusual lines |
| `run.sh` | Builds and runs everything |
| `results/` | Saved output |

## Execution evidence

Main input file (`cat -A` shows line ends as `$`):

```
25$
30$
invalid$
18$
42$
-5$
$
100$
0$
101$
  57  $
12.5$
7a$
+64$
```

```
$ ./sensor
Total records: 14
Valid measurements: 8
Invalid measurements: 6
Sum of valid measurements: 336
Minimum measurement: 0
Maximum measurement: 100
```

- Valid (8): `25`, `30`, `18`, `42`, `100`, `0`, `  57  ` (spaces around
  the number are allowed) and `+64`. Sum = 336.
- Invalid (6): `invalid`, `-5`, the empty line, `101`, `12.5` and `7a`.

The CRLF version gives the same result:

```
$ ./sensor tests/crlf.txt
Total records: 14
Valid measurements: 8
Invalid measurements: 6
Sum of valid measurements: 336
Minimum measurement: 0
Maximum measurement: 100
```

Empty file and a file with no valid readings. There is no minimum or
maximum, so the program prints `N/A`:

```
$ ./sensor tests/empty.txt               $ ./sensor tests/no_valid.txt
Total records: 0                         Total records: 5
Valid measurements: 0                    Valid measurements: 0
Invalid measurements: 0                  Invalid measurements: 5
Sum of valid measurements: 0             Sum of valid measurements: 0
Minimum measurement: N/A (no valid ...)  Minimum measurement: N/A (no valid ...)
Maximum measurement: N/A (no valid ...)  Maximum measurement: N/A (no valid ...)
```

Edge cases (`tests/edge_cases.txt`):

| Line | Result | Reason |
|---|---|---|
| `2\r5` | invalid | `\r` in the middle of the line |
| `1 0` | invalid | space inside the number |
| `--5` | invalid | two signs |
| `-0` | valid (0) | equal to 0 |
| 26 nines | invalid | out of range (no overflow) |
| `+` | invalid | no digit |
| `   ` | invalid | blank line |
| `\t42\t` | valid (42) | tabs around the number are allowed |
| `50\r\r` | invalid | two `\r` |

```
$ ./sensor tests/edge_cases.txt
Total records: 9
Valid measurements: 2
Invalid measurements: 7
Sum of valid measurements: 42
Minimum measurement: 0
Maximum measurement: 42
```

A last line with no newline still counts:

```
$ ./sensor tests/no_newline.txt          (file: "10\n20")
Total records: 2
Valid measurements: 2
...
Maximum measurement: 20
```

File errors print a message to stderr and exit with status 1:

```
$ ./sensor tests/does_not_exist.txt
Error: cannot open tests/does_not_exist.txt (errno 2)
exit status: 1
$ ./sensor tests
Error: cannot read tests (errno 21)
exit status: 1
```

Large file (`results/verify.txt`): 20,000 generated lines (77 KB, read
in 4096-byte chunks) give the same result as the same rules written in
`awk`:

```
Total records: 20000
Valid measurements: 13318
Invalid measurements: 6682
Sum of valid measurements: 665922
Minimum measurement: 0
Maximum measurement: 100
RESULT: identical
```

### Note on the brief's example

For the example in the brief (`25, 30, invalid, 18, 42, -5`):

```
$ ./sensor tests/example.txt
Total records: 6
Valid measurements: 4
Invalid measurements: 2
Sum of valid measurements: 115
Minimum measurement: 18
Maximum measurement: 42
```

The counts match the brief. The brief shows a sum of 70 and a maximum of
30, but the valid values are 25, 30, 18 and 42, so the sum is 115, the
minimum is 18 and the maximum is 42.

## How the program works

### 1. File handling

- `open(filename, O_RDONLY)` (syscall 2). A negative result means an
  error.
- `read(fd, buffer, 4096)` (syscall 0) in a loop. `> 0` is the number of
  bytes read, `0` is end of file, `< 0` is an error.
- `close(fd)` (syscall 3) at the end.
- `exit(0)` or `exit(1)` (syscall 60).

`results/strace.txt` shows the system calls:

```
open("sensor_readings.txt", O_RDONLY)   = 3
read(3, "25\n30\ninvalid\n18\n42\n-5\n\n100\n0\n10"..., 4096) = 53
read(3, "", 4096)                       = 0
close(3)                                = 0
write(1, "Total records: ", 15)         = 15
write(1, "14", 2)                       = 2
...
exit(0)                                 = ?
```

### 2. Going through memory and finding records

`rbx` points to the next character in the buffer and `rbp` points to the
end of the data read. Each character is loaded with
`movzx eax, byte [rbx]`, then `rbx` moves forward. When `rbx` reaches
`rbp`, the next chunk is read.

The state of the current line is kept in registers, so a line split
across two chunks still works:

| Register | Use |
|---|---|
| `r12` | the number so far |
| `r13` | state: before the number, in the number, after the number |
| `r14` | flags: bad character, minus sign, digit seen, previous char was `\r` |
| `r15` | characters seen on the line |

A `\n` ends a record. A `\r` followed by `\n` is treated as a normal line
end. An empty line has no digit, so it is invalid. At end of file a last
line without `\n` is still counted.

### 3. Converting and validating numbers

Digit check: `sub al, '0'` then `cmp al, 9` / `ja .bad_char`. Characters
below `'0'` wrap around to large values, so one unsigned jump catches
both sides.

Text to number: `r12 = r12 * 10 + digit` (`imul r12, r12, 10` then
`add r12, rax`). For "42": 0*10+4 = 4, then 4*10+2 = 42. Once the value
passes 1000 it stops growing, so very long numbers cannot overflow.

A record is invalid if:

1. it has a bad character (letter, `.`, second sign, space inside the
   number, stray `\r`),
2. it has no digit,
3. the value is above 100,
4. it is negative (except `-0`).

### 4. Loops, branches, arithmetic, registers and memory

- Loops: `read_chunk` reads the file chunk by chunk, `next_char` goes
  through each character. `print_str` and `print_num` also loop.
- Branches: `je`/`jne` for each kind of character, `ja`/`jae`/`jbe` for
  the digit test, range check and min/max, `js` for failed system calls.
- Arithmetic: `imul` and `add` to build the number, `add [sum], r12` and
  `inc` for the totals, `div` by 10 to print numbers.
- Registers and memory: the per-character work uses registers. The
  totals (`total`, `valid`, `invalid`, `sum`, `min`, `max`) are 64-bit
  variables in `.bss`.

### 5. Statistics and output

```
total   += 1                      every record
valid   += 1, sum += value        valid record
invalid += 1                      invalid record
first valid value: min = max = value
after that:        update min and max if needed
```

`print_num` turns a number into text by dividing by 10 again and again.
The remainder is the next digit from the right. For 70: 70/10 = 7 rem 0,
7/10 = 0 rem 7, giving "70". If there are no valid readings, min and max
print `N/A`.

### 6. Comments

`sensor.asm` has comments on every block: the system calls, the register
use, file handling, parsing, validation, loops and statistics.
