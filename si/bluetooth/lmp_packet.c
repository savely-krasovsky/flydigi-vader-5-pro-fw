#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/lmp.h"
#include "bluetooth/bulk_pool.h"
#include "bluetooth/format.h"
#include "system/interrupt.h"
#include "system/trace.h"

enum {
    LMP_POWER = 1 << 0,
    LMP_TEST = 1 << 1,
    LMP_UNSNIFF = 1 << 2,
    LMP_PAUSE = 1 << 3,
    LMP_AFH = 1 << 4,
    LMP_ENCRYPTION_CHANGE = 1 << 2,
    DM1 = 3,
};

TransmitPacket *transmit_alloc(unsigned size)
{
    TransmitPacket *packet;
    while (!(packet = buffer_alloc(tx_pool(), sizeof *packet + size)))
        semaphore_wait(&acl_tx_ready, 0);
    packet->offset = 0;
    packet->encryption_before = 0;
    packet->encryption_after = 0;
    packet->event_before = 0;
    packet->event_after = 0;
    uint8_t actions = packet->actions;
    packet->max_slots_after = 0;
    packet->actions = actions & 0xe0;
    packet->queue.next = &packet->queue;
    packet->queue.previous = &packet->queue;
    return packet;
}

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

void transmit_release(TransmitPacket *packet)
{
    trace_caller();
    buffer_check(packet);
    interrupt_lock();
    list_unlink(&packet->queue);
    interrupt_unlock();
    buffer_release(packet);
    semaphore_post(&acl_tx_ready);
}
