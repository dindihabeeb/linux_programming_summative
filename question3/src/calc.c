#include "sensor_processor.h"
#include <math.h>

/**
 * ksum_init - starts a compensated sum at zero
 * @s: the sum
 *
 * Return: nothing
 */
void ksum_init(ksum_t *s)
{
	s->sum = 0.0;
	s->c = 0.0;
}

/**
 * ksum_add - adds one value to a compensated (Neumaier) sum
 * @s: the sum
 * @x: the value to add (negative to subtract)
 *
 * Description: t = sum + x is rounded. The part of the smaller operand
 * that did not fit in t is recovered exactly:
 *     if |sum| >= |x|:  lost = (sum - t) + x
 *     else:             lost = (x - t) + sum
 * and kept in c. Cost: a few extra additions per value, still O(1).
 *
 * Example: sum = 1e16, x = 1 gives t = 1e16 and lost = 1, so the 1 is not
 * forgotten. A plain sum would return 0 after subtracting 1e16 again.
 *
 * Return: nothing
 */
void ksum_add(ksum_t *s, double x)
{
	double t = s->sum + x;

	if (fabs(s->sum) >= fabs(x))
		s->c += (s->sum - t) + x;
	else
		s->c += (x - t) + s->sum;
	s->sum = t;
}

/**
 * ksum_value - the value of a compensated sum
 * @s: the sum
 *
 * Return: sum + correction
 */
double ksum_value(const ksum_t *s)
{
	return (s->sum + s->c);
}
