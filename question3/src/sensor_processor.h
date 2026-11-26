#ifndef SENSOR_PROCESSOR_H
#define SENSOR_PROCESSOR_H

#define PY_SSIZE_T_CLEAN
#include <Python.h>

/**
 * struct readings_s - The readings of a Python list or tuple, read in place
 *
 * @items: The array of item pointers stored inside the list or tuple.
 *         These are borrowed references: the list/tuple owns them, and it
 *         is kept alive by the argument tuple for the whole call.
 * @n: Number of readings
 *
 * Description: no copy of the data is made. The C code walks this array
 * and reads each float or int as a C double when it needs it.
 */
typedef struct readings_s
{
	PyObject	**items;
	Py_ssize_t	n;
} readings_t;

/**
 * struct ksum_s - Compensated (Neumaier) running sum
 *
 * @sum: The running sum
 * @c: The low-order bits lost by the additions so far
 *
 * Description: adding doubles of very different sizes loses the small
 * one's low bits (1e16 + 1 == 1e16). @c collects what was lost, so the
 * true sum is sum + c, accurate to about one rounding error whatever the
 * number of terms. The moving average adds and subtracts the same
 * values, which is exactly where a plain running sum drifts.
 */
typedef struct ksum_s
{
	double	sum;
	double	c;
} ksum_t;

/* convert.c */
int get_readings(PyObject *data, readings_t *r);
int reading_value(PyObject *item, Py_ssize_t i, double *out);
int check_range(double minimum, double maximum);

/* calc.c */
void ksum_init(ksum_t *s);
void ksum_add(ksum_t *s, double x);
double ksum_value(const ksum_t *s);

/**
 * reading_fast - reads an element already checked by reading_value()
 * @item: a float or int that is known to convert to a finite double
 *
 * Description: used for the second pass over the data. A float is read
 * straight from the object (PyFloat_AS_DOUBLE, no function call, no
 * error possible); an int is converted with PyLong_AsDouble, which
 * cannot fail since the first pass already converted it.
 *
 * Return: the value as a C double
 */
static inline double reading_fast(PyObject *item)
{
	if (PyFloat_Check(item))
		return (PyFloat_AS_DOUBLE(item));
	return (PyLong_AsDouble(item));
}

#endif /* SENSOR_PROCESSOR_H */
