#ifndef SI_SWITCH_SUBCOMMAND_H
#define SI_SWITCH_SUBCOMMAND_H

#include "bluetooth/hid_input.h"
#include "switch/report.h"
#include "switch/rumble.h"

typedef struct {
    RumblePacket vibration;
    uint8_t command, data[53];
} SwitchOutput;

typedef struct {
    uint8_t id, timestamp, battery;
    SwitchState input;
    uint8_t vibration, ack, command;
    uint8_t data[34];
} SwitchReply;

typedef struct {
    HidInputHeader header;
    SwitchReply reply;
} SwitchReplyPacket;

_Static_assert(sizeof(SwitchOutput) == 64 && offsetof(SwitchOutput, data) == 11, "Switch output");
_Static_assert(sizeof(SwitchReply) == 49 && offsetof(SwitchReply, data) == 15, "Switch 21");
_Static_assert(sizeof(SwitchReplyPacket) == 59, "Switch ACL reply");

void switch_reply_input(SwitchReplyPacket *packet);
void switch_acknowledge(void);
void switch_subcommand(const uint8_t *frame);

#endif
