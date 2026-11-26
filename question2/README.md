# Project 2: Assembly-Based Sensor Data Validation and Analysis

`sensor.asm` is an x86-64 assembly program that reads
`sensor_readings.txt`, checks every line, and prints the statistics of
the valid measurements (integers from 0 to 100).

## Assembler and environment

- **Assembler:** NASM 2.16.01, ELF64 output, Intel syntax.
- **Linker:** GNU ld 2.42.
- **Platform:** GNU/Linux on **x86-64** (Ubuntu 24.04.5 in Docker on an
  x86-64 VM).
- **No C library.** The program calls the Linux kernel directly with
  `syscall` (`open`, `read`, `close`, `write`, `exit`), so it is a
  small static executable with its own `_start`.

## Build and run

```sh
nasm -f elf64 -g -F dwarf sensor.asm -o sensor.o   # assemble (with debug info)
ld -o sensor sensor.o                              # link
./sensor                                           # reads sensor_readings.txt
./sensor tests/crlf.txt                            # optional: another file
```

`./run.sh` does the build, runs every test file below, checks a large
generated file against `awk`, and saves the terminal output in
`results/`.

## Files

| File | Content |
|---|---|
| `sensor.asm` | The program (fully commented) |
| `sensor_readings.txt` | Main test input: valid, invalid, empty, out-of-range, signed and padded records |
| `tests/example.txt` | The example from the brief |
| `tests/crlf.txt` | `sensor_readings.txt` with Windows (CRLF) line endings |
| `tests/empty.txt` | An empty file (0 bytes) |
| `tests/no_valid.txt` | Only invalid records |
| `tests/no_newline.txt` | Last line without a final newline |
| `tests/edge_cases.txt` | Tricky records (see below) |
| `run.sh` | Builds and produces all the evidence |
| `results/` | Saved output of every run, the large-file check, and an `strace` |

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
  a number are allowed) and `+64`. 25 + 30 + 18 + 42 + 100 + 0 + 57 + 64
  = 336.
- Invalid (6): `invalid` (not a number), `-5` (below 0), the **empty
  line**, `101` (above 100), `12.5` (not an integer) and `7a`.
- The boundary values 0 and 100 are accepted; 101 and -5 are not.

The same data with **CRLF** line endings gives exactly the same result:

```
$ ./sensor tests/crlf.txt
Total records: 14
Valid measurements: 8
Invalid measurements: 6
Sum of valid measurements: 336
Minimum measurement: 0
Maximum measurement: 100
```

**Empty file** and **no valid measurement**: min and max do not exist,
so the program prints `N/A` instead of a made-up value.

```
$ ./sensor tests/empty.txt               $ ./sensor tests/no_valid.txt
Total records: 0                         Total records: 5
Valid measurements: 0                    Valid measurements: 0
Invalid measurements: 0                  Invalid measurements: 5
Sum of valid measurements: 0             Sum of valid measurements: 0
Minimum measurement: N/A (no valid ...)  Minimum measurement: N/A (no valid ...)
Maximum measurement: N/A (no valid ...)  Maximum measurement: N/A (no valid ...)
```

`no_valid.txt` is `abc`, `-1`, an empty line, `250` and a line holding
only `\r` (an empty CRLF line).

**Edge cases** (`tests/edge_cases.txt`, 9 records):

| Record | Result | Why |
|---|---|---|
| `2\r5` | invalid | a CR is only a line ending when a LF follows it |
| `1 0` | invalid | a space inside the number |
| `--5` | invalid | two signs |
| `-0` | **valid (0)** | minus zero is 0, which is in range |
| `999...9` (26 digits) | invalid | out of range; the value stops growing at 1000, so there is no 64-bit overflow |
| `+` | invalid | a sign with no digit |
| `   ` | invalid | blank line |
| `\t42\t` | **valid (42)** | tabs around the number are allowed |
| `50\r\r` | invalid | two CRs |

```
$ ./sensor tests/edge_cases.txt
Total records: 9
Valid measurements: 2
Invalid measurements: 7
Sum of valid measurements: 42
Minimum measurement: 0
Maximum measurement: 42
```

**Last line without a newline** is still a record:

```
$ ./sensor tests/no_newline.txt          (file: "10\n20")
Total records: 2
Valid measurements: 2
...
Maximum measurement: 20
```

**File errors.** The error goes to stderr with the `errno` value, and the
exit status is 1:

```
$ ./sensor tests/does_not_exist.txt
Error: cannot open tests/does_not_exist.txt (errno 2)        <- ENOENT
exit status: 1
$ ./sensor tests
Error: cannot read tests (errno 21)                          <- EISDIR: open works on a directory, read fails
exit status: 1
```

**Large file** (`results/verify.txt`): 20,000 generated lines (77 KB,
so 19 chunks of 4096 bytes, with lines cut across chunk boundaries) give
the same result as the same rules written in `awk`:

```
Total records: 20000
Valid measurements: 13318
Invalid measurements: 6682
Sum of valid measurements: 665922
Minimum measurement: 0
Maximum measurement: 100
RESULT: identical
```

### About the expected output in the brief

For the brief's example (`25, 30, invalid, 18, 42, -5`), the program
prints:

```
$ ./sensor tests/example.txt
Total records: 6
Valid measurements: 4
Invalid measurements: 2
Sum of valid measurements: 115
Minimum measurement: 18
Maximum measurement: 42
```

The counts (6, 4, 2) are the ones in the brief. The brief gives a sum of
70 and a maximum of 30, but those numbers do not match its own data. The
four valid values are 25, 30, 18 and 42, so the sum is
25 + 30 + 18 + 42 = **115**, the minimum is **18** and the maximum is
**42**. No subset of the valid values even adds up to 70. The program
follows the stated rules (valid = integer from 0 to 100) rather than the
inconsistent sample.

## How the program works

### 1. File handling

- **Open:** `open(filename, O_RDONLY)` (syscall 2). A negative result is
  `-errno`, and `js open_failed` reports it.
- **Read with a buffer:** `read(fd, buffer, 4096)` (syscall 0) in a loop.
  A result `> 0` is the number of bytes in the buffer, `0` is end of
  file, `< 0` is an error (`read_failed` closes the file, then reports).
- **Close:** `close(fd)` (syscall 3) after the last chunk, checked too.
- **Exit:** `exit(0)` or `exit(1)` (syscall 60). The program holds no
  other resource: the buffer and counters are in `.bss`, released by the
  kernel with the process.

`results/strace.txt` shows every system call the program makes: one
`open`, two `read`s (53 bytes, then 0 for end of file), one `close`, the
`write`s of the output, and `exit(0)`. There is nothing else, because
there is no C library and no dynamic loader.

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

Each label and each number is a separate `write` (18 in total). This
keeps the printing code simple. Building all the output in a buffer
first would reduce it to a single `write`.

### 2. Traversing memory and extracting records

Two pointers walk the buffer: `rbx` is the next character and `rbp` is
the end of the valid data (`buffer + bytes read`). Each character is
loaded with `movzx eax, byte [rbx]` and `rbx` moves forward by one. When
`rbx` reaches `rbp`, the next chunk is read.

The state of the **current line** is kept in registers, not in the
buffer, so a line cut between two chunks continues correctly in the next
chunk:

| Register | Meaning |
|---|---|
| `r12` | value of the number so far |
| `r13` | parser state: `ST_BEFORE` (only blanks so far), `ST_NUMBER` (in the number), `ST_AFTER` (blanks after the number) |
| `r14` | flags: `F_BAD` (bad character), `F_NEG` (minus sign), `F_DIGIT` (at least one digit), `F_CR` (previous character was `\r`) |
| `r15` | characters seen on the line |

**Line boundaries:** `\n` (LF) ends a record and calls `finish_record`.
A `\r` (CR) sets `F_CR`. If the next character is `\n`, the record ends
normally (CRLF = LF). If it is anything else, the record is invalid.
**Empty lines:** a `\n` with no digit seen gives an invalid record (an
empty LF line has `r15 = 0`, an empty CRLF line has `r15 = 1`, and both
have no `F_DIGIT`). At end of file, a last line without `\n` is finished
only if `r15 > 0`, so a file ending with `\n` gets no extra empty record.

### 3. Numeric conversion and validation

**Digit test:** `sub al, '0'` then `cmp al, 9` / `ja .bad_char`. After the
subtraction a digit is 0 to 9. A character below `'0'` wraps around to a
large unsigned value (for example `'-'` (45) - 48 = 253), so the single
unsigned jump `ja` rejects characters on both sides of the digit range.

**Text to integer:** `r12 = r12 * 10 + digit` (`imul r12, r12, 10` then
`add r12, rax`). For "42": 0×10+4 = 4, then 4×10+2 = 42. Once `r12` is
above 1000 the value is already out of range, so it stops growing. A
line of 30 digits cannot overflow the 64-bit register.

**Validation** (`finish_record`), in order. The record is invalid if any
of these is true:

1. `F_BAD` is set: a letter, `.`, a second sign, a digit after a blank,
   or a stray CR.
2. `F_DIGIT` is not set: empty line, blanks only, or a lone sign.
3. `r12 > 100` (`cmp r12, MAX_VALID` / `ja`).
4. `F_NEG` is set and `r12 != 0`: a negative number. `-0` is 0 and stays
   valid.

### 4. Loops, branches, arithmetic, registers and memory

- **Loops:** the outer loop `read_chunk` refills the buffer until
  `read` returns 0; the inner loop `next_char` runs once per character
  (`cmp rbx, rbp` / `jae read_chunk`). Printing uses two more loops:
  `print_str` scans for the 0 byte to find the length, and `print_num`
  divides by 10 until the quotient is 0.
- **Conditional branches:** `je`/`jne` select the action for each
  character (`\n`, `\r`, blank, sign, digit); `ja`/`jae`/`jbe` are
  unsigned compares for the digit test, the range check and min/max;
  `js` detects failed system calls (negative result); `test`/`jz`/`jnz`
  check the flag bits.
- **Arithmetic:** `imul` + `add` for text-to-integer; `add [sum], r12` and
  `inc qword [valid]` for the statistics; `div` (by 10) for
  integer-to-text; `neg` to turn `-errno` into `errno`.
- **Registers and memory:** the per-character work uses only registers
  (fast). The results that must survive across the whole file
  (`total`, `valid`, `invalid`, `sum`, `min`, `max`, `fd`) are 64-bit
  variables in `.bss`, zero-filled by the loader, so no initialisation
  code is needed. Every register used across a `syscall` avoids `rcx` and
  `r11`, which the kernel overwrites.

### 5. Statistics and output

```
total   += 1                      for every record
valid   += 1, sum += value        for a valid record
invalid += 1                      otherwise
first valid value:  min = max = value
then:               if value < min: min = value
                    if value > max: max = value
```

`print_num` converts a number to text by repeated division:
`div rcx` (rcx = 10) leaves the quotient in `rax` and the remainder in
`rdx`. `dl + '0'` is the next digit **from the right**, so digits are
stored backwards from the end of `numbuf`, and one `write` prints them.
For 70: 70/10 = 7 remainder 0, then 7/10 = 0 remainder 7, giving "70".
When `valid = 0`, min and max are printed as `N/A`.

### 6. Comments

Every block of `sensor.asm` is commented: the system call convention and
register plan in the header, then the file operations, record
extraction, conversion, validation, each loop and branch, and the
statistics.
