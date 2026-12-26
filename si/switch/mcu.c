#include "switch/mcu.h"
#include "switch/request.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { NFC_STATUS = 0x2a, NFC_DATA = 0x3a, FIRST_PART = 245, TAG_OFFSET = 60 };

static void status(uint8_t state)
{
    controller.mcu = (McuResponse){
        .type = NFC_STATUS, .command = 5, .size_high = 9, .size_low = 0x31, .payload = {state}};
}

static void tag_status(uint8_t state)
{
    status(state);
    controller.mcu.payload[4] = 1;
    controller.mcu.payload[5] = 1;
    controller.mcu.payload[6] = 2;
}

static void tag_data(uint8_t block)
{
    McuResponse *reply = &controller.mcu;
    *reply = (McuResponse){.type = NFC_DATA,
                           .command = 7,
                           .sequence = 1,
                           .size_high = 1,
                           .size_low = 0x31,
                           .payload = {2, 0, 0, 0, 1, 2}};
    if (block) {
        /* The page selector is one-based in the single-page request. */
        static const uint8_t page[] = {1, 3, 3};
        reply->size_high = 8;
        reply->size_low = 0x40;
        memcpy(reply->payload + 51, page, sizeof page);
        memcpy(reply->payload + TAG_OFFSET, controller.tag + (block - 1) * NFC_PAGE_SIZE,
               NFC_PAGE_SIZE);
        controller.nfc.phase = 4;
    } else {
        static const uint8_t ranges[] = {3, 0, 59, 60, 119, 120, 134, 0, 0};
        memcpy(reply->payload + 51, ranges, sizeof ranges);
        memcpy(reply->payload + TAG_OFFSET, controller.tag, FIRST_PART);
    }
}

static void read_tag(void)
{
    NfcTransfer *transfer = &controller.nfc;
    switch (transfer->phase) {
        case 0:
        case 1:
            transfer->phase++;
            tag_status(2);
            break;
        case 2:
            transfer->phase++;
            tag_data(transfer->block);
            break;
        case 3:
            transfer->phase++;
            controller.mcu = (McuResponse){
                .type = NFC_DATA, .command = 7, .sequence = 2, .size_high = 9, .size_low = 0x27};
            memcpy(controller.mcu.payload, controller.tag + FIRST_PART, NFC_TAG_SIZE - FIRST_PART);
            break;
        case 4:
            tag_status(4);
            if (transfer->write_delay)
                transfer->write_delay--;
            break;
    }
}

void switch_mcu_response(void)
{
    NfcTransfer *transfer = &controller.nfc;
    memset(&controller.mcu, 0, sizeof controller.mcu);
    switch (transfer->command) {
        case NFC_INITIALIZE:
            if (transfer->poll_count <= 5) {
                transfer->poll_count++;
                status(0x0b);
            } else {
                transfer->poll_count = 8;
                status(0);
            }
            break;
        case NFC_POLL:
            status(1);
            break;
        case NFC_IDLE:
            status(0);
            break;
        case NFC_READ:
            read_tag();
            break;
        case NFC_WRITE:
            if (controller.report_flags & NFC_WRITE_ACTIVE) {
                tag_status(3);
                controller.mcu.block = transfer->block;
                if (controller.report_flags & NFC_WRITE_COMPLETE)
                    transfer->write_delay = 5;
            }
            break;
    }
}

void switch_end_write(void)
{
    controller.report_flags &= ~NFC_WRITE_ACTIVE;
    controller.report_flags &= ~NFC_WRITE_COMPLETE;
}
