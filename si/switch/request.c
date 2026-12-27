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

static inline void empty_response(void)
{
    controller.mcu.type = 0xff;
    /* An empty response clears the rest of the eight-byte prefix,
     * including the first payload byte. The remaining data survives. */
    uint8_t *bytes = (uint8_t *)&controller.mcu;
    for (unsigned i = 1; i < 8; i++)
        bytes[i] = 0;
}

static void status_request(void)
{
    if (!controller.report_mode) {
        empty_response();
        switch_send_extended();
        return;
    }
    bool scanning = controller.mcu_mode == 4;
    if (scanning) {
        switch_end_write();
        controller.nfc.command = NFC_INITIALIZE;
        controller.nfc.poll_count = 0;
    }
    McuResponse *response = &controller.mcu;
    response->type = 1;
    response->reserved = response->command = response->sequence = 0;
    response->block = 5;
    response->size_high = 0;
    response->size_low = 24;
    response->payload[0] = scanning ? 4 : 1;
    switch_send_extended();
    if (!scanning)
        controller.nfc.status_count++;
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
    for (unsigned i = 0; i < NFC_PAGE_SIZE; i++)
        controller.tag[4 * NFC_PAGE_SIZE + i] = payload[17 + i];
    unsigned length = (uint8_t)(request->length - 24);
    for (unsigned i = 0; i < length; i++) {
        controller.tag[NFC_PAGE_SIZE * transfer->write_page + i] = payload[24 + i];
        if (++transfer->write_offset == transfer->write_size) {
            transfer->write_page = payload[22 + i];
            transfer->write_size = payload[23 + i];
            transfer->write_section++;
        }
    }
}

static void continue_write(const McuRequest *request)
{
    NfcTransfer *transfer = &controller.nfc;
    const uint8_t *data = request->payload;
    for (unsigned i = 0; i < request->length;) {
        controller.tag[transfer->write_page * NFC_PAGE_SIZE + transfer->write_offset] = data[i++];
        if (++transfer->write_offset != transfer->write_size)
            continue;
        transfer->write_offset = 0;
        transfer->write_page = data[i++];
        transfer->write_size = data[i++];
        transfer->write_section++;
        while (i < request->length)
            controller.tag[transfer->write_page * NFC_PAGE_SIZE + transfer->write_offset++] =
                data[i++];
        break;
    }
}

static void nfc_request(const McuRequest *request)
{
    NfcTransfer *transfer = &controller.nfc;
    switch (request->command) {
        case 0:
            transfer->poll_count = 0;
            return;
        case NFC_POLL:
            transfer->poll_count = 0;
            transfer->command = NFC_POLL;
            transfer->write_delay = 0;
            break;
        case NFC_IDLE:
            transfer->command = NFC_IDLE;
            transfer->poll_count = 0;
            break;
        case 4:
            if (transfer->command == NFC_WRITE)
                controller.report_flags |= NFC_WRITE_COMPLETE;
            break;
        case NFC_READ:
            controller.report_flags &= ~NFC_WRITE_COMPLETE;
            transfer->command = NFC_READ;
            transfer->block = request->payload[2];
            transfer->poll_count = transfer->phase = 0;
            break;
        case NFC_WRITE:
            transfer->command = NFC_WRITE;
            controller.report_flags &= ~NFC_WRITE_COMPLETE;
            transfer->block = request->block;
            if (transfer->block == 1)
                start_write(request);
            else
                continue_write(request);
            break;
        default:
            empty_response();
            switch_send_extended();
            transfer->request = 0;
            return;
    }
    switch_mcu_response();
    if (request->command == NFC_WRITE)
        transfer->phase = 0;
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
    switch (request->operation) {
        case 1:
            status_request();
            break;
        case 2:
            nfc_request(request);
            break;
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
        controller.nfc.command = NFC_INITIALIZE;
        controller.nfc.poll_count = 0;
        uint8_t *bytes = (uint8_t *)&controller.mcu;
        for (unsigned i = 0; i < sizeof controller.mcu; ++i)
            bytes[i] = 0;
        controller.report_mode = 0;
        empty_response();
        controller.report_flags &= ~MCU_READY;
    }
    McuRequest *request = malloc(sizeof *request);
    if (controller.report_flags & MCU_PENDING)
        handle_request(request);
    free(request);
}
