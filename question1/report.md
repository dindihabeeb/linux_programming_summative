# Project 1: Investigating and Reverse Engineering an ELF Executable

**Build** (exactly as the brief asks):

```sh
gcc -Wall -O0 -fno-inline -o program program.c        # then: strip program
gcc -Wall -O0 -g -fno-inline -o program_debug program.c
```

**Environment:** Ubuntu 24.04.5 in Docker on a real **x86-64** Linux VM
(Colima/QEMU), GCC 13.3.0, binutils 2.42, strace 6.8, GDB 15.1.
**Evidence:** `./analyse.sh` builds both executables and saves every
command output quoted below in `outputs/` (`static/` for Part B,
`strace/` for Part C, `gdb/` for Part D). The GDB commands are in
`gdb_commands.gdb`.

## Part A: The program

`program.c` simulates a bank account that starts at 500.00 and applies
six transactions.

| Requirement | Where in `program.c` |
|---|---|
| Exactly 3 functions + `main` | `create_transactions`, `process_transactions`, `print_summary` |
| Global variables | `balance` (initialised, so `.data`), `total_deposits`, `total_withdrawals`, `rejected_count` (`.bss`) |
| Transaction struct | `transaction_t { int id; double amount; char type; }`, `type` is `'D'` or `'W'` |
| `malloc()` for at least 5 records | `create_transactions` allocates 6 × 24 bytes |
| Loop, conditionals | `for` loops in both functions; `if / else if / else` for deposit, withdrawal, rejection |
| Totals and final balance | `print_summary` |
| Standard library | `printf`, `malloc`, `free`, `perror` |
| `free()` | end of `main` |

A withdrawal larger than the balance is rejected, which adds a second
branch to analyse. Output (`outputs/program_output.txt`):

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

---

## Part B: Static analysis of the stripped executable

### B1. Architecture, ELF type, entry point

```
$ file program
program: ELF 64-bit LSB pie executable, x86-64, version 1 (SYSV), dynamically linked,
interpreter /lib64/ld-linux-x86-64.so.2, ..., for GNU/Linux 3.2.0, stripped

$ readelf -h program
  Class:                             ELF64
  Data:                              2's complement, little endian
  Type:                              DYN (Position-Independent Executable file)
  Machine:                           Advanced Micro Devices X86-64
  Entry point address:               0x10e0
  Number of program headers:         13
  Number of section headers:         29
```

- **Architecture:** x86-64 (`Machine`), 64-bit (`ELF64`), little endian.
- **ELF type:** `DYN`, a **position-independent executable (PIE)**. GCC on
  Ubuntu builds PIE by default, so the program can be loaded at a random
  address (ASLR). All addresses in the file are offsets from that base.
- **Entry point:** `0x10e0`, the first byte of `.text`. This is `_start`,
  not `main` (see B4).
- `strip` removed the symbol table: `nm program` prints `no symbols`
  (`09_nm_stripped.txt`). The file shrank from 18,992 bytes
  (`program_debug`) to 14,480 bytes.

### B2. Sections

From `readelf -S -W program` (`03_readelf_S.txt`):

```
  [Nr] Name              Type            Address          Off    Size   Flg
  [13] .plt              PROGBITS        0000000000001020 001020 000060  AX
  [14] .plt.got          PROGBITS        0000000000001080 001080 000010  AX
  [15] .plt.sec          PROGBITS        0000000000001090 001090 000050  AX
  [16] .text             PROGBITS        00000000000010e0 0010e0 0005fa  AX
  [18] .rodata           PROGBITS        0000000000002000 002000 0001d6   A
  [24] .got              PROGBITS        0000000000003f98 002f98 000068  WA
  [25] .data             PROGBITS        0000000000004000 003000 000018  WA
  [26] .bss              NOBITS          0000000000004018 003018 000020  WA
```

| Section | Purpose | What it holds in this program |
|---|---|---|
| `.text` | The machine code. Flags `AX`: loaded and executable, not writable. | `_start` (0x10e0), the 3 user functions and `main` (0x11c9-0x16d9), compiler helper code. 0x5fa = 1530 bytes. |
| `.data` | Global and static variables **with an initial value**. Flags `WA`: loaded and writable. Their initial bytes are stored in the file. | 24 bytes. At 0x4010: `00000000 00407f40` = 0x407f400000000000, the IEEE-754 double **500.0** = `balance`. 0x4008 is `__dso_handle` (C runtime). |
| `.bss` | Global and static variables **without an initial value**. Type `NOBITS`: they take **no space in the file**; the loader gives zero-filled memory. | 0x20 = 32 bytes: `total_deposits` (0x4020), `total_withdrawals` (0x4028), `rejected_count` (0x4030), and a 1-byte runtime flag at 0x4018. Its file offset 0x3018 is the same as the next section's: it uses no bytes on disk. |
| `.plt` | Procedure Linkage Table: small code stubs used to call functions in shared libraries. The first entry (PLT0) jumps to the dynamic linker's resolver for lazy binding. | PLT0 and 5 lazy stubs (`push n; jmp PLT0`), 6 × 16 bytes. |
| `.plt.sec` | The stubs the code actually calls (with Intel CET/IBT on, `endbr64`). Each one jumps through its GOT slot. | `free@plt` 0x1090, `puts@plt` 0x10a0, `printf@plt` 0x10b0, `malloc@plt` 0x10c0, `perror@plt` 0x10d0. |
| `.got` | Global Offset Table: one 8-byte slot per imported address. The dynamic linker writes the real addresses of library functions/data here at load time. | 13 slots; `free` at 0x3fb0, `puts` 0x3fb8, `printf` 0x3fc0, `malloc` 0x3fc8, `perror` 0x3fd0, `__libc_start_main` 0x3fd8. |

`.rodata` (read-only data) holds the `printf` formats and the two
`static const` tables of `create_transactions` (`12_rodata_data_got.txt`):

```
 2020 23256420 20646570 6f736974 ...   #%d  deposit    %9.2f   balance %9.2f
 21a0 00000000 00c09240 00000000 00506f40  .......@.....Po@    <- amounts[]: 1200.0, 250.5,
 21b0 00000000 00c07240 00000000 00409f40  ......r@.....@.@       300.0, 2000.0,
 21c0 00000000 00505f40 00000000 00f05240  .....P_@......R@       125.25, 75.75
 21d0 44574457 5744                        DWDWWD              <- types[]
```

The program headers (`04_readelf_l.txt`) show how the loader maps these
sections: four `LOAD` segments with permissions `R` (headers, dynamic
symbols), `R E` (`.plt*`, `.text`), `R` (`.rodata`) and `RW` (`.got`,
`.data`, `.bss`). In the `RW` segment `FileSiz 0x280` < `MemSiz 0x2a0`:
the 0x20 extra bytes are `.bss`, created zero-filled in memory. A
`GNU_RELRO` segment covers `.init_array` up to `.got`: those pages are
made read-only once relocation is done.

### B3. Static or dynamic linking?

**Dynamically linked.** Evidence:

- `file` says `dynamically linked, interpreter /lib64/ld-linux-x86-64.so.2`.
- An `INTERP` program header names the dynamic linker, and a `.dynamic`
  section exists. Its first entry is `(NEEDED) Shared library: [libc.so.6]`.
- `printf`, `malloc`, `free`, `puts`, `perror` and `__libc_start_main` are
  **undefined** (`UND`) in `.dynsym`, with versions such as `GLIBC_2.2.5`.
  Their code is not in the file.
- `ldd program` lists `libc.so.6` and `ld-linux-x86-64.so.2`.
- The executable is only 14 KB. A static one would contain the C library
  code itself and be close to 1 MB.

`.dynamic` also has `FLAGS BIND_NOW` and `FLAGS_1 NOW PIE`. Ubuntu's GCC
links with `-z now`, so every imported function is resolved **at load
time**, before `main`, not lazily (see B6).

### B4. Finding and reconstructing `main` and the three functions

**Finding `main` in a stripped file.** The entry point 0x10e0 is `_start`
(`10_objdump_d.txt`, Intel syntax):

```
10e0: endbr64
10e4: xor    ebp,ebp                 ; mark the outermost stack frame
10e6: mov    r9,rdx                  ; arg 6: rtld_fini (from the loader)
10e9: pop    rsi                     ; arg 2: argc
10ea: mov    rdx,rsp                 ; arg 3: argv
10ed: and    rsp,0xfffffffffffffff0  ; align the stack to 16 bytes
10f3: xor    r8d,r8d                 ; arg 5: fini = NULL
10f6: xor    ecx,ecx                 ; arg 4: init = NULL
10f8: lea    rdi,[rip+0x54f]   # 164e  ; arg 1: the address of main
10ff: call   QWORD PTR [rip+0x2ed3]  # 3fd8  ; __libc_start_main (GOT slot)
1105: hlt
```

GOT slot 0x3fd8 has the relocation `R_X86_64_GLOB_DAT __libc_start_main`
(`06_readelf_r.txt`), so this is `__libc_start_main(main, argc, argv, ...)`
and **`main` is at 0x164e**. `main` calls three addresses: 0x11c9, 0x1307
and 0x15ae. Each one starts with the same prologue (`endbr64; push rbp;
mov rbp,rsp`), which marks the start of a function.

Some general patterns used below:

- System V x86-64 calling convention: integer/pointer arguments go in
  `rdi`, `rsi`, `rdx`, ...; `double` arguments in `xmm0`, `xmm1`, ...; the
  result comes back in `rax` (or `xmm0`).
- For a variadic function such as `printf`, `al` holds the number of
  vector registers used. So `mov eax,0x2` before `call printf` means two
  `double` arguments.
- At `-O0` every local variable lives on the stack at `[rbp-n]`.
- `movsd`/`addsd`/`subsd`/`comisd` work on `double`s, so a global used
  with them is a `double`. `mov DWORD PTR` means a 4-byte `int`.
- `rip+offset` addressing: objdump prints the target address, for example
  `# 4010`. Matching it with the section table gives `.data`/`.bss`/`.rodata`.

#### `main` ( )

```
165a: mov    DWORD PTR [rbp-0xc],0x6        ; int count = 6
1661: mov    rax,QWORD PTR [rip+0x29a8]  # 4010 ; global double at 0x4010 (.data)
1668: movq   xmm0,rax
166d: lea    rax,[rip+0xaf4]       # 2168   ; "Opening balance: %.2f\n"
1677: mov    eax,0x1
167c: call   10b0 <printf@plt>
1681: mov    eax,DWORD PTR [rbp-0xc]
1686: call   11c9                           ; rax = func_11c9(count)
168b: mov    QWORD PTR [rbp-0x8],rax        ; list = ...
168f: cmp    QWORD PTR [rbp-0x8],0x0
1694: jne    16ac                           ; if (list == NULL)
1696: lea    rax,[rip+0xae2]       # 217f   ;   "malloc"
16a0: call   10d0 <perror@plt>              ;   perror("malloc")
16a5: mov    eax,0x1                        ;   return 1
16aa: jmp    16d8
16ac: ...    call 1307                      ; func_1307(list, count)
16bd: ...    call 15ae                      ; func_15ae(count)
16c7: ...    call 1090 <free@plt>           ; free(list)
16d3: mov    eax,0x0                        ; return 0
```

Reconstructed:

```c
int main(void)
{
	transaction_t *list;
	int count = 6;

	printf("Opening balance: %.2f\n", balance);
	list = create_transactions(count);
	if (list == NULL) { perror("malloc"); return 1; }
	process_transactions(list, count);
	print_summary(count);
	free(list);
	return 0;
}
```

#### Function 1 (0x11c9): `create_transactions(int count)`

```
11d5: mov    DWORD PTR [rbp-0x14],edi      ; count (int argument)
11db: movsxd rdx,eax                       ; rdx = count
11de: mov    rax,rdx
11e1: add    rax,rax                       ; 2 * count
11e4: add    rax,rdx                       ; 3 * count
11e7: shl    rax,0x3                       ; 24 * count
11ee: call   10c0 <malloc@plt>             ; malloc(count * 24)
11f3: mov    QWORD PTR [rbp-0x8],rax       ; list
11f7: cmp    QWORD PTR [rbp-0x8],0x0
11fc: jne    1208                          ; NULL -> return NULL
1208: mov    DWORD PTR [rbp-0xc],0x0       ; i = 0
...   (address of list[i] = list + i * 24, same add/add/shl pattern)
1234: add    edx,0x3e9                     ; i + 1001
123a: mov    DWORD PTR [rax],edx           ; list[i] + 0  (int)   = i + 1001
1242: imul   rax,rax,0x2aaaaaab            ; i / 6 by "magic number"
1249: shr    rax,0x20                      ;   multiplication: 0x2aaaaaab ~ 2^32/6
...   add eax,eax / add eax,edx / add eax,eax ; q * 6
125f: sub    ecx,eax                       ; r = i - (i/6)*6  =  i % 6
128b: lea    rdx,[rip+0xf0e]       # 21a0  ; .rodata table of doubles
1292: movsd  xmm0,QWORD PTR [rcx+rdx*1]    ; amounts[r]
1297: movsd  QWORD PTR [rax+0x8],xmm0      ; list[i] + 8  (double) = amounts[r]
12e3: lea    rdx,[rip+0xee6]       # 21d0  ; .rodata "DWDWWD"
12ea: movzx  eax,BYTE PTR [rax+rdx*1]      ; types[r]
12ee: mov    BYTE PTR [rcx+0x10],al        ; list[i] + 16 (char)  = types[r]
12f1: add    DWORD PTR [rbp-0xc],0x1       ; i++
12f5: mov    eax,DWORD PTR [rbp-0xc]
12f8: cmp    eax,DWORD PTR [rbp-0x14]
12fb: jl     1214                          ; while (i < count)
1301: mov    rax,QWORD PTR [rbp-0x8]       ; return list
```

The offsets give the **struct layout**: an `int` at +0, a `double` at +8
(4 padding bytes after the `int`, because a `double` must be 8-byte
aligned), a `char` at +16, and a size of 24 (7 padding bytes at the end so
that the next element's `double` is aligned again). The constant 0x3e9 is
1001, the first transaction ID. The `imul 0x2aaaaaab / shr 32` sequence is
how GCC divides by the constant 6 without the slow `div` instruction, so
the source had `i % 6`.

```c
transaction_t *create_transactions(int count)
{
	transaction_t *list = malloc(count * sizeof(transaction_t));  /* 24 */
	int i;

	if (list == NULL)
		return NULL;
	for (i = 0; i < count; i++) {
		list[i].id = 1001 + i;
		list[i].amount = amounts[i % 6];   /* {1200, 250.5, 300, 2000, 125.25, 75.75} */
		list[i].type = types[i % 6];       /* "DWDWWD" */
	}
	return list;
}
```

#### Function 2 (0x1307): `process_transactions(transaction_t *list, int count)`

```
1313: mov    QWORD PTR [rbp-0x18],rdi      ; list
1317: mov    DWORD PTR [rbp-0x1c],esi      ; count
131a: mov    DWORD PTR [rbp-0x4],0x0       ; i = 0
1321: jmp    159e                          ; go to the loop test
1343: movzx  eax,BYTE PTR [rax+0x10]       ; list[i].type
1347: cmp    al,0x44                       ; 'D' ?
1349: jne    1427                          ; no -> withdrawal
      ; ---- deposit ----
1371: movsd  xmm0,QWORD PTR [rip+0x2ca7]  # 4020   ; global double (.bss)
1379: addsd  xmm0,xmm1                             ; += list[i].amount
137d: movsd  QWORD PTR [rip+0x2c9b],xmm0  # 4020
13a7: movsd  xmm0,QWORD PTR [rip+0x2c61]  # 4010   ; balance
13af: addsd  xmm0,xmm1                             ; += list[i].amount
13b3: movsd  QWORD PTR [rip+0x2c55],xmm0  # 4010
140e: lea    rax,[rip+0xc0b]       # 2020  ; "#%d  deposit  %9.2f  balance %9.2f\n"
1418: mov    eax,0x2                       ; 2 doubles: amount, balance
141d: call   10b0 <printf@plt>
1422: jmp    159a                          ; skip the else part
      ; ---- withdrawal ----
1444: movsd  xmm1,QWORD PTR [rax+0x8]      ; xmm1 = list[i].amount
1449: movsd  xmm0,QWORD PTR [rip+0x2bbf]  # 4010   ; xmm0 = balance
1451: comisd xmm0,xmm1                     ; compare balance with amount
1455: jb     1530                          ; balance < amount -> rejected
1485: addsd  ...                    # 4028 ; global double (.bss) += amount
14bb: subsd  xmm0,xmm1                     ; balance -= amount
1529: call   10b0 <printf@plt>             ; "#%d  withdrawal ... balance ..."
152e: jmp    159a
      ; ---- rejected ----
1530: mov    eax,DWORD PTR [rip+0x2afa]  # 4030    ; global int (.bss)
1536: add    eax,0x1                               ; ++
1539: mov    DWORD PTR [rip+0x2af1],eax  # 4030
1590: mov    eax,0x1                       ; 1 double: amount
1595: call   10b0 <printf@plt>             ; "... REJECTED: insufficient funds\n"
159a: add    DWORD PTR [rbp-0x4],0x1       ; i++
159e: mov    eax,DWORD PTR [rbp-0x4]
15a1: cmp    eax,DWORD PTR [rbp-0x1c]
15a4: jl     1326                          ; while (i < count)
```

```c
void process_transactions(transaction_t *list, int count)
{
	int i;

	for (i = 0; i < count; i++) {
		if (list[i].type == 'D') {
			total_deposits += list[i].amount;
			balance += list[i].amount;
			printf("#%d  deposit ...", list[i].id, list[i].amount, balance);
		} else if (list[i].amount <= balance) {
			total_withdrawals += list[i].amount;
			balance -= list[i].amount;
			printf("#%d  withdrawal ...", list[i].id, list[i].amount, balance);
		} else {
			rejected_count++;
			printf("#%d  withdrawal ... REJECTED", list[i].id, list[i].amount);
		}
	}
}
```

The names of the globals come from their use: 0x4010 starts at 500.0 and
changes with every transaction (`balance`); 0x4020 only grows on deposits
(`total_deposits`); 0x4028 only on withdrawals (`total_withdrawals`);
0x4030 is an `int` that counts rejections.

#### Function 3 (0x15ae): `print_summary(int count)`

```
15ba: mov    DWORD PTR [rbp-0x4],edi      ; count
15bd: lea    rax,[rip+0xae4]       # 20a8 ; "-----...-----" (no '\n' in .rodata)
15c7: call   10a0 <puts@plt>
15cc: mov    edx,DWORD PTR [rip+0x2a5e]  # 4030 ; rejected count
15d7: lea    rax,[rip+0xafa]       # 20d8 ; "Transactions processed : %d (%d rejected)\n"
15e1: mov    eax,0x0                      ; no double argument
15e6: call   10b0 <printf@plt>
15eb: mov    rax,QWORD PTR [rip+0x2a2e]  # 4020 ; then the same for 0x4020,
...                                             ; 0x4028 and 0x4010 with
1646: call   10b0 <printf@plt>                  ; "Total deposits", "Total
                                                ; withdrawals", "Final account balance"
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

The import list shows `puts`, but the source never calls `puts`. GCC
replaced `printf("----...\n")`, a constant string with no `%` that ends
in `\n`, by the cheaper `puts("----...")`. It does this even at `-O0`. The
string in `.rodata` has lost its `\n` because `puts` adds one.

### B5. A conditional branch and a loop in assembly

**Conditional branch: `if (list[i].type == 'D')`**

```
1343: movzx  eax,BYTE PTR [rax+0x10]   ; load the 1-byte type, zero-extended
1347: cmp    al,0x44                   ; compute al - 0x44 ('D'); set the flags only
1349: jne    1427                      ; jump if ZF = 0 (not equal) -> else part
134f: ...                              ; fall through: the deposit block
1422: jmp    159a                      ; end of the if block: skip the else part
```

`cmp` subtracts without storing the result and sets the flags. ZF (zero
flag) is 1 only when the two values are equal. The compiler **inverts**
the C condition: the code jumps *away* when the type is not 'D', and
falls through into the `if` block when it is. The `jmp 159a` at the end of
the block skips the `else` code.

The `else if (list[i].amount <= balance)` is a floating-point comparison:
`comisd xmm0, xmm1` compares `balance` with `amount` and sets CF when
`balance < amount`. `jb` ("jump if below", CF = 1) goes to the rejection
code at 0x1530. Again the condition is inverted: `amount <= balance`
becomes "jump to reject if balance < amount". (`comisd` also sets CF when
a value is NaN, so a NaN amount would be rejected.)

**Loop: `for (i = 0; i < count; i++)` in `process_transactions`**

```
131a: mov    DWORD PTR [rbp-0x4],0x0     ; init:      i = 0
1321: jmp    159e                        ; jump straight to the test
1326: ...                                ; body (one transaction)
159a: add    DWORD PTR [rbp-0x4],0x1     ; increment: i++
159e: mov    eax,DWORD PTR [rbp-0x4]     ; test:      i < count ?
15a1: cmp    eax,DWORD PTR [rbp-0x1c]
15a4: jl     1326                        ; yes -> back to the body
15aa: nop                                ; no  -> leave the loop
```

The test is placed **after** the body, and the initial `jmp` enters the
loop at the test. Each iteration then costs a single conditional jump
(`jl` back to 0x1326), not a forward jump plus a backward jump. A backward
jump to an earlier address is how a loop shows up in assembly. `jl`
("jump if less") is a **signed** comparison (SF ≠ OF), which tells us
that `i` and `count` are signed `int`s.

### B6. How `printf()` and `malloc()` are reached through dynamic linking

The code never contains the address of `printf`: libc is loaded at a
random address only when the program starts. The call goes through two
tables:

```
141d: call   10b0 <printf@plt>                     ; in .text: call the stub

00000000000010b0 <printf@plt>:                     ; in .plt.sec
    10b0: endbr64
    10b4: jmp    QWORD PTR [rip+0x2f06]   # 3fc0   ; jump to the address in GOT slot 0x3fc0
```

`readelf -r` (`06_readelf_r.txt`) says who fills that slot:

```
Relocation section '.rela.plt' at offset 0x690 contains 5 entries:
0000000000003fb0  ... R_X86_64_JUMP_SLOT  free@GLIBC_2.2.5 + 0
0000000000003fb8  ... R_X86_64_JUMP_SLOT  puts@GLIBC_2.2.5 + 0
0000000000003fc0  ... R_X86_64_JUMP_SLOT  printf@GLIBC_2.2.5 + 0
0000000000003fc8  ... R_X86_64_JUMP_SLOT  malloc@GLIBC_2.2.5 + 0
0000000000003fd0  ... R_X86_64_JUMP_SLOT  perror@GLIBC_2.2.5 + 0
```

1. **On disk**, the GOT slots point back into `.plt`: slot 0x3fc0 holds
   0x1050, the lazy stub `push 0x2; jmp PLT0` (`12_rodata_data_got.txt`).
   With lazy binding, the first call would go to PLT0 and then to the
   resolver in `ld-linux`, which looks `printf` up in libc, writes its
   address into the slot and jumps there. Later calls would go straight
   to libc.
2. **This executable has `BIND_NOW`** (B3). The dynamic linker therefore
   processes all five `JUMP_SLOT` relocations **before `main` runs**: it
   finds each symbol in `libc.so.6` (checking the `GLIBC_2.2.5` version)
   and writes its real address into the GOT. GDB shows the result at
   `main` (`outputs/gdb/gdb_session.txt`):

   ```
   (gdb) x/5a 0x555555557fb0
   0x555555557fb0 <free@got.plt>:   0x7ffff7e54e10 <__GI___libc_free>  0x7ffff7e2ecc0 <__GI__IO_puts>
   0x555555557fc0 <printf@got.plt>: 0x7ffff7e07100 <__printf>          0x7ffff7e54730 <__GI___libc_malloc>
   0x555555557fd0 <perror@got.plt>: 0x7ffff7dcfa93 <__GI_perror>
   (gdb) x/2i 0x5555555550b0
      0x5555555550b0 <printf@plt>:   endbr64
      0x5555555550b4 <printf@plt+4>: jmp    QWORD PTR [rip+0x2f06]  # 0x555555557fc0 <printf@got.plt>
   ```

3. Then the loader makes the GOT **read-only** (`GNU_RELRO`). It is the
   `mprotect(0x605069720000, 4096, PROT_READ)` in the strace below:
   program base + 0x3000, the page holding `.got`. A memory-corruption bug
   can then no longer overwrite a GOT slot to redirect `printf`.

`call malloc` works the same way: `call 10c0 <malloc@plt>` → `jmp [0x3fc8]`
→ `__libc_malloc` in libc. Why use tables? The code (`.text`) never
changes, so it stays read-only and can be shared between processes. Only
the small writable GOT is patched for each process.

---

## Part C: Dynamic analysis with strace

`strace ./program` was run with a real terminal on standard output (as
when it is run by hand), saved in `outputs/strace/strace_terminal.txt`.
A second run with output redirected is in `strace_redirected.txt`, the
count of each call in `strace_summary.txt`, and `strace -k` (the stack
of user code that made each call) in `strace_stack.txt`.

### C1. System calls observed

The terminal run makes **46 system calls of 19 different kinds**:

```
execve  brk  mmap  access  openat  fstat  read  pread64  close  arch_prctl
set_tid_address  set_robust_list  rseq  mprotect  prlimit64  munmap
getrandom  write  exit_group        (+ ioctl when output is redirected)
```

With output redirected there are only 35 calls (`strace -c`), because
the 12 `write` calls become 1 (see C3).

### C2. Classification

| Category | System calls | What happens |
|---|---|---|
| **Program startup** | `execve` | The kernel replaces the process image with `./program`, reads the ELF headers, maps the `LOAD` segments and, because of `INTERP`, also maps `ld-linux-x86-64.so.2` and starts **it** first. |
| | `access("/etc/ld.so.preload")`, `openat("/etc/ld.so.cache")`, `fstat`, `openat(".../libc.so.6")`, `read(3, "\177ELF...", 832)`, `pread64` ×2, `close` | The dynamic linker finds libc (through the cache), reads its ELF header and program headers. |
| | `arch_prctl(ARCH_SET_FS, ...)`, `set_tid_address`, `set_robust_list`, `rseq`, `prlimit64` | Thread setup by the loader/libc: FS register for thread-local storage (`errno` lives there), thread ID, robust futex list, restartable sequences, stack size limit. |
| **Memory management** | `brk(NULL)`, `brk(0x605071f17000)` | Read the heap end, then grow the heap (`malloc`, see C3). |
| | `mmap` ×8 | Loader: an anonymous page for its own data, the `ld.so.cache` file, the 4 segments of libc (`PROT_READ`, `PROT_READ\|PROT_EXEC`, ...) and its zero-filled `.bss`, and a TLS area. |
| | `mprotect` ×3 | RELRO: make libc's, the program's and the loader's relocated data read-only after relocation. |
| | `munmap` | Release `ld.so.cache`, no longer needed. |
| | `getrandom(..., 8, GRND_NONBLOCK)` | glibc's `malloc` initialisation takes 8 random bytes to protect its free lists. |
| **Input/output** | `fstat(1, ...)` | `printf`'s first call checks what standard output is (here a character device, a terminal). |
| | `write(1, ..., n)` ×12 | The program's output (see C3). |
| | `ioctl(1, TCGETS)` (redirected run only) | "Is stdout a terminal?" → `ENOTTY`. |
| **Program termination** | `exit_group(0)` | `return 0` from `main` → `exit()` → flush stdio, run `atexit`/destructors, then end **all** threads of the process with status 0. The kernel frees every mapping, including the heap. |

Everything before the first `write` except the two `brk` calls is the
**dynamic loader**: the program itself opens no file. The program's own
work is the last few lines: `fstat`, `getrandom`, `brk` ×2, `write`
×12 and `exit_group`.

### C3. How `malloc()` and `printf()` relate to the system calls

**`malloc()` does not make one system call per call.** `malloc` manages
the heap in user space and only asks the kernel for big blocks.
`strace -k` shows which C function caused the heap growth
(`strace_stack.txt`, shortened):

```
brk(0x5959672b7000)                     = 0x5959672b7000
 > libc.so.6(brk+0xb)
 > libc.so.6(sbrk+0xa4)
 > libc.so.6(malloc+0x126)
 > libc.so.6(_IO_file_doallocate+0x95)     <- stdio allocating stdout's buffer
 > libc.so.6(_IO_printf+0xb3)              <- printf(...)
 > /work/program() [0x1681]                <- return address after the call at 0x167c in main
```

1. The **first** `printf` in `main` (the opening balance) needs a buffer
   for `stdout`. It calls `malloc`. On this first use, `malloc`
   initialises the heap: `getrandom` for its key, `brk(NULL)` to learn
   where the heap ends, then `brk(end + 0x21000)` to get **132 KiB** in
   one step. In GDB this is the `[heap]` mapping
   `0x555555559000-0x55555557a000`, size `0x21000`.
2. **Our** `malloc(6 * 24)` (144 bytes) comes later, in
   `create_transactions`. It produces **no system call at all**: the
   chunk is cut from the 132 KiB already obtained. That is why there is
   no `brk` between the writes.
3. `free(list)` makes **no system call** either. The chunk goes back to
   `malloc`'s free lists for reuse. The memory is returned to the
   kernel only when the process exits.
4. A large request (≥ 128 KiB by default) would be served by its own
   `mmap` instead, and its `free` would call `munmap`.

**`printf()` writes to a buffer; `write()` empties the buffer.**
`printf` only formats text into the `stdout` buffer in user space. The
`write(1, ...)` system call happens when that buffer is flushed, and
when that happens depends on what `stdout` is:

- **Terminal:** `fstat(1)` reports a character device whose major number
  0x88 is a pseudo-terminal, so `stdout` is **line-buffered**. Every `\n`
  flushes: 12 lines give **12 `write` calls**.

  ```
  write(1, "Opening balance: 500.00\n", 24) = 24
  write(1, "#1001  deposit       1200.00   b"..., 49) = 49
  ...
  write(1, "Final account balance  :   1700."..., 35) = 35
  exit_group(0)                           = ?
  ```

- **Redirected** (`> /dev/null`): `ioctl(TCGETS)` fails with `ENOTTY`, so
  `stdout` is **fully buffered** (4 KiB). The 521 bytes of output fit in
  the buffer, so there is **one single `write`**, and `strace -k` shows
  it is made by `exit()` → `_IO_flush_all`, after `main` has returned:

  ```
  ioctl(1, TCGETS, 0x7ffdc6b94430)        = -1 ENOTTY (Inappropriate ioctl for device)
  ...
  write(1, "Opening balance: 500.00\n#1001  d"..., 521) = 521
  exit_group(0)                           = ?
  ```

`puts` (in `print_summary`) uses the same buffer, so it behaves the same.
Buffering is the reason `printf` is cheap: a system call costs a switch
into the kernel, and the buffer replaces many of them with a few.

---

## Part D: Debugging and memory inspection with GDB

`gdb -q -batch -x gdb_commands.gdb ./program_debug`; the whole session
is in `outputs/gdb/gdb_session.txt`. GDB turns ASLR off, so the PIE base
address is `0x555555554000` and file offset `X` is at `0x555555554000 + X`.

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

`_start` has no debug information (it comes from the C runtime file
`crt1.o`), so GDB sets the breakpoint on its address. `main` and
`process_transactions` stop after their prologue, on the first source
line.

**First stop: there are two `_start`s.** The first one hit is not the
program's:

```
Breakpoint 1.2, 0x00007ffff7fe4530 in _start () from /lib64/ld-linux-x86-64.so.2
rsp            0x7fffffffed60
(gdb) x/2gx $rsp
0x7fffffffed60: 0x0000000000000001      0x00007fffffffef4f      <- argc = 1, argv[0]
(gdb) x/s *(char **)($rsp + 8)
0x7fffffffef4f: "/work/program_debug"
```

Because the program is dynamically linked, the kernel starts the
**interpreter** (`ld-linux`) at its own `_start`, with `argc`, `argv`
and the environment on the stack. The loader maps libc, applies the
relocations, then jumps to the program's entry point:

```
Breakpoint 1.1, 0x00005555555550e0 in _start ()       <- base + 0x10e0 = ELF entry point
rdx            0x7ffff7fca380      140737353917312
(gdb) info symbol $rdx
_dl_fini in section .text of /lib64/ld-linux-x86-64.so.2
   0x5555555550f8 <_start+24>:  lea    rdi,[rip+0x54f]        # 0x55555555564e <main>
   0x5555555550ff <_start+31>:  call   QWORD PTR [rip+0x2ed3] # 0x555555557fd8
```

`rdx` holds `_dl_fini`, the loader's clean-up function, which `_start`
passes on to `__libc_start_main` (the `mov r9,rdx` of B4). This is the
same code that was found by hand in the stripped file.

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
 Saved registers:
  rbp at 0x7fffffffec20, rip at 0x7fffffffec28
```

The saved return address `0x5555555556bd` is base + **0x16bd**, the
instruction right after `call 1307` in `main` (B4). `call` pushed it on the
stack at `0x7fffffffec28`, and `ret` will pop it. Under it is the saved
`rbp` of `main` (`0x7fffffffec20`), which links the frames together.
`main`'s frame (`0x7fffffffec50`) is **above** (at a higher address than)
`process_transactions`' frame (`0x7fffffffec30`): the stack grows downward.

### D3. Inspecting the three kinds of memory

**A global variable.** At `main`, before any transaction:

```
(gdb) print balance                  $1 = 500
(gdb) print total_deposits           $2 = 0
(gdb) print &balance                 $4 = (double *) 0x555555558010 <balance>
(gdb) print &total_deposits          $5 = (double *) 0x555555558020 <total_deposits>
(gdb) info symbol &balance           balance in section .data of /work/program_debug
(gdb) info symbol &total_deposits    total_deposits in section .bss of /work/program_debug
```

These are file offsets 0x4010 and 0x4020 + base, the same addresses seen
in the stripped binary. After the loop (`finish`), `balance` = 1700,
`total_deposits` = 1575.75, `total_withdrawals` = 375.75,
`rejected_count` = 1. A breakpoint on line 75 shows `balance` change
between two iterations: 500 at `i = 0`, then 1700 at `i = 1`, after the
1200.00 deposit.

**The heap records.** After `list = create_transactions(count)`:

```
(gdb) print list
$10 = (transaction_t *) 0x55555555b2b0
(gdb) print *list@count
$11 = {{id = 1001, amount = 1200, type = 68 'D'}, {id = 1002, amount = 250.5, type = 87 'W'},
       {id = 1003, amount = 300, type = 68 'D'}, {id = 1004, amount = 2000, type = 87 'W'},
       {id = 1005, amount = 125.25, type = 87 'W'}, {id = 1006, amount = 75.75, type = 68 'D'}}
(gdb) print sizeof(transaction_t)
$12 = 24
(gdb) x/18gx list
0x55555555b2b0: 0x00000000000003e9      0x4092c00000000000    <- id 1001 (+4 padding), 1200.0
0x55555555b2c0: 0x0000000000000044      0x00000000000003ea    <- 'D' (+7 padding), id 1002
0x55555555b2d0: 0x406f500000000000      0x0000000000000057    <- 250.5, 'W'
...
```

The raw memory confirms the layout found in B4: 24 bytes per record, the
`double` at +8 and the `char` at +16, with the padding bytes visible.

**A local variable on the stack.**

```
(gdb) info locals                    (in main, before line 122 runs)
list = 0x7fffffffed68
count = 32767                        <- not yet initialised: leftover stack bytes
(gdb) next ×3
(gdb) info locals
list = 0x55555555b2b0
count = 6
(gdb) print &count                   $6 = (int *) 0x7fffffffec34
(gdb) print &list                    $7 = (transaction_t **) 0x7fffffffec38
(gdb) print &i                       $15 = (int *) 0x7fffffffec1c    (in process_transactions)
```

### D4. Stack, heap and global memory compared

`info proc mappings` places every address above in its region:

```
          Start Addr           End Addr       Size     Offset  Perms  objfile
      0x555555558000     0x555555559000     0x1000     0x3000  rw-p   /work/program_debug   <- .data/.bss
      0x555555559000     0x55555557a000    0x21000        0x0  rw-p   [heap]
      0x7ffffffde000     0x7ffffffff000    0x21000        0x0  rw-p   [stack]
```

| | Global (`.data` / `.bss`) | Heap | Stack |
|---|---|---|---|
| **Example** | `balance` at `0x555555558010`, `total_deposits` at `0x555555558020` | the 6 records at `list = 0x55555555b2b0` (144 bytes) | `count` at `0x7fffffffec34`, `list` (the pointer) at `0x7fffffffec38`, `i` at `0x7fffffffec1c` |
| **Created** | At load time, from the executable: `.data` copied from the file (500.0), `.bss` zero-filled | At run time by `malloc`, inside the `[heap]` area grown with `brk` | At each function call: `sub rsp, n` in the prologue reserves the frame |
| **Lifetime** | The whole run of the program | From `malloc` until `free(list)` | Only while the function runs. `i` no longer exists after `process_transactions` returns |
| **Initial value** | Defined: the initial value, or 0 | Whatever `malloc` returns: undefined until written (`create_transactions` fills it) | Undefined: `count = 32767`, `i = 21845` before assignment |
| **Size known** | At compile time | At run time (`count * 24`) | At compile time (fixed frame size) |
| **Address** | Low, next to the code: base + fixed offset, the same in every run under GDB | Just after the program's data, grows **up** | Near the top of user space (`0x7fff...`), grows **down**: `i` (callee) is below `count` (caller) |
| **Access in assembly** | `[rip + offset]` | Through a pointer: `[rax + 8]` | `[rbp - n]` |

The pointer `list` shows how the three regions work together: the
variable `list` is on the **stack** in `main`'s frame, its value
`0x55555555b2b0` points into the **heap**, and the code that walks the
records updates the **global** `balance`.

---

## Summary: from loading to termination

1. `execve` → the kernel reads the ELF header, maps the program's `LOAD`
   segments with their permissions (`R`, `R E`, `RW` + zero-filled
   `.bss`), and, because of `INTERP`, maps and starts `ld-linux` at its
   `_start`.
2. `ld-linux` loads `libc.so.6` (`openat`, `read`, `mmap`), applies the
   relocations (with `BIND_NOW`, it fills every GOT slot now), sets up TLS
   (`arch_prctl`), makes the relocated data read-only (`mprotect`,
   RELRO), and jumps to the entry point `0x10e0`.
3. `_start` calls `__libc_start_main(main, ...)` through the GOT, and that
   calls `main`.
4. `main` and the three functions run. Library calls go through
   `.plt.sec` → GOT → libc. `printf` fills the `stdout` buffer, and the
   buffer's first allocation grows the heap (`brk`). `malloc(144)` and
   `free` need no system call. Line-buffered output produces one `write`
   per line.
5. `main` returns 0 → `exit()` flushes stdio → `exit_group(0)`, and the
   kernel releases all the memory of the process.
