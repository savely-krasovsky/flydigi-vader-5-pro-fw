#include "sdk/btctrler/radio_switch.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/slots.h"
#include "kernel/assert.h"
#include <string.h>

/* Where the two sides put the start of the slot, relative to the middle of the
 * receive window. */
enum { SCAN_LEAD_US = 5, PAGE_LEAD_US = 16 };

void radio_set_lt_address(RadioFrame *frame, uint8_t address)
{
    frame->mode = (frame->mode & ~FRAME_LT_ADDRESS) | (address & FRAME_LT_ADDRESS);
}

void radio_role_scan_prepare(RadioLink *link)
{
    RadioFrame *frame = link->frame;
    struct PageScan *scan = link->role_switch->scan;
    unsigned rx = frame->rx_toggle & 1;
    unsigned tx = frame->tx_toggle & 1;
    frame->window = PAGE_WINDOW_US;
    int offset = SCAN_LEAD_US - (int)frame_half_window(frame);
    link->last_bit_offset = 0;
    scan->remote.peer.clock_offset = 0;
    scan->substate = ROLE_SCAN_FHS;
    if (offset < 0) {
        frame->bit_offset = (offset + BT_SLOT_US) & FRAME_BIT_MASK;
        scan->remote.peer.clock_offset = 1;
        radio_set_offset(frame, 1);
        radio_frame_phase(frame, SLOTS_ODD);
    } else {
        frame->bit_offset = offset & FRAME_BIT_MASK;
        radio_frame_phase(frame, SLOTS_EVEN);
    }
    link->last_bit_offset = (int16_t)offset;
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(scan->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(scan->fhs);
    radio_rx_pointer(frame, 0, scan->fhs);
    radio_rx_pointer(frame, 1, scan->fhs);
    memcpy(scan->address[0], hci_info.address, 6);
    radio_access_parity(scan->parity[0], hci_info.address);
    radio_set_lt_address(frame, scan->backup_address);
    radio_set_format(frame, scan->train, FRAME_SLAVE);
    frame->link_control[tx] = FRAME_ENABLE | PACKET_NULL;
    frame->link_control[tx ^ 1] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_NULL;
    radio_set_address(frame, hci_info.address);
    radio_set_parity(frame, scan->parity[0]);
    radio_set_offset(frame, (int32_t)scan->remote.peer.clock_offset);
    frame->tx_header[tx] = FRAME_HEADER_EMPTY;
    frame->tx_header[tx ^ 1] = FRAME_HEADER_EMPTY;
    frame->tx_control[0] |= FRAME_BANK_DONE;
    frame->tx_control[1] |= FRAME_BANK_DONE;
    link->role_switch->timeout = ROLE_RETRY;
    discovery_alarm(ROLE_SCAN_SLOTS);
    if (rx == 0) {
        radio_enable_rx(frame, 1);
        frame->rx_control[0] |= FRAME_BANK_DONE;
    } else {
        radio_enable_rx(frame, 0);
        frame->rx_control[1] |= FRAME_BANK_DONE;
    }
    radio_set_power(link, false, RADIO_FULL_POWER);
}

void radio_role_scan(RadioLink *link, uint16_t offset)
{
    struct PageScan *scan = bt_malloc(sizeof *scan);
    BR23_ASSERT(scan);
    RadioRoleSwitch *change = bt_malloc(sizeof *change);
    BR23_ASSERT(change);
    change->slot_offset = offset;
    change->scan = scan;
    link->role_switch = change;
    scan->backup_address = link->frame->mode & FRAME_LT_ADDRESS;
    radio_role_scan_prepare(link);
}

/* Reconcile the old signed bit offset with the new piconet, allowing
 * one slot of carry when the edge moves across the half-slot boundary. */
static void page_offset(RadioLink *link, struct Page *request, RadioFrame *frame)
{
    unsigned phase = (frame->bit_offset + frame_half_window(frame) - PAGE_LEAD_US) & UINT16_MAX;
    int16_t offset = (int16_t)phase;
    if (phase == BT_SLOT_US) {
        offset = 0;
        ++request->remote.peer.clock_offset;
    }
    frame->bit_offset = (offset < 0 ? offset + BT_SLOT_US : offset) & FRAME_BIT_MASK;
    if (offset < 0 && link->last_bit_offset >= 0 && link->last_bit_offset < HALF_SLOT_US) {
        ++request->remote.peer.clock_offset;
        radio_set_offset(frame, (int32_t)request->remote.peer.clock_offset);
    } else if (offset >= 0 && offset < HALF_SLOT_US && link->last_bit_offset < 0) {
        --request->remote.peer.clock_offset;
        radio_set_offset(frame, (int32_t)request->remote.peer.clock_offset);
    }
    link->last_bit_offset = offset;
}

void radio_role_page(RadioLink *link, uint16_t offset)
{
    struct Page *request = bt_malloc(sizeof *request);
    BR23_ASSERT(request);
    RadioRoleSwitch *change = bt_malloc(sizeof *change);
    BR23_ASSERT(change);
    change->slot_offset = offset;
    change->page = request;
    link->role_switch = change;
    RadioFrame *frame = link->frame;
    request->backup_address = frame->mode & FRAME_LT_ADDRESS;
    unsigned tx = frame->tx_toggle & 1;
    memcpy(request->remote.peer.address, link->address, 6);
    memcpy(request->address, hci_info.address, 6);
    radio_access_parity(request->remote.peer.parity, link->address);
    radio_access_parity(request->parity, request->address);
    request->substate = ROLE_PAGE_ACK;
    request->train_clock = classic_clock();
    request->lt_address = radio_allocate_address();
    request->clock_offset = classic_device.clock_base;
    request->remote.repetition = link->page_scan;
    request->remote.peer.clock_offset = 0;
    request->frame = frame;
    request->state = TURN_PENDING;
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    /* Use the frame selected before the clock latch. The link may
     * already refer to its replacement when the latch completes. */
    page_offset(link, request, frame);
    frame->window = PAGE_WINDOW_US;
    radio_tx_pointer(frame, tx, request->fhs);
    radio_set_format(frame, request->train, FRAME_MASTER);
    frame->link_control[tx] = FRAME_ENABLE | PACKET_FHS;
    frame->link_control[tx ^ 1] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_POLL;
    frame->tx_header[tx] = FRAME_HEADER_EMPTY;
    frame->tx_header[tx ^ 1] = FRAME_HEADER_EMPTY;
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(request->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(request->fhs);
    radio_rx_pointer(frame, 0, request->fhs);
    radio_rx_pointer(frame, 1, request->fhs);
    radio_enable_rx(frame, 0);
    radio_enable_rx(frame, 1);
    link->role_switch->timeout = ROLE_RETRY;
    discovery_alarm(ROLE_PAGE_SLOTS);
    radio_set_power(link, false, RADIO_FULL_POWER);
}
