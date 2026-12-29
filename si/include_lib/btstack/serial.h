#ifndef SI_SERIAL_H
#define SI_SERIAL_H

#include <stddef.h>
#include <stdint.h>

typedef union {
    struct {
        uint8_t prefix, sequence, opcode, length;
        uint8_t data[252];
    };
    uint8_t bytes[256];
} SerialFrame;

_Static_assert(sizeof(SerialFrame) == 256 && offsetof(SerialFrame, data) == 4,
               "Serial profile frame");

/* Both writes share a live receive buffer. A command leaves it pending.
 * A request consumes the current frame after its acknowledgement. */
const SerialFrame *att_store_write(const uint8_t *value, int length);
const SerialFrame *att_take_write(void);

void serial_receive(const SerialFrame *frame);

void serial_identify(void);

#endif
