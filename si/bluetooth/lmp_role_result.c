/* The BR23 Classic link manager keeps its timeout and completion handler
 * together, with a short call from the slot timer callback. */
#pragma code_seg(".text.classic_lmp_code.result")
#include "bluetooth/lmp_role_result.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_release.h"
#include "system/fault.h"

enum {
    ROLE_SWITCH_PENDING = 1 << 5,
    ROLE_SWITCH_DONE = 1 << 13,
    SWITCH_COMPLETE = 2,
    SWITCH_FAILED = 3,
};

/* The controller task owns the pending switch. Sample it once in the
 * completion interrupt and publish both fields on that same object. */
static RoleSwitch *pending_switch(const volatile LmpConnection *connection)
{
    return connection->role_switch;
}

void lmp_role_result(RadioLink *link, int failed)
{
    LmpConnection *connection = lmp_find(link);
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    connection->state &= ~ROLE_SWITCH_PENDING;
    RoleSwitch *change;
    if (failed) {
        change = pending_switch(connection);
        change->state = SWITCH_FAILED;
        connection->switch_role = 1;
    } else {
        connection->transaction = !connection->role;
        connection->role = connection->transaction;
        connection->state |= ROLE_SWITCH_DONE;
        change = pending_switch(connection);
        change->state = SWITCH_COMPLETE;
    }
    change->changed = 1;
}

void lmp_role_timeout(void *context)
{
    LmpConnection *connection = context;
    lmp_role_result(connection->link, 1);
    controller_post_link(connection->link, 2, 4, 1);
}
