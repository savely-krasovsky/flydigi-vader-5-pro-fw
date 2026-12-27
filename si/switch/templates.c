#include "switch/reply.h"

enum { REPLY = 0x21 };

const SwitchReply pairing_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x81,
    .command = MANUAL_PAIRING,
    .data = {1, [8] = 0x25, 8, 'P', 'r', 'o', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
             [30] = 0x68}};

const SwitchReply command_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x80,
    .command = SHIPMENT_STATE};

const SwitchReply device_reply = {
    .id = REPLY,
    .timestamp = 0x15,
    .battery = 0x60,
    .input = {.left_stick = {0x4f, 0xe7, 0x7e}, .right_stick = {0x4a, 0xb8, 0x79}},
    .vibration = 15,
    .ack = 0x82,
    .command = DEVICE_INFO,
    .data = {3, 0x48, 3, 2, 0x98, 0xb6, 0xe9, 0x7a, 0xf3, 0xc9, 1, 2}};

const SwitchReply mcu_reply = {
    .id = REPLY,
    .timestamp = 0xb5,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0x07, 0x7d}, .right_stick = {0x49, 0x28, 0x77}},
    .ack = 0xa0,
    .command = MCU_CONFIG,
    .data = {1, 0, 0xff, 0, 3, 0, 5, 1, [33] = 0x5c}};
