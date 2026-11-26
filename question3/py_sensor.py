"""Pure Python version of sensor_processor.

This is the "current Python application" of the scenario: the same five
functions written with ordinary Python loops. It is used as the reference
to check the C results and as the baseline of the benchmark.
"""
import math


def _check(data):
    if not isinstance(data, (list, tuple)):
        raise TypeError("data must be a list or tuple of numbers, not "
                        + type(data).__name__)
    for i, x in enumerate(data):
        if isinstance(x, bool) or not isinstance(x, (int, float)):
            raise TypeError("reading %d must be a float or int, not %s"
                            % (i, type(x).__name__))
        if not math.isfinite(x):
            raise ValueError("reading %d is not a finite number" % i)


def _check_range(minimum, maximum):
    if math.isnan(minimum) or math.isnan(maximum):
        raise ValueError("minimum and maximum must not be NaN")
    if minimum > maximum:
        raise ValueError("minimum must not be greater than maximum")


def filter_readings(data, minimum, maximum):
    _check(data)
    _check_range(minimum, maximum)
    return [float(x) for x in data if minimum <= x <= maximum]


def count_outliers(data, minimum, maximum):
    _check(data)
    _check_range(minimum, maximum)
    return sum(1 for x in data if x < minimum or x > maximum)


def moving_average(data, window):
    _check(data)
    if not 1 <= window <= len(data):
        raise ValueError("window must be between 1 and the number of readings")
    # Same O(n) sliding window as the C version (plain float sum)
    total = float(sum(data[:window]))
    result = [total / window]
    for i in range(window, len(data)):
        total += data[i] - data[i - window]
        result.append(total / window)
    return result


def maximum_difference(data):
    _check(data)
    if not data:
        raise ValueError("maximum_difference() needs at least one reading")
    return float(max(data) - min(data))


def sensor_summary(data):
    _check(data)
    if not data:
        raise ValueError("sensor_summary() needs at least one reading")
    mean = math.fsum(data) / len(data)
    return {"samples": len(data), "minimum": float(min(data)),
            "maximum": float(max(data)), "average": mean,
            "above_average": sum(1 for x in data if x > mean)}
