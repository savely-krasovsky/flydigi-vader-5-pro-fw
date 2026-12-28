#include "bluetooth/controller.h"
#include "bluetooth/controller_log.h"
#include "bluetooth/bytes.h"
#include "bluetooth/classic_radio.h"
#include "bluetooth/le_worker.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/le_link.h"
#include "bluetooth/lmp.h"
#include "bluetooth/transport.h"
#include "system/assert.h"
#include "system/message.h"
#include "system/task_config.h"

#include <string.h>

/* BR23's HCI link manager information channel is disabled on this board. */
const uint8_t log_tag_const_i_HCI_LMP = 0;

volatile uint8_t controller_pending = 0;

#pragma bss_seg(".hci_controller_bss")
HciController hci_controller;
/* BR23 hci_controller.o reserves 2560 bytes for pHci_buffer_static.
 * Only its first 512 bytes are passed to the command queue. */
enum { HCI_BUFFER_BYTES = 2560, HCI_COMMAND_BYTES = 512 };
static uint8_t command_memory[HCI_BUFFER_BYTES];
static const char hci_worker_name[] = "hci_controller";

/* These workers share the existing btctrler task. The first registration
 * and last removal therefore require no RTOS task creation or deletion. */
#pragma code_seg(".text.hci_controller_code")
static int controller_start(WorkerDispatch run, unsigned id)
{
    (void)run;
    (void)id;
    return 0;
}

static int controller_stop(unsigned id)
{
    (void)id;
    return 0;
}

static int controller_wait(unsigned id, uint8_t delay)
{
    (void)id;
    (void)delay;
    controller_pending = 0;
    return 0;
}

static int controller_wake(void)
{
    controller_pending = 1;
    task_post(controller_name, 255, 0, NULL);
    return 0;
}

#pragma code_seg()

WorkerGroup controller_workers = {
    .start = controller_start,
    .stop = controller_stop,
    .wait = controller_wait,
    .wake = controller_wake,
};

static void controller_prepare(void)
{
    ListHead *head = &controller_workers.workers;
    head->next = head;
    head->previous = head;
    if (hci_transport) {
        if (hci_transport->init)
            hci_transport->init(NULL);
        if (hci_transport->open)
            hci_transport->open();
        if (hci_transport->set_sender)
            hci_transport->set_sender(controller_receive);
    }
    hci_controller.memory = command_memory;
    hci_controller.commands = packet_pool_init(command_memory, HCI_COMMAND_BYTES);
    BR23_ASSERT(hci_controller.commands);
    worker_register(&hci_controller.worker, hci_worker_name, controller_process,
                    &controller_workers);
}

void controller_start_layers(void)
{
    controller_prepare();
    bulk_start();
    classic_radio_start();
    classic_state_reset();
    lmp_reset_connections();
    le_start();
}

void controller_receive(int type, const uint8_t *packet, int size)
{
    if (type == HCI_COMMAND) {
        BR23_ASSERT(size < 255);
        HciRequest *request = packet_alloc(hci_controller.commands, sizeof *request + size);
        if (request) {
            request->length = size;
            memcpy(request->bytes, packet, size);
            packet_push(request);
            worker_wake(&hci_controller.worker);
        }
    } else {
        unsigned handle = bt_read16(packet, 0) & HANDLE_MASK;
        if (le_find(handle))
            le_push_acl(packet);
        else if (lmp_by_handle(handle))
            lmp_send_acl(packet, size);
    }
}

/* The secondary ACL entry point queries both handle spaces. The direct
 * transport callback above stops after the first LE match. */
__attribute__((noinline)) void controller_route_acl(const uint8_t *packet, unsigned size)
{
    unsigned handle = bt_read16(packet, 0) & HANDLE_MASK;
    if (le_find(handle))
        le_push_acl(packet);
    if (lmp_by_handle(handle))
        lmp_send_acl(packet, size);
}
