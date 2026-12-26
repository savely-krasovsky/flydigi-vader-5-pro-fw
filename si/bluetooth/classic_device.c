#include "bluetooth/classic_device.h"

/* The BR23 controller retains the earlier family name in its defaults. */
ClassicDevice classic_device = {
    .drift = 250,
    .jitter = 10,
    .name = "JL-BR22",
    .version = "br22xx\x11\x22\x33\x44\x55\x66\xaa\xbb",
    .supervision_timeout = 8000,
    .page_timeout = 8000,
    .response = {.repetition = 1, .enabled = 1, .packet_type = 3},
    .local = {0xcb, 0x35, 0x3a, 0x53, 0x98, 0xd7},
    .remote = {0x80, 0xba, 0xa3, 0x28, 0x97, 0xad},
};
