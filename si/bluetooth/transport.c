#include "bluetooth/transport.h"
#include "bluetooth/format.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

const HciTransport *hci_transport;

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
            uint32_t args[] = {(uintptr_t)packet, length};
            task_post(stack_name, HOST_ACL, 2, args);
            break;
        }
    }
    return 0;
}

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

void transport_send(unsigned type, const uint8_t *data, unsigned size)
{
    if (hci_transport && hci_transport->write)
        hci_transport->write(type, data, size);
}

enum { COMMAND_COMPLETE = 14, EVENT_HEADER = 2, HCI_BUFFER_SIZE = 260 };

void hci_event(unsigned event, const char *format, ...)
{
    uint8_t packet[HCI_BUFFER_SIZE];
    va_list args;
    packet[0] = event;
    va_start(args, format);
    packet[1] = packet_encode(packet + EVENT_HEADER, format, args);
    va_end(args);
    transport_send(HCI_EVENT, packet, packet[1] + EVENT_HEADER);
}

/* The Classic link manager builds the entire event in a 256-byte
 * buffer. The command and LE paths reserve a larger HCI buffer. */
void lmp_emit_event(unsigned event, const char *format, ...)
{
    uint8_t packet[256];
    va_list args;
    packet[0] = event;
    va_start(args, format);
    uint8_t length = packet_encode(packet + EVENT_HEADER, format, args);
    packet[1] = length;
    va_end(args);
    transport_send(HCI_EVENT, packet, length + EVENT_HEADER);
}

void hci_command_complete(unsigned opcode, const char *format, ...)
{
    enum { COMMAND_CREDITS = 1, PREFIX = 3 };
    uint8_t packet[HCI_BUFFER_SIZE];
    va_list args;
    packet[0] = COMMAND_COMPLETE;
    va_start(args, format);
    packet[1] = packet_encode(packet + EVENT_HEADER + PREFIX, format, args) + PREFIX;
    va_end(args);
    packet[2] = COMMAND_CREDITS;
    packet[3] = opcode;
    packet[4] = opcode >> 8;
    transport_send(HCI_EVENT, packet, packet[1] + EVENT_HEADER);
}
