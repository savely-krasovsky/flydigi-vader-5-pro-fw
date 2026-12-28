#include "bluetooth/tws.h"
#include "reconstruction/literals.h"
#include "bluetooth/access_code.h"
#include "bluetooth/afh.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_receive.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { SUPERVISION_UNIT = 800, REFRESH_INTERVAL = 30, ESCO_INTERVAL = 5, SLOT_US = 625 };

static uint8_t tws_repeats;
uint8_t tws_esco_countdown;

/* Empty constraints preserve the BR23 compiler's register lifetimes across
 * the clock read and keep the two packet length decisions independent. */
int tws_link_build(LmpConnection *connection, uint8_t *output, int option)
{
    RadioLink *link = connection->link;
    RadioFrame *frame = link->frame;
    TwsLinkState *state = (TwsLinkState *)output;
    state->edr = (frame->mode >> 3) & 1;
    /* The radio can update the control halfword between these samples. */
    state->rx_enabled = frame->link_control[0] >> 15;
    state->tx_enabled = (frame->link_control[0] >> 7) & 1;
    state->afh = (frame->format >> 6) & 1;
    __asm__ volatile("" : : "r"(option));
    state->instant = link->link_clock;
    /* Latching the native clock can race a new supervision timestamp. */
    register uint32_t start __asm__("r3") = link->supervision_start;
    __asm__ volatile("" : : "r"(start));
    state->supervision = classic_clock_elapsed(start, radio_native_clock()) / SUPERVISION_UNIT;
    memcpy(state->channels, link->channel_map, sizeof state->channels);
    memcpy(state->key, (const void *)link->frame->key, sizeof state->key);
    state->offset = 0;
    state->phase = 0;
    state->reserved = 0;
    if (connection->esco) {
        if (option)
            return 0;
        if (!tws_esco_countdown)
            return 0;
        unsigned length = --tws_esco_countdown % ESCO_INTERVAL == 0 ? sizeof *state : 0;
        __asm__ volatile("" : : "r"(length));
        return length;
    }

    uint32_t hash = 5381;
    __asm__ volatile("" : : "r"(hash));
    for (unsigned i = 0; i < sizeof *state; ++i)
        hash = hash * 33 + output[i];
    if (controller.tws_link_hash != hash || tws_repeats >= REFRESH_INTERVAL) {
        controller.tws_link_hash = hash;
        controller.tws_link_pending = 1;
        tws_repeats = 0;
        return sizeof *state;
    }
    ++tws_repeats;
    uint8_t pending = controller.tws_link_pending;
    unsigned length = 0;
    __asm__ volatile("" : : "r"(length));
    if (!pending)
        return length;
    if (option)
        return sizeof *state;
    controller.tws_link_pending = 0;
    return length;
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
    int phase = state->phase + (peer->bit_offset & 0x3ff);
    if (phase >= SLOT_US) {
        phase -= SLOT_US;
        --offset;
    }
    frame->bit_offset = phase;
    radio_set_offset(frame, offset);
}

int tws_link_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply)
{
    (void)length;
    (void)reply;
    RadioLink *link = connection->link;
    const TwsLinkState *state = (const TwsLinkState *)data;
    radio_frame_edr(link->frame, state->edr);
    uint8_t rx = state->rx_enabled, tx = state->tx_enabled;
    radio_frame_encryption(link->frame, rx, tx);
    memcpy((void *)link->frame->key, state->key, sizeof state->key);
    int32_t now = radio_native_clock();
    int32_t elapsed = state->supervision * SUPERVISION_UNIT;
    if (now >= elapsed && classic_clock_ahead(now - elapsed, link->supervision_start))
        link->supervision_start = now - elapsed;
    uint32_t instant = state->instant;
    if (classic_clock_ahead(instant, link->link_clock) || !link->link_clock)
        afh_schedule(link, instant, state->afh, state->channels);
    if (state->offset)
        synchronize_offset(link->frame, state);
    return 0;
}

int tws_slot_build(LmpConnection *connection, uint8_t *output, int option)
{
    (void)connection;
    (void)output;
    (void)option;
    return 0;
}

int tws_slot_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply)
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

void tws_slot_receive(LmpConnection *connection, uint8_t *data, int length)
{
    enum { INVALID_LMP_PARAMETERS = 0x1e };
    (void)length;
    const SlotRequest *request = (const SlotRequest *)data;
    if (!request->active)
        return;
    if (request->opcode == LMP_MAX_SLOTS_REQUEST)
        lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED,
                     LMP_MAX_SLOTS_REQUEST >> 1, INVALID_LMP_PARAMETERS);
    else if (request->opcode == LMP_INCREASE_POWER)
        lmp_power_increase(connection);
}

REGISTER_TWS_CHANNEL(tws_link_channel, 1) = {
    .id = 1,
    .group = 2,
    .build = tws_link_build,
    .exchange = tws_link_exchange,
};

REGISTER_TWS_CHANNEL(tws_slot_channel, 13) = {
    .id = 13,
    .group = 3,
    .build = tws_slot_build,
    .exchange = tws_slot_exchange,
    .receive = tws_slot_receive,
};
