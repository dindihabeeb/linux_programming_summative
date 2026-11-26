"""Benchmark: sensor_processor (C) against py_sensor (pure Python).

    python3 benchmark.py > results/benchmark.md

Each function runs on 1,000,000 readings. The time is the best of 5 runs
(the least disturbed by other processes).
"""
import platform
import random
import timeit

import py_sensor
import sensor_processor as sp

N = 1_000_000
random.seed(1)
data = [round(random.gauss(25.0, 8.0), 2) for _ in range(N)]

CASES = [
    ("filter_readings(data, 10, 40)", "filter_readings", (data, 10.0, 40.0)),
    ("count_outliers(data, 10, 40)", "count_outliers", (data, 10.0, 40.0)),
    ("moving_average(data, 50)", "moving_average", (data, 50)),
    ("maximum_difference(data)", "maximum_difference", (data,)),
    ("sensor_summary(data)", "sensor_summary", (data,)),
]


def best(func, args):
    """Best time of 5 single calls, in milliseconds."""
    return min(timeit.repeat(lambda: func(*args), number=1, repeat=5)) * 1000


print("Python %s, %s, %d readings, best of 5 runs\n"
      % (platform.python_version(), platform.machine(), N))
print("| Function | Python (ms) | C (ms) | Speedup |")
print("|---|---:|---:|---:|")
for label, name, args in CASES:
    t_py = best(getattr(py_sensor, name), args)
    t_c = best(getattr(sp, name), args)
    print("| `%s` | %.1f | %.1f | **%.1fx** |" % (label, t_py, t_c, t_py / t_c))

print("\nValidation alone (both versions check every reading first):")
t_check = best(py_sensor._check, (data,))
print("Python `_check(data)`: %.1f ms" % t_check)
