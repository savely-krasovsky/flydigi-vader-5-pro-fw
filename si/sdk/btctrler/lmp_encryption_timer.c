#include "sdk/btctrler/lmp_encryption_timer.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_machine.h"

void lmp_request_encryption(LmpConnection *connection)
{
    connection->link->acl_enabled |= ACL_PAUSED;
    lmp_cancel_encryption_timer(connection);
    lmp_request(connection, "11", LMP_ENCRYPTION_MODE_REQUEST, 1);
}

void lmp_encryption_timeout(void *context)
{
    LmpConnection *connection = context;
    connection->encryption_timer = 0;
    if (!(connection->encryption & (ENCRYPTED | MODE_REQUESTED))) {
        lmp_request_encryption(connection);
        connection->step = WAIT_ENCRYPTION_MODE;
        if (!connection->role)
            connection->stage = LMP_LOCAL_ENCRYPTION;
    }
}
