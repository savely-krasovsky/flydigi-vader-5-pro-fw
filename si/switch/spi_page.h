#ifndef SI_SWITCH_SPI_PAGE_H
#define SI_SWITCH_SPI_PAGE_H

#include "switch/subcommand.h"

/* Answer a read or a write of the SPI flash of a Pro Controller. */
void switch_read_page(SwitchReplyPacket *packet, const uint8_t *frame);
void switch_write_page(SwitchReplyPacket *packet, const uint8_t *frame);

#endif
