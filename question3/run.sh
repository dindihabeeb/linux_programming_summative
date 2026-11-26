#!/bin/sh
# Builds the extension, runs the test program and the benchmark.
# Run on GNU/Linux with python3-dev and setuptools, from question3.
#
#   results/build.txt         compiler output (warnings are errors)
#   results/test_output.txt   output of test_sensor_processor.py
#   results/benchmark.md      C against pure Python, 1,000,000 readings
set -e

mkdir -p results
python3 setup.py build_ext --inplace > results/build.txt 2>&1
python3 -c "import sensor_processor as sp; print(sp.__file__); help(sp)" \
	| head -40 >> results/build.txt
python3 test_sensor_processor.py | tee results/test_output.txt
python3 benchmark.py | tee results/benchmark.md
