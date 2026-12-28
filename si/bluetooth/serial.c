#include "bluetooth/serial.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/notification.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "storage/update.h"
#include "system/task.h"
#include <string.h>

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
        controller.le_reply.bytes[i] = frame->bytes[i];
}

static uint16_t start_image(void)
{
    if (!controller.input_paused_for_update) {
        controller.input_paused_for_update = 1;
        if (controller.mode_request == 1 && !(controller.disconnect_pending & 1))
            hci_command(&catalog.hci_commands[WRITE_SCAN_ENABLE], 0);
    }
    const SerialFrame *frame = controller.serial_request;
    SerialFrame *reply = &controller.le_reply;
    controller.fragment_bytes = 0;
    controller.serial_length = frame->length;
    memcpy(update_buffer.data, frame->data, frame->length);
    /* Submission can switch tasks. Sample the request again for the
     * response, including its current payload length. */
    unsigned length;
    if (update_submit(UPDATE_BEGIN, &update_buffer.request, controller.serial_length)) {
        copy_header(controller.serial_request);
        length = controller.serial_length;
        for (unsigned i = 0; i < length; ++i)
            reply->data[i] = 0;
    } else {
        length = controller.serial_length;
        frame = controller.serial_request;
        for (uint16_t i = 0; i < HEADER_SIZE + length; ++i)
            reply->bytes[i] = frame->bytes[i];
    }
    reply->opcode = BEGIN_IMAGE + 1;
    return HEADER_SIZE + length;
}

static void product(void)
{
    SerialFrame *reply = &controller.le_reply;
    copy_header(&controller.le_write);
    const uint8_t *label = (const uint8_t *)&controller.product;
    for (unsigned i = 0; i < sizeof controller.product; ++i)
        reply->data[i] = label[i];
    reply->opcode = 0x84;
    controller.serial_length = 21;
    att_notify_input(reply->bytes, controller.serial_length);
    controller.update_bytes = 0;
    controller.update_status = 0;
    controller.fragment_error = 0;
    controller.input_paused_for_update = 0;
}

static void fragment(void)
{
    const SerialFrame *frame = controller.serial_request;
    controller.fragment_sum = 0;
    if (!frame->sequence)
        controller.fragment_bytes = 0;
    unsigned offset = (frame->sequence & ~FINAL_FRAGMENT) * FRAGMENT_SIZE;
    controller.serial_length = frame->length;
    memcpy(update_buffer.data + offset, frame->data, frame->length);
    unsigned length = controller.serial_length;
    uint16_t pending = (uint16_t)(controller.fragment_bytes + length);
    controller.fragment_bytes = pending;
    frame = controller.serial_request;
    for (unsigned i = 0; i < length; i++)
        controller.fragment_sum += frame->data[i];
    if (controller.fragment_sum != frame->data[length])
        controller.fragment_error = 1;

    bool full = pending == UPDATE_BUFFER;
    uint8_t error = controller.fragment_error;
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
    controller.fragment_bytes = 0;
    controller.fragment_error = 0;
    return;

submit:
    controller.update_bytes += pending;
    if (!update_submit(UPDATE_DATA, update_buffer.data, pending)) {
        int status = update_wait();
        SerialFrame *reply = &controller.le_reply;
        reply->opcode = WRITE_IMAGE + 1;
        reply->length = STATUS_SIZE;
        reply->data[0] = status;
        reply->sequence = controller.serial_request->sequence;
        att_notify_input(reply->bytes, HEADER_SIZE + STATUS_SIZE);
    }
    controller.fragment_bytes = 0;
}

/* Return the reply size for the shared notification path. A rejected
 * update must send its own reply before resuming USB. */
static uint16_t verify_image(void)
{
    task_delay(100);
    const SerialFrame *frame = controller.serial_request;
    controller.serial_length = frame->length;
    SerialFrame *reply = &controller.le_reply;
    if (update_submit(UPDATE_END, frame->data, frame->length)) {
        copy_header(controller.serial_request);
        /* The error fill includes four bytes past the transmitted data. */
        for (unsigned i = 0; i < HEADER_SIZE + STATUS_SIZE; ++i)
            reply->data[i] = 1;
        reply->opcode = VERIFY_IMAGE + 1;
        reply->length = STATUS_SIZE;
        att_notify_input(reply->bytes, HEADER_SIZE + STATUS_SIZE);
        controller.input_paused_for_update = 0;
        return 0;
    }
    /* The update task can publish completion while the reply is being
     * assembled. Sample its status again after writing the header. */
    const volatile uint8_t *status = &controller.update_status;
    for (uint8_t i = 0; i < 101 && !*status; i++)
        task_delay(2);
    frame = controller.serial_request;
    for (unsigned i = 0; i < HEADER_SIZE + STATUS_SIZE; ++i)
        reply->bytes[i] = frame->bytes[i];
    reply->opcode = VERIFY_IMAGE + 1;
    reply->length = STATUS_SIZE;
    if (*status != 1) {
        reply->data[0] = 1;
        controller.input_paused_for_update = 0;
    } else {
        reply->data[0] = 0;
    }
    return HEADER_SIZE + STATUS_SIZE;
}

static inline __attribute__((always_inline)) uint16_t profile(unsigned command)
{
    SerialFrame *reply = &controller.le_reply;
    if (command == SET_PROFILE)
        controller.rumble.profile = controller.le_write.data[0];
    copy_header(&controller.le_write);
    for (unsigned i = 0; i < PROFILE_SIZE; ++i)
        reply->data[i] = 0;
    if (command == SET_PROFILE)
        controller.profile_dirty = 1;
    reply->opcode = command + 1;
    reply->length = PROFILE_SIZE;
    if (command == READ_PROFILE) {
        reply->data[0] = controller.battery_code;
        reply->data[1] = controller.rumble.profile;
        /* The read response publishes a nine-byte status prefix,
         * clearing its last seven bytes again after the two live fields. */
        for (unsigned i = 2; i < 9; ++i)
            reply->data[i] = 0;
    }
    controller.serial_length = HEADER_SIZE + PROFILE_SIZE;
    return controller.serial_length;
}

void serial_receive(void)
{
    if (!controller.le_received)
        return;
    controller.le_received = 0;
    controller.serial_request = &controller.le_write;
    uint16_t length;
    switch (__builtin_expect(controller.serial_request->opcode, 0)) {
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
    att_notify_input(controller.le_reply.bytes, length);
}
