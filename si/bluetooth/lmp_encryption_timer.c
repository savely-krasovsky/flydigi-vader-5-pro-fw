#include "bluetooth/lmp_encryption_timer.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/commands.h"

void lmp_request_encryption(LmpConnection *connection)
{
    connection->link->acl_enabled |= ACL_PAUSED;
    lmp_cancel_encryption_timer(connection);
    lmp_request(connection, literals.opcode_reason, ENCRYPTION_MODE_REQUEST, 1);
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
