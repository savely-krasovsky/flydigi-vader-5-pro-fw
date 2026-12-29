#include "include_lib/btstack/bond_store.h"
#include "base/state.h"
#include "include_lib/btctrler/bytes.h"
#include "kernel/message.h"
#include "apps/gamepad/include/records.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/peers.h"
#include <string.h>

MODULE_STATE struct {
    uint8_t address[BT_ADDRESS_BYTES];
    uint8_t slot;
} bonding;

void le_peer_connected(const uint8_t address[6])
{
    peers_set_reversed_address(address);
}

const uint8_t *le_bond_address(void)
{
    return peers_state()->address;
}

void le_peer_ready(void)
{
    if (peers_state()->flashplay.connect == LE_CONNECT_KNOWN) {
        policy_set_wireless_ready(1);
        connection_set_peer(1);
        task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    }
}

const uint8_t *le_bond_identity(unsigned slot)
{
    return slot < LE_PEERS ? peers_state()->le[slot].peer_key : NULL;
}

static void remember_keys(FlashplayProfile *profile, const uint8_t local_key[16])
{
    memcpy(profile->local_key, local_key, sizeof profile->local_key);
    memcpy(profile->identity_key, local_key, sizeof profile->identity_key);
}

void le_bond_restore(unsigned slot, const uint8_t identity[16], uint8_t local_key[16])
{
    FlashplayProfile *profile = flashplay_profile();
    bt_copy_octets(profile->peer_key, identity, sizeof profile->peer_key);
    memcpy(local_key, peers_state()->le[slot].local_key, sizeof profile->local_key);
    remember_keys(profile, local_key);
}

bool le_bond_requested(void)
{
    return peers_state()->flashplay.connect == LE_CONNECT_PAIR;
}

void le_bond_created(const uint8_t local_key[16])
{
    enum { SIGNATURE = 0x55, PAIRED = 0xaa };
    FlashplayProfile *profile = flashplay_profile();
    /* A task that reads the profile can see the signature before the flags. */
    volatile FlashplayProfile *shared = profile;
    shared->signature = SIGNATURE;
    shared->flags = PAIRED;
    remember_keys(profile, local_key);
    peers_set_dirty(1);
}

void le_bond_set_identity(const uint8_t identity[16])
{
    FlashplayProfile *profile = flashplay_profile();
    bt_copy_octets(profile->peer_key, identity, sizeof profile->peer_key);
    peers_set_dirty(1);
}

static inline void save_peer(LePeer *peer, const uint8_t local_key[16])
{
    bt_copy_octets(peer->address, bonding.address, sizeof peer->address);
    bt_copy_octets(peer->peer_key, peers_state()->flashplay.peer_key, sizeof peer->peer_key);
    bt_copy_octets(peer->local_key, local_key, sizeof peer->local_key);
}

_Static_assert(sizeof(PeerHistory) == LE_BOND_WORKSPACE, "LE peer record workspace");

void le_bond_save(const uint8_t address[6], const uint8_t local_key[16],
                  uint8_t history[LE_BOND_WORKSPACE])
{
    /* If the record is short, the rest of the buffer keeps what it had. */
    enum { STORED = 0x55 };
    enum {
        SIGNATURE = offsetof(PeerHistory, signature),
        LAST = offsetof(PeerHistory, last),
        PEERS = offsetof(PeerHistory, peers)
    };
    bt_copy_octets(bonding.address, address, sizeof bonding.address);
    records_read(RECORD_LE_PEERS, history, sizeof(PeerHistory));
    memcpy(peers_le(), history + PEERS, sizeof peers_state()->le);
    uint8_t slot = history[SIGNATURE] == STORED ? history[LAST] : 0;
    bonding.slot = slot;
    /* Only the first slot is searched for the address. */
    bool replaces_first =
        !memcmp(bonding.address, peers_state()->le[0].address, sizeof bonding.address);
    if (replaces_first || history[SIGNATURE] != STORED) {
        save_peer(&peers_le()[0], local_key);
        bonding.slot = slot = 0;
    } else {
        if (++slot >= LE_PEERS)
            slot = 0;
        bonding.slot = slot;
        save_peer(&peers_le()[slot], local_key);
    }
    history[SIGNATURE] = STORED;
    history[LAST] = slot;
    bt_copy_octets(history + PEERS, peers_state()->le, sizeof peers_state()->le);
    records_write(RECORD_LE_PEERS, history, sizeof(PeerHistory));
}
