#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp.h"
#include "kernel/assert.h"
#include "kernel/interrupt.h"
#include "kernel/task_config.h"
#include "system/event.h"
#include <stdarg.h>

void controller_post(uint32_t type, int count, ...)
{
    uint32_t words[CONTROLLER_MESSAGE_WORDS];
    BR23_ASSERT((unsigned)count < sizeof words / sizeof words[0]);
    va_list args;
    va_start(args, count);
    for (int i = 0; i < count; i++)
        words[i] = va_arg(args, uint32_t);
    va_end(args);

    while (task_post(controller_name, type, count, words) == MESSAGE_FULL) {
        if (interrupt_active())
            break;
        task_delay(CONTROLLER_RETRY_TICKS);
    }
}

static int post_command(LmpConnection *connection, int count, va_list args)
{
    if (!connection)
        return -22;

    uint32_t words[8];
    BR23_ASSERT((unsigned)count + 1 < sizeof words / sizeof words[0]);
    words[0] = (uintptr_t)connection;
    uint32_t *command = &words[1];
    for (int i = 0; i < count; i++)
        command[i] = va_arg(args, uint32_t);

    MessageResult result;
    while ((result = task_post(controller_name, CONTROLLER_LINK_COMMAND, count + 1, words)) ==
           MESSAGE_FULL)
        task_delay(CONTROLLER_RETRY_TICKS);
    return result;
}

int controller_link_command(unsigned handle, int count, ...)
{
    LmpConnection *connection = lmp_by_handle(handle);
    va_list args;
    va_start(args, count);
    int result = post_command(connection, count, args);
    va_end(args);
    return result;
}

void controller_voice_request(void)
{
    SystemEvent event;
    event.type = EVENT_BLUETOOTH;
    event.source = SOURCE_CONTROLLER;
    event.payload[0] = 1;
    event_post(&event);
}
