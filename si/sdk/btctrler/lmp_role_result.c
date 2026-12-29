#include "sdk/btctrler/lmp_role_result.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_release.h"
#include "kernel/fault.h"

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
        change->state = SWITCH_SUCCEEDED;
    }
    change->changed = 1;
}

void lmp_role_timeout(void *context)
{
    LmpConnection *connection = context;
    lmp_role_result(connection->link, 1);
    controller_post_link(connection->link, 2, LINK_ROLE_CHANGE, 1);
}
