#include "bluetooth/voice.h"
#include "bluetooth/voice_dma.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/slot_timer.h"

/* The voice port is a separate, contiguous part of the SDK Classic RF
 * section. LTO also sees the earlier slot and timer operations. */
#define VOICE_PORT_CODE __attribute__((section(".text.classic_rf_code.voice")))

VOICE_PORT_CODE void radio_voice_disable(unsigned channel)
{
    BT_RADIO_CONTROL &= ~1u;
    if (channel == 0)
        BT_VOICE[0].control &= ~VOICE_ENABLE;
    else if (channel == 1)
        BT_VOICE[1].control &= ~VOICE_ENABLE;
}

VOICE_PORT_CODE void radio_voice_slots(unsigned mask)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~(3u << 13);
    if (mask)
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= mask << 13;
}

VOICE_PORT_CODE void radio_voice_buffers(void)
{
    const uint8_t *idle = classic_exchange.voice;
    BT_VOICE[0].format = 0x14050770;
    BT_VOICE[1].format = 0x14050770;
    WRITE_VOICE_DMA(BT_VOICE[1].rx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[1].tx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[0].rx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[0].tx, idle, idle);
}

VOICE_PORT_CODE void radio_voice_close(RadioLink *link)
{
    if (!link->esco)
        return;

    /* A slot release can change the active eSCO owner before IRQs are
     * masked. Clear each timer on the link visible after the release. */
    radio_voice_disable(0);
    radio_voice_disable(1);
    if (link->esco->timer) {
        slot_timer_release(link->esco->timer);
        link->esco->timer = 0;
    }
    if (link->esco->retry_timer) {
        slot_timer_release(link->esco->retry_timer);
        link->esco->retry_timer = 0;
    }
    link->frame->format &= ~VOICE_ACTIVE;
    radio_voice_slots(3);
    radio_schedule_bit(15, false);
    radio_schedule_bit(11, false);
    interrupt_lock();
    radio_voice_buffers();
    receive_release(link->esco->rx[0]);
    receive_release(link->esco->rx[1]);
    for (unsigned i = 0; i < 3; ++i)
        if (link->esco->tx[i])
            transmit_release(link->esco->tx[i]);
    for (ListHead *item = link->esco->transmit.next, *next; item != &link->esco->transmit;
         item = next) {
        next = item->next;
        transmit_release(TRANSMIT_FROM_QUEUE(item));
    }
    for (ListHead *item = link->esco->receive.next, *next; item != &link->esco->receive;
         item = next) {
        next = item->next;
        radio_queue_join(next, item->previous);
        receive_release((ReceivePacket *)item);
    }
    if (link->esco->sync)
        bt_free(link->esco->sync);
    bt_free(link->esco);
    link->esco = NULL;
    interrupt_unlock();
    semaphore_post(&link->voice_ready);
}

/* Program both rate bits before adding the logical transport address. */
VOICE_SETUP_CODE void voice_set_interval(VoicePort *port, bool enhanced, bool sco, uint8_t address)
{
    port->interval = (enhanced << 5) | (enhanced << 4);
    port->interval |= (sco << 3) | (address & 7);
}

VOICE_SETUP_CODE void voice_set_format(VoicePort *port, uint8_t transmit, uint16_t tx_length,
                                       uint8_t receive, uint16_t rx_length)
{
    uint32_t tx = (uint32_t)tx_length << 22;
    uint32_t rx = (uint32_t)rx_length << 12;
    port->format = tx | transmit << 8 | receive << 4 | rx;
}
