#include "switch/request.h"
#include "reconstruction/ram.h"
#include "switch/subcommand.h"
#include "system/heap.h"

/* The wireless output report follows the nine-byte ACL and HID prefix. */
typedef struct {
    uint8_t prefix[9];
    RumblePacket vibration;
    uint8_t operation, command, block, reserved[2], length;
    uint8_t payload[75];
} McuRequest;

_Static_assert(sizeof(McuRequest) == 100 && offsetof(McuRequest, payload) == 25, "MCU output");

/* An empty reply clears the first payload byte as well as the header.
 * Keep the rest of the previous payload for the next report. */
#define CLEAR_MCU_RESPONSE()                                                                       \
    do {                                                                                           \
        uint8_t *prefix = (uint8_t *)&controller.mcu;                                              \
        prefix[0] = 0xff;                                                                          \
        __builtin_memset(prefix + 1, 0, 7);                                                        \
    } while (0)

static void status_request(void)
{
    if (!controller.report_mode) {
        CLEAR_MCU_RESPONSE();
        switch_send_extended();
        return;
    }
    bool scanning = controller.mcu_mode == 4;
    volatile NfcTransfer *transfer = &controller.nfc;
    if (scanning) {
        switch_end_write();
        transfer->command = NFC_INITIALIZE;
        transfer->poll_count = 0;
    }
    volatile McuResponse *response = &controller.mcu;
    response->type = 1;
    response->reserved = 0;
    response->command = 0;
    response->sequence = 0;
    response->block = 5;
    response->size_high = 0;
    response->size_low = 24;
    response->payload[0] = scanning ? 4 : 1;
    switch_send_extended();
    if (!scanning)
        transfer->status_count++;
}

static void start_write(const McuRequest *request)
{
    const uint8_t *payload = request->payload;
    if (payload[21] != 3)
        return;
    NfcTransfer *transfer = &controller.nfc;
    transfer->write_page = payload[22];
    transfer->write_size = payload[23];
    transfer->write_section = 1;
    transfer->write_offset = 0;
    /* The header carries all of page 4 ahead of the sections. */
    const uint8_t *header = payload + 17;
    uint8_t *page = controller.tag + 4 * NFC_PAGE_SIZE;
    unsigned length = (uint8_t)(request->length - 24);
    page[0] = header[0];
    page[1] = header[1];
    page[2] = header[2];
    page[3] = header[3];
    const uint8_t *data = payload + 24;
    for (unsigned i = 0; length; length--, i++, data++) {
        controller.tag[NFC_PAGE_SIZE * transfer->write_page + i] = *data;
        if (++transfer->write_offset == transfer->write_size) {
            /* Read the next page and size two bytes behind the cursor. */
            transfer->write_page = data[-2];
            transfer->write_size = data[-1];
            transfer->write_section++;
        }
    }
}

static void continue_write(const McuRequest *request)
{
    NfcTransfer *transfer = &controller.nfc;
    const uint8_t *data = request->payload;
    /* A continuation keeps the current page and section length until it
     * reaches the next header. Publish the offset after each tag byte. */
    volatile NfcTransfer *section = transfer;
    unsigned page = section->write_page;
    unsigned length = ((const volatile McuRequest *)request)->length;
    uint8_t size = transfer->write_size;
    for (unsigned i = 0; i < length;) {
        controller.tag[page * NFC_PAGE_SIZE + transfer->write_offset] = data[i++];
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
        /* Test the low byte on entry as well as on subsequent passes. */
        uint8_t offset = 0;
        __asm__("" : "+r"(offset));
        while (offset < remaining) {
            controller.tag[page * NFC_PAGE_SIZE + offset] = data[i + 2 + offset];
            transfer->write_offset = ++offset;
        }
        break;
    }
}

/* The reader advances the phase as it builds the reply. Acknowledge
 * the request at handoff without clearing the newly selected phase. */
static void read_request(const McuRequest *request, NfcTransfer *transfer)
{
    controller.report_flags &= ~NFC_WRITE_COMPLETE;
    transfer->command = NFC_READ;
    transfer->block = request->payload[2];
    transfer->poll_count = 0;
    transfer->phase = 0;
    switch_mcu_response();
    switch_send_extended();
    transfer->request = 0;
}

static void nfc_request(const McuRequest *request)
{
    enum { NFC_FINISH_WRITE = 4 };
    NfcTransfer *transfer = &controller.nfc;
    switch (request->command) {
        case NFC_INITIALIZE:
            transfer->poll_count = 0;
            return;
        case NFC_POLL: {
            volatile NfcTransfer *poll = transfer;
            poll->poll_count = 0;
            poll->command = NFC_POLL;
            poll->write_delay = 0;
            switch_mcu_response();
            switch_send_extended();
            transfer->request = 0;
            return;
        }
        case NFC_IDLE:
            transfer->command = NFC_IDLE;
            transfer->poll_count = 0;
            switch_mcu_response();
            break;
        case NFC_FINISH_WRITE:
            if (transfer->command == NFC_WRITE)
                controller.report_flags |= NFC_WRITE_COMPLETE;
            switch_mcu_response();
            break;
        case NFC_READ:
            read_request(request, transfer);
            return;
        case NFC_WRITE:
            transfer->command = NFC_WRITE;
            controller.report_flags &= ~NFC_WRITE_COMPLETE;
            transfer->block = request->block;
            if (transfer->block == 1)
                start_write(request);
            else
                continue_write(request);
            switch_mcu_response();
            transfer->phase = 0;
            break;
        default:
            CLEAR_MCU_RESPONSE();
            break;
    }
    switch_send_extended();
    transfer->request = 0;
}

static void handle_request(McuRequest *request)
{
    controller.report_flags &= ~MCU_PENDING;
    /* The HID callback can refill the mailbox as soon as MCU_PENDING
     * is cleared. Latch the length once and read the bytes in order. */
    const volatile uint8_t *mailbox = controller.mcu_mailbox;
    uint8_t *bytes = (uint8_t *)request;
    unsigned length = controller.mcu_length;
    while (length--)
        *bytes++ = *mailbox++;

    const uint8_t *vibration = (const uint8_t *)&request->vibration;
    uint8_t *motor = (uint8_t *)&controller.switch_rumble;
    for (unsigned i = 0; i < sizeof controller.switch_rumble; i++)
        motor[i] = vibration[i];
    switch_rumble_apply();
    unsigned operation = request->operation;
    if (__builtin_expect(operation == 2, false)) {
        nfc_request(request);
    } else {
        /* Retain both the operation and the flag address across the NFC test. */
        __asm__("" : : "r"(operation), "r"(&controller.report_flags));
        if (operation == 1)
            status_request();
    }
}

void switch_requests(void)
{
    controller.nfc.request_ticks++;
    if (controller.report_flags & MCU_RESUME)
        controller.report_flags &= ~MCU_RESUME;
    if (controller.report_flags & STANDARD_REQUEST) {
        controller.report_flags &= ~STANDARD_REQUEST;
        controller.report_mode = 0;
        controller.switch_usb = 0;
        controller.report_flags &= ~MCU_READY;
    }
    if (controller.report_flags & EXTENDED_REQUEST) {
        controller.report_flags &= ~EXTENDED_REQUEST;
        switch_end_write();
        /* Start publishes the new command before clearing its count.
         * A poll publishes these two bytes in the opposite order. */
        volatile NfcTransfer *transfer = &controller.nfc;
        transfer->command = NFC_INITIALIZE;
        transfer->poll_count = 0;
        uint8_t *bytes = (uint8_t *)&controller.mcu;
        for (unsigned i = 0; i < sizeof controller.mcu; ++i)
            bytes[i] = 0;
        controller.report_mode = 0;
        CLEAR_MCU_RESPONSE();
        controller.report_flags &= ~MCU_READY;
    }
    McuRequest *request = malloc(sizeof *request);
    if (__builtin_expect((controller.report_flags & MCU_PENDING) != 0, false))
        handle_request(request);
    free(request);
}
