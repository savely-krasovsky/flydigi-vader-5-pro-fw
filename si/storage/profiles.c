#include "storage/profiles.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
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

static void restore_mode(Profile profile)
{
    enum { BLUETOOTH, SWITCH, PRIMARY, ALTERNATE };
    if (profile.signature != MODE_SIGNATURE)
        profile = (Profile){.mode = MODE_SWITCH};

    controller.mode = profile.mode;
    controller.peer_option = profile.option;
    controller.alternate_peer = profile.alternate;

    /* Unknown modes keep the last peer even though the mode falls back
     * to Switch. An invalid signature selects the Switch peer instead. */
    switch (profile.mode) {
        case MODE_FIXED_CLOCK:
            if (!profile.alternate)
                controller.peer_option = 0;
            select_peer(&controller.peers[profile.alternate ? ALTERNATE : PRIMARY]);
            controller.profile_mask = profile.alternate ? 15 : 1;
            break;
        case MODE_SWITCH:
            select_peer(&controller.peers[SWITCH]);
            break;
        case MODE_BLUETOOTH:
            select_peer(&controller.peers[BLUETOOTH]);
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
