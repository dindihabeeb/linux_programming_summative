# Project 3: Python C Extension for IoT Sensor Data Filtering and Analysis

**Environment:** Ubuntu 24.04 (Docker), AArch64, 2 vCPUs, Python 3.12.3,
GCC 13.3.0. **Evidence:** `./run.sh` builds the module and saves
`results/build.txt`, `results/test_output.txt` and
`results/benchmark.md`.

```sh
python3 setup.py build_ext --inplace     # builds sensor_processor.cpython-312-<platform>.so
python3 test_sensor_processor.py         # the test program (45 checks)
python3 benchmark.py                     # C against pure Python
```

This needs `python3-dev` (for `Python.h`) and `setuptools`. `setup.py`
compiles with `-O2 -Wall -Wextra -Werror -ffp-contract=off
-fvisibility=hidden`.

| File | Content |
|---|---|
| `src/module.c` | The five functions, the method table, the module definition, `PyInit_sensor_processor` |
| `src/convert.c` | Python → C: checking `data` and converting each reading; range checks |
| `src/calc.c` | Compensated (Neumaier) summation |
| `src/sensor_processor.h` | Shared types and prototypes |
| `setup.py` | setuptools build configuration |
| `test_sensor_processor.py` | The test program required by the brief |
| `py_sensor.py` | The same five functions in pure Python (reference and benchmark baseline) |
| `benchmark.py` | Timing on 1,000,000 readings |

## The five functions

| Function | Returns | Formula |
|---|---|---|
| `filter_readings(data, minimum, maximum)` | new `list` of floats | every `x` with `minimum ≤ x ≤ maximum`, in order |
| `count_outliers(data, minimum, maximum)` | `int` | number of `x` with `x < minimum` or `x > maximum` |
| `moving_average(data, window)` | new `list` of `n − w + 1` floats | `avg[k] = (x[k] + … + x[k+w−1]) / w` |
| `maximum_difference(data)` | `float` | `max(data) − min(data)` |
| `sensor_summary(data)` | `dict` | `samples = n`, `minimum`, `maximum`, `average = Σx / n`, `above_average = count(x > average)` |

The examples from the brief all give the expected results
(`results/test_output.txt`, section 2):

```
[PASS] filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == [25.0, 35.5]
[PASS] count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0) == 2
[PASS] moving_average([10.0, 20.0, 30.0, 40.0], 2) == [15.0, 25.0, 35.0]
[PASS] maximum_difference([10.0, 25.0, 40.0, 15.0]) == 30.0
[PASS] sensor_summary([10.0, 20.0, 30.0, 40.0]) == brief's dict
```

## Python C API structure

- **Method table** (`sensor_methods[]`): each entry gives the Python
  name, the C function, the calling convention and the docstring. The
  three functions with several arguments use `METH_VARARGS` (they get a
  tuple and unpack it with `PyArg_ParseTuple`). `maximum_difference` and
  `sensor_summary` take a single argument, so they use `METH_O`: the
  object is passed directly and no argument tuple is built.
- **Module definition** (`struct PyModuleDef sensor_module`): the module
  name, its docstring, `-1` (no per-module state), and the method table.
- **Initialization** (`PyInit_sensor_processor`): Python calls it on
  `import sensor_processor`. The name must be `PyInit_` + the module
  name. It returns `PyModule_Create(&sensor_module)`. With
  `-fvisibility=hidden` it is the only symbol the `.so` exports.

`help(sensor_processor)` shows the five functions with their docstrings
(`results/build.txt`).

## From Python objects to C values

- **The data argument.** `get_readings()` accepts only a `list` or a
  `tuple` (`PyList_Check` / `PyTuple_Check`); anything else raises
  `TypeError`. Then `PySequence_Fast_ITEMS()` returns the **C array of
  `PyObject *` that the list or tuple already stores internally**. No copy
  is made, nothing is allocated, and no reference is taken: the C code
  walks that array directly.
- **Each reading.** `reading_value()` converts one element:
  - `float` → `PyFloat_AS_DOUBLE()`, which reads the C `double` stored
    inside the object, with no function call and no possible error;
  - `int` → `PyLong_AsDouble()`, which raises `OverflowError` for an int
    too large for a double (for example `10**400`);
  - `bool` is refused even though it is a subclass of `int` (`True` is
    not a sensor reading); any other type raises `TypeError`;
  - NaN and ±infinity are refused with `ValueError`: they would make every
    comparison and the average meaningless.
- **Scalar arguments.** `PyArg_ParseTuple(args, "Odd", ...)` converts
  `minimum`/`maximum` to C doubles (`TypeError` if not numbers), and
  `"On"` converts `window` to a `Py_ssize_t` (`TypeError` for a float).
- **Second passes.** When a function reads the data a second time, the
  values were already checked, so `reading_fast()` (an inline function)
  converts them without any checks.

## Input validation and exceptions

| Situation | Exception |
|---|---|
| `data` is not a list or tuple (string, set, `None`, …) | `TypeError` |
| a reading is not an `int`/`float` (string, `None`, `bool`) | `TypeError`, with the index of the reading |
| a reading is NaN or infinite | `ValueError` |
| an `int` reading too large for a float | `OverflowError` |
| `minimum` or `maximum` not a number / missing | `TypeError` (from `PyArg_ParseTuple`) |
| `minimum` or `maximum` is NaN, or `minimum > maximum` | `ValueError` |
| `window < 1` or `window > len(data)` | `ValueError` |
| `window` not an integer | `TypeError` |
| `maximum_difference` / `sensor_summary` on empty data | `ValueError` (no minimum or maximum exists) |
| result does not fit in a double (`1e308 − (−1e308)`) | `OverflowError` |

**Empty input** is not always an error. `filter_readings([], ...)`
returns `[]` and `count_outliers([], ...)` returns `0`, which are
meaningful answers. `moving_average([], w)` fails because no window
`1 ≤ w ≤ 0` exists. The other two functions fail because the minimum
and maximum of nothing do not exist.

Infinite **bounds** are allowed (`count_outliers(data, -inf, inf)` means
"no limit"). Only NaN bounds are refused, since every comparison with
NaN is false.

## Memory and reference management

Every reference is either **borrowed** (used but not owned) or **new**
(owned, and must be handed over or released):

- The arguments and the items of `data` are **borrowed**. The argument
  tuple keeps `data` alive for the whole call, and the list keeps its
  items alive, so the C code never `Py_INCREF`s or `Py_DECREF`s them.
- `PyList_New`, `PyFloat_FromDouble`, `PyLong_FromSsize_t` and
  `Py_BuildValue` return **new** references. Each one is either returned
  to Python, which then owns it, or stored with `PyList_SET_ITEM`, which
  **steals** the reference: the list now owns it.
- **`filter_readings` reuses objects.** A kept reading that is already a
  `float` is put in the result list **as the same object**: one
  `Py_INCREF`, no new allocation. The test checks it with `is`. Only an
  `int` reading needs a new float.
- **Exact sizes.** `filter_readings` counts the kept readings in its
  first pass, so `PyList_New(kept)` allocates the result once with the
  right size. A list grown with `append` would be reallocated as it
  grows. `moving_average` knows its size (`n − w + 1`) in advance.
- **Errors after an allocation.** If a reading turns out to be invalid
  (or memory runs out) after the result list was created,
  `Py_DECREF(result)` frees the list and every item already in it. The
  slots not yet filled are `NULL`, which the list deallocator skips.
- **Sum and min/max** need O(1) memory: a few C `double`s on the stack.
  No C array is ever allocated (no `malloc`/`PyMem_Malloc`).
- `sensor_summary` builds the dict and its five values in **one**
  `Py_BuildValue("{s:n,s:d,s:d,s:d,s:n}", ...)` call, which manages all
  the intermediate references itself.

**Evidence** (`results/test_output.txt`, section 5): after a warm-up,
every function (plus two calls that raise an exception) is called
**20,000 times** under `tracemalloc`:

```
traced memory growth over 20,000 rounds: 0 bytes
[PASS] reference count of a reading is unchanged
[PASS] no memory growth (< 1 KB)
```

Leaking even one float per call would show about 3.4 MB here, and a
missing or extra `Py_INCREF` on a reading would change its reference
count.

## Numerical implementation and accuracy

- **Comparisons** (`filter_readings`, `count_outliers`): `lo <= x && x <= hi`
  on C doubles, so the bounds are inclusive. `count_outliers` counts
  exactly the readings that `filter_readings` drops.
- **Min and max**: one pass, keeping the smallest and largest value seen
  (the first reading starts both).
- **Mean**: `average = Σx / n`. The sum uses **Neumaier compensated
  summation** (`calc.c`). Adding doubles of very different sizes loses
  the low bits of the smaller one (`1e16 + 1 == 1e16` in double
  precision). After each addition `t = sum + x`, the lost part is
  recovered exactly as `(sum − t) + x` (or `(x − t) + sum` when `x` is
  the larger one) and accumulated in `c`; the result is `sum + c`. The
  error stays around one rounding error however many readings are
  added, instead of growing with `n`. The cost is a few extra additions
  per value.
- **`above_average`** needs the mean first, so it is a second pass:
  `count(x > mean)`, strictly greater.
- **Moving average, sliding window:** the first window sum is computed
  once; each next window adds the entering value and subtracts the
  leaving one: `S(k) = S(k−1) + x[k+w−1] − x[k−1]`. Adding **and
  subtracting** the same values is exactly where a plain running sum
  drifts, so the running sum is also compensated. The test shows the
  difference:

  ```
  moving_average([1e+16, 1.0, 1.0, 1.0], 2):
    C (compensated sum)    -> [5000000000000000.0, 1.0, 1.0]
    Python (plain sum)     -> [5000000000000000.0, 0.0, 0.0]     <- wrong: [1,1] averages to 1
  moving_average(window=50) largest error vs exact math.fsum: C 0, Python plain sum 1.42e-13
  ```

  On 10,000 realistic readings the C results are **exactly equal** to the
  correctly rounded `math.fsum` of each window.
- `-ffp-contract=off` stops GCC from fusing `a*b + c` into one FMA
  instruction, which would change the roundings that the compensated sum
  depends on.
- **Overflow:** with finite readings, a sum or `max − min` can still
  exceed the double range (about 1.8e308). This is detected with
  `isfinite()` and reported as `OverflowError`, never returned as `inf`.

The C and pure-Python versions return the same results on 10,000 random
readings with injected outliers (section 4 of the test output); the
averages agree to 1e-12.

## Time complexity

`n = len(data)`, `w = window`, `k` = number of readings kept.

| Function | Time | Extra memory | Notes |
|---|---|---|---|
| `filter_readings` | **O(n)**: 2 passes | O(k): the result list only | Pass 1 checks and counts, pass 2 fills a list of exact size |
| `count_outliers` | **O(n)**: 1 pass | O(1) | |
| `moving_average` | **O(n)**: 1 pass | O(n − w + 1): the result list | Sliding window: O(1) per window, independent of `w` (summing every window again would be O(n·w)) |
| `maximum_difference` | **O(n)**: 1 pass | O(1) | |
| `sensor_summary` | **O(n)**: 2 passes | O(1) | Pass 2 (count above the mean) needs the mean from pass 1 |

Each function must look at every reading at least once, so O(n) is the
best possible.

## Performance

`benchmark.py`, 1,000,000 readings, best of 5 runs (`results/benchmark.md`):

| Function | Python (ms) | C (ms) | Speedup |
|---|---:|---:|---:|
| `filter_readings(data, 10, 40)` | 79.0 | 4.9 | **16.1x** |
| `count_outliers(data, 10, 40)` | 75.2 | 2.4 | **31.9x** |
| `moving_average(data, 50)` | 105.7 | 18.8 | **5.6x** |
| `maximum_difference(data)` | 72.3 | 1.9 | **38.9x** |
| `sensor_summary(data)` | 97.7 | 9.6 | **10.1x** |

The Python version uses the same algorithms (including the O(n) sliding
window), so the difference comes only from where the loop runs.

**Why C is faster on large datasets:**

- **No interpreter per element.** Each step of a Python loop is several
  bytecode instructions (`FOR_ITER`, `LOAD_FAST`, `COMPARE_OP`, …), each
  dispatched by the interpreter. In C the loop body is a handful of
  machine instructions.
- **No objects for intermediate values.** In Python, `total += x` or
  `x - mean` creates a new float object (allocate, initialise, free
  later). In C they are plain `double`s in registers.
- **No dynamic type checks.** Python checks the types of the operands of
  every `<` and `+`. The C code checks the type of each reading once, then
  works on raw doubles.
- **Direct memory access.** The readings are read from the list's
  internal array, `PyFloat_AS_DOUBLE` is a single memory load, and the
  values are visited in order, which is cache friendly.
- **Validation is cheap in C.** In the Python version, checking that
  every reading is a finite number (`_check`) alone takes **60.4 ms**,
  most of each Python function's time. In C the same check is fused into
  the first pass for almost nothing.

The speedup is smaller where the work is dominated by **creating Python
objects**, which costs the same from C. `moving_average` must create
about 1,000,000 new float objects for its result, so it is only 5.6×
faster, and `filter_readings` must build a list. The functions that
return one number (`maximum_difference`, `count_outliers`) gain the
most (32-39×). For the greatest gains on very large datasets, the data
should stay in C memory (an `array('d')` or NumPy buffer) instead of a
list of Python float objects. The brief asks for lists and tuples, so
that is what this module accepts.

## Test program

`test_sensor_processor.py` imports `sensor_processor`, creates sample
greenhouse readings, calls all five functions and displays the results:

```
readings = [21.5, 22.0, 23.4, 85.0, 22.8, -40.0, 24.1, 23.9, 22.7, 21.9]
acceptable range = [0.0, 50.0]
filter_readings    -> [21.5, 22.0, 23.4, 22.8, 24.1, 23.9, 22.7, 21.9]
count_outliers     -> 2
moving_average(3)  -> [22.3, 43.4667, 43.7333, 22.6, 2.3, 2.6667, 23.5667, 22.8333]
maximum_difference -> 125.0
sensor_summary     -> {'samples': 10, 'minimum': -40.0, 'maximum': 85.0, 'average': 22.73, 'above_average': 5}
```

It then runs **45 checks**, all passing: the brief's examples; **empty
input** for all five functions; **17 invalid inputs** (wrong container,
wrong element types, NaN/inf, a huge int, bad range, bad window);
**boundary conditions** (inclusive bounds, `minimum == maximum`,
infinite bounds, ints in, floats out, one reading, `window = 1` and
`window = len(data)`, all-equal readings, negative readings); equality
with the pure-Python version; and the reference/memory check.

```
  [PASS] window = 0 -> ValueError: window must be between 1 and the number of readings (10), got 0
  [PASS] a reading is a string -> TypeError: reading 1 must be a float or int, not str
  [PASS] minimum > maximum -> ValueError: minimum (50) must not be greater than maximum (0)
  ...
45 passed, 0 failed
```
