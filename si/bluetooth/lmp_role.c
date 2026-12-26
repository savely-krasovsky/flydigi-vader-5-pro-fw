#include "bluetooth/lmp_role.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/commands.h"
#include "bluetooth/lmp_role_result.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/transport.h"

enum {
    SLOT_US = 625,
    SWITCH_DELAY = 250,
    SWITCH_TIMEOUT = 256,
    ROLE_CHANGE = 18,
};

static const char switch_fields[] = "14";
static const char offset_fields[] = "12A";

unsigned radio_slot_offset(RadioLink *link)
{
    uint32_t clock = radio_clock_offset(link);
    int offset = radio_bit_offset(link);
    unsigned duration = clock & 1 ? SLOT_US : 2 * SLOT_US;
    if (offset > SLOT_US) {
        duration = clock & 1 ? 2 * SLOT_US : SLOT_US;
        offset %= SLOT_US;
    }
    return duration - offset;
}

void lmp_role_changed(unsigned role, RadioLink *link, unsigned status)
{
    hci_event(ROLE_CHANGE, role_fields, status, link->address, (uint8_t)role);
}

static void request_switch(LmpConnection *connection, uint32_t clock)
{
    uint32_t instant = (clock + SWITCH_DELAY) & 0x7ffffff;
    instant += instant & 1;
    connection->role_switch->instant = instant;
    lmp_request(connection, switch_fields, 38, instant);
    connection->role_switch->state = 1;
}

void lmp_role_request(LmpConnection *connection)
{
    lmp_role_open(connection);
    request_switch(connection, radio_native_clock());
    RoleSwitch *change = connection->role_switch;
    connection->switch_role = 0;
    if (change->timer == UINT8_MAX)
        change->timer = slot_timer_allocate();
    slot_timer_set(change->timer, lmp_role_timeout, connection, SWITCH_TIMEOUT);
}

void lmp_role_switch(LmpConnection *connection)
{
    if (connection->role) {
        unsigned offset = radio_slot_offset(connection->link);
        lmp_role_open(connection);
        lmp_request(connection, offset_fields, 104, offset, hci_info.address);
        request_switch(connection, radio_link_clock(connection->link));
        connection->step = 60;
    } else {
        lmp_role_request(connection);
    }
}

void lmp_resume_encryption(LmpConnection *connection)
{
    if (connection->encryption_flags & 0x10) {
        connection->encryption_flags &= ~0x10u;
        lmp_response(connection, opcode_reason, 254, 24);
    }
}
