#include "bluetooth/serial.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/notification.h"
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
    HEADER_SIZE = 4
};

/* The host assembles sixteen 32-byte fragments at a time. */
static union {
    UpdateRequest request;
    uint8_t data[2 * UPDATE_BUFFER];
} update_buffer;

static void start_image(void)
{
    if (!controller.usb_suspended) {
        controller.usb_suspended = 1;
        if (controller.mode_request == 1 && !(controller.disconnect_pending & 1))
            hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    }
    const SerialFrame *frame = controller.serial_request;
    SerialFrame *reply = &controller.le_reply;
    controller.fragment_bytes = 0;
    controller.serial_length = frame->length;
    memcpy(update_buffer.data, frame->data, frame->length);
    int error = update_submit(UPDATE_BEGIN, &update_buffer.request, controller.serial_length);
    memcpy(reply->bytes, frame->bytes, HEADER_SIZE);
    if (error)
        memset(reply->data, 0, controller.serial_length);
    else
        memcpy(reply->data, frame->data, controller.serial_length);
    reply->opcode = BEGIN_IMAGE + 1;
    att_notify_input(reply->bytes, controller.serial_length + HEADER_SIZE);
}

static void product(void)
{
    SerialFrame *reply = &controller.le_reply;
    memcpy(reply->bytes, controller.le_write.bytes, HEADER_SIZE);
    memcpy(reply->data, &controller.product, sizeof controller.product);
    reply->opcode = 0x84;
    controller.serial_length = 21;
    att_notify_input(reply->bytes, controller.serial_length);
    controller.update_bytes = 0;
    controller.update_status = 0;
    controller.fragment_error = 0;
    controller.usb_suspended = 0;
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
    controller.fragment_bytes += frame->length;
    for (unsigned i = 0; i < frame->length; i++)
        controller.fragment_sum += frame->data[i];
    if (controller.fragment_sum != frame->data[frame->length])
        controller.fragment_error = 1;

    if (controller.fragment_error & 1) {
        controller.fragment_bytes = 0;
        controller.fragment_error = 0;
        return;
    }
    if (controller.fragment_bytes != UPDATE_BUFFER && !(frame->sequence & FINAL_FRAGMENT))
        return;

    controller.update_bytes += controller.fragment_bytes;
    if (!update_submit(UPDATE_DATA, update_buffer.data, controller.fragment_bytes)) {
        int status = update_wait();
        SerialFrame *reply = &controller.le_reply;
        reply->opcode = WRITE_IMAGE + 1;
        reply->length = 5;
        reply->data[0] = status;
        reply->sequence = frame->sequence;
        att_notify_input(reply->bytes, 9);
    }
    controller.fragment_bytes = 0;
}

static void verify_image(void)
{
    task_delay(100);
    const SerialFrame *frame = controller.serial_request;
    controller.serial_length = frame->length;
    SerialFrame *reply = &controller.le_reply;
    if (update_submit(UPDATE_END, frame->data, frame->length)) {
        memcpy(reply->bytes, frame->bytes, HEADER_SIZE);
        memset(reply->data, 1, 9);
        controller.usb_suspended = 0;
    } else {
        for (unsigned i = 0; i < 101 && !controller.update_status; i++)
            task_delay(2);
        memcpy(reply->bytes, frame->bytes, 9);
        if (controller.update_status != 1) {
            reply->data[0] = 1;
            controller.usb_suspended = 0;
        } else {
            reply->data[0] = 0;
        }
    }
    reply->opcode = VERIFY_IMAGE + 1;
    reply->length = 5;
    att_notify_input(reply->bytes, 9);
}

static void profile(unsigned command)
{
    SerialFrame *reply = &controller.le_reply;
    if (command == SET_PROFILE)
        controller.rumble.profile = controller.le_write.data[0];
    memcpy(reply->bytes, controller.le_write.bytes, HEADER_SIZE);
    memset(reply->data, 0, 16);
    reply->opcode = command + 1;
    reply->length = 16;
    if (command == READ_PROFILE) {
        reply->data[0] = controller.battery_code;
        reply->data[1] = controller.rumble.profile;
    } else {
        controller.profile_dirty = 1;
    }
    controller.serial_length = 20;
    att_notify_input(reply->bytes, controller.serial_length);
}

void serial_receive(void)
{
    if (!controller.le_received)
        return;
    controller.le_received = 0;
    controller.serial_request = &controller.le_write;
    switch (controller.serial_request->opcode) {
        case BEGIN_IMAGE:
            start_image();
            break;
        case READ_PRODUCT:
            product();
            break;
        case WRITE_IMAGE:
            fragment();
            break;
        case VERIFY_IMAGE:
            verify_image();
            break;
        case READ_PROFILE:
        case SET_PROFILE:
            profile(controller.serial_request->opcode);
            break;
    }
}
