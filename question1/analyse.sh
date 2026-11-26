#!/bin/sh
# Builds program and program_debug and saves all the evidence of the
# report. Run on x86-64 GNU/Linux from the question1 folder, with gcc,
# binutils, strace and gdb installed (and ptrace allowed).
#
#   outputs/static/   readelf and objdump output of the stripped program
#   outputs/strace/   strace of the stripped program
#   outputs/gdb/      gdb session on program_debug
set -e

gcc -Wall -O0 -fno-inline -o program program.c
strip program
gcc -Wall -O0 -g -fno-inline -o program_debug program.c

rm -rf outputs
mkdir -p outputs/static outputs/strace outputs/gdb
s=outputs/static

# ---- Part B: static analysis of the stripped executable --------------
{ echo '$ ./program'; ./program; } > outputs/program_output.txt
{ file program; file program_debug; ls -l program program_debug; } > $s/01_file.txt
readelf -h program > $s/02_readelf_h.txt
readelf -S -W program > $s/03_readelf_S.txt
readelf -l -W program > $s/04_readelf_l.txt
readelf -d program > $s/05_readelf_d.txt
readelf -r -W program > $s/06_readelf_r.txt
readelf --dyn-syms -W program > $s/07_dynsym.txt
readelf -s program_debug | grep -E ' (main|create_transactions|process_transactions|print_summary|balance|total_deposits|total_withdrawals|rejected_count)$' > $s/08_symbols_debug_build.txt
{ echo '$ nm program'; nm program 2>&1 || true; } > $s/09_nm_stripped.txt
objdump -d -M intel program > $s/10_objdump_d.txt
objdump -d -M intel -j .plt -j .plt.sec -j .plt.got program > $s/11_objdump_plt.txt
objdump -s -j .rodata -j .data -j .got program > $s/12_rodata_data_got.txt
objdump -R program > $s/13_objdump_R.txt
ldd program > $s/14_ldd.txt
objdump -h program > $s/15_objdump_h.txt

# ---- Part C: dynamic analysis with strace ------------------------------
# strace writes its trace to stderr. `script` gives the program a real
# terminal, as when it is run by hand; the second run sends stdout to a
# file to show how buffering changes the write() calls.
script -qc 'strace ./program' outputs/strace/strace_terminal.txt > /dev/null
sed -i 's/\r$//' outputs/strace/strace_terminal.txt
strace -o outputs/strace/strace_redirected.txt ./program > /dev/null
strace -c ./program 2> outputs/strace/strace_summary.txt > /dev/null
strace -e trace=memory ./program 2> outputs/strace/strace_memory.txt > /dev/null
# -k prints the user-space stack of each call: it shows which C library
# function (printf? malloc?) made the brk() and write() system calls.
strace -k -e trace=brk,write ./program 2> outputs/strace/strace_stack.txt > /dev/null

# ---- Part D: gdb on the debug build --------------------------------------
gdb -q -batch -x gdb_commands.gdb ./program_debug > outputs/gdb/gdb_session.txt 2>&1

ls -R outputs
