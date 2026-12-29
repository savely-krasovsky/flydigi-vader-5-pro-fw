#include "apps/gamepad/switch/request.h"
#include "kernel/heap.h"
#include "apps/gamepad/switch/mcu.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/flags.h"

/* The wireless output report follows the nine-byte ACL and HID prefix. */
typedef struct {
    uint8_t prefix[SWITCH_ACL_PREFIX];
    RumblePacket vibration;
    uint8_t operation, command, block, reserved[2], length;
    uint8_t payload[75];
} McuRequest;

_Static_assert(sizeof(McuRequest) == 100 && offsetof(McuRequest, payload) == 25, "MCU output");

/* McuRequest.operation. */
enum { REQUEST_STATUS = 1, REQUEST_NFC = 2 };
/* McuResponse.type of a state report and of an empty reply. */
enum { MCU_STATE_REPORT = 0x01, MCU_EMPTY = 0xff };
/* The firmware version of the MCU in a state report. */
enum { MCU_VERSION_MAJOR = 5, MCU_VERSION_MINOR = 24 };

/* The start of a write: page 4 of the tag, and then sections, each behind
 * its page and its size. */
typedef struct {
    uint8_t reserved[17];
    uint8_t header[NFC_PAGE_SIZE];
    uint8_t kind, page, size;
    uint8_t data[];
} NfcWriteStart;

_Static_assert(offsetof(NfcWriteStart, data) == 24, "NFC write request");

enum { WRITE_START_KIND = 3, WRITE_HEADER_PAGE = 4 };

/* An empty reply clears the first payload byte as well as the header.
 * Keep the rest of the previous payload for the next report. */
static void clear_response(SwitchSession *session)
{
    McuResponse *response = &session->mcu;
    uint8_t *bytes = (uint8_t *)response;
    bytes[0] = MCU_EMPTY;
    __builtin_memset(bytes + 1, 0, offsetof(McuResponse, payload));
}

static void status_request(SwitchSession *session)
{
    if (!session->report_mode) {
        clear_response(session);
        switch_send_extended(session);
        return;
    }
    bool scanning = session->mcu_mode == MCU_MODE_NFC;
    volatile NfcTransfer *transfer = &session->nfc;
    if (scanning) {
        switch_end_write();
        transfer->command = NFC_INITIALIZE;
        transfer->poll_count = 0;
    }
    volatile McuResponse *response = &session->mcu;
    response->type = MCU_STATE_REPORT;
    response->reserved = 0;
    response->command = 0;
    response->sequence = 0;
    response->block = MCU_VERSION_MAJOR;
    response->size_high = 0;
    response->size_low = MCU_VERSION_MINOR;
    response->payload[0] = scanning ? MCU_MODE_NFC : MCU_MODE_STANDBY;
    switch_send_extended(session);
    if (!scanning)
        transfer->status_count++;
}

static void start_write(SwitchSession *session, const McuRequest *request)
{
    const NfcWriteStart *start = (const NfcWriteStart *)request->payload;
    if (start->kind != WRITE_START_KIND)
        return;
    NfcTransfer *transfer = &session->nfc;
    transfer->write_page = start->page;
    transfer->write_size = start->size;
    transfer->write_section = 1;
    transfer->write_offset = 0;
    uint8_t *page = session->tag + WRITE_HEADER_PAGE * NFC_PAGE_SIZE;
    unsigned length = (uint8_t)(request->length - sizeof *start);
    page[0] = start->header[0];
    page[1] = start->header[1];
    page[2] = start->header[2];
    page[3] = start->header[3];
    const uint8_t *data = start->data;
    for (unsigned i = 0; length; length--, i++, data++) {
        session->tag[NFC_PAGE_SIZE * transfer->write_page + i] = *data;
        if (++transfer->write_offset == transfer->write_size) {
            /* Read the next page and size two bytes behind the cursor. */
            transfer->write_page = data[-2];
            transfer->write_size = data[-1];
            transfer->write_section++;
        }
    }
}

static void continue_write(SwitchSession *session, const McuRequest *request)
{
    NfcTransfer *transfer = &session->nfc;
    const uint8_t *data = request->payload;
    /* A continuation keeps the current page and section length until it
     * reaches the next header. Publish the offset after each tag byte. */
    volatile NfcTransfer *section = transfer;
    unsigned page = section->write_page;
    unsigned length = ((const volatile McuRequest *)request)->length;
    uint8_t size = transfer->write_size;
    for (unsigned i = 0; i < length;) {
        session->tag[page * NFC_PAGE_SIZE + transfer->write_offset] = data[i++];
        if (++transfer->write_offset != size)
            continue;
        section->write_offset = 0;
        const volatile uint8_t *header = data + i;
        page = header[0];
        section->write_page = page;
        section->write_size = header[1];
        transfer->write_section++;
        /* The next section starts after its two header bytes. A signed
         * count leaves the tail empty when the packet ends in the header. */
        int remaining = (int)length - 2 - (int)i;
        uint8_t offset = 0;
        while (offset < remaining) {
            session->tag[page * NFC_PAGE_SIZE + offset] = data[i + 2 + offset];
            transfer->write_offset = ++offset;
        }
        break;
    }
}

/* The reader advances the phase as it builds the reply. Acknowledge
 * the request at handoff without clearing the newly selected phase. */
static void read_request(SwitchSession *session, const McuRequest *request)
{
    NfcTransfer *transfer = &session->nfc;
    report_flags_clear(NFC_WRITE_COMPLETE);
    transfer->command = NFC_READ;
    transfer->block = request->payload[2];
    transfer->poll_count = 0;
    transfer->phase = 0;
    switch_mcu_response(session);
    switch_send_extended(session);
    transfer->request = 0;
}

static void nfc_request(SwitchSession *session, const McuRequest *request)
{
    NfcTransfer *transfer = &session->nfc;
    switch (request->command) {
        case NFC_INITIALIZE:
            transfer->poll_count = 0;
            return;
        case NFC_POLL: {
            volatile NfcTransfer *poll = transfer;
            poll->poll_count = 0;
            poll->command = NFC_POLL;
            poll->write_delay = 0;
            switch_mcu_response(session);
            switch_send_extended(session);
            transfer->request = 0;
            return;
        }
        case NFC_IDLE:
            transfer->command = NFC_IDLE;
            transfer->poll_count = 0;
            switch_mcu_response(session);
            break;
        case NFC_FINISH_WRITE:
            if (transfer->command == NFC_WRITE)
                report_flags_set(NFC_WRITE_COMPLETE);
            switch_mcu_response(session);
            break;
        case NFC_READ:
            read_request(session, request);
            return;
        case NFC_WRITE:
            transfer->command = NFC_WRITE;
            report_flags_clear(NFC_WRITE_COMPLETE);
            transfer->block = request->block;
            if (transfer->block == 1)
                start_write(session, request);
            else
                continue_write(session, request);
            switch_mcu_response(session);
            transfer->phase = 0;
            break;
        default:
            clear_response(session);
            break;
    }
    switch_send_extended(session);
    transfer->request = 0;
}

static void handle_request(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                           McuRequest *request)
{
    report_flags_clear(MCU_PENDING);
    /* The HID callback can refill the mailbox as soon as MCU_PENDING
     * is cleared. Latch the length once and read the bytes in order. */
    const volatile uint8_t *mailbox = session->mcu_mailbox;
    uint8_t *bytes = (uint8_t *)request;
    unsigned length = session->mcu_length;
    while (length--)
        *bytes++ = *mailbox++;

    /* A request too short for the vibration leaves what the heap block had. */
    const uint8_t *vibration = (const uint8_t *)&request->vibration;
    uint8_t *motor = (uint8_t *)&session->rumble;
    for (unsigned i = 0; i < sizeof session->rumble; i++)
        motor[i] = vibration[i]; // NOLINT(clang-analyzer-core.uninitialized.Assign): see above
    switch_rumble_apply(session, wireless_level, usb_level);
    unsigned operation = request->operation;
    if (operation == REQUEST_NFC)
        nfc_request(session, request);
    else if (operation == REQUEST_STATUS)
        status_request(session);
}

void switch_serve_requests(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level)
{
    session->nfc.request_ticks++;
    if (report_flags_test(MCU_RESUME))
        report_flags_clear(MCU_RESUME);
    if (report_flags_test(STANDARD_REQUEST)) {
        report_flags_clear(STANDARD_REQUEST);
        session->report_mode = 0;
        session->usb = 0;
        report_flags_clear(MCU_READY);
    }
    if (report_flags_test(EXTENDED_REQUEST)) {
        report_flags_clear(EXTENDED_REQUEST);
        switch_end_write();
        /* Start publishes the new command before clearing its count.
         * A poll publishes these two bytes in the opposite order. */
        volatile NfcTransfer *transfer = &session->nfc;
        transfer->command = NFC_INITIALIZE;
        transfer->poll_count = 0;
        uint8_t *bytes = (uint8_t *)&session->mcu;
        for (unsigned i = 0; i < sizeof session->mcu; ++i)
            bytes[i] = 0;
        session->report_mode = 0;
        clear_response(session);
        report_flags_clear(MCU_READY);
    }
    McuRequest *request = malloc(sizeof *request);
    if (report_flags_test(MCU_PENDING))
        handle_request(session, wireless_level, usb_level, request);
    free(request);
}
