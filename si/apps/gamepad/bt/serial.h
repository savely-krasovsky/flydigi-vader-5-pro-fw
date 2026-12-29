#ifndef SI_GAMEPAD_SERIAL_H
#define SI_GAMEPAD_SERIAL_H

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

void serial_receive(const SerialFrame *frame);

void serial_identify(void);

#endif
