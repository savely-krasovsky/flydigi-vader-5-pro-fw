#include "bluetooth/bytes.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_service.h"
#include "bluetooth/packet_pool.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "driver/power_client.h"
#include "driver/sleep_timer.h"
#include "system/interrupt.h"
#include "system/task_timer.h"
#include <stddef.h>

/* The controller calls back into the platform for sleep, packet and
 * timer services. Registration uses a short call to the sleep hook. */
#pragma code_seg(".text.controller.port")

void radio_rearm_sleep(void)
{
    critical_enter();
    sleep_timer_rearm();
    interrupt_unlock();
}

/* Save the next descriptor before detaching the current one. The packet
 * pool can reuse its link during release. */
void le_queue_clear(ListHead *queue)
{
    ListHead *first = queue->next;
    while (first != queue) {
        ListHead *next = first->next;
        le_unlink(first);
        packet_release(first);
        first = next;
    }
}

bool packet_pool_empty(PacketPool *pool)
{
    critical_enter();
    bool empty = pool->queued.next == &pool->queued;
    interrupt_unlock();
    return empty;
}

/* The controller samples the hardware generator once per output byte. */
void random_bytes(uint8_t *data, unsigned length)
{
    while (length--)
        *data++ = RANDOM_NUMBER;
}

/* LE passes the kernel's 16-bit task timer handles in full words. */
unsigned le_timer_start(unsigned ms, TimerCallback callback)
{
    return timer_add(NULL, callback, ms);
}

void le_timer_bind(unsigned timer, void *argument)
{
    timer_set_argument(timer, argument);
}

char bt_hex_digit(int nibble)
{
    if (nibble < 10)
        return '0' + nibble;
    nibble -= 10;
    if (nibble < 6)
        return 'A' + nibble;
    return '?';
}

char bt_address_text[18];

void bt_format_address(const uint8_t *address)
{
    /* The diagnostic buffer includes a separator after all six octets. */
    char *out = bt_address_text;
    int i = 6;
    while (i > 0) {
        uint8_t octet = address[--i];
        *out++ = bt_hex_digit(octet >> 4);
        *out++ = bt_hex_digit(octet & 15);
        *out++ = ':';
    }
}

ListHead *radio_power_register(void *context, const PowerOps *ops)
{
    radio_rearm_sleep();
    return power_client_add(&power.clients, context, ops);
}
