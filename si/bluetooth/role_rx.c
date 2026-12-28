#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/radio_switch.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/discovery_irq.h"
#include "bluetooth/exchange.h"
#include "bluetooth/rx_banks.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_role_result.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"

enum { ROLE_WINDOW = 80, FHS = 2, BIT_MASK = 1023 };

enum RoleSide { ROLE_PAGE, ROLE_SCAN };

/* Both successful and cancelled switches prepare the two RX banks. */
static inline void prepare_role_banks(RadioLink *link)
{
    unsigned bank = 0;
    for (;;) {
        __asm__ volatile("" : : "r"(bank));
        if (bank == RADIO_RX_BANKS)
            break;
        radio_prepare_rx(link, bank++);
    }
}

static inline void role_complete(RadioLink *link, enum RoleSide side, bool failed)
{
    RadioRoleSwitch *change = link->role_switch;
    if (side == ROLE_SCAN)
        bt_free(change->scan);
    else
        bt_free(change->page);
    /* Re-read the owner after releasing its request. An interrupt can
     * change the record without changing which side completed. */
    bt_free(link->role_switch);
    link->role_switch = NULL;
    if (!failed) {
        if (side == ROLE_SCAN)
            link->link_flags |= LINK_SLAVE;
        else
            link->link_flags &= ~LINK_SLAVE;
        prepare_role_banks(link);
    }
    lmp_role_result(link, failed);
    controller_post_link(link, 2, LINK_ROLE_CHANGE, failed);
}

static void role_headers(RadioFrame *frame, unsigned bank)
{
    volatile uint16_t *controls = frame->link_control;
    controls[bank] = 0x4011;
    controls[bank ^ 1] = 0x4001;
    frame->tx_header[bank] = FHS;
    frame->tx_header[bank ^ 1] = FHS;
}

static void reset_role_sync(RadioFrame *frame, bool local_clock)
{
    /* The remote clock path uses one frame base for both status words. */
    if (!local_clock)
        __asm__("" : "+r"(frame));
    frame->rx_status_low |= 0x90;
    frame->rx_status_high |= 0x90;
    if (local_clock)
        frame->window = ROLE_WINDOW;
    frame->mode &= 0x3f;
    frame->format &= ~0x40u;
}

static inline void use_local_clock(RadioFrame *frame, struct Page *request, bool entering)
{
    radio_set_offset(frame, 0);
    radio_set_address(frame, request->address);
    radio_set_parity(frame, request->parity);
    frame->bit_offset = 0;
    /* On page entry the base for both status words and the window is
     * the mode byte. Leave r0 free for the status updates. Rollback
     * keeps the original frame base. */
    if (entering) {
        volatile uint8_t *control = &frame->mode;
        __asm__("" : "+r"(control) : : "r0");
        frame = (RadioFrame *)((uintptr_t)control - offsetof(RadioFrame, mode));
    }
    frame->rx_toggle = 0;
    reset_role_sync(frame, true);
    request->remote.peer.clock_offset = 0;
}

static void received_page(RadioFrame *frame, RadioLink *link, struct Page *request)
{
    unsigned bank = (~frame->rx_toggle) & 1;
    unsigned tx = frame->tx_toggle & 1;
    const volatile uint16_t *samples = frame->rx_status;
    unsigned status = samples[bank];
    (void)frame->rx_header[bank];
    if ((status & 0xff0f) != 0x8f00)
        return;
    uint8_t substate = request->substate;
    /* Keep the remote record and phase zero available before dispatch. */
    register unsigned phase __asm__("r12") = 0;
    __asm__ volatile("" : : "r"(&request->remote), "r"(phase));
    if (!substate) {
        discovery_cancel_alarm();
        radio_frame_suspend(frame);
        BT_CONTROL |= 1u << 31;
        discovery_alarm(16);
        request->remote.lt_address = request->lt_address;
        use_local_clock(frame, request, true);
        radio_frame_phase(frame, phase);
    } else if (substate == 1) {
        frame->rx_toggle = 0;
        radio_frame_phase(frame, phase);
    }
    ++request->substate;
    link->role_switch->timeout = 0;
    radio_set_lt_address(frame, request->remote.lt_address);
    radio_set_format(frame, request->train, 2);
    role_headers(frame, tx);
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    radio_enable_rx(frame, bank);
    if (request->substate >= 2) {
        discovery_cancel_alarm();
        discovery_enable_link(frame, true);
        role_complete(link, ROLE_PAGE, false);
    }
}

static inline void select_role_phase(RadioFrame *frame, uint8_t phase)
{
    if (phase)
        radio_frame_phase(frame, 1);
    else
        radio_frame_phase(frame, 0);
}

static void receive_sync(RadioFrame *frame, RadioLink *link, struct PageScan *scan, unsigned bank)
{
    FhsInfo *remote = &scan->remote;
    uint32_t clock = discovery_read_fhs(remote, scan->fhs)->peer.clock;
    RadioPeer *peer = &remote->peer;
    /* Both slot corrections refer to the edge latched with this FHS.
     * Publish the measured offset before retiming the receive window. */
    uint32_t clock_offset = clock - radio_rx_clock(frame);
    peer->clock_offset = clock_offset;
    BT_RX_WINDOW = 46;
    frame->window = BT_RX_WINDOW + 20;
    uint16_t offset = link->role_switch->slot_offset;
    int16_t delta = offset - ((frame->window >> 1) & 2047);
    if (offset) {
        clock_offset += 2;
        peer->clock_offset = clock_offset;
    }
    if (delta >= BT_SLOT_US) {
        frame->bit_offset = (delta - BT_SLOT_US) & BIT_MASK;
        peer->clock_offset = --clock_offset;
    } else if (delta < 0) {
        frame->bit_offset = (delta + BT_SLOT_US) & BIT_MASK;
        peer->clock_offset = ++clock_offset;
    } else {
        frame->bit_offset = delta & BIT_MASK;
    }
    link->last_bit_offset = delta;
    select_role_phase(frame, clock_offset & 1);
    radio_set_offset(frame, peer->clock_offset);
    radio_set_address(frame, peer->address);
    radio_set_parity(frame, peer->parity);
    reset_role_sync(frame, false);
    link->role_switch->timeout = 2;
    scan->last_clock = radio_rx_clock(frame);
    radio_enable_rx(frame, bank);
    discovery_alarm(12);
}

static void receive_poll(RadioFrame *frame, RadioLink *link, struct PageScan *scan)
{
    frame->rx_control[0] |= 1;
    frame->rx_control[1] |= 1;
    int bit = frame->rx_bit & BIT_MASK;
    int delta = bit - 68 - ((frame->window >> 1) & 2047);
    frame->bit_offset = (delta < 0 ? delta + BT_SLOT_US : delta) & BIT_MASK;
    RadioPeer *peer = &scan->remote.peer;
    peer->clock_offset -= frame->rx_bit >> 13;
    peer->clock_offset += ((unsigned)delta >> 10) & 1;
    radio_set_offset(frame, peer->clock_offset);
    link->last_bit_offset = delta;
    /* The completed poll samples only the low octet after programming
     * both halves of the clock offset. */
    select_role_phase(frame, peer->clock_offset_low & 1);
    link->role_switch->timeout = 0;
    discovery_cancel_alarm();
}

static void received_scan(RadioFrame *frame, RadioLink *link, struct PageScan *scan)
{
    uint8_t low = frame->rx_control[0];
    uint8_t high = frame->rx_control[1];
    unsigned tx = frame->tx_toggle & 1;
    unsigned preferred = frame->rx_toggle & 1;
    /* A new clock can precede the first ready flag. Until a bank is
     * selected the controller uses 0xff for both status and rearming. */
    unsigned bank = UINT8_MAX;
    for (;;) {
        bank = radio_rx_select((RadioRxSnapshot){low, high}, preferred, bank);
        /* Keep the peer record available through both status checks. */
        __asm__ volatile("" : : "r"(&scan->remote));
        unsigned status = *radio_bank_word(frame->rx_status, bank);
        uint8_t flags = status >> 8;
        if (flags == RX_GOOD) {
            switch (scan->substate) {
                case 0:
                    if ((status & 15) != FHS)
                        goto discard;
                    receive_sync(frame, link, scan, bank);
                    break;
                case 1:
                    receive_poll(frame, link, scan);
                    break;
            }
            ++scan->substate;
            radio_set_lt_address(frame, scan->remote.lt_address);
            radio_set_format(frame, scan->train, 3);
            frame->link_control[tx] = 0x4010;
            frame->link_control[tx ^ 1] = 0x4000;
            frame->tx_header[tx] = FHS;
            frame->tx_header[tx ^ 1] = FHS;
            if (scan->substate >= 2) {
                frame->rx_toggle = 0;
                discovery_cancel_alarm();
                discovery_enable_link(frame, false);
                radio_release_address(scan->backup_address);
                role_complete(link, ROLE_SCAN, false);
            }
            return;
        }
    discard:
        radio_enable_rx(frame, bank);
        if (__builtin_expect(bank != 0, 1)) {
            high = 0;
            if (!low)
                return;
        } else {
            low = 0;
            if (!high)
                return;
        }
    }
}

/* The role handshake follows the descriptor that raised this interrupt.
 * A later sample of link->frame could already belong to a new slot. */
void radio_role_received(RadioFrame *frame, RadioLink *link)
{
    RadioRoleSwitch *change = link->role_switch;
    if (change->page)
        received_page(frame, link, change->page);
    else if (change->scan)
        received_scan(frame, link, change->scan);
}

/* Both rollback paths reopen the two RX banks. A responder also
 * restores the scan window and enables the low buffer-control bits. */
static inline void restore_receive(RadioLink *link, RadioFrame *frame, enum RoleSide side)
{
    prepare_role_banks(link);
    frame->bit_offset = 0;
    if (side == ROLE_SCAN)
        frame->window = ROLE_WINDOW;
    frame->tx_toggle = 0;
    frame->tx_control[0] |= 1;
    frame->tx_control[1] |= 1;
    discovery_cancel_alarm();
    frame->buffer_control &= ~0xf00u;
    frame->buffer_control |= 256;
    if (side == ROLE_SCAN)
        frame->buffer_control |= 3;
}

static void restore_page(RadioLink *link, struct Page *request, unsigned bank)
{
    RadioFrame *frame = link->frame;
    /* Select the DMA bank before reprogramming the frame. */
    __asm__ volatile("" : : "r"(bank));
    radio_set_offset(frame, 0);
    radio_set_lt_address(frame, request->remote.lt_address);
    radio_set_format(frame, request->train, 2);
    role_headers(frame, bank);
    restore_receive(link, frame, ROLE_PAGE);
    radio_frame_phase(frame, 0);
    role_complete(link, ROLE_PAGE, true);
}

static void restore_scan(RadioLink *link, struct PageScan *scan, unsigned bank)
{
    RadioFrame *frame = link->frame;
    __asm__ volatile("" : : "r"(bank), "r"(link));
    radio_set_offset(frame, 0);
    scan->remote.lt_address = scan->backup_address;
    radio_set_lt_address(frame, scan->backup_address);
    radio_set_format(frame, scan->train, 2);
    /* Scan rollback uses fixed control banks. The TX header
     * update still starts at the active bank. */
    frame->link_control_low = 0x4011;
    frame->link_control_high = 0x4001;
    radio_set_address(frame, hci_info.address);
    radio_set_parity(frame, scan->parity[0]);
    frame->tx_header[bank] = FHS;
    frame->tx_header[bank ^ 1] = FHS;
    restore_receive(link, frame, ROLE_SCAN);
    radio_frame_phase(frame, 0);
    role_complete(link, ROLE_SCAN, true);
}

void radio_role_timeout(void)
{
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        RadioRoleSwitch *change = link->role_switch;
        if (!change)
            continue;
        /* Retain the pending role while sampling the DMA toggles. */
        struct Page *request = change->page;
        if (request) {
            RadioFrame *frame = link->frame;
            (void)frame->rx_toggle;
            unsigned bank = frame->tx_toggle & 1;
            if (!change->timeout) {
                restore_page(link, request, bank);
                continue;
            }
            change->timeout = 0;
            discovery_alarm(16);
            /* Rearming can replace the page and its DMA descriptor. */
            request = link->role_switch->page;
            frame = link->frame;
            bank = frame->tx_toggle & 1;
            use_local_clock(frame, request, false);
            ++request->substate;
            request->remote.lt_address = request->backup_address;
            radio_set_lt_address(frame, request->backup_address);
            radio_set_format(frame, request->train, 2);
            role_headers(frame, bank);
            radio_frame_phase(frame, 0);
        } else {
            struct PageScan *scan = change->scan;
            if (!scan)
                continue;
            RadioFrame *frame = link->frame;
            (void)frame->rx_toggle;
            unsigned bank = frame->tx_toggle & 1;
            switch (change->timeout) {
                case 1:
                    change->timeout = 0;
                    discovery_alarm(8);
                    break;
                case 2:
                    radio_role_scan_prepare(link);
                    break;
                default:
                    restore_scan(link, scan, bank);
                    break;
            }
        }
    }
}
