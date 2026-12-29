#ifndef SI_BLUETOOTH_CONTROLLER_MAIL_H
#define SI_BLUETOOTH_CONTROLLER_MAIL_H

#include "sdk/btctrler/baseband.h"
#include "kernel/message.h"

enum { CONTROLLER_MESSAGE_WORDS = 16, CONTROLLER_RETRY_TICKS = 2 };

enum {
    CONTROLLER_LINK_EVENT = 0x400001,
    CONTROLLER_CLASSIC_COMMAND = 0x400002,
    CONTROLLER_LINK_COMMAND = 0x400003,
    CONTROLLER_LE_COMMAND = 0x400006,
    CONTROLLER_UPDATE_START = 0x400008,
    CONTROLLER_LE_TEST_UPDATE = 0x40000a,
    /* The LE peer answered LL_VENDOR_READY. The task ignores it. */
    CONTROLLER_LE_VENDOR_READY = 0x40000b,
    CONTROLLER_READY = 0x40000c
};

void controller_voice_request(void);
void controller_post(uint32_t type, int count, ...);
/* Takes up to four words. */
MessageResult controller_post_link(RadioLink *link, int count, ...);
int controller_link_command(unsigned handle, int count, ...);

#endif
