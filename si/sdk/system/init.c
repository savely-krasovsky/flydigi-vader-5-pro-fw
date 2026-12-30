#include "kernel/kernel.h"
#include "system/application.h"

void app_core(void *arg)
{
    (void)arg;
    app_task_init();

    TaskInbox inbox;
    for (;;)
        if (application_wait(&inbox.message) == MESSAGE_RECEIVED)
            application_message(&inbox.message);
}
