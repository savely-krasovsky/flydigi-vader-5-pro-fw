#include "bluetooth/controller_mail.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include <stdarg.h>
#include <string.h>

/* The argument cursor follows the four-word BR23 link event. A fourth
 * payload word can reuse that slot after the final argument is read. */
enum { LINK_PREFIX_WORDS = 4 };
typedef struct {
    uint32_t prefix[LINK_PREFIX_WORDS];
    va_list cursor;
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
        /* Index the whole record, including the closed cursor slot. */
        __builtin_memcpy((uint8_t *)&event + i * sizeof word, &word, sizeof word);
    }
    if (count <= 0)
        va_end(event.cursor);

    /* An IRQ cannot wait for a mailbox slot. Retrying from the
     * consumer itself would stall the controller. */
    MessageResult result;
    while ((result = task_post(controller_name, CONTROLLER_LINK_EVENT, count + 1, &event)) ==
           MESSAGE_FULL) {
        if (interrupt_active() || !strcmp(task_current_name(), controller_name))
            break;
        task_delay(CONTROLLER_RETRY_TICKS);
    }
    return result;
}
