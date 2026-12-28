#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/transport.h"
#include "reconstruction/literals.h"

static const char stop_fields[] = "ev1";

void lmp_encryption_enabled(unsigned handle)
{
    lmp_emit_event(8, literals.status_fields, 0, (uint16_t)handle, 1);
}

void lmp_pause_encryption(LmpConnection *connection)
{
    if (connection->encryption & ENCRYPTED)
        lmp_request(connection, literals.opcode_reason, LMP_ESCAPE_EXTENDED,
                    LMP_EXT_PAUSE_ENCRYPTION);
}

void lmp_stop_encryption(LmpConnection *connection)
{
    lmp_response(connection, stop_fields, 1, 8, LMP_STOP_ENCRYPTION);
}

void lmp_set_handler(LmpConnection *connection, LmpHandler handler)
{
    connection->role_handler = handler;
}
