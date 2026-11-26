"""Test program for the sensor_processor C extension.

    python3 setup.py build_ext --inplace
    python3 test_sensor_processor.py

1. Calls the five functions on sample readings and shows the results.
2. Checks the examples given in the brief.
3. Tests empty input, invalid inputs and boundary conditions.
4. Compares the C results with the pure Python version (py_sensor) on
   10,000 random readings.
5. Checks that repeated calls leak no references or memory.
"""
import gc
import math
import random
import sys
import tracemalloc

import py_sensor
import sensor_processor as sp

passed = failed = 0


def check(label, ok):
    """Prints one PASS/FAIL line and counts it."""
    global passed, failed
    if ok:
        passed += 1
    else:
        failed += 1
    print("  [%s] %s" % ("PASS" if ok else "FAIL", label))


def expect_error(label, exc_type, func, *args):
    """Calls func(*args) and checks that it raises exc_type."""
    try:
        result = func(*args)
    except exc_type as e:
        check("%s -> %s: %s" % (label, exc_type.__name__, e), True)
    except Exception as e:  # wrong exception type
        check("%s -> unexpected %s: %s" % (label, type(e).__name__, e), False)
    else:
        check("%s -> no error, returned %r" % (label, result), False)


def section(title):
    print("\n=== %s ===" % title)


# ---------------------------------------------------------------------
section("1. Sample readings (greenhouse temperature, degrees C)")
readings = [21.5, 22.0, 23.4, 85.0, 22.8, -40.0, 24.1, 23.9, 22.7, 21.9]
low, high = 0.0, 50.0
print("readings =", readings)
print("acceptable range = [%s, %s]" % (low, high))
print("filter_readings    ->", sp.filter_readings(readings, low, high))
print("count_outliers     ->", sp.count_outliers(readings, low, high))
print("moving_average(3)  ->",
      [round(x, 4) for x in sp.moving_average(readings, 3)])
print("maximum_difference ->", sp.maximum_difference(readings))
print("sensor_summary     ->", sp.sensor_summary(readings))
print("tuple input works  ->", sp.sensor_summary(tuple(readings)))

# ---------------------------------------------------------------------
section("2. Examples from the brief")
check("filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == [25.0, 35.5]",
      sp.filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == [25.0, 35.5])
check("count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == 2",
      sp.count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == 2)
check("moving_average([10.0, 20.0, 30.0, 40.0], 2) == [15.0, 25.0, 35.0]",
      sp.moving_average([10.0, 20.0, 30.0, 40.0], 2) == [15.0, 25.0, 35.0])
check("maximum_difference([10.0, 25.0, 40.0, 15.0]) == 30.0",
      sp.maximum_difference([10.0, 25.0, 40.0, 15.0]) == 30.0)
check("sensor_summary([10.0, 20.0, 30.0, 40.0]) == brief's dict",
      sp.sensor_summary([10.0, 20.0, 30.0, 40.0]) ==
      {"samples": 4, "minimum": 10.0, "maximum": 40.0,
       "average": 25.0, "above_average": 2})

# ---------------------------------------------------------------------
section("3a. Empty input")
check("filter_readings([], 0, 10) == []", sp.filter_readings([], 0, 10) == [])
check("count_outliers((), 0, 10) == 0", sp.count_outliers((), 0, 10) == 0)
expect_error("moving_average([], 1)", ValueError, sp.moving_average, [], 1)
expect_error("maximum_difference([])", ValueError, sp.maximum_difference, [])
expect_error("sensor_summary(())", ValueError, sp.sensor_summary, ())

section("3b. Invalid data")
expect_error("data is a string", TypeError, sp.sensor_summary, "12,13")
expect_error("data is a set", TypeError, sp.count_outliers, {1.0}, 0, 5)
expect_error("data is None", TypeError, sp.maximum_difference, None)
expect_error("a reading is a string", TypeError,
             sp.filter_readings, [1.0, "2.0", 3.0], 0, 5)
expect_error("a reading is None", TypeError, sp.sensor_summary, [1.0, None])
expect_error("a reading is a bool", TypeError, sp.sensor_summary, [1.0, True])
expect_error("a reading is NaN", ValueError,
             sp.moving_average, [1.0, float("nan"), 3.0], 2)
expect_error("a reading is infinity", ValueError,
             sp.maximum_difference, [1.0, float("inf")])
expect_error("an int too big for a float", OverflowError,
             sp.sensor_summary, [1.0, 10 ** 400])

section("3c. Invalid range and window arguments")
expect_error("minimum > maximum", ValueError,
             sp.filter_readings, readings, 50.0, 0.0)
expect_error("minimum is NaN", ValueError,
             sp.count_outliers, readings, float("nan"), 10.0)
expect_error("maximum is a string", TypeError,
             sp.filter_readings, readings, 0.0, "50")
expect_error("missing maximum", TypeError, sp.count_outliers, readings, 0.0)
expect_error("window = 0", ValueError, sp.moving_average, readings, 0)
expect_error("window = -3", ValueError, sp.moving_average, readings, -3)
expect_error("window > len(data)", ValueError,
             sp.moving_average, readings, len(readings) + 1)
expect_error("window is a float", TypeError, sp.moving_average, readings, 2.5)

section("3d. Boundary conditions")
check("range bounds are inclusive: filter([20.0, 40.0], 20, 40) keeps both",
      sp.filter_readings([20.0, 40.0], 20.0, 40.0) == [20.0, 40.0])
check("bounds equal: filter([5.0, 5.0, 6.0], 5, 5) == [5.0, 5.0]",
      sp.filter_readings([5.0, 5.0, 6.0], 5.0, 5.0) == [5.0, 5.0])
check("infinite bounds: count_outliers(readings, -inf, inf) == 0",
      sp.count_outliers(readings, -math.inf, math.inf) == 0)
check("ints are accepted and returned as floats",
      sp.filter_readings([1, 2, 30], 0, 10) == [1.0, 2.0]
      and all(type(x) is float for x in sp.filter_readings([1, 2], 0, 10)))
check("one reading: maximum_difference([7.5]) == 0.0",
      sp.maximum_difference([7.5]) == 0.0)
check("window = 1 returns the readings",
      sp.moving_average([1.0, 2.0, 3.0], 1) == [1.0, 2.0, 3.0])
check("window = len(data) returns one value (the mean)",
      sp.moving_average([1.0, 2.0, 3.0], 3) == [2.0])
check("all readings equal: above_average == 0",
      sp.sensor_summary([4.0] * 5)["above_average"] == 0)
check("negative readings: summary of [-5, -1, -3]",
      sp.sensor_summary([-5, -1, -3]) == {"samples": 3, "minimum": -5.0,
                                           "maximum": -1.0, "average": -3.0,
                                           "above_average": 1})
check("filter returns the same float objects (no new allocation)",
      all(a is b for a, b in zip(sp.filter_readings(readings, low, high),
                                 [x for x in readings if low <= x <= high])))
big_small = [1e16, 1.0, 1.0, 1.0]
print("  moving_average(%s, 2):" % big_small)
print("    C (compensated sum)    ->", sp.moving_average(big_small, 2))
print("    Python (plain sum)     ->", py_sensor.moving_average(big_small, 2))
check("compensated sliding sum stays exact: last window [1.0, 1.0] -> 1.0",
      sp.moving_average(big_small, 2)[-1] == 1.0)

# ---------------------------------------------------------------------
section("4. C results equal the pure Python results (10,000 random readings)")
random.seed(7)
data = [round(random.gauss(25.0, 8.0), 2) for _ in range(10000)]
data[::97] = [random.choice([-50.0, 150.0, 999.9])] * len(data[::97])
check("filter_readings", sp.filter_readings(data, 10, 40) ==
      py_sensor.filter_readings(data, 10, 40))
check("count_outliers", sp.count_outliers(data, 10, 40) ==
      py_sensor.count_outliers(data, 10, 40))
exact = [math.fsum(data[k:k + 50]) / 50 for k in range(len(data) - 49)]
c_err = max(abs(a - b) for a, b in zip(sp.moving_average(data, 50), exact))
py_err = max(abs(a - b) for a, b in
             zip(py_sensor.moving_average(data, 50), exact))
print("  moving_average(window=50) largest error vs exact math.fsum:"
      " C %.3g, Python plain sum %.3g" % (c_err, py_err))
check("moving_average within 1e-12 of the exact window means", c_err < 1e-12)
check("maximum_difference", sp.maximum_difference(data) ==
      py_sensor.maximum_difference(data))
c_sum, py_sum = sp.sensor_summary(data), py_sensor.sensor_summary(data)
check("sensor_summary (average within 1e-12)",
      all(c_sum[k] == py_sum[k] for k in
          ("samples", "minimum", "maximum", "above_average"))
      and math.isclose(c_sum["average"], py_sum["average"], rel_tol=1e-12))

# ---------------------------------------------------------------------
section("5. References and memory after 20,000 calls of every function")
sample = [float(x) for x in range(100)]
mixed = [1, 2.5, "bad"]


def call_all():
    """One call of every function, plus two calls that raise."""
    sp.filter_readings(sample, 10, 90)
    sp.count_outliers(sample, 10, 90)
    sp.moving_average(sample, 7)
    sp.maximum_difference(sample)
    sp.sensor_summary(sample)
    for bad_call in (lambda: sp.moving_average(sample, 0),
                     lambda: sp.moving_average(mixed, 2)):
        try:
            bad_call()
        except (ValueError, TypeError):
            pass


ref_before = sys.getrefcount(sample[50])
tracemalloc.start()
for _ in range(2000):         # warm-up: let caches and free lists fill
    call_all()
gc.collect()
before = tracemalloc.get_traced_memory()[0]
for _ in range(20000):
    call_all()
gc.collect()
growth = tracemalloc.get_traced_memory()[0] - before
tracemalloc.stop()
print("  traced memory growth over 20,000 rounds: %d bytes" % growth)
print("  (leaking one float per call would be about 20000 * 7 * 24 ="
      " 3.4 MB)")
check("reference count of a reading is unchanged",
      sys.getrefcount(sample[50]) == ref_before)
check("no memory growth (< 1 KB)", growth < 1024)

print("\n%d passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
