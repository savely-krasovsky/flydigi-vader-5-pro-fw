#include "sdk/btctrler/voice_port.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/voice.h"
#include "sdk/btctrler/voice_dma.h"
#include "sdk/btctrler/voice_schedule.h"
#include "kernel/interrupt.h"

/* Bits 13 and 14 of a schedule word belong to the voice channels. */
enum { SLOT_VOICE_SHIFT = 13 };

static uint32_t voice_format(uint8_t transmit, uint16_t tx_length, uint8_t receive,
                             uint16_t rx_length)
{
    uint32_t tx = (uint32_t)tx_length << VOICE_TX_LENGTH_SHIFT;
    uint32_t rx = (uint32_t)rx_length << VOICE_RX_LENGTH_SHIFT;
    return tx | transmit << VOICE_TX_TYPE_SHIFT | receive << VOICE_RX_TYPE_SHIFT | rx;
}

void radio_voice_disable(unsigned channel)
{
    BT_RADIO_CONTROL &= ~1u;
    if (channel == 0)
        BT_VOICE[0].control &= ~VOICE_ENABLE;
    else if (channel == 1)
        BT_VOICE[1].control &= ~VOICE_ENABLE;
}

void radio_voice_slots(unsigned mask)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~((unsigned)VOICE_SLOTS_IDLE << SLOT_VOICE_SHIFT);
    if (mask)
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= mask << SLOT_VOICE_SHIFT;
}

void radio_voice_buffers(void)
{
    const uint8_t *idle = classic_exchange.voice;
    enum { SIZE = sizeof classic_exchange.voice };
    BT_VOICE[0].format = voice_format(PACKET_EV3, SIZE, PACKET_EV3, SIZE);
    BT_VOICE[1].format = voice_format(PACKET_EV3, SIZE, PACKET_EV3, SIZE);
    WRITE_VOICE_DMA(BT_VOICE[1].rx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[1].tx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[0].rx, idle, idle);
    WRITE_VOICE_DMA(BT_VOICE[0].tx, idle, idle);
}

void radio_voice_close(RadioLink *link)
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
    link->frame->format &= ~FRAME_VOICE;
    radio_voice_schedule(VOICE_SLOTS_IDLE, false, false);
    interrupt_lock();
    radio_voice_buffers();
    receive_release(link->esco->rx[0]);
    receive_release(link->esco->rx[1]);
    for (unsigned i = 0; i < sizeof link->esco->tx / sizeof link->esco->tx[0]; ++i)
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
void voice_set_interval(VoicePort *port, bool enhanced, bool sco, uint8_t address)
{
    port->interval = (enhanced << (VOICE_RATE_SHIFT + 1)) | (enhanced << VOICE_RATE_SHIFT);
    port->interval |= (sco * VOICE_SCO) | (address & FRAME_LT_ADDRESS);
}

void voice_set_format(VoicePort *port, uint8_t transmit, uint16_t tx_length, uint8_t receive,
                      uint16_t rx_length)
{
    port->format = voice_format(transmit, tx_length, receive, rx_length);
}
