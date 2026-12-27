#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp.h"
#include "system/assert.h"
#include "system/event.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include <stdarg.h>
#include <string.h>

enum { POST_RETRY_TICKS = 2 };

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
        task_delay(POST_RETRY_TICKS);
    }
}

/* A radio interrupt cannot wait for a mailbox slot. The consumer itself
 * can also be the producer, in which case retrying would stall the task. */
static MessageResult post_link(RadioLink *link, int count, va_list args)
{
    /* BR23 places the argument cursor just after the four-word event.
     * A fourth payload word consumes that slot on the final read. Give
     * it its own storage here so the same message stays in bounds. */
    uint32_t words[5];
    words[0] = (uintptr_t)link;
    for (int i = 1; i <= count; i++)
        words[i] = va_arg(args, uint32_t);

    MessageResult result;
    while ((result = task_post(controller_name, CONTROLLER_LINK_EVENT, count + 1, words)) ==
           MESSAGE_FULL) {
        if (interrupt_active() || !strcmp(task_current_name(), controller_name))
            break;
        task_delay(POST_RETRY_TICKS);
    }
    return result;
}

MessageResult controller_post_link(RadioLink *link, int count, ...)
{
    va_list args;
    va_start(args, count);
    MessageResult result = post_link(link, count, args);
    va_end(args);
    return result;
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
        task_delay(POST_RETRY_TICKS);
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
