#include "apps/gamepad/switch/mcu.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/flags.h"

/* McuResponse.type. */
enum { NFC_STATUS = 0x2a, NFC_DATA = 0x3a };
/* NfcTransfer.phase of a read. */
enum { POLL_FIRST, POLL_AGAIN, SEND_FIRST, SEND_REST, READ_COMPLETE };

/* McuResponse.command of the two kinds of reply. */
enum { REPORT_STATUS = 5, REPORT_DATA = 7 };

/* The sizes that the reader puts in its headers. */
enum {
    STATUS_SIZE = 0x0931,
    FIRST_PART_SIZE = 0x0131,
    LAST_PART_SIZE = 0x0927,
    SINGLE_PAGE_SIZE = 0x0840
};

/* The first payload byte of a status. */
enum {
    TAG_IDLE = 0,
    TAG_POLLING = 1,
    TAG_FOUND = 2,
    TAG_WRITING = 3,
    TAG_DONE = 4,
    TAG_INITIALIZING = 0x0b
};

enum { INITIALIZE_POLLS = 5, INITIALIZED = 8 };
/* Status replies after a write during which the next one has to wait. */
enum { WRITE_DELAY = 5 };

/* Each byte is published separately in the report mailbox. */
static void set_header(volatile McuResponse *frame, uint8_t type, uint8_t command, uint8_t sequence,
                       uint8_t block, uint16_t size)
{
    frame->type = type;
    frame->reserved = 0;
    frame->command = command;
    frame->sequence = sequence;
    frame->block = block;
    frame->size_high = (uint8_t)(size >> 8);
    frame->size_low = (uint8_t)size;
}

static void set_status(volatile McuResponse *frame, uint8_t block)
{
    set_header(frame, NFC_STATUS, REPORT_STATUS, 0, block, STATUS_SIZE);
}

/* The status of a tag that has an empty ID. */
static void set_tag_status(volatile McuResponse *frame, uint8_t block, uint8_t state)
{
    static const uint8_t tag[] = {0, 0, 0, 1, 1, 2, 0, 0};
    set_status(frame, block);
    frame->payload[0] = state;
    for (unsigned i = 0; i < sizeof tag; ++i)
        frame->payload[1 + i] = tag[i];
}

static void first_fragment(SwitchSession *session)
{
    volatile McuResponse *reply = &session->mcu;
    NfcReadPayload *part = &session->mcu.read;
    static const uint8_t prefix[sizeof part->prefix] = {TAG_FOUND, 0, 0, 0, 1, 2, 0, 0};
    set_header(reply, NFC_DATA, REPORT_DATA, 1, 0, FIRST_PART_SIZE);
    for (unsigned i = 0; i < sizeof prefix; ++i)
        reply->payload[i] = prefix[i];
    __builtin_memset(part->metadata, 0, sizeof part->metadata);
    for (unsigned i = 0; i < sizeof part->signature; i++)
        part->signature[i] = 0;

    uint8_t block = session->nfc.block;
    if (block) {
        /* A one-based request selects one page and skips the continuation. */
        session->mcu.size_high = SINGLE_PAGE_SIZE >> 8;
        session->mcu.size_low = SINGLE_PAGE_SIZE & 0xff;
        part->range_count = 1;
        part->primary.first = 3;
        part->primary.last = 3;
        __builtin_memset(part->extra, 0, sizeof part->extra);
        for (unsigned i = 0; i < NFC_PAGE_SIZE; i++)
            part->data[i] = session->tag[(block - 1) * NFC_PAGE_SIZE + i];
        session->nfc.phase = READ_COMPLETE;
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
            part->data[i] = session->tag[i];
    }
}

static void read_tag(SwitchSession *session)
{
    NfcTransfer *transfer = &session->nfc;
    volatile McuResponse *reply = &session->mcu;
    switch (transfer->phase) {
        case POLL_FIRST:
            transfer->phase = POLL_AGAIN;
            set_tag_status(reply, 0, TAG_FOUND);
            break;
        case POLL_AGAIN:
            transfer->phase = SEND_FIRST;
            set_tag_status(reply, 0, TAG_FOUND);
            break;
        case SEND_FIRST:
            transfer->phase = SEND_REST;
            first_fragment(session);
            break;
        case READ_COMPLETE:
            set_tag_status(reply, 0, TAG_DONE);
            if (transfer->write_delay)
                transfer->write_delay--;
            break;
        case SEND_REST:
            transfer->phase = READ_COMPLETE;
            set_header(reply, NFC_DATA, REPORT_DATA, 2, 0, LAST_PART_SIZE);
            for (unsigned i = 0; i < NFC_TAG_SIZE - NFC_FIRST_PART; ++i)
                session->mcu.payload[i] = session->tag[NFC_FIRST_PART + i];
            break;
        default:
            break;
    }
}

void switch_mcu_response(SwitchSession *session)
{
    enum { CLEARED_BYTES = 30 };
    NfcTransfer *transfer = &session->nfc;
    volatile McuResponse *reply = &session->mcu;
    uint8_t *buffer = (uint8_t *)&session->mcu;
    for (unsigned i = 0; i < sizeof session->mcu; ++i)
        buffer[i] = 0;

    if (transfer->command == NFC_INITIALIZE) {
        set_status(reply, 0);
        if (transfer->poll_count <= INITIALIZE_POLLS) {
            transfer->poll_count++;
            reply->payload[0] = TAG_INITIALIZING;
        } else {
            reply->payload[0] = TAG_IDLE;
            transfer->poll_count = INITIALIZED;
        }
    } else if (transfer->command == NFC_POLL) {
        set_status(reply, 0);
        for (unsigned i = 0; i < CLEARED_BYTES; ++i)
            reply->payload[i] = 0;
        reply->payload[0] = TAG_POLLING;
    } else if (transfer->command == NFC_IDLE) {
        set_status(reply, 0);
        reply->payload[0] = TAG_IDLE;
    } else if (transfer->command == NFC_WRITE) {
        if (report_flags_test(NFC_WRITE_ACTIVE)) {
            /* Recheck completion before the first status byte is visible. */
            unsigned flags = report_flags();
            set_tag_status(reply, transfer->block, TAG_WRITING);
            if (flags & NFC_WRITE_COMPLETE)
                transfer->write_delay = WRITE_DELAY;
        }
    } else if (transfer->command == NFC_READ) {
        read_tag(session);
    }
}

void switch_end_write(void)
{
    report_flags_clear(NFC_WRITE_ACTIVE);
    report_flags_clear(NFC_WRITE_COMPLETE);
}
