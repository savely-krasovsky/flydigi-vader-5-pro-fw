#ifndef SI_SWITCH_SUBCOMMAND_H
#define SI_SWITCH_SUBCOMMAND_H

#include "include_lib/btstack/hid_input.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/rumble.h"

/* Subcommands 10 and 11 carry a little-endian 32-bit SPI address.
 * SI selects its emulated page using the low two bytes only. */
typedef struct {
    uint8_t low, high, upper[2], length;
} SwitchPageHeader;

typedef struct {
    uint8_t step;
    uint8_t address[6];
} SwitchPairingRequest;

typedef struct {
    RumblePacket vibration;
    uint8_t command;
    union {
        uint8_t data[53];
        SwitchPairingRequest pairing;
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

_Static_assert(sizeof(SwitchPairingRequest) == 7 && offsetof(SwitchOutput, pairing.step) == 11 &&
                   offsetof(SwitchOutput, pairing.address) == 12,
               "Wired Switch pairing");
_Static_assert(sizeof(SwitchPageHeader) == 5 && offsetof(SwitchPageHeader, length) == 4 &&
                   offsetof(SwitchOutput, page.values) == 16 &&
                   offsetof(SwitchReply, page.values) == 20,
               "Switch SPI transfers");
_Static_assert(sizeof(SwitchOutput) == 64 && _Alignof(SwitchOutput) == 1 &&
                   offsetof(SwitchOutput, data) == 11,
               "Switch output");
_Static_assert(sizeof(SwitchReply) == 49 && offsetof(SwitchReply, data) == 15, "Switch 21");
_Static_assert(sizeof(SwitchReplyPacket) == 59, "Switch ACL reply");

_Static_assert(sizeof(SwitchReplyPacket) <= SWITCH_PACKET_CAPACITY &&
                   _Alignof(SwitchReplyPacket) == 1,
               "Switch HID reply buffer");

/* Answer the command that is pending in the session. */
void switch_subcommand(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                       const uint8_t *frame);

#endif
