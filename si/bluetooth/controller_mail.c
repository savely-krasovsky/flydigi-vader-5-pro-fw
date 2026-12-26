#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp.h"
#include "system/fault.h"
#include "system/event.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include <stdarg.h>
#include <string.h>

enum { POST_RETRY_TICKS = 2 };

void controller_post(uint32_t type, unsigned count, ...)
{
    uint32_t words[16];
    if (count >= sizeof words / sizeof words[0]) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    va_list args;
    va_start(args, count);
    for (unsigned i = 0; i < count; i++)
        words[i] = va_arg(args, uint32_t);
    va_end(args);

    while (task_post(controller_name, type, count, words) == MESSAGE_FULL) {
        if (interrupt_active())
            break;
        task_delay(POST_RETRY_TICKS);
    }
}

/* A radio interrupt cannot wait for a mailbox slot. The consumer itself
 * can also be the producer, in which case retrying would stall the task. */
MessageResult controller_post_link(RadioLink *link, unsigned count, ...)
{
    uint32_t words[5];
    words[0] = (uintptr_t)link;
    va_list args;
    va_start(args, count);
    for (unsigned i = 1; i <= count; i++)
        words[i] = va_arg(args, uint32_t);
    va_end(args);

    MessageResult result;
    while ((result = task_post(controller_name, CONTROLLER_LINK_EVENT, count + 1, words)) ==
           MESSAGE_FULL) {
        if (interrupt_active() || !strcmp(task_current_name(), controller_name))
            break;
        task_delay(POST_RETRY_TICKS);
    }
    return result;
}

int controller_link_command(unsigned handle, unsigned count, ...)
{
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection)
        return -22;

    uint32_t words[8];
    words[0] = (uintptr_t)connection;
    va_list args;
    va_start(args, count);
    for (unsigned i = 0; i < count; i++)
        words[i + 1] = va_arg(args, uint32_t);
    va_end(args);
    MessageResult result;
    while ((result = task_post(controller_name, CONTROLLER_LINK_COMMAND, count + 1, words)) ==
           MESSAGE_FULL)
        task_delay(POST_RETRY_TICKS);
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
