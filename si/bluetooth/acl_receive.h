#ifndef SI_BLUETOOTH_ACL_RECEIVE_H
#define SI_BLUETOOTH_ACL_RECEIVE_H

#include "bluetooth/lmp.h"
#include <stdint.h>

extern volatile uint8_t classic_rx_resumed;
void classic_release_acl(uint8_t *data);
void radio_block_rx(RadioLink *link);
void radio_resume_rx(RadioLink *link);
void radio_drain_rx(RadioLink *link, unsigned slot);
void radio_release_packet(ReceivePacket *packet);
void lmp_resume_acl(LmpConnection *connection);
void lmp_process(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);
void lmp_receive(LmpConnection *connection);

void radio_receive_frame(RadioFrame *frame);

#endif
