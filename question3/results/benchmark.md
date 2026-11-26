Python 3.12.3, aarch64, 1000000 readings, best of 5 runs

| Function | Python (ms) | C (ms) | Speedup |
|---|---:|---:|---:|
| `filter_readings(data, 10, 40)` | 79.0 | 4.9 | **16.1x** |
| `count_outliers(data, 10, 40)` | 75.2 | 2.4 | **31.9x** |
| `moving_average(data, 50)` | 105.7 | 18.8 | **5.6x** |
| `maximum_difference(data)` | 72.3 | 1.9 | **38.9x** |
| `sensor_summary(data)` | 97.7 | 9.6 | **10.1x** |

Validation alone (both versions check every reading first):
Python `_check(data)`: 60.4 ms
