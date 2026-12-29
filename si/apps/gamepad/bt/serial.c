#include "apps/gamepad/bt/serial.h"
#include "base/state.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/hci.h"
#include "apps/gamepad/profile/notification.h"
#include "kernel/task.h"
#include "storage/update.h"
#include "apps/gamepad/power/battery.h"
#include "system/connection.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/settings/rumble_profile.h"
#include <stdbool.h>
#include <string.h>

/* The factory copies 16 bytes from a 15-byte label. The next byte
 * is the H4 type of the adjacent LE parameter response. */
typedef struct {
    uint8_t prefix[4];
    char model[11];
    uint8_t following_type;
} ProductInfo;

_Static_assert(sizeof(ProductInfo) == 16 && offsetof(ProductInfo, following_type) == 15,
               "Serial product information");

static const ProductInfo product_info = {
    .prefix = {0x14, 0x1a, 0x03, 0x19}, .model = "18F500-P-A", .following_type = HCI_ACL};

MODULE_STATE struct {
    SerialFrame reply;
    const SerialFrame *request;
    uint16_t length;
    uint16_t fragment_bytes;
    uint8_t fragment_sum;
    uint8_t fragment_error;
    uint32_t update_bytes;
    ProductInfo product;
} serial_link;

enum {
    BEGIN_IMAGE = 1,
    READ_PRODUCT = 3,
    WRITE_IMAGE = 5,
    VERIFY_IMAGE = 7,
    READ_PROFILE = 9,
    SET_PROFILE = 11,
};

enum {
    FRAGMENT_SIZE = 32,
    FINAL_FRAGMENT = 0x80,
    HEADER_SIZE = offsetof(SerialFrame, data),
    STATUS_SIZE = 5,
    PROFILE_SIZE = 16,
    PROFILE_STATUS_SIZE = 9,
};

/* An answer has the opcode of the request plus one. The product has this bit too. */
enum { PRODUCT_REPLY = (READ_PRODUCT + 1) | 0x80 };

/* The product goes out with one byte more, left over from the previous reply. */
enum { PRODUCT_REPLY_SIZE = HEADER_SIZE + sizeof(ProductInfo) + 1 };

/* In task ticks. */
enum { VERIFY_DELAY = 100, STATUS_DELAY = 2, STATUS_ATTEMPTS = 101 };

/* The gamepad assembles sixteen 32-byte fragments at a time. */
static union {
    UpdateRequest request;
    uint8_t data[2 * UPDATE_BUFFER];
} update_buffer;

/* Replies share a single buffer. The gamepad copies each request byte
 * directly to the corresponding reply byte before filling in the result. */
static void copy_header(const SerialFrame *frame)
{
    for (unsigned i = 0; i < HEADER_SIZE; ++i)
        serial_link.reply.bytes[i] = frame->bytes[i];
}

static uint16_t start_image(void)
{
    if (!report_timing()->paused) {
        report_set_paused(1);
        if (mode_state()->request == INCOMING_CONNECTION &&
            !(connection_state()->disconnect_pending & 1))
            hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    }
    const SerialFrame *frame = serial_link.request;
    SerialFrame *reply = &serial_link.reply;
    serial_link.fragment_bytes = 0;
    serial_link.length = frame->length;
    memcpy(update_buffer.data, frame->data, frame->length);
    /* Submission can switch tasks. Sample the request again for the
     * response, including its current payload length. */
    unsigned length;
    if (update_submit(UPDATE_BEGIN, &update_buffer.request, serial_link.length)) {
        copy_header(serial_link.request);
        length = serial_link.length;
        for (unsigned i = 0; i < length; ++i)
            reply->data[i] = 0;
    } else {
        length = serial_link.length;
        frame = serial_link.request;
        for (uint16_t i = 0; i < HEADER_SIZE + length; ++i)
            reply->bytes[i] = frame->bytes[i];
    }
    reply->opcode = BEGIN_IMAGE + 1;
    return HEADER_SIZE + length;
}

static void product(const SerialFrame *frame)
{
    SerialFrame *reply = &serial_link.reply;
    copy_header(frame);
    const uint8_t *label = (const uint8_t *)&serial_link.product;
    for (unsigned i = 0; i < sizeof serial_link.product; ++i)
        reply->data[i] = label[i];
    reply->opcode = PRODUCT_REPLY;
    serial_link.length = PRODUCT_REPLY_SIZE;
    att_notify_input(reply->bytes, serial_link.length);
    serial_link.update_bytes = 0;
    update_set_status(0);
    serial_link.fragment_error = 0;
    report_set_paused(0);
}

/* Write a block to flash and tell the host how it went. A block that the update task
 * does not take gets no answer. */
static void store_block(uint16_t bytes)
{
    serial_link.update_bytes += bytes;
    if (!update_submit(UPDATE_DATA, update_buffer.data, bytes)) {
        int status = update_wait();
        SerialFrame *reply = &serial_link.reply;
        reply->opcode = WRITE_IMAGE + 1;
        reply->length = STATUS_SIZE;
        reply->data[0] = status;
        reply->sequence = serial_link.request->sequence;
        att_notify_input(reply->bytes, HEADER_SIZE + STATUS_SIZE);
    }
    serial_link.fragment_bytes = 0;
}

static void fragment(void)
{
    const SerialFrame *frame = serial_link.request;
    serial_link.fragment_sum = 0;
    if (!frame->sequence)
        serial_link.fragment_bytes = 0;
    unsigned offset = (frame->sequence & ~FINAL_FRAGMENT) * FRAGMENT_SIZE;
    serial_link.length = frame->length;
    memcpy(update_buffer.data + offset, frame->data, frame->length);
    unsigned length = serial_link.length;
    uint16_t pending = (uint16_t)(serial_link.fragment_bytes + length);
    serial_link.fragment_bytes = pending;
    frame = serial_link.request;
    for (unsigned i = 0; i < length; i++)
        serial_link.fragment_sum += frame->data[i];
    if (serial_link.fragment_sum != frame->data[length])
        serial_link.fragment_error = 1;

    bool full = pending == UPDATE_BUFFER;
    uint8_t error = serial_link.fragment_error;
    /* A complete, valid block goes straight to storage. Otherwise the
     * gamepad samples the final-fragment bit, even on a checksum error. */
    if (!(error & 1) && full) {
        store_block(pending);
        return;
    }
    bool blocked = (error | full) & 1;
    bool final = serial_link.request->sequence & FINAL_FRAGMENT;
    if (blocked) {
        serial_link.fragment_bytes = 0;
        serial_link.fragment_error = 0;
    } else if (final) {
        store_block(pending);
    }
}

/* Return the reply size for the shared notification path. A rejected
 * update must send its own reply before resuming USB. */
static uint16_t verify_image(void)
{
    task_delay(VERIFY_DELAY);
    const SerialFrame *frame = serial_link.request;
    serial_link.length = frame->length;
    SerialFrame *reply = &serial_link.reply;
    if (update_submit(UPDATE_END, frame->data, frame->length)) {
        copy_header(serial_link.request);
        /* The error fill includes four bytes past the transmitted data. */
        for (unsigned i = 0; i < HEADER_SIZE + STATUS_SIZE; ++i)
            reply->data[i] = 1;
        reply->opcode = VERIFY_IMAGE + 1;
        reply->length = STATUS_SIZE;
        att_notify_input(reply->bytes, HEADER_SIZE + STATUS_SIZE);
        report_set_paused(0);
        return 0;
    }
    /* The update task can publish completion while the reply is being
     * assembled. Sample its status again after writing the header. */
    for (uint8_t i = 0; i < STATUS_ATTEMPTS && !update_status(); i++)
        task_delay(STATUS_DELAY);
    frame = serial_link.request;
    for (unsigned i = 0; i < HEADER_SIZE + STATUS_SIZE; ++i)
        reply->bytes[i] = frame->bytes[i];
    reply->opcode = VERIFY_IMAGE + 1;
    reply->length = STATUS_SIZE;
    if (update_status() != IMAGE_ACCEPTED) {
        reply->data[0] = 1;
        report_set_paused(0);
    } else {
        reply->data[0] = 0;
    }
    return HEADER_SIZE + STATUS_SIZE;
}

static inline uint16_t profile(const SerialFrame *frame, unsigned command)
{
    SerialFrame *reply = &serial_link.reply;
    if (command == SET_PROFILE)
        rumble_set_profile(frame->data[0]);
    copy_header(frame);
    for (unsigned i = 0; i < PROFILE_SIZE; ++i)
        reply->data[i] = 0;
    if (command == SET_PROFILE)
        peers_set_dirty(1);
    reply->opcode = command + 1;
    reply->length = PROFILE_SIZE;
    if (command == READ_PROFILE) {
        reply->data[0] = battery_state()->code;
        reply->data[1] = rumble_profile();
        for (unsigned i = 2; i < PROFILE_STATUS_SIZE; ++i)
            reply->data[i] = 0;
    }
    serial_link.length = HEADER_SIZE + PROFILE_SIZE;
    return serial_link.length;
}

void serial_receive(const SerialFrame *frame)
{
    serial_link.request = frame;
    uint16_t length;
    switch (frame->opcode) {
        case BEGIN_IMAGE:
            length = start_image();
            break;
        case READ_PRODUCT:
            product(frame);
            return;
        case WRITE_IMAGE:
            fragment();
            return;
        case VERIFY_IMAGE:
            length = verify_image();
            if (!length)
                return;
            break;
        case READ_PROFILE:
            length = profile(frame, READ_PROFILE);
            break;
        case SET_PROFILE:
            length = profile(frame, SET_PROFILE);
            break;
        default:
            return;
    }
    att_notify_input(serial_link.reply.bytes, length);
}

void serial_identify(void)
{
    memcpy(&serial_link.product, &product_info, sizeof serial_link.product);
}
