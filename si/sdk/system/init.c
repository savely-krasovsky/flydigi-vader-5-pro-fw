#include "kernel/kernel.h"
#include "kernel/message.h"

void app_core(void *arg)
{
    (void)arg;
    app_task_init();

    TaskInbox inbox;
    for (;;)
        if (application_wait(inbox.words) == MESSAGE_RECEIVED)
            app_core_msg_handler(inbox.words);
}
