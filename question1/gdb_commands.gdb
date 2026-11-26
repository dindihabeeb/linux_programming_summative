# GDB session for Part D. Run with:
#   gdb -q -batch -x gdb_commands.gdb ./program_debug
set pagination off
set disassembly-flavor intel
set print pretty on

echo \n===== 1. Breakpoints: _start, main, a user-defined function =====\n
break _start
break main
break process_transactions
info breakpoints

echo \n===== 2a. First stop: _start of the dynamic linker (ld-linux) =====\n
echo The program is dynamically linked, so the kernel starts the\n
echo interpreter /lib64/ld-linux-x86-64.so.2 first, not the program.\n
run
backtrace 1
info registers rip rsp
echo --- argc and argv[0] on the stack, as the kernel left them:\n
x/2gx $rsp
x/s *(char **)($rsp + 8)

echo \n===== 2b. Second stop: _start of the program (ELF entry point) =====\n
continue
backtrace
info registers rip rsp rdx
info symbol $rdx
echo --- _start passes main's address to __libc_start_main:\n
x/12i $pc

echo \n===== 3. Stopped at main =====\n
continue
backtrace
echo --- global variables before any transaction:\n
print balance
print total_deposits
print rejected_count
print &balance
print &total_deposits
info symbol &balance
info symbol &total_deposits
echo --- dynamic linking: the GOT slots of free, puts, printf, malloc, perror\n
echo --- (file offset 0x3fb0) now hold the libc addresses written by ld.so:\n
x/5a 0x555555557fb0
echo --- and the printf@plt stub (offset 0x10b0) jumps through its slot:\n
x/2i 0x5555555550b0
echo --- main's locals before they are set (stack garbage):\n
info locals
echo --- run 3 lines: count = 6, printf, list = create_transactions(6)\n
next
next
next
info locals
print &count
print &list
print $rsp
print $rbp

echo \n===== 4. Stopped in process_transactions (user-defined function) =====\n
continue
echo --- the call stack:\n
backtrace
info frame
echo --- the heap records (list points into the heap):\n
print list
print *list@count
print sizeof(transaction_t)
print &list[1].amount
print &list[1].type
x/18gx list
echo --- local variable on the stack (loop counter i) and its address:\n
info locals
print &i
echo --- the caller's frame (main), further up the stack:\n
frame 1
info locals
print &count
frame 0

echo \n===== 5. Watching the loop and the global variable change =====\n
break 75
continue
print i
print list[i]
print balance
continue
print i
print list[i]
print balance
delete
echo --- finish the function: all transactions applied\n
finish
print balance
print total_deposits
print total_withdrawals
print rejected_count

echo \n===== 6. Where each kind of memory lives =====\n
info proc mappings
continue
