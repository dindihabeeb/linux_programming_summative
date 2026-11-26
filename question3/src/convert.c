#include "sensor_processor.h"
#include <math.h>

/**
 * get_readings - checks that data is a list or tuple and gets its items
 * @data: the Python object passed as data (borrowed reference)
 * @r: where to store the item array and the count
 *
 * Description: PySequence_Fast_ITEMS() returns the C array of PyObject
 * pointers that a list or tuple already stores internally, so nothing is
 * copied or allocated and no new reference is created. The elements are
 * only checked later, when each function reads them.
 *
 * Return: 1 on success, 0 with a TypeError set
 */
int get_readings(PyObject *data, readings_t *r)
{
	if (!PyList_Check(data) && !PyTuple_Check(data))
	{
		PyErr_Format(PyExc_TypeError,
			     "data must be a list or tuple of numbers, not %s",
			     Py_TYPE(data)->tp_name);
		return (0);
	}
	r->items = PySequence_Fast_ITEMS(data);
	r->n = PySequence_Fast_GET_SIZE(data);
	return (1);
}

/**
 * reading_value - converts one Python element into a C double, checking it
 * @item: the element (borrowed reference)
 * @i: its index, used in the error message
 * @out: where to store the value
 *
 * Description: Python float -> C double with PyFloat_AS_DOUBLE (reads the
 * double stored in the object). Python int -> C double with
 * PyLong_AsDouble (raises OverflowError for an int too big for a double).
 * bool is refused even though it is a subclass of int: True is not a
 * sensor reading. NaN and infinity are refused: they would make every
 * comparison and the mean meaningless.
 *
 * Return: 1 on success, 0 with a Python exception set
 */
int reading_value(PyObject *item, Py_ssize_t i, double *out)
{
	double x;

	if (PyFloat_Check(item))
		x = PyFloat_AS_DOUBLE(item);
	else if (PyLong_Check(item) && !PyBool_Check(item))
	{
		x = PyLong_AsDouble(item);
		if (x == -1.0 && PyErr_Occurred())
			return (0);
	}
	else
	{
		PyErr_Format(PyExc_TypeError,
			     "reading %zd must be a float or int, not %s",
			     i, Py_TYPE(item)->tp_name);
		return (0);
	}
	if (!isfinite(x))
	{
		PyErr_Format(PyExc_ValueError,
			     "reading %zd is not a finite number (%R)", i, item);
		return (0);
	}
	*out = x;
	return (1);
}

/**
 * check_range - validates the minimum and maximum of an acceptable range
 * @minimum: lower bound (inclusive)
 * @maximum: upper bound (inclusive)
 *
 * Description: the types were already checked by PyArg_ParseTuple ("d"
 * raises TypeError for a non-number). Here the values are checked: both
 * must be real numbers (not NaN) and minimum must not exceed maximum.
 * Infinite bounds are allowed (an open-ended range).
 *
 * Return: 1 if valid, 0 with a ValueError set
 */
int check_range(double minimum, double maximum)
{
	char msg[128];

	if (isnan(minimum) || isnan(maximum))
	{
		PyErr_SetString(PyExc_ValueError,
				"minimum and maximum must not be NaN");
		return (0);
	}
	if (minimum > maximum)
	{
		/* PyErr_Format has no %g, so the message is built first */
		snprintf(msg, sizeof(msg),
			 "minimum (%g) must not be greater than maximum (%g)",
			 minimum, maximum);
		PyErr_SetString(PyExc_ValueError, msg);
		return (0);
	}
	return (1);
}
