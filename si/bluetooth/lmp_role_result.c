#include "bluetooth/lmp_role_result.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_release.h"
#include "system/fault.h"

enum { ROLE_SWITCH_PENDING = 1 << 5, ROLE_SWITCH_DONE = 1 << 13 };

void lmp_role_result(RadioLink *link, int failed)
{
    LmpConnection *connection = lmp_find(link);
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    connection->state &= ~ROLE_SWITCH_PENDING;
    if (failed) {
        connection->role_switch->state = 3;
        connection->switch_role = 1;
    } else {
        connection->role = !connection->role;
        connection->transaction = connection->role;
        connection->state |= ROLE_SWITCH_DONE;
        connection->role_switch->state = 2;
    }
    connection->role_switch->changed = 1;
}

void lmp_role_timeout(void *context)
{
    LmpConnection *connection = context;
    lmp_role_result(connection->link, 1);
    controller_post_link(connection->link, 2, 4, 1);
}
