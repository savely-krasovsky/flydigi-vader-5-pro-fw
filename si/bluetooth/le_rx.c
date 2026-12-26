#include "bluetooth/le_rx.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_timing.h"
#include "system/fault.h"

struct LeReceive *le_rx_alloc(unsigned size)
{
    struct LeReceive *packet = le_dma_alloc(false, size + sizeof *packet);
    if (packet && ((uintptr_t)packet & 3)) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return packet;
}

bool le_rx_refill(LeRadio *radio, unsigned bank)
{
    enum { BUFFER_FREE = 1 };
    volatile uint8_t *control = &radio->frame.rx_control[bank];
    if (!(*control & BUFFER_FREE))
        return false;

    struct LeReceive *packet = le_rx_alloc(LE_RX_CAPACITY);
    radio->rx[bank] = packet;
    if (packet) {
        le_prepare_rx(radio, packet, bank);
        *control &= ~BUFFER_FREE;
    }
    return true;
}
