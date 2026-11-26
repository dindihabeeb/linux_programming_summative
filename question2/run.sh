#!/bin/sh
# Assembles and links sensor.asm, runs it on every test file and saves
# the terminal output. Run on x86-64 GNU/Linux from the question2 folder.
#
#   results/<test>.txt   command, output and exit status of each run
#   results/verify.txt   a 20,000-line generated file (many 4096-byte
#                        chunks) checked against the same rules in awk
set -e

nasm -f elf64 -g -F dwarf sensor.asm -o sensor.o
ld -o sensor sensor.o
rm -rf results
mkdir -p results

# run <name> [file]: runs ./sensor and saves what the terminal shows
run()
{
	name=$1
	shift
	{
		echo "\$ ./sensor $*"
		./sensor "$@" 2>&1 && status=0 || status=$?
		echo "exit status: $status"
	} > "results/$name.txt"
	cat "results/$name.txt"
	echo
}

echo "--- input: sensor_readings.txt"
cat -A sensor_readings.txt
echo
run main
run example tests/example.txt
run crlf tests/crlf.txt
run empty_file tests/empty.txt
run no_valid tests/no_valid.txt
run no_newline tests/no_newline.txt
run edge_cases tests/edge_cases.txt
run missing_file tests/does_not_exist.txt
run read_error tests

# Large file: every 7th line is text, the others go from -10 to 119.
big=/tmp/sensor_big.txt
awk 'BEGIN { for (i = 1; i <= 20000; i++)
	if (i % 7 == 0) print "err" i; else print (i * 37) % 130 - 10 }' > "$big"
{
	echo "\$ wc -lc $big"
	wc -lc "$big"
	echo "--- expected (awk):"
	awk '{ t++ }
	     /^-?[0-9]+$/ && $1 >= 0 && $1 <= 100 { v++; s += $1;
		if (v == 1 || $1 < mn) mn = $1; if (v == 1 || $1 > mx) mx = $1; next }
	     { iv++ }
	     END { printf "Total records: %d\nValid measurements: %d\nInvalid measurements: %d\n", t, v, iv;
		   printf "Sum of valid measurements: %d\nMinimum measurement: %d\nMaximum measurement: %d\n", s, mn, mx }' "$big" > /tmp/expected.txt
	cat /tmp/expected.txt
	echo "--- ./sensor $big"
	./sensor "$big" > /tmp/actual.txt
	cat /tmp/actual.txt
	if cmp -s /tmp/expected.txt /tmp/actual.txt; then
		echo "RESULT: identical"
	else
		echo "RESULT: DIFFERENT"
	fi
} > results/verify.txt
rm -f "$big" /tmp/expected.txt /tmp/actual.txt
cat results/verify.txt

# Every system call the program makes (no C library: these are all ours)
strace ./sensor > /dev/null 2> results/strace.txt
cat results/strace.txt
