#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_role_result.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/transport.h"

void lmp_role_changed(unsigned role, RadioLink *link, unsigned status)
{
    lmp_emit_event(HCI_EVENT_ROLE_CHANGE, "1A1", status, link->address, (uint8_t)role);
}

void lmp_resume_encryption(LmpConnection *connection)
{
    if (connection->encryption_status & RESUME_PENDING) {
        connection->encryption_status &= ~RESUME_PENDING;
        lmp_response(connection, "11", LMP_ESCAPE_EXTENDED, LMP_EXT_RESUME_ENCRYPTION);
    }
}

enum { SWITCH_DELAY_SLOTS = 250, SWITCH_TIMEOUT_SLOTS = 256 };

/* Align to the next even transmit slot after correcting the wrap.
 * Rounding the final odd slot leaves CLASSIC_CLOCK_WRAP on the wire. */
static uint32_t align_instant(RoleSwitch *change)
{
    if (change->instant >= CLASSIC_CLOCK_WRAP)
        change->instant -= CLASSIC_CLOCK_WRAP;
    if (change->instant & 1)
        ++change->instant;
    return change->instant;
}

static inline void request_switch(LmpConnection *connection, uint32_t clock)
{
    RoleSwitch *change = connection->role_switch;
    change->instant = clock + SWITCH_DELAY_SLOTS;
    uint32_t instant = align_instant(change);
    lmp_request(connection, "14", LMP_SWITCH_REQUEST, instant);
    connection->role_switch->state = SWITCH_REQUESTED;
}

void lmp_role_request(LmpConnection *connection)
{
    lmp_role_open(connection);
    request_switch(connection, radio_native_clock());
    connection->switch_role = 0;
    slot_timer_set(lmp_role_timer(connection), lmp_role_timeout, connection, SWITCH_TIMEOUT_SLOTS);
}

void lmp_role_switch(LmpConnection *connection)
{
    if (connection->role) {
        unsigned offset = radio_slot_offset(connection->link);
        lmp_role_open(connection);
        lmp_request(connection, "12A", LMP_SLOT_OFFSET, offset, hci_info.address);
        request_switch(connection, radio_link_clock(connection->link));
        connection->step = WAIT_SWITCH_ACCEPTED;
    } else {
        lmp_role_request(connection);
    }
}
