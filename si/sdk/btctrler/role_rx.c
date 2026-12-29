#include "sdk/btctrler/role_rx.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/discovery_irq.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/discovery_rx.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_role_result.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/radio_switch.h"
#include "sdk/btctrler/rx_banks.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"

enum RoleSide { ROLE_PAGE, ROLE_SCAN };

static inline void prepare_role_banks(RadioLink *link)
{
    for (unsigned bank = 0; bank < RADIO_RX_BANKS; ++bank)
        radio_prepare_rx(link, bank);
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
    controls[bank] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_POLL;
    controls[bank ^ 1] = FRAME_ENABLE | PACKET_POLL;
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    frame->tx_header[bank ^ 1] = FRAME_HEADER_EMPTY;
}

static void reset_role_sync(RadioFrame *frame, bool local_clock)
{
    frame->rx_status_low |= FRAME_STATUS_BIT_4 | FRAME_STATUS_BIT_7;
    frame->rx_status_high |= FRAME_STATUS_BIT_4 | FRAME_STATUS_BIT_7;
    if (local_clock)
        frame->window = PAGE_WINDOW_US;
    frame->mode &= ~FRAME_TABLE_MASK;
    frame->format &= ~FRAME_AFH;
}

static inline void use_local_clock(RadioFrame *frame, struct Page *request)
{
    radio_set_offset(frame, 0);
    radio_set_address(frame, request->address);
    radio_set_parity(frame, request->parity);
    frame->bit_offset = 0;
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
    if (frame_flags(status) != FRAME_RX_GOOD || frame_packet_type(status) != PACKET_NULL)
        return;
    uint8_t substate = request->substate;
    if (substate == ROLE_PAGE_ACK) {
        discovery_cancel_alarm();
        radio_frame_suspend(frame);
        BT_CONTROL |= CONTROL_UPDATE;
        discovery_alarm(ROLE_PAGE_SLOTS);
        request->remote.lt_address = request->lt_address;
        use_local_clock(frame, request);
        radio_frame_phase(frame, SLOTS_EVEN);
    } else if (substate == ROLE_PAGE_REPLY) {
        frame->rx_toggle = 0;
        radio_frame_phase(frame, SLOTS_EVEN);
    }
    ++request->substate;
    link->role_switch->timeout = ROLE_GIVE_UP;
    radio_set_lt_address(frame, request->remote.lt_address);
    radio_set_format(frame, request->train, FRAME_MASTER);
    role_headers(frame, tx);
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    radio_enable_rx(frame, bank);
    if (request->substate >= ROLE_PAGE_DONE) {
        discovery_cancel_alarm();
        discovery_enable_link(frame, true);
        role_complete(link, ROLE_PAGE, false);
    }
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
    BT_RX_WINDOW = LINK_WINDOW_US;
    frame->window = BT_RX_WINDOW + WINDOW_MARGIN_US;
    uint16_t offset = link->role_switch->slot_offset;
    int16_t delta = (int16_t)(offset - frame_half_window(frame));
    if (offset) {
        clock_offset += 2;
        peer->clock_offset = clock_offset;
    }
    if (delta >= BT_SLOT_US) {
        frame->bit_offset = (delta - BT_SLOT_US) & FRAME_BIT_MASK;
        peer->clock_offset = --clock_offset;
    } else if (delta < 0) {
        frame->bit_offset = (delta + BT_SLOT_US) & FRAME_BIT_MASK;
        peer->clock_offset = ++clock_offset;
    } else {
        frame->bit_offset = delta & FRAME_BIT_MASK;
    }
    link->last_bit_offset = delta;
    radio_frame_phase(frame, clock_offset & 1 ? SLOTS_ODD : SLOTS_EVEN);
    radio_set_offset(frame, (int32_t)peer->clock_offset);
    radio_set_address(frame, peer->address);
    radio_set_parity(frame, peer->parity);
    reset_role_sync(frame, false);
    link->role_switch->timeout = ROLE_LISTEN_AGAIN;
    scan->last_clock = radio_rx_clock(frame);
    radio_enable_rx(frame, bank);
    discovery_alarm(ROLE_POLL_SLOTS);
}

static void receive_poll(RadioFrame *frame, RadioLink *link, struct PageScan *scan)
{
    frame->rx_control[0] |= FRAME_BANK_DONE;
    frame->rx_control[1] |= FRAME_BANK_DONE;
    int delta = radio_sync_error(frame);
    frame->bit_offset = (delta < 0 ? delta + BT_SLOT_US : delta) & FRAME_BIT_MASK;
    RadioPeer *peer = &scan->remote.peer;
    peer->clock_offset -= frame->rx_bit >> FRAME_RX_SLOTS_SHIFT;
    peer->clock_offset += delta & POSITION_BORROW ? 1 : 0;
    radio_set_offset(frame, (int32_t)peer->clock_offset);
    link->last_bit_offset = (int16_t)delta;
    /* The completed poll samples only the low octet after programming
     * both halves of the clock offset. */
    radio_frame_phase(frame, peer->clock_offset_low & 1 ? SLOTS_ODD : SLOTS_EVEN);
    link->role_switch->timeout = ROLE_GIVE_UP;
    discovery_cancel_alarm();
}

/* False if the packet is not the one that this step waits for. */
static bool accept_step(RadioFrame *frame, RadioLink *link, struct PageScan *scan, unsigned bank,
                        unsigned status)
{
    if (frame_flags(status) != FRAME_RX_GOOD)
        return false;
    switch (scan->substate) {
        case ROLE_SCAN_FHS:
            if (frame_packet_type(status) != PACKET_FHS)
                return false;
            receive_sync(frame, link, scan, bank);
            break;
        case ROLE_SCAN_POLL:
            receive_poll(frame, link, scan);
            break;
        default:
            break;
    }
    return true;
}

static void answer_step(RadioFrame *frame, RadioLink *link, struct PageScan *scan, unsigned tx)
{
    ++scan->substate;
    radio_set_lt_address(frame, scan->remote.lt_address);
    radio_set_format(frame, scan->train, FRAME_SLAVE);
    frame->link_control[tx] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_NULL;
    frame->link_control[tx ^ 1] = FRAME_ENABLE | PACKET_NULL;
    frame->tx_header[tx] = FRAME_HEADER_EMPTY;
    frame->tx_header[tx ^ 1] = FRAME_HEADER_EMPTY;
    if (scan->substate >= ROLE_SCAN_DONE) {
        frame->rx_toggle = 0;
        discovery_cancel_alarm();
        discovery_enable_link(frame, false);
        radio_release_address(scan->backup_address);
        role_complete(link, ROLE_SCAN, false);
    }
}

static void received_scan(RadioFrame *frame, RadioLink *link, struct PageScan *scan)
{
    RadioRxSnapshot ready = radio_rx_snapshot(frame);
    unsigned tx = frame->tx_toggle & 1;
    unsigned preferred = frame->rx_toggle & 1;
    /* A new clock can precede the first ready flag. Until a bank is
     * selected the controller uses NO_BANK for both status and rearming. */
    unsigned bank = NO_BANK;
    do {
        bank = radio_rx_select(ready, preferred, bank);
        unsigned status = *radio_bank_word(frame->rx_status, bank);
        if (accept_step(frame, link, scan, bank, status)) {
            answer_step(frame, link, scan, tx);
            return;
        }
        radio_enable_rx(frame, bank);
    } while (radio_rx_advance(&ready, bank));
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
        frame->window = PAGE_WINDOW_US;
    frame->tx_toggle = 0;
    frame->tx_control[0] |= FRAME_BANK_DONE;
    frame->tx_control[1] |= FRAME_BANK_DONE;
    discovery_cancel_alarm();
    frame->buffer_control &= ~FRAME_BUFFER_ROLE_MASK;
    frame->buffer_control |= FRAME_BUFFER_MASTER;
    if (side == ROLE_SCAN)
        frame->buffer_control |= FRAME_BUFFER_LOW_BITS;
}

static void restore_page(RadioLink *link, struct Page *request, unsigned bank)
{
    RadioFrame *frame = link->frame;
    /* Select the DMA bank before reprogramming the frame. */
    radio_set_offset(frame, 0);
    radio_set_lt_address(frame, request->remote.lt_address);
    radio_set_format(frame, request->train, FRAME_MASTER);
    role_headers(frame, bank);
    restore_receive(link, frame, ROLE_PAGE);
    radio_frame_phase(frame, SLOTS_EVEN);
    role_complete(link, ROLE_PAGE, true);
}

static void restore_scan(RadioLink *link, struct PageScan *scan, unsigned bank)
{
    RadioFrame *frame = link->frame;
    radio_set_offset(frame, 0);
    scan->remote.lt_address = scan->backup_address;
    radio_set_lt_address(frame, scan->backup_address);
    radio_set_format(frame, scan->train, FRAME_MASTER);
    /* Scan rollback uses fixed control banks. The TX header
     * update still starts at the active bank. */
    frame->link_control_low = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_POLL;
    frame->link_control_high = FRAME_ENABLE | PACKET_POLL;
    radio_set_address(frame, hci_info.address);
    radio_set_parity(frame, scan->parity[0]);
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    frame->tx_header[bank ^ 1] = FRAME_HEADER_EMPTY;
    restore_receive(link, frame, ROLE_SCAN);
    radio_frame_phase(frame, SLOTS_EVEN);
    role_complete(link, ROLE_SCAN, true);
}

static void page_timeout(RadioLink *link, RadioRoleSwitch *change)
{
    struct Page *request = change->page;
    RadioFrame *frame = link->frame;
    (void)frame->rx_toggle;
    unsigned bank = frame->tx_toggle & 1;
    if (change->timeout == ROLE_GIVE_UP) {
        restore_page(link, request, bank);
        return;
    }
    change->timeout = ROLE_GIVE_UP;
    discovery_alarm(ROLE_PAGE_SLOTS);
    /* Rearming can replace the page and its DMA descriptor. */
    request = link->role_switch->page;
    frame = link->frame;
    bank = frame->tx_toggle & 1;
    use_local_clock(frame, request);
    ++request->substate;
    request->remote.lt_address = request->backup_address;
    radio_set_lt_address(frame, request->backup_address);
    radio_set_format(frame, request->train, FRAME_MASTER);
    role_headers(frame, bank);
    radio_frame_phase(frame, SLOTS_EVEN);
}

static void scan_timeout(RadioLink *link, RadioRoleSwitch *change)
{
    struct PageScan *scan = change->scan;
    if (!scan)
        return;
    RadioFrame *frame = link->frame;
    (void)frame->rx_toggle;
    unsigned bank = frame->tx_toggle & 1;
    switch (change->timeout) {
        case ROLE_RETRY:
            change->timeout = ROLE_GIVE_UP;
            discovery_alarm(ROLE_EXTRA_SLOTS);
            break;
        case ROLE_LISTEN_AGAIN:
            radio_role_scan_prepare(link);
            break;
        default:
            restore_scan(link, scan, bank);
            break;
    }
}

void radio_role_timeout(void)
{
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        RadioRoleSwitch *change = link->role_switch;
        if (!change)
            continue;
        if (change->page)
            page_timeout(link, change);
        else
            scan_timeout(link, change);
    }
}
