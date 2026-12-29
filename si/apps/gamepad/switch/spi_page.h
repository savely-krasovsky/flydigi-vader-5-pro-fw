#ifndef SI_SWITCH_SPI_PAGE_H
#define SI_SWITCH_SPI_PAGE_H

#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"

/* Answer a read or a write of the SPI flash of a Pro Controller. */
void switch_read_page(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame);
void switch_write_page(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame);

#endif
