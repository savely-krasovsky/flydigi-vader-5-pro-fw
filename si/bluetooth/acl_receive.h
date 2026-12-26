#ifndef SI_BLUETOOTH_ACL_RECEIVE_H
#define SI_BLUETOOTH_ACL_RECEIVE_H

#include "bluetooth/lmp.h"

void radio_drain_rx(RadioLink *link, unsigned slot);
void radio_release_packet(ReceivePacket *packet);
void lmp_resume_acl(LmpConnection *connection);
void lmp_receive(LmpConnection *connection);

#endif
