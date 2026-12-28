#include "switch/mcu.h"
#include "switch/request.h"
#include "switch/session_state.h"
#include "system/flags.h"

enum { NFC_STATUS = 0x2a, NFC_DATA = 0x3a };
enum { POLL_FIRST, POLL_AGAIN, SEND_FIRST, SEND_REST, READ_COMPLETE };

/* Each status byte is published separately in the report mailbox. */
#define SET_HEADER(frame, kind, code, part, page, high, low)                                       \
    do {                                                                                           \
        (frame)->type = (kind);                                                                    \
        (frame)->reserved = 0;                                                                     \
        (frame)->command = (code);                                                                 \
        (frame)->sequence = (part);                                                                \
        (frame)->block = (page);                                                                   \
        (frame)->size_high = (high);                                                               \
        (frame)->size_low = (low);                                                                 \
    } while (0)

#define SET_TAG_STATUS(frame, page, state)                                                         \
    do {                                                                                           \
        SET_HEADER(frame, NFC_STATUS, 5, 0, page, 9, 0x31);                                        \
        (frame)->payload[0] = (state);                                                             \
        (frame)->payload[1] = 0;                                                                   \
        (frame)->payload[2] = 0;                                                                   \
        (frame)->payload[3] = 0;                                                                   \
        (frame)->payload[4] = 1;                                                                   \
        (frame)->payload[5] = 1;                                                                   \
        (frame)->payload[6] = 2;                                                                   \
        (frame)->payload[7] = 0;                                                                   \
        (frame)->payload[8] = 0;                                                                   \
    } while (0)

static void first_fragment(void)
{
    volatile McuResponse *reply = &switch_session.mcu;
    NfcReadPayload *part = &switch_session.mcu.read;
    SET_HEADER(reply, NFC_DATA, 7, 1, 0, 1, 0x31);
    reply->payload[0] = 2;
    reply->payload[1] = 0;
    reply->payload[2] = 0;
    reply->payload[3] = 0;
    reply->payload[4] = 1;
    reply->payload[5] = 2;
    reply->payload[6] = 0;
    reply->payload[7] = 0;
    /* These fixed fields are cleared in place. The freestanding build
     * otherwise sends memset through the C library. */
    __builtin_memset(part->metadata, 0, sizeof part->metadata);
    for (unsigned i = 0; i < sizeof part->signature; i++)
        part->signature[i] = 0;

    uint8_t block = switch_session.nfc.block;
    if (block) {
        /* A one-based request selects one page and skips the continuation. */
        switch_session.mcu.size_high = 8;
        switch_session.mcu.size_low = 0x40;
        part->range_count = 1;
        part->primary.first = 3;
        part->primary.last = 3;
        __builtin_memset(part->extra, 0, sizeof part->extra);
        for (unsigned i = 0; i < NFC_PAGE_SIZE; i++)
            part->data[i] = switch_session.tag[(block - 1) * NFC_PAGE_SIZE + i];
        switch_session.nfc.phase = READ_COMPLETE;
    } else {
        part->range_count = 3;
        part->primary.first = 0;
        part->primary.last = 59;
        part->extra[0].first = 60;
        part->extra[0].last = 119;
        part->extra[1].first = 120;
        part->extra[1].last = 134;
        part->extra[2].first = 0;
        part->extra[2].last = 0;
        for (unsigned i = 0; i < sizeof part->data; i++)
            part->data[i] = switch_session.tag[i];
    }
}

static void read_tag(void)
{
    NfcTransfer *transfer = &switch_session.nfc;
    volatile McuResponse *reply = &switch_session.mcu;
    switch (transfer->phase) {
        case POLL_FIRST:
            transfer->phase = POLL_AGAIN;
            SET_TAG_STATUS(reply, 0, 2);
            break;
        case POLL_AGAIN:
            transfer->phase = SEND_FIRST;
            SET_TAG_STATUS(reply, 0, 2);
            break;
        case SEND_FIRST:
            transfer->phase = SEND_REST;
            first_fragment();
            break;
        case READ_COMPLETE:
            SET_TAG_STATUS(reply, 0, 4);
            if (transfer->write_delay)
                transfer->write_delay--;
            break;
        case SEND_REST:
            transfer->phase = READ_COMPLETE;
            SET_HEADER(&switch_session.mcu, NFC_DATA, 7, 2, 0, 9, 0x27);
            for (unsigned i = 0; i < NFC_TAG_SIZE - NFC_FIRST_PART; ++i)
                switch_session.mcu.payload[i] = switch_session.tag[NFC_FIRST_PART + i];
            break;
    }
}

void switch_mcu_response(void)
{
    NfcTransfer *transfer = &switch_session.nfc;
    volatile McuResponse *reply = &switch_session.mcu;
    uint8_t *buffer = (uint8_t *)&switch_session.mcu;
    for (unsigned i = 0; i < sizeof switch_session.mcu; ++i)
        buffer[i] = 0;

    if (transfer->command == NFC_INITIALIZE) {
        SET_HEADER(reply, NFC_STATUS, 5, 0, 0, 9, 0x31);
        if (transfer->poll_count <= 5) {
            transfer->poll_count++;
            reply->payload[0] = 0x0b;
        } else {
            reply->payload[0] = 0;
            transfer->poll_count = 8;
        }
    } else if (transfer->command == NFC_POLL) {
        SET_HEADER(reply, NFC_STATUS, 5, 0, 0, 9, 0x31);
        for (unsigned i = 0; i < 30; ++i)
            reply->payload[i] = 0;
        reply->payload[0] = 1;
    } else if (transfer->command == NFC_IDLE) {
        SET_HEADER(reply, NFC_STATUS, 5, 0, 0, 9, 0x31);
        reply->payload[0] = 0;
    } else if (transfer->command == NFC_WRITE) {
        if (report_flags_test(NFC_WRITE_ACTIVE)) {
            /* Recheck completion before the first status byte is visible. */
            unsigned flags = report_flags();
            SET_TAG_STATUS(reply, transfer->block, 3);
            if (flags & NFC_WRITE_COMPLETE)
                transfer->write_delay = 5;
        }
    } else if (transfer->command == NFC_READ) {
        read_tag();
    }
}

void switch_end_write(void)
{
    report_flags_clear(NFC_WRITE_ACTIVE);
    report_flags_clear(NFC_WRITE_COMPLETE);
}
