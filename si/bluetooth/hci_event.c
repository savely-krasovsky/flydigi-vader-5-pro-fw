#include "bluetooth/transport.h"
#include "bluetooth/format.h"

void transport_send(unsigned type, const uint8_t *data, unsigned size)
{
    if (hci_transport && hci_transport->write)
        hci_transport->write(type, data, size);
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
