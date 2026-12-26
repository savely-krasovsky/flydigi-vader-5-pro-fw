#include "bluetooth/radio_switch.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "system/fault.h"
#include <string.h>

enum { SLOT_US = 625, HALF_SLOT_US = 312, SWITCH_WINDOW = 80, FULL_POWER = 15 };

void radio_set_lt_address(RadioFrame *frame, uint8_t address)
{
    frame->mode = (frame->mode & ~7u) | (address & 7);
}

/* A slot boundary changes the parity of the local piconet. */
unsigned radio_slot_offset(const RadioLink *link)
{
    uint32_t clock = frame_clock_offset(link->frame);
    int16_t offset = radio_bit_offset(link);
    if (clock & 1) {
        if (offset <= SLOT_US)
            return SLOT_US - offset;
        return 2 * SLOT_US - offset % SLOT_US;
    }
    if (offset <= SLOT_US)
        return 2 * SLOT_US - offset;
    return SLOT_US - offset % SLOT_US;
}

/* The role change and scan setup are adjacent in the controller's Classic RF section. */
#define ROLE_SCAN_CODE __attribute__((section(".text.classic_rf_code.scan")))
ROLE_SCAN_CODE void radio_role_scan_prepare(RadioLink *link)
{
    RadioFrame *frame = link->frame;
    struct PageScan *scan = link->role_switch->scan;
    unsigned rx = frame->rx_toggle & 1;
    unsigned tx = frame->tx_toggle & 1;
    frame->window = SWITCH_WINDOW;
    int offset = 5 - (int)((frame->window >> 1) & 0x7ff);
    link->last_bit_offset = 0;
    scan->remote.peer.clock_offset = 0;
    scan->substate = 0;
    if (offset < 0) {
        frame->bit_offset = (offset + SLOT_US) & 0x3ff;
        scan->remote.peer.clock_offset = 1;
        radio_set_offset(frame, 1);
        radio_frame_phase(frame, 1);
    } else {
        frame->bit_offset = offset & 0x3ff;
        radio_frame_phase(frame, 0);
    }
    link->last_bit_offset = offset;
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(scan->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(scan->fhs);
    radio_rx_pointer(frame, 0, scan->fhs);
    radio_rx_pointer(frame, 1, scan->fhs);
    memcpy(scan->address[0], hci_info.address, 6);
    radio_access_parity(scan->parity[0], hci_info.address);
    radio_set_lt_address(frame, scan->backup_address);
    radio_set_format(frame, scan->train, 3);
    frame->link_control[tx] = 0x4000;
    frame->link_control[tx ^ 1] = 0x4010;
    radio_set_address(frame, hci_info.address);
    radio_set_parity(frame, scan->parity[0]);
    radio_set_offset(frame, scan->remote.peer.clock_offset);
    frame->tx_header[tx] = 2;
    frame->tx_header[tx ^ 1] = 2;
    frame->tx_control[0] |= 1;
    frame->tx_control[1] |= 1;
    link->role_switch->timeout = 1;
    discovery_alarm(32);
    if (rx == 0) {
        radio_enable_rx(frame, 1);
        frame->rx_control[0] |= 1;
    } else {
        radio_enable_rx(frame, 0);
        frame->rx_control[1] |= 1;
    }
    radio_set_power(link, false, FULL_POWER);
}

ROLE_SCAN_CODE void radio_role_scan(RadioLink *link, uint16_t offset)
{
    struct PageScan *scan = bt_malloc(sizeof *scan);
    if (!scan)
        goto failed;
    RadioRoleSwitch *change = bt_malloc(sizeof *change);
    if (!change)
        goto failed;
    change->slot_offset = offset;
    change->scan = scan;
    link->role_switch = change;
    scan->backup_address = link->frame->mode & 7;
    radio_role_scan_prepare(link);
    return;

failed:
    cpu_assert_debug();
    for (;;) {
    }
}

/* Reconcile the old signed bit offset with the new piconet, allowing
 * one slot of carry when the edge moves across the half-slot boundary. */
static void page_offset(RadioLink *link, struct Page *request, RadioFrame *frame)
{
    unsigned phase = (frame->bit_offset + ((frame->window & 0xfff) >> 1) - 16) & UINT16_MAX;
    int16_t offset = phase;
    if (phase == SLOT_US) {
        offset = 0;
        ++request->remote.peer.clock_offset;
    }
    frame->bit_offset = (offset < 0 ? offset + SLOT_US : offset) & 0x3ff;
    if (offset < 0 && link->last_bit_offset >= 0 && link->last_bit_offset < HALF_SLOT_US) {
        ++request->remote.peer.clock_offset;
        radio_set_offset(frame, request->remote.peer.clock_offset);
    } else if (offset >= 0 && offset < HALF_SLOT_US && link->last_bit_offset < 0) {
        --request->remote.peer.clock_offset;
        radio_set_offset(frame, request->remote.peer.clock_offset);
    }
    link->last_bit_offset = offset;
}

void radio_role_page(RadioLink *link, uint16_t offset)
{
    struct Page *request = bt_malloc(sizeof *request);
    if (!request)
        goto failed;
    RadioRoleSwitch *change = bt_malloc(sizeof *change);
    if (!change)
        goto failed;
    change->slot_offset = offset;
    change->page = request;
    link->role_switch = change;
    RadioFrame *frame = link->frame;
    request->backup_address = frame->mode & 7;
    unsigned tx = frame->tx_toggle & 1;
    memcpy(request->remote.peer.address, link->address, 6);
    memcpy(request->address, hci_info.address, 6);
    radio_access_parity(request->remote.peer.parity, link->address);
    radio_access_parity(request->parity, request->address);
    request->substate = 0;
    request->train_clock = classic_clock();
    request->lt_address = radio_allocate_address();
    request->clock_offset = classic_device.clock_base;
    request->remote.repetition = link->page_scan;
    request->remote.peer.clock_offset = 0;
    request->frame = frame;
    request->state = 1;
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    /* Use the frame selected before the clock latch. The link may
     * already refer to its replacement when the latch completes. */
    page_offset(link, request, frame);
    frame->window = SWITCH_WINDOW;
    radio_tx_pointer(frame, tx, request->fhs);
    radio_set_format(frame, request->train, 2);
    frame->link_control[tx] = 0x4002;
    frame->link_control[tx ^ 1] = 0x4011;
    frame->tx_header[tx] = 2;
    frame->tx_header[tx ^ 1] = 2;
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(request->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(request->fhs);
    radio_rx_pointer(frame, 0, request->fhs);
    radio_rx_pointer(frame, 1, request->fhs);
    radio_enable_rx(frame, 0);
    radio_enable_rx(frame, 1);
    link->role_switch->timeout = 1;
    discovery_alarm(16);
    radio_set_power(link, false, FULL_POWER);
    return;

failed:
    cpu_assert_debug();
    for (;;) {
    }
}
