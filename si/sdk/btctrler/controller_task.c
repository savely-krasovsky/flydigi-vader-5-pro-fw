#include "btctrler/controller_task.h"
#include "btctrler/controller.h"
#include "btctrler/controller_mail.h"
#include "btctrler/controller_update.h"
#include "btctrler/le_command.h"
#include "btctrler/lmp_command.h"
#include "btctrler/lmp_event.h"
#include "btctrler/radio_start.h"
#include "btctrler/h4.h"
#include "kernel/assert.h"
#include "kernel/heap.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "system/task.h"
#include "system/os/os_api.h"

void controller_launch(void)
{
    hci_transport = &h4_controller;
    task_create(controller_task, NULL, controller_name);
}

bool controller_wait_ready(void)
{
    union {
        Semaphore semaphore;
        int word;
    } *ready = malloc(sizeof *ready);
    BR23_ASSERT(ready);
    /* The queue copies the first word of what it gets. In a new semaphore that is
     * its own address, so the controller receives a pointer to it. */
    semaphore_create(&ready->semaphore, 0);
    if (os_taskq_post_type(controller_name, CONTROLLER_READY, 1, &ready->word) == MESSAGE_OK) {
        semaphore_wait(&ready->semaphore, 0);
        free(ready);
        return true;
    }
    free(ready);
    return false;
}

typedef struct {
    uint32_t type, arguments[CONTROLLER_MESSAGE_WORDS - 1];
} ControllerMessage;

_Static_assert(sizeof(ControllerMessage) == 64 && offsetof(ControllerMessage, arguments) == 4,
               "Controller mailbox frame");
_Static_assert(offsetof(Semaphore, head) == 0 && sizeof(void *) == sizeof(uint32_t),
               "Controller ready message");

static void process(const ControllerMessage *message)
{
    const uint32_t *arguments = message->arguments;
    switch (message->type) {
        case CONTROLLER_LINK_EVENT:
            lmp_event(arguments);
            break;
        case CONTROLLER_CLASSIC_COMMAND:
            lmp_command(arguments);
            break;
        case CONTROLLER_LINK_COMMAND:
            lmp_connection_command(arguments);
            break;
        case CONTROLLER_LE_COMMAND:
            le_message(arguments);
            break;
        case CONTROLLER_READY:
            semaphore_post((Semaphore *)arguments[0]);
            break;
        case CONTROLLER_UPDATE_START:
            mode_update(UPDATE_BLUETOOTH);
            break;
        case CONTROLLER_LE_TEST_UPDATE:
            mode_update(UPDATE_LE_TEST);
            break;
        default:
            break;
    }
}

void controller_task(void *arg)
{
    (void)arg;
    radio_start();
    controller_start_layers();
    for (;;) {
        ControllerMessage message;
        if (task_wait(&message) != MESSAGE_RECEIVED)
            continue;
        process(&message);
        while (controller_pending)
            workers_dispatch(&controller_workers);
    }
}
