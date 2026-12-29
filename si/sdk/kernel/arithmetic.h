#ifndef SI_ARITHMETIC_H
#define SI_ARITHMETIC_H

#include <stdint.h>

/* A stopped clock or an ADC channel that has not been scanned yet gives a
 * zero divisor. The quotient is then zero. */
static inline uint32_t divide(uint32_t numerator, uint32_t denominator)
{
    return denominator ? numerator / denominator : 0;
}

#endif
