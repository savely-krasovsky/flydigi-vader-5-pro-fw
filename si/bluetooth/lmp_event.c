#include "bluetooth/lmp_event.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/discovery.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_master.h"
#include "bluetooth/lmp_name.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_role.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/sniff_cycle.h"
#include "bluetooth/transport.h"
#include "bluetooth/voice_port.h"
#include "kernel/fault.h"
#include "kernel/task.h"
#include "kernel/task_timer.h"
#include <string.h>

enum {
    FIRST_HANDLE = 0x30,
    CONNECTING = 1,
    REQUEST_KEY = 1 << 14,
    NAME_ONLY = 1 << 21,
    CONNECTION_TIMEOUT = 8,
    ROLE_SWITCH_FAILED = 53,
    SWITCH_SUCCEEDED = 2,
    ENHANCED_POWER_CONTROL = 4,
    EXT_POWER_REQUEST = 31,
    PACKETS_COMPLETED = 19,
    KEY_REQUEST = 23,
    KEY_NOTIFICATION = 24,
    SYNCHRONOUS_COMPLETE = 44,
};

const char address_fields[] = "A";
static const char notification_fields[] = "Ac161";
static const char synchronous_fields[] = "1HA111221";

void lmp_key_notification(LmpConnection *connection)
{
    lmp_emit_event(KEY_NOTIFICATION, notification_fields, connection->link->address,
                   connection->link_key, 0);
}

void lmp_key_request(RadioLink *link)
{
    lmp_emit_event(KEY_REQUEST, address_fields, link->address);
}

static void start_connection(LmpConnection *connection, enum LmpStep step)
{
    /* On open, publish both bytes in one little-endian halfword.
     * Later transitions can change the step without touching the stage. */
    const uint16_t phase = LMP_CONNECT | (step << 8);
    __builtin_memcpy(&connection->phase, &phase, sizeof phase);
}

static void open_connection(RadioLink *link, uint8_t role)
{
    for (LmpConnection *connection = connections; connection < connections + BR_EDR_LINKS;
         ++connection) {
        if (connection->handle)
            continue;
        memset(connection, 0, sizeof *connection);
        connection->handle = FIRST_HANDLE + (connection - connections);
        ListHead *queue = &connection->pending_acl;
        queue->previous = queue->next = queue;
        for (LmpConnection *peer = connections; peer < connections + BR_EDR_LINKS; ++peer) {
            if (peer->link && peer != connection) {
                radio_receive_limit(peer->link->index, 60);
                task_delay(2);
            }
        }
        connection->link = link;
        connection->role = role;
        link->discard_acl = 0;
        connection->policy = hci_info.default_policy;
        connection->state = 0;
        /* Limiting a peer yields to the scheduler. Select the current
         * page request and publish its handler before the stage and step. */
        if (!role) {
            if (page_request.name_request) {
                page_request.name_request = 0;
                connection->state = NAME_ONLY;
                connection->role_handler = lmp_query_name;
                start_connection(connection, SEND_FEATURES);
                lmp_query_name(connection, NULL, NULL);
            } else {
                connection->role_handler = lmp_master;
                uint32_t command = 0;
                start_connection(connection, SEND_FEATURES);
                lmp_master(connection, NULL, &command);
            }
            connection->timer = timer_add(connection, lmp_connection_timeout, 5000);
        } else {
            connection->role_handler = lmp_slave;
            start_connection(connection, WAIT_HOST_CONNECTION);
        }
        connection->state |= CONNECTING;
        lmp_scan_enable(hci_info.scan_enable);
        return;
    }
    cpu_assert_debug();
}

static void voice_open(LmpConnection *connection)
{
    EscoParameters *negotiated = &connection->esco->parameters;
    RadioLink *link = connection->link;
    link->esco_address = negotiated->lt_address;
    if (link->esco)
        return;
    /* The initial negotiation survives sniff exit. Re-read the ACL and
     * voice owners after each callback for setup and completion. */
    sniff_exit(connection);
    radio_voice_open(connection->link, negotiated, connection->esco->link_type);
    if (negotiated->air_mode <= 1)
        cpu_assert_debug();
    EscoConnection *esco = connection->esco;
    EscoParameters *parameters = &esco->parameters;
    uint8_t handle = esco->handle;
    if (esco->link_type) {
        lmp_emit_event(SYNCHRONOUS_COMPLETE, synchronous_fields, 0, handle,
                       connection->link->address, 2, parameters->interval, parameters->window,
                       parameters->tx_length, parameters->rx_length, parameters->air_mode);
    } else {
        lmp_connection_complete(connection->link, 0, handle, 0);
    }
}

static void power_request(LmpConnection *connection, uint8_t adjustment)
{
    if (adjustment == POWER_DECREASE) {
        if ((connection->features[7] & ENHANCED_POWER_CONTROL) &&
            (hci_info.features[0][7] & ENHANCED_POWER_CONTROL))
            lmp_request(connection, "P111", LMP_ESCAPE_EXTENDED, EXT_POWER_REQUEST, 0);
        else
            lmp_request(connection, "P11", LMP_DECREASE_POWER, 0);
    } else if (adjustment == POWER_INCREASE) {
        if ((connection->features[7] & ENHANCED_POWER_CONTROL) &&
            (hci_info.features[0][7] & ENHANCED_POWER_CONTROL))
            lmp_request(connection, "P111", LMP_ESCAPE_EXTENDED, EXT_POWER_REQUEST, 1);
        else
            lmp_request(connection, "P11", LMP_INCREASE_POWER, 0);
    }
}

static void role_complete(LmpConnection *connection)
{
    if (connection->stage < LMP_ENCRYPTED_SWITCH) {
        if (connection->role_switch->state == SWITCH_SUCCEEDED) {
            lmp_role_changed(connection->role, connection->link, 0);
            if (connection->role) {
                if (connection->state & REQUEST_KEY && connection->step == WAIT_SWITCH_COMPLETE &&
                    connection->encryption_flags & AUTHENTICATE_ON_CONNECT) {
                    lmp_key_request(connection->link);
                    connection->step = WAIT_LINK_KEY;
                }
            } else {
                lmp_response(connection, "11", LMP_ACCEPTED, LMP_HOST_CONNECTION_REQUEST >> 1);
                connection->step = WAIT_AUTHENTICATION;
            }
        } else {
            if (connection->role) {
                lmp_response(connection, "11", LMP_ACCEPTED, LMP_HOST_CONNECTION_REQUEST >> 1);
                connection->step = WAIT_AUTHENTICATION;
            } else if (++connection->role_switch->retries <= 2) {
                connection->switch_role = 0;
                lmp_role_request(connection);
                return;
            } else if (connection->state & REQUEST_KEY &&
                       connection->step == WAIT_SWITCH_COMPLETE &&
                       connection->encryption_flags & AUTHENTICATE_ON_CONNECT) {
                lmp_key_request(connection->link);
                connection->step = WAIT_LINK_KEY;
            }
            lmp_role_changed(connection->role, connection->link, ROLE_SWITCH_FAILED);
        }
    } else if (connection->stage == LMP_ENCRYPTED_SWITCH) {
        if (connection->role_switch->state == SWITCH_SUCCEEDED) {
            /* The resume operation can change the current role. Choose
             * the handler from the role that initiated that operation. */
            if (!connection->role) {
                if (connection->encryption_status & RESTART_AFTER_SWITCH) {
                    connection->encryption_status &= ~RESTART_AFTER_SWITCH;
                    lmp_start_encryption(connection);
                    connection->step = WAIT_START_ACCEPTED;
                } else {
                    connection->step = LMP_IDLE;
                    connection->stage = LMP_CONNECTED;
                }
                connection->role_handler = lmp_master;
            } else {
                if (connection->encryption_status & RESTART_AFTER_SWITCH) {
                    connection->encryption_status &= ~RESTART_AFTER_SWITCH;
                    lmp_resume_encryption(connection);
                    connection->step = WAIT_START_ENCRYPTION;
                } else {
                    connection->step = LMP_IDLE;
                    connection->stage = LMP_CONNECTED;
                }
                connection->role_handler = lmp_slave;
            }
            lmp_role_changed(connection->role, connection->link, 0);
        } else {
            lmp_role_changed(connection->role, connection->link, ROLE_SWITCH_FAILED);
            connection->error = CONNECTION_TIMEOUT;
            connection->state |= DETACH_SENT;
        }
    } else {
        if (connection->role_switch->state == SWITCH_SUCCEEDED) {
            lmp_role_changed(connection->role, connection->link, 0);
        } else {
            lmp_role_changed(connection->role, connection->link, ROLE_SWITCH_FAILED);
            connection->error = CONNECTION_TIMEOUT;
            connection->state |= DETACH_SENT;
        }
        /* The event can change the role while a live link is switching. */
        if (!connection->role) {
            connection->role_handler = lmp_master;
            lmp_role_close(connection);
            return;
        }
        connection->role_handler = lmp_slave;
    }
    lmp_role_close(connection);
}

void lmp_event(const uint32_t *arguments)
{
    LinkEvent event = arguments[1];
    if (event == LINK_OPEN) {
        RadioLink *link = (RadioLink *)arguments[0];
        open_connection(link, arguments[2]);
        return;
    }
    if (event == LINK_HCI_EVENT) {
        transport_send(HCI_EVENT, (const uint8_t *)arguments[2], (uint8_t)arguments[3]);
        return;
    }
    LmpConnection *connection = lmp_find((RadioLink *)arguments[0]);
    if (!connection)
        return;
    switch (event) {
        case LINK_TIMEOUT:
            connection->error = CONNECTION_TIMEOUT;
            connection->state |= DETACH_SENT;
            break;
        case LINK_ROLE_CHANGE:
            role_complete(connection);
            break;
        case LINK_PACKET_RECEIVED:
            lmp_receive(connection);
            break;
        case LINK_LIMIT_SLOTS:
            lmp_limit_slots(connection, arguments[2]);
            break;
        case LINK_LIMIT_PEERS:
            lmp_limit_peers(connection, arguments[2]);
            break;
        case LINK_VOICE_OPEN:
            voice_open(connection);
            break;
        case LINK_PACKET_SENT:
            lmp_emit_event(PACKETS_COMPLETED, "1H2", 1, connection->handle, 1);
            break;
        case LINK_POWER_REQUEST:
            power_request(connection, arguments[2]);
            break;
        case LINK_DETACH:
            connection->error = arguments[2];
            connection->state |= DETACH_SENT;
            lmp_request(connection, "11", LMP_DETACH, connection->error);
            break;
        default:
            break;
    }
    lmp_release_connections();
}

enum { MAX_ACL_SLOTS = 5 };

static const char slots_fields[] = "M11";

void lmp_limit_peers(LmpConnection *connection, uint8_t slots)
{
    for (LmpConnection *peer = connections; peer < connections + BR_EDR_LINKS; ++peer) {
        if (peer == connection || !peer->handle)
            continue;
        peer->link->max_slots = slots;
        lmp_request(peer, "11", LMP_MAX_SLOTS, slots);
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
