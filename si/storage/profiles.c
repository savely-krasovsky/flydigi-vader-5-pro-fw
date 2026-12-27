#include "storage/profiles.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "system/task.h"
#include <string.h>

void profiles_load_peers(void)
{
    /* SI skips both header bytes and copies the complete payload even
     * when the storage backend only supplied a prefix of the record. */
    uint8_t record[sizeof(PeerHistory)];
    records_read(RECORD_LE_PEERS, record, sizeof record);
    memcpy(controller.le_peers, record + offsetof(PeerHistory, peers), sizeof controller.le_peers);
}

ClassicPeer *profiles_lookup(uint8_t mode, uint8_t alternate)
{
    switch (mode) {
        case MODE_BLUETOOTH:
            return &controller.peers[PEER_BLUETOOTH];
        case MODE_SWITCH:
            return &controller.peers[PEER_SWITCH];
        case MODE_FIXED_CLOCK:
            return &controller.peers[alternate ? PEER_ALTERNATE : PEER_PRIMARY];
        default:
            return NULL;
    }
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
