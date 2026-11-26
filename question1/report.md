# Project 1: Investigating and Reverse Engineering an ELF Executable

Build:

```sh
gcc -Wall -O0 -fno-inline -o program program.c
strip program
gcc -Wall -O0 -g -fno-inline -o program_debug program.c
```

Environment: Ubuntu 24.04.5 in Docker on an x86-64 VM, GCC 13.3.0,
binutils 2.42, strace 6.8, GDB 15.1.

`./analyse.sh` builds both programs and saves all the outputs used below
in `outputs/` (`static/` for Part B, `strace/` for Part C, `gdb/` for
Part D). The GDB commands are in `gdb_commands.gdb`.

## Part A: The program

`program.c` simulates a bank account that starts at 500.00 and goes
through six transactions.

| Requirement | In `program.c` |
|---|---|
| 3 functions + `main` | `create_transactions`, `process_transactions`, `print_summary` |
| Global variables | `balance` (initialised, in `.data`), `total_deposits`, `total_withdrawals`, `rejected_count` (in `.bss`) |
| Struct | `transaction_t { int id; double amount; char type; }`, type is `'D'` or `'W'` |
| `malloc()` for at least 5 records | `create_transactions` allocates 6 records |
| Loop and conditionals | `for` loops, `if / else if / else` |
| Totals and final balance | `print_summary` |
| Standard library | `printf`, `malloc`, `free`, `perror` |
| `free()` | end of `main` |

A withdrawal bigger than the balance is rejected. Output
(`outputs/program_output.txt`):

```
Opening balance: 500.00
#1001  deposit       1200.00   balance   1700.00
#1002  withdrawal     250.50   balance   1449.50
#1003  deposit        300.00   balance   1749.50
#1004  withdrawal    2000.00   REJECTED: insufficient funds
#1005  withdrawal     125.25   balance   1624.25
#1006  deposit         75.75   balance   1700.00
----------------------------------------------
Transactions processed : 6 (1 rejected)
Total deposits         :   1575.75
Total withdrawals      :    375.75
Final account balance  :   1700.00
```

## Part B: Static analysis of the stripped executable

### B1. Architecture, ELF type, entry point

```
$ file program
program: ELF 64-bit LSB pie executable, x86-64, version 1 (SYSV), dynamically linked,
interpreter /lib64/ld-linux-x86-64.so.2, ..., for GNU/Linux 3.2.0, stripped

$ readelf -h program
  Class:                             ELF64
  Type:                              DYN (Position-Independent Executable file)
  Machine:                           Advanced Micro Devices X86-64
  Entry point address:               0x10e0
```

- Architecture: x86-64, 64-bit, little endian.
- ELF type: `DYN`, a position-independent executable (PIE). Ubuntu's GCC
  builds PIE by default, so the program is loaded at a random address and
  all addresses in the file are offsets from that base.
- Entry point: `0x10e0`. This is `_start`, not `main` (see B4).
- `strip` removed the symbol table, so `nm program` prints `no symbols`.

### B2. Sections

From `readelf -S -W program` (`03_readelf_S.txt`):

```
  [Nr] Name              Type            Address          Off    Size   Flg
  [13] .plt              PROGBITS        0000000000001020 001020 000060  AX
  [15] .plt.sec          PROGBITS        0000000000001090 001090 000050  AX
  [16] .text             PROGBITS        00000000000010e0 0010e0 0005fa  AX
  [18] .rodata           PROGBITS        0000000000002000 002000 0001d6   A
  [24] .got              PROGBITS        0000000000003f98 002f98 000068  WA
  [25] .data             PROGBITS        0000000000004000 003000 000018  WA
  [26] .bss              NOBITS          0000000000004018 003018 000020  WA
```

| Section | Purpose | In this program |
|---|---|---|
| `.text` | The machine code (read and execute). | `_start`, `main` and the 3 functions (0x11c9 to 0x16d9). |
| `.data` | Globals with an initial value. Stored in the file. | At 0x4010: the double 500.0, which is `balance`. |
| `.bss` | Globals with no initial value. Takes no space in the file, the loader fills it with zeros. | `total_deposits` (0x4020), `total_withdrawals` (0x4028), `rejected_count` (0x4030). |
| `.plt` / `.plt.sec` | Small stubs used to call library functions. | `free@plt` 0x1090, `puts@plt` 0x10a0, `printf@plt` 0x10b0, `malloc@plt` 0x10c0, `perror@plt` 0x10d0. |
| `.got` | Table of addresses filled by the dynamic linker at load time. | `printf` slot at 0x3fc0, `malloc` at 0x3fc8, `__libc_start_main` at 0x3fd8. |

`.rodata` holds the `printf` format strings and the two constant tables
used by `create_transactions` (`12_rodata_data_got.txt`):

```
 21a0 00000000 00c09240 00000000 00506f40   <- amounts: 1200.0, 250.5,
 21b0 00000000 00c07240 00000000 00409f40      300.0, 2000.0,
 21c0 00000000 00505f40 00000000 00f05240      125.25, 75.75
 21d0 44574457 5744                         <- types: "DWDWWD"
```

### B3. Static or dynamic linking?

The program is dynamically linked:

- `file` says `dynamically linked, interpreter /lib64/ld-linux-x86-64.so.2`.
- `readelf -d` shows `(NEEDED) Shared library: [libc.so.6]`.
- `printf`, `malloc`, `free`, `puts` and `perror` are undefined (`UND`)
  in `.dynsym`, so their code is not in the file.
- `ldd program` lists `libc.so.6`.
- The file is only 14 KB. A static build would include libc and be close
  to 1 MB.

### B4. Finding `main` and reconstructing the functions

`_start` at the entry point (`10_objdump_d.txt`):

```
10e0: endbr64
10e4: xor    ebp,ebp
10e6: mov    r9,rdx
10e9: pop    rsi                      ; argc
10ea: mov    rdx,rsp                  ; argv
10ed: and    rsp,0xfffffffffffffff0
10f3: xor    r8d,r8d
10f6: xor    ecx,ecx
10f8: lea    rdi,[rip+0x54f]   # 164e ; first argument = main
10ff: call   QWORD PTR [rip+0x2ed3]  # 3fd8 ; __libc_start_main
```

GOT slot 0x3fd8 belongs to `__libc_start_main` (`06_readelf_r.txt`). Its
first argument is the address of `main`, so `main` is at 0x164e. `main`
calls 0x11c9, 0x1307 and 0x15ae, which are the three functions.

Things used to read the code:

- Arguments go in `rdi`, `rsi`, `rdx`, ... and doubles in `xmm0`,
  `xmm1`, ... The return value is in `rax`.
- Before `printf`, `eax` holds the number of double arguments.
- At `-O0` local variables are on the stack at `[rbp-n]`.
- `movsd`/`addsd`/`subsd` work on doubles, `DWORD` means a 4-byte int.
- `[rip+offset]` with a comment like `# 4010` points into `.data`, `.bss`
  or `.rodata`.

#### `main` (0x164e)

```
165a: mov    DWORD PTR [rbp-0xc],0x6        ; count = 6
1661: mov    rax,QWORD PTR [rip+0x29a8]  # 4010 ; balance
166d: lea    rax,[rip+0xaf4]       # 2168   ; "Opening balance: %.2f\n"
167c: call   10b0 <printf@plt>
1686: call   11c9                           ; list = create_transactions(count)
168f: cmp    QWORD PTR [rbp-0x8],0x0
1694: jne    16ac                           ; if list == NULL
16a0: call   10d0 <perror@plt>              ;   perror("malloc"); return 1
16ac: ...    call 1307                      ; process_transactions(list, count)
16bd: ...    call 15ae                      ; print_summary(count)
16c7: ...    call 1090 <free@plt>           ; free(list)
16d3: mov    eax,0x0                        ; return 0
```

```c
int main(void)
{
	transaction_t *list;
	int count = 6;

	printf("Opening balance: %.2f\n", balance);
	list = create_transactions(count);
	if (list == NULL)
	{
		perror("malloc");
		return (1);
	}
	process_transactions(list, count);
	print_summary(count);
	free(list);
	return (0);
}
```

#### Function 1 (0x11c9): `create_transactions(int count)`

```
11e1: add    rax,rax                       ; count * 2
11e4: add    rax,rdx                       ; count * 3
11e7: shl    rax,0x3                       ; count * 24
11ee: call   10c0 <malloc@plt>             ; malloc(count * 24)
1208: mov    DWORD PTR [rbp-0xc],0x0       ; i = 0
1234: add    edx,0x3e9                     ; i + 1001
123a: mov    DWORD PTR [rax],edx           ; list[i].id      (offset 0)
1242: imul   rax,rax,0x2aaaaaab            ; i % 6 (GCC's way of dividing by 6)
1292: movsd  xmm0,QWORD PTR [rcx+rdx*1]    ; amounts[i % 6]  (table at 0x21a0)
1297: movsd  QWORD PTR [rax+0x8],xmm0      ; list[i].amount  (offset 8)
12ea: movzx  eax,BYTE PTR [rax+rdx*1]      ; types[i % 6]    (table at 0x21d0)
12ee: mov    BYTE PTR [rcx+0x10],al        ; list[i].type    (offset 16)
12f1: add    DWORD PTR [rbp-0xc],0x1       ; i++
12f8: cmp    eax,DWORD PTR [rbp-0x14]
12fb: jl     1214                          ; loop while i < count
```

The offsets give the struct layout: `int` at 0, `double` at 8 (4 bytes
of padding after the int), `char` at 16, total size 24. 0x3e9 is 1001,
the first ID.

```c
transaction_t *create_transactions(int count)
{
	transaction_t *list = malloc(count * sizeof(transaction_t));
	int i;

	if (list == NULL)
		return (NULL);
	for (i = 0; i < count; i++)
	{
		list[i].id = 1001 + i;
		list[i].amount = amounts[i % 6];
		list[i].type = types[i % 6];
	}
	return (list);
}
```

#### Function 2 (0x1307): `process_transactions(transaction_t *list, int count)`

```
131a: mov    DWORD PTR [rbp-0x4],0x0       ; i = 0
1343: movzx  eax,BYTE PTR [rax+0x10]       ; list[i].type
1347: cmp    al,0x44                       ; == 'D' ?
1349: jne    1427                          ; no -> withdrawal
1371: movsd  xmm0,QWORD PTR [rip+0x2ca7]  # 4020   ; total_deposits += amount
13a7: movsd  xmm0,QWORD PTR [rip+0x2c61]  # 4010   ; balance += amount
141d: call   10b0 <printf@plt>
1422: jmp    159a
1449: movsd  xmm0,QWORD PTR [rip+0x2bbf]  # 4010   ; balance
1451: comisd xmm0,xmm1                             ; compare with amount
1455: jb     1530                                  ; balance < amount -> rejected
1485: addsd  ...                    # 4028         ; total_withdrawals += amount
14bb: subsd  xmm0,xmm1                             ; balance -= amount
1530: mov    eax,DWORD PTR [rip+0x2afa]  # 4030    ; rejected_count++
159a: add    DWORD PTR [rbp-0x4],0x1               ; i++
15a4: jl     1326                                  ; loop while i < count
```

```c
void process_transactions(transaction_t *list, int count)
{
	int i;

	for (i = 0; i < count; i++)
	{
		if (list[i].type == 'D')
		{
			total_deposits += list[i].amount;
			balance += list[i].amount;
			printf("#%d  deposit ...", list[i].id, list[i].amount, balance);
		}
		else if (list[i].amount <= balance)
		{
			total_withdrawals += list[i].amount;
			balance -= list[i].amount;
			printf("#%d  withdrawal ...", list[i].id, list[i].amount, balance);
		}
		else
		{
			rejected_count++;
			printf("#%d  withdrawal ... REJECTED", list[i].id, list[i].amount);
		}
	}
}
```

The global names come from how they are used: 0x4010 starts at 500 and
changes every time (balance), 0x4020 only grows on deposits, 0x4028 only
on withdrawals, and 0x4030 is an int that counts rejections.

#### Function 3 (0x15ae): `print_summary(int count)`

```
15c7: call   10a0 <puts@plt>               ; the "-----" line
15cc: mov    edx,DWORD PTR [rip+0x2a5e]  # 4030 ; rejected_count
15e6: call   10b0 <printf@plt>             ; "Transactions processed : %d (%d rejected)\n"
...                                        ; then printf for 0x4020, 0x4028, 0x4010
```

```c
void print_summary(int count)
{
	puts("----------------------------------------------");
	printf("Transactions processed : %d (%d rejected)\n", count, rejected_count);
	printf("Total deposits         : %9.2f\n", total_deposits);
	printf("Total withdrawals      : %9.2f\n", total_withdrawals);
	printf("Final account balance  : %9.2f\n", balance);
}
```

The source uses `printf` for the dashed line, but GCC turned it into
`puts` because the string has no `%` and ends with `\n`.

### B5. A conditional branch and a loop

Branch, `if (list[i].type == 'D')`:

```
1343: movzx  eax,BYTE PTR [rax+0x10]   ; load type
1347: cmp    al,0x44                   ; compare with 'D'
1349: jne    1427                      ; not equal -> jump to the else part
...                                    ; deposit code
1422: jmp    159a                      ; skip the else part
```

`cmp` sets the flags and `jne` jumps when they are not equal. The
compiler flips the condition: it jumps away when the type is not 'D' and
falls into the deposit code when it is.

Loop, `for (i = 0; i < count; i++)`:

```
131a: mov    DWORD PTR [rbp-0x4],0x0   ; i = 0
1321: jmp    159e                      ; go to the test
1326: ...                              ; loop body
159a: add    DWORD PTR [rbp-0x4],0x1   ; i++
159e: mov    eax,DWORD PTR [rbp-0x4]
15a1: cmp    eax,DWORD PTR [rbp-0x1c]  ; i < count ?
15a4: jl     1326                      ; yes -> back to the body
```

The test is after the body, and the backward jump `jl 1326` is what
makes it a loop. `jl` is a signed compare, so `i` and `count` are `int`.

### B6. How `printf()` and `malloc()` are called through dynamic linking

The program does not know where libc will be loaded, so it calls a stub
in `.plt.sec`, which jumps to the address stored in the GOT:

```
141d: call   10b0 <printf@plt>

00000000000010b0 <printf@plt>:
    10b0: endbr64
    10b4: jmp    QWORD PTR [rip+0x2f06]   # 3fc0   ; address in the GOT slot
```

`readelf -r` shows the relocations that fill those slots:

```
0000000000003fc0  ... R_X86_64_JUMP_SLOT  printf@GLIBC_2.2.5 + 0
0000000000003fc8  ... R_X86_64_JUMP_SLOT  malloc@GLIBC_2.2.5 + 0
```

The program is linked with `BIND_NOW`, so the dynamic linker fills every
GOT slot with the real libc address before `main` runs. GDB shows the
filled slots at `main`:

```
(gdb) x/5a 0x555555557fb0
0x555555557fb0 <free@got.plt>:   0x7ffff7e54e10 <__GI___libc_free>  0x7ffff7e2ecc0 <__GI__IO_puts>
0x555555557fc0 <printf@got.plt>: 0x7ffff7e07100 <__printf>          0x7ffff7e54730 <__GI___libc_malloc>
```

`malloc` works the same way: `call malloc@plt` -> `jmp [0x3fc8]` ->
`malloc` in libc. After this the GOT is made read-only (the
`mprotect(..., PROT_READ)` seen in strace).

## Part C: Dynamic analysis with strace

`strace ./program` output is in `outputs/strace/strace_terminal.txt`.
There is also a run with output redirected (`strace_redirected.txt`), a
count of each call (`strace_summary.txt`) and `strace -k`
(`strace_stack.txt`).

### C1. System calls observed

46 calls of 19 kinds:

```
execve  brk  mmap  access  openat  fstat  read  pread64  close  arch_prctl
set_tid_address  set_robust_list  rseq  mprotect  prlimit64  munmap
getrandom  write  exit_group
```

### C2. Classification

| Category | System calls | What they do |
|---|---|---|
| Program startup | `execve` | Loads `./program` and the dynamic linker. |
| | `access`, `openat`, `fstat`, `read`, `pread64`, `close` | The dynamic linker finds and reads `libc.so.6`. |
| | `arch_prctl`, `set_tid_address`, `set_robust_list`, `rseq`, `prlimit64` | Thread and TLS setup done by the loader and libc. |
| Memory management | `brk` x2 | Find the end of the heap, then grow it (malloc). |
| | `mmap` x8 | Map libc and other areas into memory. |
| | `mprotect` x3 | Make data read-only after relocation. |
| | `munmap` | Unmap `ld.so.cache`. |
| | `getrandom` | malloc setup. |
| Input/output | `fstat(1)` | `printf` checks what stdout is. |
| | `write(1, ...)` x12 | The program's output. |
| Termination | `exit_group(0)` | Ends the process. The kernel frees all its memory. |

Almost everything before the first `write` is the dynamic linker. The
program's own work is `fstat`, `getrandom`, `brk` x2, 12 `write`s and
`exit_group`.

### C3. How `malloc()` and `printf()` relate to system calls

`malloc` does not make a system call each time. It asks the kernel for a
big block with `brk` and then hands out pieces of it. `strace -k` shows
where the `brk` came from:

```
brk(0x5959672b7000)                     = 0x5959672b7000
 > libc.so.6(malloc+0x126)
 > libc.so.6(_IO_file_doallocate+0x95)     <- stdout's buffer
 > libc.so.6(_IO_printf+0xb3)              <- the first printf in main
```

- The first `printf` needs a buffer for stdout, so it calls `malloc`,
  which grows the heap by 132 KB with `brk`.
- Our `malloc(6 * 24)` comes later and makes no system call. It uses
  memory already in that 132 KB.
- `free(list)` makes no system call either. The memory goes back to
  malloc, not to the kernel.

`printf` only writes into the stdout buffer. The `write` system call
happens when the buffer is flushed:

- To a terminal, stdout is line buffered, so each `\n` flushes. 12 lines
  give 12 `write` calls:

  ```
  write(1, "Opening balance: 500.00\n", 24) = 24
  write(1, "#1001  deposit       1200.00   b"..., 49) = 49
  ...
  write(1, "Final account balance  :   1700."..., 35) = 35
  exit_group(0)                           = ?
  ```

- Redirected to a file, stdout is fully buffered, so all 521 bytes go out
  in one `write` when the program exits:

  ```
  write(1, "Opening balance: 500.00\n#1001  d"..., 521) = 521
  exit_group(0)                           = ?
  ```

## Part D: Debugging with GDB

Run with `gdb -q -batch -x gdb_commands.gdb ./program_debug`. The full
session is in `outputs/gdb/gdb_session.txt`. GDB turns off address
randomisation, so the program is loaded at `0x555555554000`.

### D1. Breakpoints

```
(gdb) break _start
(gdb) break main
(gdb) break process_transactions
(gdb) info breakpoints
1       breakpoint     keep y   0x00000000000010e0 <_start>
2       breakpoint     keep y   0x000000000000165a in main at program.c:122
3       breakpoint     keep y   0x000000000000131a in process_transactions at program.c:73
```

The first stop at `_start` is in the dynamic linker, because the kernel
starts `ld-linux` first:

```
Breakpoint 1.2, 0x00007ffff7fe4530 in _start () from /lib64/ld-linux-x86-64.so.2
(gdb) x/2gx $rsp
0x7fffffffed60: 0x0000000000000001      0x00007fffffffef4f      <- argc = 1, argv[0]
```

The second stop is the program's own `_start` at base + 0x10e0, the same
code found in B4:

```
Breakpoint 1.1, 0x00005555555550e0 in _start ()
   0x5555555550f8 <_start+24>:  lea    rdi,[rip+0x54f]        # 0x55555555564e <main>
   0x5555555550ff <_start+31>:  call   QWORD PTR [rip+0x2ed3] # 0x555555557fd8
```

### D2. Call stack

At `process_transactions`:

```
(gdb) backtrace
#0  process_transactions (list=0x55555555b2b0, count=6) at program.c:73
#1  0x00005555555556bd in main () at program.c:131
(gdb) info frame
Stack level 0, frame at 0x7fffffffec30:
 rip = 0x55555555531a in process_transactions (program.c:73); saved rip = 0x5555555556bd
 called by frame at 0x7fffffffec50
```

The saved return address 0x5555555556bd is base + 0x16bd, the
instruction right after `call 1307` in `main`. `main`'s frame
(0x7fffffffec50) is at a higher address than `process_transactions`'
frame (0x7fffffffec30), because the stack grows down.

### D3. Inspecting memory

Global variables at `main`, before the transactions:

```
(gdb) print balance                  $1 = 500
(gdb) print total_deposits           $2 = 0
(gdb) print &balance                 $4 = (double *) 0x555555558010 <balance>
(gdb) info symbol &balance           balance in section .data of /work/program_debug
(gdb) info symbol &total_deposits    total_deposits in section .bss of /work/program_debug
```

After the loop, `balance` = 1700 and `total_deposits` = 1575.75.

Heap records after `create_transactions`:

```
(gdb) print *list@count
$11 = {{id = 1001, amount = 1200, type = 68 'D'}, {id = 1002, amount = 250.5, type = 87 'W'},
       {id = 1003, amount = 300, type = 68 'D'}, {id = 1004, amount = 2000, type = 87 'W'},
       {id = 1005, amount = 125.25, type = 87 'W'}, {id = 1006, amount = 75.75, type = 68 'D'}}
(gdb) print sizeof(transaction_t)
$12 = 24
(gdb) x/6gx list
0x55555555b2b0: 0x00000000000003e9      0x4092c00000000000    <- id 1001, 1200.0
0x55555555b2c0: 0x0000000000000044      0x00000000000003ea    <- 'D', id 1002
0x55555555b2d0: 0x406f500000000000      0x0000000000000057    <- 250.5, 'W'
```

Local variables on the stack:

```
(gdb) info locals                    (before line 122 runs)
list = 0x7fffffffed68
count = 32767                        <- not set yet, leftover stack data
(gdb) next                           (3 times)
(gdb) info locals
list = 0x55555555b2b0
count = 6
(gdb) print &count                   $6 = (int *) 0x7fffffffec34
```

### D4. Stack, heap and global memory compared

`info proc mappings`:

```
          Start Addr           End Addr       Size     Offset  Perms  objfile
      0x555555558000     0x555555559000     0x1000     0x3000  rw-p   /work/program_debug
      0x555555559000     0x55555557a000    0x21000        0x0  rw-p   [heap]
      0x7ffffffde000     0x7ffffffff000    0x21000        0x0  rw-p   [stack]
```

| | Global | Heap | Stack |
|---|---|---|---|
| Example | `balance` at 0x555555558010 | the records at 0x55555555b2b0 | `count` at 0x7fffffffec34 |
| Created | when the program is loaded | by `malloc` at run time | when a function is called |
| Lifetime | whole program | until `free` | until the function returns |
| Initial value | given value or 0 | undefined until written | undefined (`count = 32767`) |
| Address | low, next to the code | just after the program data, grows up | near the top (0x7fff...), grows down |

The variable `list` shows all three: it lives on the stack, it points to
the heap, and the loop over the records updates the global `balance`.

## Summary

1. `execve` loads the program and starts the dynamic linker.
2. The dynamic linker loads libc, fills the GOT and jumps to `_start`.
3. `_start` calls `__libc_start_main`, which calls `main`.
4. `main` runs the three functions. Library calls go through the PLT and
   GOT. The first `printf` makes the heap grow with `brk`. Each output
   line is one `write`.
5. `main` returns 0, `exit` flushes stdout and `exit_group(0)` ends the
   process.
