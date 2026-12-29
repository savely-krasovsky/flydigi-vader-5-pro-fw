#ifndef SI_SFC_H
#define SI_SFC_H

#include "driver/br23.h"
#include <stdint.h>

typedef struct {
    uint8_t digital, digital_high, pullup, pulldown, high_drive, drive, direction;
} FlashPins;

_Static_assert(sizeof(FlashPins) == 7, "retained flash pins");

enum {
    SFC_ENABLE = 1u << 0,
    SFC_BUSY = 1u << 31,
    SFC_READ_MODE_SHIFT = 8,
    SFC_READ_MODE_MASK = 15
};

/* How the controller reads the flash. Output modes send only the data on
 * several lines, I/O modes the address too. In the continuous modes the
 * flash expects no opcode. */
enum {
    NOR_SINGLE,
    NOR_FAST,
    NOR_DUAL_OUTPUT,
    NOR_QUAD_OUTPUT,
    NOR_DUAL_IO,
    NOR_QUAD_IO,
    NOR_DUAL_CONTINUOUS,
    NOR_QUAD_CONTINUOUS,
    NOR_DUAL_RESERVED,
    NOR_QUAD_RESERVED
};

/* Read the mode without calling into flash while it is off. */
static inline __attribute__((always_inline)) unsigned sfc_read_mode(void)
{
    return (SFC->control >> SFC_READ_MODE_SHIFT) & SFC_READ_MODE_MASK;
}

/* Zero when the flash is on port D. */
unsigned flash_route(void);
void sfc_set_rate(uint8_t divider);
void sfc_suspend(void);

#endif
