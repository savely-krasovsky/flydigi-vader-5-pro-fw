#ifndef SI_ARITHMETIC_H
#define SI_ARITHMETIC_H

#include <stdbool.h>
#include <stdint.h>

/* The USB gate and the reconnect timer invert bit zero before testing
 * it. A direct C mask folds the inversion into the branch, moving the
 * IRQ boundary in the predicated USB send. */
static inline __attribute__((always_inline)) bool pi32_low_bit_clear(uint8_t state)
{
    unsigned inverted;
    __asm__("%0 = %1 ^ 1" : "=r"(inverted) : "r"((unsigned)state));
    return inverted & 1;
}

/* PI32v2 unsigned division returns zero for a zero divisor. Clock source
 * transitions can reach this case, which ordinary C division leaves
 * undefined. Use the core operation only where that behavior is required. */
#define PI32_DIVIDE(result, numerator, denominator)                                                \
    __asm__("%0 = %1 / %2 (u)"                                                                     \
            : "=r"(result)                                                                         \
            : "r"((uint32_t)(numerator)), "r"((uint32_t)(denominator)))

/* Drag steps use signed deltas and may specify a zero duration. */
#define PI32_DIVIDE_SIGNED(result, numerator, denominator)                                         \
    __asm__("%0 = %1 / %2 (s)"                                                                     \
            : "=r"(result)                                                                         \
            : "r"((int32_t)(numerator)), "r"((int32_t)(denominator)))

#endif
