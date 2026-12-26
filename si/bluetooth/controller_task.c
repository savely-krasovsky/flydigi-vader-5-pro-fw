#include "bluetooth/controller_task.h"
#include "bluetooth/controller.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/le_command.h"
#include "bluetooth/lmp.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/radio_start.h"
#include "link/mode.h"
#include "system/semaphore.h"

static void process(const Message *message)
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
        case CONTROLLER_UPDATE_START:
            mode_update(UPDATE_BLUETOOTH);
            break;
        case CONTROLLER_LE_TEST_UPDATE:
            mode_update(UPDATE_LE_TEST);
            break;
        case CONTROLLER_READY:
            semaphore_post((Semaphore *)arguments[0]);
            break;
    }
}

void controller_task(void)
{
    radio_start();
    controller_start_layers();
    for (;;) {
        Message message;
        if (task_wait(&message) != MESSAGE_RECEIVED)
            continue;
        process(&message);
        while (controller_pending)
            workers_dispatch(&controller_workers);
    }
}
