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
    enum { BLUETOOTH, SWITCH, PRIMARY, ALTERNATE };
    switch (mode) {
        case MODE_BLUETOOTH:
            return &controller.peers[BLUETOOTH];
        case MODE_SWITCH:
            return &controller.peers[SWITCH];
        case MODE_FIXED_CLOCK:
            return &controller.peers[alternate ? ALTERNATE : PRIMARY];
        default:
            return NULL;
    }
}

static void save_peer(ClassicPeer *peer)
{
    memcpy(peer->link_key, controller.link_key, sizeof peer->link_key);
    memcpy(peer->address, controller.peer_address, sizeof peer->address);
}

void profiles_save(void)
{
    if (!controller.profile_dirty)
        return;

    records_write(RECORD_FLASHPLAY, &controller.flashplay, sizeof controller.flashplay);
    controller.profile_dirty = 0;
    ClassicPeer last;
    save_peer(&last);
    records_write(RECORD_LAST_PEER, &last, sizeof last);
    SavedProfile profile = {MODE_SIGNATURE, controller.mode, controller.peer_option,
                            controller.alternate_peer};
    records_write(RECORD_PROFILE, &profile, sizeof profile);

    ClassicPeer *peer = profiles_lookup(controller.mode, controller.alternate_peer);
    if (peer) {
        save_peer(peer);
        records_write(RECORD_CLASSIC_PEERS, controller.peers, sizeof controller.peers);
    } else if (controller.mode == MODE_FLASHPLAY && !controller.peer_state) {
        controller.peer_delay = 30;
    }
    task_delay(1);
}
