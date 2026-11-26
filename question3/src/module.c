#include "sensor_processor.h"
#include <math.h>

/*
 * sensor_processor - filtering and statistics of sensor readings in C.
 *
 * Every function takes `data`, a list or tuple of floats/ints. The values
 * are read in place from the list/tuple (see get_readings in convert.c);
 * all loops and arithmetic run in C, never in the Python interpreter.
 *
 * Reference counting rules used in this file:
 *  - Arguments and the items of `data` are BORROWED references: they are
 *    used during the call but never DECREF'd here.
 *  - PyList_New, PyFloat_FromDouble, PyLong_FromSsize_t, Py_BuildValue
 *    return NEW references. Each one is either returned to Python (the
 *    caller then owns it) or handed to a list with PyList_SET_ITEM, which
 *    "steals" it (the list owns it now).
 *  - On an error after a list was created, Py_DECREF(list) frees the list
 *    and every item already put in it; slots not yet filled are NULL,
 *    which the list deallocator skips.
 */

/**
 * sp_filter_readings - filter_readings(data, minimum, maximum) -> list
 * @self: the module (unused)
 * @args: (data, minimum, maximum)
 *
 * Description: keeps the readings with minimum <= x <= maximum, in their
 * original order. Pass 1 checks every element and counts the readings to
 * keep, so the result list is created once with its exact size (no
 * resizing). Pass 2 fills it. A kept float is the SAME object as in the
 * input (Py_INCREF, no new allocation); a kept int becomes a new float so
 * the result is always a list of floats.
 * Time O(n), extra memory O(k) for the k readings kept.
 *
 * Return: a new list, or NULL with an exception set
 */
static PyObject *sp_filter_readings(PyObject *self, PyObject *args)
{
	PyObject *data, *result, *item;
	readings_t r;
	double lo, hi, x;
	Py_ssize_t i, j = 0, kept = 0;

	(void)self;
	if (!PyArg_ParseTuple(args, "Odd:filter_readings", &data, &lo, &hi) ||
	    !get_readings(data, &r) || !check_range(lo, hi))
		return (NULL);
	for (i = 0; i < r.n; i++)
	{
		if (!reading_value(r.items[i], i, &x))
			return (NULL);
		if (x >= lo && x <= hi)
			kept++;
	}
	result = PyList_New(kept);
	if (!result)
		return (NULL);
	/* No Python code can run in this loop, so the input cannot change */
	for (i = 0; i < r.n && j < kept; i++)
	{
		item = r.items[i];
		x = reading_fast(item);
		if (x < lo || x > hi)
			continue;
		if (PyFloat_CheckExact(item))
			Py_INCREF(item);		/* share the float */
		else if (!(item = PyFloat_FromDouble(x)))
		{
			Py_DECREF(result);
			return (NULL);
		}
		PyList_SET_ITEM(result, j++, item);	/* list takes the ref */
	}
	return (result);
}

/**
 * sp_count_outliers - count_outliers(data, minimum, maximum) -> int
 * @self: the module (unused)
 * @args: (data, minimum, maximum)
 *
 * Description: counts the readings with x < minimum or x > maximum, the
 * complement of filter_readings. One pass, no allocation except the
 * returned int. Time O(n), extra memory O(1).
 *
 * Return: a new int, or NULL with an exception set
 */
static PyObject *sp_count_outliers(PyObject *self, PyObject *args)
{
	PyObject *data;
	readings_t r;
	double lo, hi, x;
	Py_ssize_t i, outliers = 0;

	(void)self;
	if (!PyArg_ParseTuple(args, "Odd:count_outliers", &data, &lo, &hi) ||
	    !get_readings(data, &r) || !check_range(lo, hi))
		return (NULL);
	for (i = 0; i < r.n; i++)
	{
		if (!reading_value(r.items[i], i, &x))
			return (NULL);
		if (x < lo || x > hi)
			outliers++;
	}
	return (PyLong_FromSsize_t(outliers));
}

/**
 * sp_moving_average - moving_average(data, window) -> list
 * @self: the module (unused)
 * @args: (data, window)
 *
 * Description: result[k] = (x[k] + ... + x[k + w - 1]) / w for
 * k = 0 .. n - w, so the result has n - w + 1 values.
 * Sliding window: the sum of the first window is computed once; then each
 * step adds the value entering the window and subtracts the one leaving
 * it: S(k) = S(k-1) + x[k+w-1] - x[k-1]. Each step is O(1), so the whole
 * function is O(n) instead of O(n * w) for summing every window again.
 * The running sum is compensated (ksum_t) so the error does not grow
 * with n. Extra memory: the result list only, O(n - w + 1).
 * Valid windows: 1 <= window <= len(data).
 *
 * Return: a new list, or NULL with an exception set
 */
static PyObject *sp_moving_average(PyObject *self, PyObject *args)
{
	PyObject *data, *result, *avg;
	readings_t r;
	Py_ssize_t w, i;
	ksum_t s;
	double x;

	(void)self;
	if (!PyArg_ParseTuple(args, "On:moving_average", &data, &w) ||
	    !get_readings(data, &r))
		return (NULL);
	if (w < 1 || w > r.n)
	{
		PyErr_Format(PyExc_ValueError,
			     "window must be between 1 and the number of readings (%zd), got %zd",
			     r.n, w);
		return (NULL);
	}
	result = PyList_New(r.n - w + 1);
	if (!result)
		return (NULL);
	ksum_init(&s);
	for (i = 0; i < r.n; i++)
	{
		if (!reading_value(r.items[i], i, &x))
			break;
		ksum_add(&s, x);			/* value entering */
		if (i >= w)				/* value leaving */
			ksum_add(&s, -reading_fast(r.items[i - w]));
		if (i < w - 1)				/* first window not full */
			continue;
		avg = PyFloat_FromDouble(ksum_value(&s) / (double)w);
		if (!avg)
			break;
		PyList_SET_ITEM(result, i - w + 1, avg);
	}
	if (i < r.n)		/* stopped early: an exception is set */
	{
		Py_DECREF(result);
		return (NULL);
	}
	return (result);
}

/**
 * sp_maximum_difference - maximum_difference(data) -> float
 * @self: the module (unused)
 * @data: the readings
 *
 * Description: max(data) - min(data), found in one pass that keeps the
 * smallest and largest value seen. Time O(n), extra memory O(1).
 * Empty data has no minimum or maximum, so it raises ValueError.
 *
 * Return: a new float, or NULL with an exception set
 */
static PyObject *sp_maximum_difference(PyObject *self, PyObject *data)
{
	readings_t r;
	double x, lo = 0.0, hi = 0.0;
	Py_ssize_t i;

	(void)self;
	if (!get_readings(data, &r))
		return (NULL);
	if (r.n == 0)
	{
		PyErr_SetString(PyExc_ValueError,
				"maximum_difference() needs at least one reading");
		return (NULL);
	}
	for (i = 0; i < r.n; i++)
	{
		if (!reading_value(r.items[i], i, &x))
			return (NULL);
		if (i == 0 || x < lo)
			lo = x;
		if (i == 0 || x > hi)
			hi = x;
	}
	if (!isfinite(hi - lo))
	{
		PyErr_SetString(PyExc_OverflowError,
				"difference is too large for a float");
		return (NULL);
	}
	return (PyFloat_FromDouble(hi - lo));
}

/**
 * sp_sensor_summary - sensor_summary(data) -> dict
 * @self: the module (unused)
 * @data: the readings
 *
 * Description: pass 1 checks the values and finds the count n, min, max
 * and the compensated sum; mean = sum / n. Pass 2 counts the readings
 * strictly above the mean (it needs the mean, so it cannot be in pass 1).
 * Time O(n) (two passes), extra memory O(1) apart from the dict.
 * Py_BuildValue creates the dict and its five values in one call.
 *
 * Return: a new dict, or NULL with an exception set
 */
static PyObject *sp_sensor_summary(PyObject *self, PyObject *data)
{
	readings_t r;
	ksum_t s;
	double x, lo = 0.0, hi = 0.0, mean;
	Py_ssize_t i, above = 0;

	(void)self;
	if (!get_readings(data, &r))
		return (NULL);
	if (r.n == 0)
	{
		PyErr_SetString(PyExc_ValueError,
				"sensor_summary() needs at least one reading");
		return (NULL);
	}
	ksum_init(&s);
	for (i = 0; i < r.n; i++)
	{
		if (!reading_value(r.items[i], i, &x))
			return (NULL);
		ksum_add(&s, x);
		if (i == 0 || x < lo)
			lo = x;
		if (i == 0 || x > hi)
			hi = x;
	}
	mean = ksum_value(&s) / (double)r.n;
	if (!isfinite(mean))
	{
		PyErr_SetString(PyExc_OverflowError,
				"sum of readings is too large for a float");
		return (NULL);
	}
	for (i = 0; i < r.n; i++)
		if (reading_fast(r.items[i]) > mean)
			above++;
	return (Py_BuildValue("{s:n,s:d,s:d,s:d,s:n}",
			      "samples", r.n, "minimum", lo, "maximum", hi,
			      "average", mean, "above_average", above));
}

PyDoc_STRVAR(filter_doc,
"filter_readings(data, minimum, maximum) -> list\n\n"
"Return a new list with the readings x of data (a list or tuple of\n"
"numbers) such that minimum <= x <= maximum, in their original order.");

PyDoc_STRVAR(outliers_doc,
"count_outliers(data, minimum, maximum) -> int\n\n"
"Return how many readings are below minimum or above maximum.");

PyDoc_STRVAR(moving_doc,
"moving_average(data, window) -> list\n\n"
"Return the averages of every run of `window` consecutive readings\n"
"(len(data) - window + 1 values). 1 <= window <= len(data).");

PyDoc_STRVAR(maxdiff_doc,
"maximum_difference(data) -> float\n\n"
"Return max(data) - min(data). data must not be empty.");

PyDoc_STRVAR(summary_doc,
"sensor_summary(data) -> dict\n\n"
"Return {'samples', 'minimum', 'maximum', 'average', 'above_average'}.\n"
"above_average counts the readings strictly greater than the average.");

/*
 * Method table: the Python name, the C function, how arguments are
 * passed, and the docstring. METH_VARARGS functions get a tuple of the
 * arguments; METH_O functions take exactly one argument, passed directly
 * (no tuple is built, so the call is slightly cheaper).
 */
static PyMethodDef sensor_methods[] = {
	{"filter_readings", sp_filter_readings, METH_VARARGS, filter_doc},
	{"count_outliers", sp_count_outliers, METH_VARARGS, outliers_doc},
	{"moving_average", sp_moving_average, METH_VARARGS, moving_doc},
	{"maximum_difference", sp_maximum_difference, METH_O, maxdiff_doc},
	{"sensor_summary", sp_sensor_summary, METH_O, summary_doc},
	{NULL, NULL, 0, NULL}	/* end of the table */
};

/* Module definition: name, docstring, per-module state size, methods */
static struct PyModuleDef sensor_module = {
	PyModuleDef_HEAD_INIT,
	"sensor_processor",
	"Native C filtering and analysis of IoT sensor readings.",
	-1,
	sensor_methods,
	NULL, NULL, NULL, NULL
};

/**
 * PyInit_sensor_processor - module initialization function
 *
 * Description: called by Python on `import sensor_processor`. The name
 * must be PyInit_<module name>. It creates the module object from the
 * definition above.
 *
 * Return: the new module, or NULL on failure
 */
PyMODINIT_FUNC PyInit_sensor_processor(void)
{
	return (PyModule_Create(&sensor_module));
}
