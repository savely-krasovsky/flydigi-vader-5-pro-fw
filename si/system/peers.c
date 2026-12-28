#include "system/peers.h"
#include "reconstruction/ram.h"
#include "system/settings.h"
#include "kernel/task.h"
#include <string.h>

void profiles_load_peers(void)
{
    /* SI skips both header bytes and copies the complete payload even
     * when the storage backend only supplied a prefix of the record. */
    uint8_t record[sizeof(PeerHistory)];
    records_read(RECORD_LE_PEERS, record, sizeof record);
    memcpy(controller.le_peers, record + offsetof(PeerHistory, peers), sizeof controller.le_peers);
}

static void save_peer(ClassicPeer *peer)
{
    memcpy(peer->link_key, controller.link_key, sizeof peer->link_key);
    memcpy(peer->address, controller.peer_address, sizeof peer->address);
}

static void save_slot(unsigned slot)
{
    save_peer(&controller.peers[slot]);
    records_write(RECORD_CLASSIC_PEERS, controller.peers, sizeof controller.peers);
}

void profiles_save(void)
{
    if (!controller.profile_dirty)
        return;

    records_write(RECORD_FLASHPLAY, &controller.flashplay, sizeof controller.flashplay);
    controller.profile_dirty = 0;

    /* Both records are serialized through the same write buffer. */
    union {
        ClassicPeer last;
        SavedProfile profile;
    } record;
    save_peer(&record.last);
    records_write(RECORD_LAST_PEER, &record.last, sizeof record.last);
    record.profile.signature = MODE_SIGNATURE;
    record.profile.mode = controller.mode;
    record.profile.option = controller.peer_option;
    record.profile.alternate = controller.alternate_peer;
    records_write(RECORD_PROFILE, &record.profile, sizeof record.profile);

    switch (controller.mode) {
        case MODE_FIXED_CLOCK:
            if (controller.alternate_peer)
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
            if (!controller.peer_state)
                controller.peer_delay = 30;
            break;
    }
    task_delay(1);
}

void peers_select(const ClassicPeer *peer)
{
    memcpy(controller.link_key, peer->link_key, sizeof controller.link_key);
    memcpy(controller.peer_address, peer->address, sizeof controller.peer_address);
}

/* The HCI event handler can replace the peer during paging. Read
 * the low two LAP bytes first, then the remaining four address bytes. */
void read_page_address(uint8_t peer[6])
{
    const volatile uint8_t *address = controller.peer_address;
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
