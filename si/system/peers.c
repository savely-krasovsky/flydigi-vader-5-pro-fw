#include "system/peers.h"
#include "kernel/task.h"
#include "system/connection.h"
#include "system/mode_state.h"
#include "system/settings.h"
#include <stdbool.h>
#include <string.h>

static PeerState peer_values;

void profiles_load_peers(void)
{
    /* SI skips both header bytes and copies the complete payload even
     * when the storage backend only supplied a prefix of the record. */
    uint8_t record[sizeof(PeerHistory)];
    records_read(RECORD_LE_PEERS, record, sizeof record);
    memcpy(peer_values.le, record + offsetof(PeerHistory, peers), sizeof peer_values.le);
}

static void save_peer(ClassicPeer *peer)
{
    memcpy(peer->link_key, peer_values.link_key, sizeof peer->link_key);
    memcpy(peer->address, peer_values.address, sizeof peer->address);
}

static void save_slot(unsigned slot)
{
    save_peer(&peer_values.classic[slot]);
    records_write(RECORD_CLASSIC_PEERS, peer_values.classic, sizeof peer_values.classic);
}

void profiles_save(void)
{
    if (!peer_values.dirty)
        return;

    records_write(RECORD_FLASHPLAY, &peer_values.flashplay, sizeof peer_values.flashplay);
    peer_values.dirty = 0;

    /* Both records are serialized through the same write buffer. */
    union {
        ClassicPeer last;
        SavedProfile profile;
    } record;
    save_peer(&record.last);
    records_write(RECORD_LAST_PEER, &record.last, sizeof record.last);
    record.profile.signature = MODE_SIGNATURE;
    record.profile.mode = mode_state()->mode;
    record.profile.option = peer_values.option;
    record.profile.alternate = peer_values.alternate;
    records_write(RECORD_PROFILE, &record.profile, sizeof record.profile);

    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            if (peer_values.alternate)
                save_slot(PEER_ALTERNATE);
            else
                save_slot(PEER_PRIMARY);
            break;
        case MODE_SWITCH:
            save_slot(PEER_SWITCH);
            break;
        case MODE_BLUETOOTH:
            save_slot(PEER_BLUETOOTH);
            break;
        case MODE_FLASHPLAY:
            if (!connection_state()->peer)
                peer_values.delay = 30;
            break;
    }
    task_delay(1);
}

void peers_select(const ClassicPeer *peer)
{
    memcpy(peer_values.link_key, peer->link_key, sizeof peer_values.link_key);
    memcpy(peer_values.address, peer->address, sizeof peer_values.address);
}

/* The HCI event handler can replace the peer during paging. Read
 * the low two LAP bytes first, then the remaining four address bytes. */
void read_page_address(uint8_t peer[6])
{
    const volatile uint8_t *address = peer_values.address;
    uint8_t lap_low = address[5], lap_mid = address[4];
    peer[0] = lap_low;
    peer[1] = lap_mid;
    uint8_t lap_high = address[3], uap = address[2];
    uint8_t nap_low = address[1], nap_high = address[0];
    peer[2] = lap_high;
    peer[3] = uap;
    peer[4] = nap_low;
    peer[5] = nap_high;
}

void peers_load(SavedProfile *profile)
{
    /* The records share one buffer. A short read leaves the previous
     * contents of the tail available to SI. */
    uint8_t record[sizeof peer_values.classic];
    records_read(RECORD_LAST_PEER, record, sizeof(ClassicPeer));
    memcpy(peer_values.link_key, record, sizeof peer_values.link_key);
    memcpy(peer_values.address, record + offsetof(ClassicPeer, address),
           sizeof peer_values.address);
    records_read(RECORD_CLASSIC_PEERS, record, sizeof record);
    memcpy(peer_values.classic, record, sizeof peer_values.classic);
    records_read(RECORD_PROFILE, record, sizeof *profile);
    memcpy(profile, record, sizeof *profile);
}

void flashplay_load(void)
{
    enum { FLASHPLAY_SIGNATURE = 0x55 };
    FlashplayProfile *profile = &peer_values.flashplay;
    records_read(RECORD_FLASHPLAY, profile, sizeof *profile);
    if (profile->signature != FLASHPLAY_SIGNATURE)
        memset(profile, 0, sizeof *profile);
}

FlashplayProfile *flashplay_profile(void)
{
    return &peer_values.flashplay;
}

LePeer *peers_le(void)
{
    return peer_values.le;
}

void peers_set_address(const uint8_t address[6])
{
    memcpy(peer_values.address, address, sizeof peer_values.address);
}

void peers_set_link_key(const uint8_t key[16])
{
    memcpy(peer_values.link_key, key, sizeof peer_values.link_key);
}

void peers_set_local_address(const uint8_t address[6])
{
    memcpy(peer_values.local_address, address, sizeof peer_values.local_address);
}

const PeerState *peers_state(void)
{
    return &peer_values;
}

void peers_set_dirty(uint8_t value)
{
    peer_values.dirty = value;
}

void peers_set_option(uint8_t value)
{
    peer_values.option = value;
}

void peers_set_alternate(uint8_t value)
{
    peer_values.alternate = value;
}

bool peers_count_delay(void)
{
    return peer_values.delay && !--peer_values.delay;
}

void peers_set_local_profile(uint8_t octet)
{
    peer_values.local_address[3] = octet;
}

void peers_set_reversed_address(const uint8_t reversed[6])
{
    for (unsigned i = 0; i < sizeof peer_values.address; ++i)
        peer_values.address[sizeof peer_values.address - 1 - i] = reversed[i];
}
