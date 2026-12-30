#include "btctrler/tws_link.h"
#include "base/state.h"
#include "btctrler/access_code.h"
#include "btctrler/afh.h"
#include "btctrler/classic_clock.h"
#include "btctrler/hci_codes.h"
#include "btctrler/lmp_receive.h"
#include "btctrler/lmp_reply.h"
#include "btctrler/radio_frame.h"
#include "btctrler/radio_sleep.h"
#include "btctrler/tws.h"
#include <string.h>

MODULE_STATE struct {
    uint8_t pending;
    uint32_t hash;
} tws_link_check;

/* The state goes out when it changes, and every REFRESH_POLLS polls otherwise.
 * With a voice link it goes out in each ESCO_POLLS-th poll of the countdown. */
enum { SUPERVISION_UNIT_SLOTS = 800, REFRESH_POLLS = 30, ESCO_POLLS = 5 };

static uint8_t tws_repeats;
MODULE_STATE uint8_t tws_esco_countdown;

/* The hash of Bernstein, h * 33 + c. */
static uint32_t state_hash(const uint8_t *state)
{
    uint32_t hash = 5381;
    for (unsigned i = 0; i < sizeof(TwsLinkState); ++i)
        hash = hash * 33 + state[i];
    return hash;
}

int tws_link_build(LmpConnection *connection, void *output, int option)
{
    RadioLink *link = connection->link;
    RadioFrame *frame = link->frame;
    TwsLinkState *state = output;
    state->edr = (frame->mode & FRAME_EDR) != 0;
    /* The radio can update the control halfword between these samples. */
    state->rx_enabled = frame->link_control[0] >> FRAME_RX_ENCRYPTION_SHIFT;
    state->tx_enabled = (frame->link_control[0] >> FRAME_TX_ENCRYPTION_SHIFT) & 1;
    state->afh = (frame->format & FRAME_AFH) != 0;
    state->instant = link->link_clock;
    /* Read the start first. A packet can move it past a clock that was read before. */
    uint32_t start = link->supervision_start;
    state->supervision =
        classic_clock_elapsed(start, radio_native_clock()) / SUPERVISION_UNIT_SLOTS;
    memcpy(state->channels, link->channel_map, sizeof state->channels);
    /* Read each volatile halfword once for both bytes of the TWS state. */
    const volatile uint16_t *words = link->frame->key;
    for (unsigned i = 0; i < sizeof frame->key / sizeof *words; ++i) {
        uint16_t word = words[i];
        state->key[2 * i] = word;
        state->key[2 * i + 1] = word >> 8;
    }
    state->offset = 0;
    state->phase = 0;
    state->reserved = 0;
    if (connection->esco) {
        if (option)
            return 0;
        if (!tws_esco_countdown)
            return 0;
        return --tws_esco_countdown % ESCO_POLLS == 0 ? sizeof *state : 0;
    }

    uint32_t hash = state_hash(output);
    if (tws_link_check.hash != hash || tws_repeats >= REFRESH_POLLS) {
        tws_link_check.hash = hash;
        tws_link_check.pending = 1;
        tws_repeats = 0;
        return sizeof *state;
    }
    ++tws_repeats;
    uint8_t pending = tws_link_check.pending;
    if (!pending)
        return 0;
    if (option)
        return sizeof *state;
    tws_link_check.pending = 0;
    return 0;
}

static void synchronize_offset(RadioFrame *frame, const TwsLinkState *state)
{
    (void)frame->bit_offset;
    (void)frame->clock_offset_high;
    (void)frame->clock_offset_low;
    /* This build has no sibling link. The remaining offset path loads
     * the frame pointer at the frame member's offset from address zero. */
    const RadioFrame *peer = *(RadioFrame *volatile *)offsetof(RadioLink, frame);
    uint32_t offset = (uint32_t)peer->clock_offset_high << 16;
    offset |= peer->clock_offset_low;
    offset += state->offset;
    int phase = state->phase + (peer->bit_offset & FRAME_BIT_MASK);
    if (phase >= BT_SLOT_US) {
        phase -= BT_SLOT_US;
        --offset;
    }
    frame->bit_offset = phase;
    radio_set_offset(frame, (int32_t)offset);
}

int tws_link_exchange(LmpConnection *connection, void *data, int length, void *reply)
{
    (void)length;
    (void)reply;
    RadioLink *link = connection->link;
    const TwsLinkState *state = data;
    radio_frame_edr(link->frame, state->edr);
    uint8_t rx = state->rx_enabled, tx = state->tx_enabled;
    radio_frame_encryption(link->frame, rx, tx);
    radio_frame_key(link->frame, state->key);
    int32_t now = (int32_t)radio_native_clock();
    int32_t elapsed = state->supervision * SUPERVISION_UNIT_SLOTS;
    if (now >= elapsed && classic_clock_ahead(now - elapsed, link->supervision_start))
        link->supervision_start = now - elapsed;
    uint32_t instant = state->instant;
    if (classic_clock_ahead(instant, link->link_clock) || !link->link_clock)
        afh_schedule(link, instant, state->afh, state->channels);
    if (state->offset)
        synchronize_offset(link->frame, state);
    return 0;
}

int tws_slot_build(LmpConnection *connection, void *output, int option)
{
    (void)connection;
    (void)output;
    (void)option;
    return 0;
}

int tws_slot_exchange(LmpConnection *connection, void *data, int length, void *reply)
{
    (void)connection;
    (void)data;
    (void)length;
    (void)reply;
    return 0;
}

/* The channel passes an aligned buffer. Only the first six bytes
 * belong to the request. The trailing struct padding is not sent. */
typedef struct {
    uint32_t active;
    uint16_t opcode;
} SlotRequest;

_Static_assert(offsetof(SlotRequest, opcode) == 4 && sizeof(SlotRequest) == 8, "TWS slot request");

void tws_slot_receive(LmpConnection *connection, void *data, int length)
{
    (void)length;
    const SlotRequest *request = data;
    if (!request->active)
        return;
    if (request->opcode == LMP_MAX_SLOTS_REQUEST)
        lmp_reject(connection, LMP_MAX_SLOTS_REQUEST, HCI_INVALID_LMP_PARAMETERS);
    else if (request->opcode == LMP_INCREASE_POWER)
        lmp_power_increase(connection);
}

REGISTER_TWS_CHANNEL(tws_link_channel, 1) = {
    .id = TWS_LINK_CHANNEL,
    .group = 2,
    .build = tws_link_build,
    .exchange = tws_link_exchange,
};

REGISTER_TWS_CHANNEL(tws_slot_channel, 13) = {
    .id = TWS_SLOT_CHANNEL,
    .group = 3,
    .build = tws_slot_build,
    .exchange = tws_slot_exchange,
    .receive = tws_slot_receive,
};
