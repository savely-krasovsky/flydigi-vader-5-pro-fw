#ifndef SI_BLUETOOTH_ACL_RECEIVE_H
#define SI_BLUETOOTH_ACL_RECEIVE_H

#include "bluetooth/lmp.h"

extern volatile uint8_t classic_rx_resumed;
void classic_release_acl(uint8_t *data);
void lmp_discard_audio(LmpConnection *connection);
unsigned lmp_audio_queued(LmpConnection *connection);
unsigned lmp_audio_space(LmpConnection *connection);
bool radio_rx_ready(RadioLink *link);
void radio_block_rx(RadioLink *link);
void radio_resume_rx(RadioLink *link);
void radio_drain_rx(RadioLink *link, unsigned slot);
void radio_release_packet(ReceivePacket *packet);
void lmp_resume_acl(LmpConnection *connection);
void lmp_receive(LmpConnection *connection);

#endif
