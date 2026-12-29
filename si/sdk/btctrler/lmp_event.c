#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/acl_receive.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/discovery.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_master.h"
#include "sdk/btctrler/lmp_name.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/lmp_slave.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/sniff_cycle.h"
#include "sdk/btctrler/transport.h"
#include "sdk/btctrler/voice_port.h"
#include "kernel/fault.h"
#include "kernel/task.h"
#include "kernel/task_timer.h"
#include <string.h>

enum {
    FIRST_HANDLE = 0x30,
    CONNECTION_TIMEOUT_MS = 5000,
    ROLE_SWITCH_RETRIES = 2,
    /* The part of the receive pool that a link may use while another opens. */
    PEER_RECEIVE_PERCENT = 60,
};

const char address_fields[] = "A";
static const char notification_fields[] = "Ac161";
static const char synchronous_fields[] = "1HA111221";

void lmp_key_notification(LmpConnection *connection)
{
    lmp_emit_event(HCI_EVENT_LINK_KEY_NOTIFICATION, notification_fields, connection->link->address,
                   connection->link_key, 0);
}

void lmp_key_request(RadioLink *link)
{
    lmp_emit_event(HCI_EVENT_LINK_KEY_REQUEST, address_fields, link->address);
}

static void start_connection(LmpConnection *connection, enum LmpStep step)
{
    /* On open, publish both bytes in one little-endian halfword.
     * Later transitions can change the step without touching the stage. */
    const uint16_t phase = LMP_CONNECT | (step << 8);
    __builtin_memcpy(&connection->phase, &phase, sizeof phase);
}

static LmpConnection *free_connection(void)
{
    for (LmpConnection *connection = connections; connection < connections + BR_EDR_LINKS;
         ++connection) {
        if (!connection->handle)
            return connection;
    }
    return NULL;
}

static void limit_peer_receive(const LmpConnection *connection)
{
    for (LmpConnection *peer = connections; peer < connections + BR_EDR_LINKS; ++peer) {
        if (peer->link && peer != connection) {
            radio_receive_limit(peer->link->index, PEER_RECEIVE_PERCENT);
            task_delay(2);
        }
    }
}

static void start_master(LmpConnection *connection)
{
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
    connection->timer = timer_add(connection, lmp_connection_timeout, CONNECTION_TIMEOUT_MS);
}

static void open_connection(RadioLink *link, uint8_t role)
{
    LmpConnection *connection = free_connection();
    if (!connection) {
        cpu_assert_debug();
        return;
    }
    memset(connection, 0, sizeof *connection);
    connection->handle = FIRST_HANDLE + (connection - connections);
    ListHead *queue = &connection->pending_acl;
    queue->previous = queue->next = queue;
    limit_peer_receive(connection);
    connection->link = link;
    connection->role = role;
    link->discard_acl = 0;
    connection->policy = hci_info.default_policy;
    connection->state = 0;
    /* Limiting a peer yields to the scheduler. Select the current
     * page request and publish its handler before the stage and step. */
    if (!role) {
        start_master(connection);
    } else {
        connection->role_handler = lmp_slave;
        start_connection(connection, WAIT_HOST_CONNECTION);
    }
    connection->state |= CONNECTING;
    lmp_scan_enable(hci_info.scan_enable);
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
    if (negotiated->air_mode <= AIR_MODE_A_LAW)
        cpu_assert_debug();
    EscoConnection *esco = connection->esco;
    EscoParameters *parameters = &esco->parameters;
    uint8_t handle = esco->handle;
    if (esco->link_type) {
        lmp_emit_event(HCI_EVENT_SYNCHRONOUS_COMPLETE, synchronous_fields, 0, handle,
                       connection->link->address, LINK_TYPE_ESCO, parameters->interval,
                       parameters->window, parameters->tx_length, parameters->rx_length,
                       parameters->air_mode);
    } else {
        lmp_connection_complete(connection->link, 0, handle, LINK_TYPE_SCO);
    }
}

static void power_request(LmpConnection *connection, uint8_t adjustment)
{
    enum { ONE_STEP_DOWN = 0, ONE_STEP_UP = 1 };
    if (adjustment != POWER_DECREASE && adjustment != POWER_INCREASE)
        return;
    bool increase = adjustment == POWER_INCREASE;
    if ((connection->features[7] & FEATURE_ENHANCED_POWER_CONTROL) &&
        (hci_info.features[0][7] & FEATURE_ENHANCED_POWER_CONTROL))
        lmp_request(connection, "P111", LMP_ESCAPE_EXTENDED, LMP_EXT_POWER_REQUEST,
                    increase ? ONE_STEP_UP : ONE_STEP_DOWN);
    else
        lmp_request(connection, "P11", increase ? LMP_INCREASE_POWER : LMP_DECREASE_POWER, 0);
}

/* Accepts the connection request that waited for the switch. */
static void accept_connection(LmpConnection *connection)
{
    lmp_accept(connection, LMP_HOST_CONNECTION_REQUEST);
    connection->step = WAIT_AUTHENTICATION;
}

/* Goes on with the authentication that waited for the switch. */
static void request_key(LmpConnection *connection)
{
    if (connection->state & CONNECTION_ACCEPTED && connection->step == WAIT_SWITCH_COMPLETE &&
        connection->encryption_status & AUTHENTICATE_ON_CONNECT) {
        lmp_key_request(connection->link);
        connection->step = WAIT_LINK_KEY;
    }
}

/* Returns false if the switch is tried again. */
static bool setup_role_complete(LmpConnection *connection)
{
    if (connection->role_switch->state == SWITCH_SUCCEEDED) {
        lmp_role_changed(connection->role, connection->link, 0);
        if (connection->role)
            request_key(connection);
        else
            accept_connection(connection);
        return true;
    }
    if (connection->role) {
        accept_connection(connection);
    } else if (++connection->role_switch->retries <= ROLE_SWITCH_RETRIES) {
        connection->switch_role = 0;
        lmp_role_request(connection);
        return false;
    } else {
        request_key(connection);
    }
    lmp_role_changed(connection->role, connection->link, HCI_ROLE_SWITCH_FAILED);
    return true;
}

/* A link does not survive a failed switch. */
static void live_role_failed(LmpConnection *connection)
{
    lmp_role_changed(connection->role, connection->link, HCI_ROLE_SWITCH_FAILED);
    connection->error = HCI_CONNECTION_TIMEOUT;
    connection->state |= DETACH_SENT;
}

static void encrypted_role_complete(LmpConnection *connection)
{
    if (connection->role_switch->state != SWITCH_SUCCEEDED) {
        live_role_failed(connection);
        return;
    }
    /* The resume operation can change the current role. Choose
     * the handler from the role that initiated that operation. */
    uint8_t role = connection->role;
    if (connection->encryption_status & RESTART_AFTER_SWITCH) {
        connection->encryption_status &= ~RESTART_AFTER_SWITCH;
        if (role) {
            lmp_resume_encryption(connection);
            connection->step = WAIT_START_ENCRYPTION;
        } else {
            lmp_start_encryption(connection);
            connection->step = WAIT_START_ACCEPTED;
        }
    } else {
        connection->step = LMP_IDLE;
        connection->stage = LMP_CONNECTED;
    }
    connection->role_handler = role ? lmp_slave : lmp_master;
    lmp_role_changed(connection->role, connection->link, 0);
}

static void role_complete(LmpConnection *connection)
{
    if (connection->stage < LMP_ENCRYPTED_SWITCH) {
        if (!setup_role_complete(connection))
            return;
    } else if (connection->stage == LMP_ENCRYPTED_SWITCH) {
        encrypted_role_complete(connection);
    } else {
        if (connection->role_switch->state == SWITCH_SUCCEEDED)
            lmp_role_changed(connection->role, connection->link, 0);
        else
            live_role_failed(connection);
        /* The event can change the role while a live link is switching. */
        connection->role_handler = connection->role ? lmp_slave : lmp_master;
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
            connection->error = HCI_CONNECTION_TIMEOUT;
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
            lmp_emit_event(HCI_EVENT_COMPLETED_PACKETS, "1H2", 1, connection->handle, 1);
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
