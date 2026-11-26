#!/bin/sh
# Builds the reservation system, runs it and saves the evidence.
# Run on GNU/Linux from the question4 folder. Each run takes about 46 s.
#
#   results/output.txt     terminal output of a normal run (seed 13)
#   results/helgrind.txt   the same run under valgrind --tool=helgrind,
#                          which reports data races and lock misuse
#   results/memcheck.txt   the same run under valgrind memcheck (leaks)
set -e

make
mkdir -p results

./library | tee results/output.txt
cp reservations.log results/reservations.log

valgrind --tool=helgrind ./library > /dev/null 2> results/helgrind.txt
valgrind --leak-check=full ./library > /dev/null 2> results/memcheck.txt

echo
echo "helgrind: $(grep 'ERROR SUMMARY' results/helgrind.txt)"
echo "memcheck: $(grep -E 'ERROR SUMMARY|in use at exit' results/memcheck.txt | tr '\n' ' ')"
