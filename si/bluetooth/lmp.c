#include "bluetooth/lmp.h"
#include "bluetooth/format.h"
#include "system/fault.h"
#include "system/task.h"

enum {
    LMP_POWER = 1 << 0,
    LMP_TEST = 1 << 1,
    LMP_UNSNIFF = 1 << 2,
    LMP_PAUSE = 1 << 3,
    LMP_AFH = 1 << 4,
    LMP_ENCRYPTION_CHANGE = 1 << 2,
    DM1 = 3,
    LMP_PAYLOAD = 17,
};

enum { DETACH = 7, SETUP_COMPLETE = 49 };
enum { SETUP_SENT = 1 << 2, DETACH_SENT = 1 << 3 };

static LmpConnection connections[BR_EDR_LINKS];
static const char opcode_only[] = "1";
static const char opcode_reason[] = "11";

/* Prefix letters describe actions at the radio boundary. Remaining
 * fields describe the payload using the controller's HCI encoder. */
void lmp_format_packet(TransmitPacket *packet, const char *format, va_list args)
{
    for (;; ++format) {
        switch ((uint8_t)*format) {
            case 'e':
                packet->encryption_before = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'E':
                packet->encryption_after = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'v':
                packet->event_before = va_arg(args, int);
                break;
            case 'V':
                packet->event_after = va_arg(args, int);
                break;
            case 'M':
                packet->max_slots_after = va_arg(args, int);
                break;
            case 'P':
                packet->actions |= LMP_POWER;
                break;
            case 'D':
                packet->actions |= LMP_TEST;
                break;
            case 'S':
                packet->actions |= LMP_UNSNIFF;
                break;
            case 'G':
                packet->actions |= LMP_PAUSE;
                break;
            case 'A':
                packet->actions |= LMP_AFH;
                break;
            default:
                packet->llid = ACL_CONTROL;
                packet->packet_type = DM1;
                packet->length = packet_encode(packet->data, format, args);
                return;
        }
    }
}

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

void lmp_detach(LmpConnection *connection, uint8_t reason)
{
    if (!connection->link || connection->state & DETACH_SENT)
        return;
    connection->state |= DETACH_SENT;
    connection->error = reason;
    lmp_request(connection, opcode_reason, DETACH << 1, reason);
    task_delay(20);
}

void lmp_setup_complete(LmpConnection *connection)
{
    if (connection->state & SETUP_SENT)
        return;
    connection->state |= SETUP_SENT;
    lmp_request(connection, opcode_only, SETUP_COMPLETE << 1);
}

LmpConnection *lmp_find(RadioLink *link)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->link == link)
            return c;
    return NULL;
}

bool lmp_has_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->esco)
            return true;
    return false;
}

bool lmp_active_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->handle && c->esco)
            return true;
    return false;
}

bool lmp_detach_idle(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->state & DETACH_SENT || (c->handle && c->detaching))
            return false;
    return true;
}
