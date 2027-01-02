#ifndef SI_BTSTACK_BOND_STORE_H
#define SI_BTSTACK_BOND_STORE_H

#include <stdbool.h>
#include <stdint.h>

/* The application records the address from HCI in its native order.
 * The host samples the active address again for each stored identity. */
void le_peer_connected(const uint8_t address[6]);
const uint8_t *le_bond_address(void);
void le_peer_ready(void);

/* Return NULL at the end of the store. On a match the application
 * installs the selected peer and supplies the associated local key. */
const uint8_t *le_bond_identity(unsigned slot);
void le_bond_restore(unsigned slot, const uint8_t identity[16], uint8_t local_key[16]);

/* The application decides whether to distribute keys after the HCI
 * reply. The peer identity and address arrive in separate SMP packets. */
bool le_bond_requested(void);
void le_bond_created(const uint8_t local_key[16]);
void le_bond_set_identity(const uint8_t identity[16]);
/* Each ACL dispatch reserves this much scratch space for a record. The
 * application chooses its layout. A short read can leave the tail intact
 * across intervening ATT requests. */
enum { LE_BOND_WORKSPACE = 382 };
void le_bond_save(const uint8_t address[6], const uint8_t local_key[16],
                  uint8_t history[LE_BOND_WORKSPACE]);

#endif
