#include "btctrler/h4.h"
#include "btctrler/transport.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"

const hci_transport_t *hci_transport;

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

static const char h4_name[] = "H4_Controller";
const hci_transport_t h4_controller = {
    .name = h4_name,
    .init = h4_init,
    .open = h4_open,
    .close = h4_close,
    .register_packet_handler = hci_set_sender,
    .can_send_packet_now = h4_can_send,
    .send_packet = h4_write,
};

void hci_command_complete(unsigned opcode, const char *format, ...)
{
    enum { COMMAND_CREDITS = 1, PREFIX = 3 };
    HciEvent packet;
    va_list args;
    packet.event = HCI_EVENT_COMMAND_COMPLETE;
    va_start(args, format);
    packet.length = packet_encode(packet.parameters + PREFIX, format, args) + PREFIX;
    va_end(args);
    packet.parameters[0] = COMMAND_CREDITS;
    packet.parameters[1] = opcode;
    packet.parameters[2] = opcode >> 8;
    transport_send(HCI_EVENT, (const uint8_t *)&packet,
                   packet.length + offsetof(HciEvent, parameters));
}

typedef struct {
    uint8_t event, length;
    uint8_t parameters[254];
} ClassicEvent;

_Static_assert(sizeof(ClassicEvent) == 256 && offsetof(ClassicEvent, parameters) == 2,
               "Classic event header");

void lmp_emit_event(unsigned event, const char *format, ...)
{
    ClassicEvent packet;
    va_list args;
    packet.event = event;
    va_start(args, format);
    uint8_t length = packet_encode(packet.parameters, format, args);
    packet.length = length;
    va_end(args);
    transport_send(HCI_EVENT, (const uint8_t *)&packet,
                   length + offsetof(ClassicEvent, parameters));
}

void mode_change(unsigned mode, unsigned handle, unsigned interval)
{
    lmp_emit_event(HCI_EVENT_MODE_CHANGE, "1212", 0, (uint16_t)handle, (uint8_t)mode, interval);
}

void transport_send(unsigned type, const uint8_t *data, unsigned size)
{
    if (hci_transport && hci_transport->send_packet)
        hci_transport->send_packet((int)type, data, (int)size);
}

void hci_event(unsigned event, const char *format, ...)
{
    HciEvent packet;
    va_list args;
    packet.event = event;
    va_start(args, format);
    packet.length = packet_encode(packet.parameters, format, args);
    va_end(args);
    transport_send(HCI_EVENT, (const uint8_t *)&packet,
                   packet.length + offsetof(HciEvent, parameters));
}
