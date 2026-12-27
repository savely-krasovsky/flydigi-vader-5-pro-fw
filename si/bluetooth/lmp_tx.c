#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/lmp.h"
#include "system/fault.h"

enum { LMP_PAYLOAD = 17 };

static inline TransmitPacket *lmp_packet(void)
{
    TransmitPacket *packet = transmit_alloc(LMP_PAYLOAD);
    if (!packet) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return packet;
}

void lmp_request(LmpConnection *connection, const char *format, ...)
{
    TransmitPacket *packet = lmp_packet();
    va_list args;
    va_start(args, format);
    lmp_format_packet(packet, format, args);
    va_end(args);
    if (connection->role == 1)
        packet->data[0] |= 1;
    radio_enqueue(connection->link, packet);
}

void lmp_response(LmpConnection *connection, const char *format, ...)
{
    TransmitPacket *packet = lmp_packet();
    va_list args;
    va_start(args, format);
    lmp_format_packet(packet, format, args);
    va_end(args);
    packet->data[0] |= connection->transaction;
    radio_enqueue(connection->link, packet);
}
