#include "storage/profiles.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "system/task.h"
#include <string.h>

typedef struct {
    uint8_t signature, last;
    LePeer peers[LE_PEERS];
} PeerHistory;

typedef struct {
    uint8_t signature, mode, option, alternate;
} Profile;

typedef struct {
    uint8_t signature, header[25];
    uint8_t center[STICK_AXES][2], low[STICK_AXES][2], high[STICK_AXES][2];
    uint8_t tail[4];
} StickRecord;

_Static_assert(sizeof(PeerHistory) == 382 && offsetof(PeerHistory, peers) == 2, "LE peer history");
_Static_assert(sizeof(Profile) == 4 && sizeof(ClassicPeer[PROFILE_COUNT]) == 88,
               "profile selection");
_Static_assert(sizeof(StickRecord) == 54 && offsetof(StickRecord, center) == 26,
               "stored stick calibration");

void profiles_load_peers(void)
{
    PeerHistory history;
    records_read(RECORD_LE_PEERS, &history, sizeof history);
    memcpy(controller.le_peers, history.peers, sizeof history.peers);
}

static void select_peer(const ClassicPeer *peer)
{
    memcpy(controller.link_key, peer->link_key, sizeof peer->link_key);
    memcpy(controller.peer_address, peer->address, sizeof peer->address);
}

static ClassicPeer *mode_peer(uint8_t mode, uint8_t alternate)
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

void profiles_select_peer(void)
{
    ClassicPeer *peer = mode_peer(controller.mode, controller.alternate_peer);
    if (peer)
        select_peer(peer);
    if (controller.mode == MODE_FIXED_CLOCK && !controller.alternate_peer)
        controller.peer_option = 0;
}

static void restore_mode(Profile profile)
{
    if (profile.signature != MODE_SIGNATURE)
        profile = (Profile){.mode = MODE_SWITCH};

    controller.mode = profile.mode;
    controller.peer_option = profile.option;
    controller.alternate_peer = profile.alternate;

    /* Unknown modes keep the last peer even though the mode falls back
     * to Switch. An invalid signature selects the Switch peer instead. */
    profiles_select_peer();
    switch (profile.mode) {
        case MODE_FIXED_CLOCK:
            controller.profile_mask = profile.alternate ? 15 : 1;
            break;
        case MODE_SWITCH:
            break;
        case MODE_BLUETOOTH:
            controller.profile_mask = 3;
            break;
        case MODE_FLASHPLAY:
            controller.profile_mask = 15;
            break;
        default:
            controller.mode = MODE_SWITCH;
            controller.profile_mask = 15;
            break;
    }
}

static uint16_t sample(const uint8_t bytes[2])
{
    return bytes[0] | (bytes[1] << 8);
}

void profiles_restore(void)
{
    FlashplayProfile *flashplay = &controller.flashplay;
    records_read(RECORD_FLASHPLAY, flashplay, sizeof *flashplay);
    if (flashplay->signature != 0x55)
        memset(flashplay, 0, sizeof *flashplay);
    memcpy(controller.local_key, flashplay->local_key, sizeof controller.local_key);
    memcpy(controller.identity_key, flashplay->identity_key, sizeof controller.identity_key);

    /* The reads reuse the same scratch space, including on a short read. */
    union {
        ClassicPeer last;
        ClassicPeer peers[PROFILE_COUNT];
        Profile profile;
    } record;
    records_read(RECORD_LAST_PEER, &record.last, sizeof record.last);
    select_peer(&record.last);
    records_read(RECORD_CLASSIC_PEERS, record.peers, sizeof record.peers);
    memcpy(controller.peers, record.peers, sizeof record.peers);
    records_read(RECORD_PROFILE, &record.profile, sizeof record.profile);
    restore_mode(record.profile);
    records_load_settings();

    StickRecord calibration;
    records_read(RECORD_STICK_CALIBRATION, &calibration, sizeof calibration);
    controller.sticks_calibrated = calibration.signature == MODE_SIGNATURE;
    if (controller.sticks_calibrated) {
        for (unsigned i = 0; i < STICK_AXES; i++) {
            controller.sticks.center[i] = sample(calibration.center[i]);
            controller.sticks.low[i] = sample(calibration.low[i]);
            controller.sticks.high[i] = sample(calibration.high[i]);
        }
    }
    records_read(RECORD_INPUT_OPTIONS, controller.saved_options, sizeof controller.saved_options);
    controller.stick_warmup = 0;
    controller.indicator_mask = 1;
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
    Profile profile = {MODE_SIGNATURE, controller.mode, controller.peer_option,
                       controller.alternate_peer};
    records_write(RECORD_PROFILE, &profile, sizeof profile);

    ClassicPeer *peer = mode_peer(controller.mode, controller.alternate_peer);
    if (peer) {
        save_peer(peer);
        records_write(RECORD_CLASSIC_PEERS, controller.peers, sizeof controller.peers);
    } else if (controller.mode == MODE_FLASHPLAY && !controller.peer_state) {
        controller.peer_delay = 30;
    }
    task_delay(1);
}
