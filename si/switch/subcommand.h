#ifndef SI_SWITCH_SUBCOMMAND_H
#define SI_SWITCH_SUBCOMMAND_H

#include "bluetooth/hid_input.h"
#include "switch/report.h"
#include "switch/rumble.h"

/* Subcommands 10 and 11 carry a little-endian 32-bit SPI address.
 * SI selects its emulated page using the low two bytes only. */
typedef struct {
    uint8_t low, high, upper[2], length;
} SwitchPageHeader;

typedef struct {
    RumblePacket vibration;
    uint8_t command;
    union {
        uint8_t data[53];
        struct {
            SwitchPageHeader header;
            uint8_t values[48];
        } page;
    };
} SwitchOutput;

typedef struct {
    uint8_t id, timestamp, battery;
    SwitchState input;
    uint8_t vibration, ack, command;
    union {
        uint8_t data[34];
        struct {
            SwitchPageHeader header;
            uint8_t values[29];
        } page;
    };
} SwitchReply;

typedef struct {
    HidInputHeader header;
    SwitchReply reply;
} SwitchReplyPacket;

_Static_assert(sizeof(SwitchPageHeader) == 5 && offsetof(SwitchPageHeader, length) == 4 &&
                   offsetof(SwitchOutput, page.values) == 16 &&
                   offsetof(SwitchReply, page.values) == 20,
               "Switch SPI transfers");
_Static_assert(sizeof(SwitchOutput) == 64 && offsetof(SwitchOutput, data) == 11, "Switch output");
_Static_assert(sizeof(SwitchReply) == 49 && offsetof(SwitchReply, data) == 15, "Switch 21");
_Static_assert(sizeof(SwitchReplyPacket) == 59, "Switch ACL reply");

void switch_reply_input(SwitchReplyPacket *packet);
void switch_acknowledge(void);
void switch_subcommand(const uint8_t *frame);

#endif
