#include "bluetooth/transport.h"
#include "bluetooth/format.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

const HciTransport *hci_transport;

HciSend send_packet;

void hci_send_acl(const uint8_t *data, uint16_t size)
{
    send_packet(HCI_ACL, data, size);
}

#pragma code_seg(".text.hci_controller_code")
static void h4_init(const void *config)
{
    (void)config;
}

static int h4_open(void)
{
    return 0;
}

static int h4_close(void)
{
    return 0;
}

void hci_set_sender(HciSend send)
{
    send_packet = send;
}

static int h4_can_send(uint8_t type)
{
    (void)type;
    return 0;
}

/* Both ends run on the same CPU. Events often come from a stack frame
 * and need a copy. ACL messages pass ownership of the original buffer. */
static int h4_write(unsigned type, const uint8_t *packet, unsigned size)
{
    uint16_t length = size;
    switch ((uint8_t)type) {
        case HCI_EVENT: {
            uint8_t *event = buffer_alloc(controller.host->events, length + 1);
            *event = length;
            memcpy(event + 1, packet, length);
            buffer_push(event);
            task_post(stack_name, HOST_EVENT, 0, NULL);
            break;
        }
        case HCI_ACL: {
            /* The H4 callback also accepts const event data. Only the ACL
             * path hands the host a mutable packet from the receive pool. */
            HostAcl acl = {(uint8_t *)packet, length};
            task_post(stack_name, HOST_ACL, 2, &acl);
            break;
        }
    }
    return 0;
}

#pragma code_seg()

static const char h4_name[] = "H4_Controller";
const HciTransport h4_controller = {
    .name = h4_name,
    .init = h4_init,
    .open = h4_open,
    .close = h4_close,
    .set_sender = hci_set_sender,
    .can_send = h4_can_send,
    .write = h4_write,
};

void hci_command_complete(unsigned opcode, const char *format, ...)
{
    enum { COMMAND_COMPLETE = 14, COMMAND_CREDITS = 1, PREFIX = 3 };
    HciEvent packet;
    va_list args;
    packet.event = COMMAND_COMPLETE;
    va_start(args, format);
    packet.length = packet_encode(packet.parameters + PREFIX, format, args) + PREFIX;
    va_end(args);
    packet.parameters[0] = COMMAND_CREDITS;
    packet.parameters[1] = opcode;
    packet.parameters[2] = opcode >> 8;
    transport_send(HCI_EVENT, (const uint8_t *)&packet,
                   packet.length + offsetof(HciEvent, parameters));
}
