#include "bluetooth/lmp_role.h"
#include "bluetooth/transport.h"
#include "reconstruction/literals.h"

enum { ROLE_CHANGE = 18 };

void lmp_role_changed(unsigned role, RadioLink *link, unsigned status)
{
    lmp_emit_event(ROLE_CHANGE, literals.role_fields, status, link->address, (uint8_t)role);
}

void lmp_resume_encryption(LmpConnection *connection)
{
    if (connection->encryption_flags & 0x10) {
        connection->encryption_flags &= ~0x10u;
        lmp_response(connection, literals.opcode_reason, 254, 24);
    }
}
