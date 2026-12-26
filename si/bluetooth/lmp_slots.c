#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "reconstruction/literals.h"

enum { MAX_ACL_SLOTS = 5 };

static const char slots_fields[] = "M11";

void lmp_limit_peers(LmpConnection *connection, uint8_t slots)
{
    for (LmpConnection *peer = connections; peer < connections + BR_EDR_LINKS; ++peer) {
        if (peer == connection || !peer->handle)
            continue;
        peer->link->max_slots = slots;
        lmp_request(peer, literals.opcode_reason, LMP_MAX_SLOTS, slots);
    }
}

void lmp_limit_slots(LmpConnection *connection, uint8_t slots)
{
    lmp_request(connection, slots_fields, slots, LMP_MAX_SLOTS, slots);
}

void lmp_voice_stop(LmpConnection *connection, uint8_t reason)
{
    radio_voice_close(connection->link);
    lmp_limit_peers(connection, MAX_ACL_SLOTS);
    lmp_limit_slots(connection, MAX_ACL_SLOTS);
    lmp_esco_close(connection, reason);
}
