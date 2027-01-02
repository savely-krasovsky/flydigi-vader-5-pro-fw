#ifndef SI_BLUETOOTH_CONTROLLER_PORT_H
#define SI_BLUETOOTH_CONTROLLER_PORT_H

#include <stdint.h>

/* The host uses the first twelve bits of the ACL header to choose the
 * controller pool that owns the packet. */
enum { HANDLE_MASK = 0xfff, LE_HANDLE_BASE = 0x50 };

void classic_release_acl(uint8_t *data);
void le_release_acl(uint8_t *acl);
void controller_route_acl(const uint8_t *packet, unsigned size);

void hci_set_address(const uint8_t address[6]);
void le_set_public_address(const uint8_t address[6]);
void le_hold_connection(uint16_t handle);

#endif
