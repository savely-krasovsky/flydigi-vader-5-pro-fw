#include "bluetooth/serial.h"
#include "base/state.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/le_session.h"
#include "bluetooth/notification.h"
#include "bluetooth/product.h"
#include "feedback/rumble.h"
#include "kernel/task.h"
#include "storage/update.h"
#include "system/battery.h"
#include "system/connection.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <string.h>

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
    FRAGMENT_SIZE = 32,
    FINAL_FRAGMENT = 0x80,
    HEADER_SIZE = offsetof(SerialFrame, data),
    STATUS_SIZE = 5,
    PROFILE_SIZE = 16
};

/* The host assembles sixteen 32-byte fragments at a time. */
static union {
    UpdateRequest request;
    uint8_t data[2 * UPDATE_BUFFER];
} update_buffer;

/* Replies share a single buffer. The host copies each request byte
 * directly to the corresponding reply byte before filling in the result. */
static void copy_header(const SerialFrame *frame)
{
    for (unsigned i = 0; i < HEADER_SIZE; ++i)
        serial_link.reply.bytes[i] = frame->bytes[i];
}

static uint16_t start_image(void)
{
    if (!pacing_state()->paused) {
        pacing_set_paused(1);
        if (mode_state()->request == 1 && !(connection_state()->disconnect_pending & 1))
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

static void product(void)
{
    SerialFrame *reply = &serial_link.reply;
    copy_header(&le_session.write);
    const uint8_t *label = (const uint8_t *)&serial_link.product;
    for (unsigned i = 0; i < sizeof serial_link.product; ++i)
        reply->data[i] = label[i];
    reply->opcode = 0x84;
    serial_link.length = 21;
    att_notify_input(reply->bytes, serial_link.length);
    serial_link.update_bytes = 0;
    update_set_status(0);
    serial_link.fragment_error = 0;
    pacing_set_paused(0);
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
     * host samples the final-fragment bit, even on a checksum error. */
    if (!(error & 1) && full)
        goto submit;
    uint8_t blocked = error | full;
    if (frame->sequence & FINAL_FRAGMENT) {
        /* A final fragment can close a partial buffer. */
        if (!(blocked & 1))
            goto submit;
    } else if (!(blocked & 1)) {
        return;
    }
    serial_link.fragment_bytes = 0;
    serial_link.fragment_error = 0;
    return;

submit:
    serial_link.update_bytes += pending;
    if (!update_submit(UPDATE_DATA, update_buffer.data, pending)) {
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

/* Return the reply size for the shared notification path. A rejected
 * update must send its own reply before resuming USB. */
static uint16_t verify_image(void)
{
    task_delay(100);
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
        pacing_set_paused(0);
        return 0;
    }
    /* The update task can publish completion while the reply is being
     * assembled. Sample its status again after writing the header. */
    for (uint8_t i = 0; i < 101 && !update_status(); i++)
        task_delay(2);
    frame = serial_link.request;
    for (unsigned i = 0; i < HEADER_SIZE + STATUS_SIZE; ++i)
        reply->bytes[i] = frame->bytes[i];
    reply->opcode = VERIFY_IMAGE + 1;
    reply->length = STATUS_SIZE;
    if (update_status() != 1) {
        reply->data[0] = 1;
        pacing_set_paused(0);
    } else {
        reply->data[0] = 0;
    }
    return HEADER_SIZE + STATUS_SIZE;
}

static inline uint16_t profile(unsigned command)
{
    SerialFrame *reply = &serial_link.reply;
    if (command == SET_PROFILE)
        rumble_set_profile(le_session.write.data[0]);
    copy_header(&le_session.write);
    for (unsigned i = 0; i < PROFILE_SIZE; ++i)
        reply->data[i] = 0;
    if (command == SET_PROFILE)
        peers_set_dirty(1);
    reply->opcode = command + 1;
    reply->length = PROFILE_SIZE;
    if (command == READ_PROFILE) {
        reply->data[0] = battery_state()->code;
        reply->data[1] = rumble_profile();
        /* The read response publishes a nine-byte status prefix,
         * clearing its last seven bytes again after the two live fields. */
        for (unsigned i = 2; i < 9; ++i)
            reply->data[i] = 0;
    }
    serial_link.length = HEADER_SIZE + PROFILE_SIZE;
    return serial_link.length;
}

void serial_receive(void)
{
    if (!le_session.received)
        return;
    le_session.received = 0;
    serial_link.request = &le_session.write;
    uint16_t length;
    switch (serial_link.request->opcode) {
        case BEGIN_IMAGE:
            length = start_image();
            break;
        case READ_PRODUCT:
            product();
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
            length = profile(READ_PROFILE);
            break;
        case SET_PROFILE:
            length = profile(SET_PROFILE);
            break;
        default:
            return;
    }
    att_notify_input(serial_link.reply.bytes, length);
}

void serial_identify(void)
{
    memcpy(&serial_link.product, &serial_literals, sizeof serial_link.product);
}
