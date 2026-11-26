# Project 3: Python C Extension for IoT Sensor Data Filtering and Analysis

Environment: Ubuntu 24.04 (Docker), AArch64, 2 CPUs, Python 3.12.3,
GCC 13.3.0. `./run.sh` builds the module and saves the output in
`results/`.

```sh
python3 setup.py build_ext --inplace
python3 test_sensor_processor.py
python3 benchmark.py
```

Needs `python3-dev` and `setuptools`.

| File | Content |
|---|---|
| `src/module.c` | The five functions, method table, module definition, `PyInit_sensor_processor` |
| `src/convert.c` | Checking the input and converting readings to C doubles |
| `src/calc.c` | Summation helper |
| `src/sensor_processor.h` | Shared types and prototypes |
| `setup.py` | Build configuration |
| `test_sensor_processor.py` | Test program |
| `py_sensor.py` | Same functions in pure Python, for comparison |
| `benchmark.py` | Timing on 1,000,000 readings |

## The five functions

| Function | Returns |
|---|---|
| `filter_readings(data, minimum, maximum)` | list of readings with `minimum <= x <= maximum` |
| `count_outliers(data, minimum, maximum)` | number of readings outside the range |
| `moving_average(data, window)` | list of averages of each window |
| `maximum_difference(data)` | `max - min` |
| `sensor_summary(data)` | dict with `samples`, `minimum`, `maximum`, `average`, `above_average` |

The brief's examples all pass (`results/test_output.txt`):

```
[PASS] filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == [25.0, 35.5]
[PASS] count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == 2
[PASS] moving_average([10.0, 20.0, 30.0, 40.0], 2) == [15.0, 25.0, 35.0]
[PASS] maximum_difference([10.0, 25.0, 40.0, 15.0]) == 30.0
[PASS] sensor_summary([10.0, 20.0, 30.0, 40.0]) == brief's dict
```

## Python C API structure

- Method table (`sensor_methods[]`): the Python name, C function, calling
  style and docstring for each function. Functions with several
  arguments use `METH_VARARGS` and `PyArg_ParseTuple`. The two with one
  argument use `METH_O`.
- Module definition (`struct PyModuleDef sensor_module`): name,
  docstring and method table.
- `PyInit_sensor_processor` is called on `import sensor_processor` and
  returns `PyModule_Create(&sensor_module)`.

## Converting Python objects to C values

- `data` must be a list or tuple, otherwise `TypeError`.
  `PySequence_Fast_ITEMS()` gives direct access to the items without
  copying.
- Each reading: a `float` is read with `PyFloat_AS_DOUBLE()`, an `int`
  with `PyLong_AsDouble()`. Anything else (including `bool`) gives
  `TypeError`. NaN and infinity give `ValueError`.
- `minimum`/`maximum` are read with `PyArg_ParseTuple(args, "Odd", ...)`,
  and `window` with `"On"`.

## Input validation and exceptions

| Case | Exception |
|---|---|
| `data` is not a list or tuple | `TypeError` |
| a reading is not a number | `TypeError` |
| a reading is NaN or infinite | `ValueError` |
| an int too large for a float | `OverflowError` |
| `minimum` or `maximum` not a number | `TypeError` |
| `minimum > maximum` or a NaN bound | `ValueError` |
| `window < 1` or `window > len(data)` | `ValueError` |
| `window` not an int | `TypeError` |
| `maximum_difference` / `sensor_summary` on empty data | `ValueError` |
| result too large for a double | `OverflowError` |

Empty input: `filter_readings([], ...)` returns `[]` and
`count_outliers([], ...)` returns `0`. `moving_average`,
`maximum_difference` and `sensor_summary` raise `ValueError` because
there is no valid window, minimum or maximum.

## Memory and reference management

- `data` and its items are borrowed references, so the code does not
  `Py_INCREF` or `Py_DECREF` them.
- New objects (`PyList_New`, `PyFloat_FromDouble`, `Py_BuildValue`) are
  either returned to Python or put in a list with `PyList_SET_ITEM`,
  which takes ownership.
- `filter_readings` counts the kept readings first, then creates the
  result list with the exact size. Readings that are already floats are
  reused (one `Py_INCREF`) instead of creating new objects.
- If an error happens after the result list is created,
  `Py_DECREF(result)` frees the list and everything in it.
- Sums, min and max use plain C doubles. No `malloc` is used.

Test (`results/test_output.txt`): every function is called 20,000 times
under `tracemalloc`:

```
traced memory growth over 20,000 rounds: 0 bytes
[PASS] reference count of a reading is unchanged
[PASS] no memory growth (< 1 KB)
```

## Numerical implementation

- `filter_readings` and `count_outliers` use `lo <= x && x <= hi`, so
  the bounds are inclusive.
- Min and max are found in one pass.
- Average: sum / n. The sum uses compensated (Neumaier) summation, which
  keeps the small rounding errors and adds them back, so the result
  stays accurate even with very large and very small values together.
- `above_average` counts readings strictly greater than the average.
- Moving average uses a sliding window: the first window sum is computed
  once, then each step adds the new value and subtracts the old one.

```
moving_average([1e+16, 1.0, 1.0, 1.0], 2):
  C (compensated sum)    -> [5000000000000000.0, 1.0, 1.0]
  Python (plain sum)     -> [5000000000000000.0, 0.0, 0.0]
```

The C and Python versions give the same results on 10,000 random
readings.

## Time complexity

| Function | Time | Extra memory |
|---|---|---|
| `filter_readings` | O(n) | O(k) for the result |
| `count_outliers` | O(n) | O(1) |
| `moving_average` | O(n) | O(n - w + 1) for the result |
| `maximum_difference` | O(n) | O(1) |
| `sensor_summary` | O(n) | O(1) |

## Performance

`benchmark.py`, 1,000,000 readings, best of 5 (`results/benchmark.md`):

| Function | Python (ms) | C (ms) | Speedup |
|---|---:|---:|---:|
| `filter_readings` | 79.0 | 4.9 | 16.1x |
| `count_outliers` | 75.2 | 2.4 | 31.9x |
| `moving_average` | 105.7 | 18.8 | 5.6x |
| `maximum_difference` | 72.3 | 1.9 | 38.9x |
| `sensor_summary` | 97.7 | 9.6 | 10.1x |

Why C is faster:

- Python runs several bytecode instructions per loop step. In C the loop
  is a few machine instructions.
- In Python every `+` or `-` creates a new float object. In C the values
  are plain doubles in registers.
- Python checks types on every operation. The C code checks each reading
  once.

`moving_average` and `filter_readings` gain less because they still
have to create Python objects for their results.

## Test program

`test_sensor_processor.py` creates sample readings, calls all five
functions and prints the results:

```
readings = [21.5, 22.0, 23.4, 85.0, 22.8, -40.0, 24.1, 23.9, 22.7, 21.9]
acceptable range = [0.0, 50.0]
filter_readings    -> [21.5, 22.0, 23.4, 22.8, 24.1, 23.9, 22.7, 21.9]
count_outliers     -> 2
moving_average(3)  -> [22.3, 43.4667, 43.7333, 22.6, 2.3, 2.6667, 23.5667, 22.8333]
maximum_difference -> 125.0
sensor_summary     -> {'samples': 10, 'minimum': -40.0, 'maximum': 85.0, 'average': 22.73, 'above_average': 5}
```

It then runs 45 checks: the brief's examples, empty input, invalid
input, boundary cases, comparison with the Python version and the memory
check.

```
  [PASS] window = 0 -> ValueError: window must be between 1 and the number of readings (10), got 0
  [PASS] a reading is a string -> TypeError: reading 1 must be a float or int, not str
  [PASS] minimum > maximum -> ValueError: minimum (50) must not be greater than maximum (0)
  ...
45 passed, 0 failed
```
