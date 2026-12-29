#ifndef SI_COMMAND_H
#define SI_COMMAND_H

#include "apps/gamepad/link/wire.h"

/* Receive one complete SPI transfer from Main. An invalid packet leaves
 * the reply buffer untouched. */
void command_receive(const Frame *frame, unsigned length);
void command_ack(Command command, uint8_t value);

#endif
