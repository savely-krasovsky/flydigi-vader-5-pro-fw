#include "sdk/btctrler/controller.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/classic_radio.h"
#include "sdk/btctrler/controller_log.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btctrler/dispatch.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_link.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include <string.h>

/* The SDK reads this to see whether its channel of the log is on. */
const uint8_t log_tag_const_i_HCI_LMP = 0;

volatile uint8_t controller_pending = 0;

#pragma bss_seg(".hci_controller_bss")
HciController hci_controller;
/* Only the first part of the buffer is in use. */
enum { HCI_BUFFER_BYTES = 2560, HCI_COMMAND_BYTES = 512 };
static uint8_t command_memory[HCI_BUFFER_BYTES];
static const char hci_worker_name[] = "hci_controller";

/* The workers run in the task of the controller, which is there already. */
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

/* The task ignores the message itself and looks at controller_pending. */
static int controller_wake(void)
{
    enum { WAKE = 255 };
    controller_pending = 1;
    task_post(controller_name, WAKE, 0, NULL);
    return 0;
}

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
    enum { COMMAND_LIMIT = 255 };
    if (type == HCI_COMMAND) {
        BR23_ASSERT(size < COMMAND_LIMIT);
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

/* Unlike controller_receive, this looks for a Classic link also when there is an
 * LE link with the handle. */
void controller_route_acl(const uint8_t *packet, unsigned size)
{
    unsigned handle = bt_read16(packet, 0) & HANDLE_MASK;
    if (le_find(handle))
        le_push_acl(packet);
    if (lmp_by_handle(handle))
        lmp_send_acl(packet, size);
}
