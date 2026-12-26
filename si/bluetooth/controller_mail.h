#ifndef SI_BLUETOOTH_CONTROLLER_MAIL_H
#define SI_BLUETOOTH_CONTROLLER_MAIL_H

#include "bluetooth/baseband.h"
#include "system/message.h"

enum {
    CONTROLLER_LINK_EVENT = 0x400001,
    CONTROLLER_LINK_COMMAND = 0x400003,
    CONTROLLER_LE_COMMAND = 0x400006
};

void controller_post(uint32_t type, unsigned count, ...);
MessageResult controller_post_link(RadioLink *link, unsigned count, ...);
int controller_link_command(unsigned handle, unsigned count, ...);

#endif
