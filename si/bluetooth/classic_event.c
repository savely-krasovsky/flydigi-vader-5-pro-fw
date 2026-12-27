#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/transport.h"
#include "bluetooth/format.h"
#include "bluetooth/sniff.h"
#include "reconstruction/literals.h"

/* Classic reserves 256 bytes for the whole event. The command and
 * LE paths reserve a larger HCI buffer. */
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
    lmp_emit_event(HCI_MODE_CHANGE, literals.mode_fields, 0, (uint16_t)handle, (uint8_t)mode,
                   interval);
}
