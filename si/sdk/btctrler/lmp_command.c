#include "sdk/btctrler/lmp_command.h"
#include "sdk/btctrler/acl_receive.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/discovery.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/inquiry_event.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/link_policy.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_name.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/sniff.h"
#include "sdk/btctrler/sniff_cycle.h"
#include "kernel/interrupt.h"
#include "kernel/message.h"
#include "kernel/task_timer.h"
#include <string.h>

enum {
    PAGE_SETUP_MS = 20,
};

LmpConnection *lmp_by_address(const uint8_t *address)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c) {
        if (c->handle && c->link && (!address || memcmp(c->link->address, address, 6) == 0))
            return c;
    }
    return NULL;
}

void lmp_cancel_page(void)
{
    if (page_request.timer) {
        timer_cancel(page_request.timer);
        page_request.timer = 0;
        lmp_page_complete(page_request.address, PAGE_ABORTED);
    }
    page_request.name_request = 0;
    radio_cancel_page();
}

void lmp_page(bool name_request, const uint8_t *address, uint8_t repetition, uint32_t offset)
{
    if (page_request.timer)
        lmp_cancel_page();
    interrupt_lock();
    memcpy(page_request.address, address, sizeof page_request.address);
    page_request.name_request = name_request;
    page_request.repetition = repetition;
    page_request.clock_offset = offset;
    interrupt_unlock();
    page_request.timer = timer_once(&page_request, begin_page, PAGE_SETUP_MS);
}

void lmp_remote_name(const uint8_t *address, uint8_t repetition)
{
    LmpConnection *connection = lmp_by_address(address);
    if (connection)
        lmp_request_name(connection);
    else
        lmp_page(true, address, repetition, 0);
}

void lmp_command(const uint32_t *arguments)
{
    uint8_t address[6];
    switch (arguments[0]) {
        case HCI_WRITE_SCAN_ENABLE:
            lmp_scan_enable(arguments[1]);
            break;
        case HCI_VENDOR_CANCEL_PAGE:
            lmp_cancel_page();
            break;
        case HCI_VENDOR_DISCONNECT: {
            memcpy(address, arguments + 1, sizeof address);
            LmpConnection *connection = lmp_by_address(address);
            if (connection)
                lmp_detach(connection, HCI_REMOTE_USER_TERMINATED);
            break;
        }
        case HCI_REMOTE_NAME_REQUEST:
            memcpy(address, arguments + 1, sizeof address);
            lmp_remote_name(address, arguments[3]);
            break;
        case HCI_CREATE_CONNECTION: {
            uint32_t offset = arguments[4];
            lmp_page(false, (const uint8_t *)(arguments + 1), arguments[5], offset);
            break;
        }
        case HCI_INQUIRY_CANCEL:
            lmp_inquiry_complete();
            break;
        case HCI_INQUIRY:
            radio_start_inquiry((const uint8_t *)(arguments + 1),
                                (int)(arguments[2] * INQUIRY_UNIT_MS), arguments[3]);
            break;
        default:
            break;
    }
}

_Static_assert(_Alignof(LmpRequest) <= _Alignof(uint32_t) &&
                   sizeof(LmpRequest) <= (MESSAGE_ARGUMENTS - 1) * sizeof(uint32_t),
               "Controller link request after the connection word");

void lmp_connection_command(const uint32_t *arguments)
{
    LmpConnection *connection = (LmpConnection *)arguments[0];
    /* Only the active member follows the opcode. The role handler borrows
     * the same request from the mailbox while processing this command. */
    const LmpRequest *request = (const LmpRequest *)(arguments + 1);
    switch (request->opcode) {
        case HCI_SWITCH_ROLE:
            if (connection->role != request->option)
                connection->switch_role = 1;
            break;
        case HCI_HOST_COMPLETED_PACKETS:
            if (connection->pending_acl.next != &connection->pending_acl)
                lmp_resume_acl(connection);
            break;
        case HCI_VENDOR_LMP_103:
            if (connection)
                lmp_request(connection, "111", LMP_ESCAPE_VENDOR, LMP_VENDOR_103,
                            (uint8_t)request->option);
            break;
        case HCI_EXIT_SNIFF:
            sniff_exit(connection);
            break;
        case HCI_SNIFF_MODE:
            sniff_request(connection, (uint16_t)request->sniff.maximum,
                          (uint16_t)request->sniff.attempts, (uint16_t)request->sniff.timeout);
            break;
        case HCI_DISCONNECT:
            lmp_detach(connection, request->option);
            break;
        default:
            break;
    }
    lmp_process(connection, NULL, &request->opcode);
    lmp_release_connections();
}
