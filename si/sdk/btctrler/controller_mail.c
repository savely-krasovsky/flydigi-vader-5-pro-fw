#include "btctrler/controller_mail.h"
#include "btctrler/lmp.h"
#include "btctrler/lmp_handle.h"
#include "kernel/assert.h"
#include "kernel/interrupt.h"
#include "kernel/task_config.h"
#include "system/event.h"
#include "system/os/os_api.h"
#include <stdarg.h>
#include <string.h>

void controller_post(int type, int count, ...)
{
    int words[CONTROLLER_MESSAGE_WORDS];
    BR23_ASSERT((unsigned)count < sizeof words / sizeof words[0]);
    va_list args;
    va_start(args, count);
    for (int i = 0; i < count; i++)
        words[i] = va_arg(args, uint32_t);
    va_end(args);

    while (os_taskq_post_type(controller_name, type, count, words) == MESSAGE_FULL) {
        if (interrupt_active())
            break;
        os_time_dly(CONTROLLER_RETRY_TICKS);
    }
}

/* The error of a command for a handle without a link. */
enum { INVALID_ARGUMENT = -22 };
enum { LINK_COMMAND_WORDS = 8 };

static int post_command(LmpConnection *connection, int count, va_list args)
{
    if (!connection)
        return INVALID_ARGUMENT;

    int words[LINK_COMMAND_WORDS];
    BR23_ASSERT((unsigned)count + 1 < sizeof words / sizeof words[0]);
    words[0] = (intptr_t)connection;
    int *command = &words[1];
    for (int i = 0; i < count; i++)
        command[i] = va_arg(args, uint32_t);

    MessageResult result;
    while ((result = os_taskq_post_type(controller_name, CONTROLLER_LINK_COMMAND, count + 1,
                                        words)) == MESSAGE_FULL)
        os_time_dly(CONTROLLER_RETRY_TICKS);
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

/* The link and up to four words. The last word takes the place of the cursor,
 * which is of no use once that word is read. */
enum { LINK_PREFIX_WORDS = 4 };
typedef union {
    struct {
        uint32_t prefix[LINK_PREFIX_WORDS];
        va_list cursor;
    };
    int words[LINK_PREFIX_WORDS + 1];
} LinkEvent;

_Static_assert(offsetof(LinkEvent, cursor) == 16 && sizeof(LinkEvent) == 20,
               "PI32v2 link event and argument cursor");

MessageResult controller_post_link(RadioLink *link, int count, ...)
{
    LinkEvent event;
    va_list args;
    va_start(args, count);
    va_copy(event.cursor, args);
    va_end(args);

    event.prefix[0] = (uintptr_t)link;
    for (int i = 1; i <= count; i++) {
        uint32_t word = va_arg(event.cursor, uint32_t);
        if (i == count)
            va_end(event.cursor);
        __builtin_memcpy((uint8_t *)&event + i * sizeof word, &word, sizeof word);
    }
    if (count <= 0)
        va_end(event.cursor);

    /* An interrupt cannot wait for space in the queue, nor can the task that
     * empties it. */
    MessageResult result;
    while ((result = os_taskq_post_type(controller_name, CONTROLLER_LINK_EVENT, count + 1,
                                        event.words)) == MESSAGE_FULL) {
        if (interrupt_active() || !strcmp(task_current_name(), controller_name))
            break;
        os_time_dly(CONTROLLER_RETRY_TICKS);
    }
    return result;
}
