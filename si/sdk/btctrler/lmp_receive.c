#include "sdk/btctrler/lmp_receive.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_authentication.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_extended.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_information.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_pair.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/lmp_switch.h"
#include "sdk/btctrler/lmp_vendor.h"
#include "sdk/btctrler/lmp_voice.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_test.h"
#include "sdk/btctrler/radio_tx.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff.h"
#include "sdk/btctrler/sniff_offset.h"
#include "sdk/btctrler/sniff_schedule.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include "kernel/task.h"
#include <string.h>

/* A switch starts this many slots after the answer, when the timer has begun to run. */
enum { SWITCH_SETUP_SLOTS = 4 };

static const char connection_request_fields[] = "A31";

void lmp_power_increase(LmpConnection *connection)
{
    uint8_t status = radio_set_power(connection->link, true, 1);
    RadioLink *link = connection->link;
    /* Test mode reports the limit without touching the transmit queues. */
    if (link->test) {
        if (status == POWER_AT_MAXIMUM)
            lmp_response(connection, opcode_only, LMP_MAX_POWER);
    } else if (status == POWER_AT_MAXIMUM && radio_tx_empty(link)) {
        lmp_response(connection, opcode_only, LMP_MAX_POWER);
    }
}

void lmp_report_key_sizes(LmpConnection *connection)
{
    enum { ALL_KEY_SIZES = 0xffff };
    if (connection->role)
        lmp_response(connection, "12", LMP_KEY_SIZE_MASK_RESPONSE, ALL_KEY_SIZES);
    else
        lmp_reject(connection, LMP_KEY_SIZE_MASK_REQUEST, HCI_UNSUPPORTED_REMOTE_FEATURE);
}

static void switch_request(LmpConnection *connection, const uint8_t *payload)
{
    if (!(connection->policy & POLICY_ROLE_SWITCH)) {
        lmp_reject(connection, LMP_SWITCH_REQUEST, HCI_LMP_PDU_NOT_ALLOWED);
        return;
    }
    radio_link_clock(connection->link);
    if (!(hci_info.features[0][0] & FEATURE_ROLE_SWITCH)) {
        lmp_reject(connection, LMP_SWITCH_REQUEST, HCI_ROLE_CHANGE_NOT_ALLOWED);
        lmp_role_changed(connection->role, connection->link, HCI_ROLE_CHANGE_NOT_ALLOWED);
        return;
    }
    lmp_role_open(connection);
    /* Reserve the slot now. The active switch record may change before
     * the reply is sent and the timer is actually armed. */
    if (connection->role_switch->timer == UINT8_MAX) {
        uint8_t timer = slot_timer_allocate();
        connection->role_switch->timer = timer;
    }
    connection->role_switch->instant = bt_load32(payload);
    if (connection->role)
        lmp_response(connection, "12A", LMP_SLOT_OFFSET, radio_slot_offset(connection->link),
                     hci_info.address);
    lmp_accept(connection, LMP_SWITCH_REQUEST);
    slot_timer_set(connection->role_switch->timer, lmp_switch_schedule, connection,
                   SWITCH_SETUP_SLOTS);
    if (connection->stage)
        connection->stage = LMP_ENCRYPTED_SWITCH;
}

static void switch_rejected(LmpConnection *connection)
{
    if (!connection->role_switch)
        return;
    slot_timer_release(connection->role_switch->timer);
    /* Both the timer release and the role notification can hand the
     * connection to a new switch request. */
    RoleSwitch *change = connection->role_switch;
    change->timer = UINT8_MAX;
    change->changed = 1;
    change->state = SWITCH_FAILED;
    if (radio_multiple_links()) {
        connection->transaction = 0;
        lmp_detach(connection, HCI_REMOTE_USER_TERMINATED);
        return;
    }
    if (!(connection->state & CONNECTED)) {
        connection->transaction = 0;
        lmp_accept(connection, LMP_HOST_CONNECTION_REQUEST);
        lmp_setup_complete(connection);
    }
    lmp_role_changed(connection->role, connection->link, HCI_ROLE_CHANGE_NOT_ALLOWED);
    connection->role_switch->state = SWITCH_REPORTED;
}

static void accepted(LmpConnection *connection, unsigned opcode)
{
    switch (opcode) {
        case LMP_SNIFF_REQUEST:
            sniff_accepted(connection);
            break;
        case LMP_UNSNIFF_REQUEST:
            sniff_stopped(connection);
            break;
        case LMP_MAX_SLOTS_REQUEST:
            lmp_emit_event(HCI_EVENT_MAX_SLOTS, "21", connection->handle,
                           connection->link->max_slots);
            break;
        case LMP_HOST_CONNECTION_REQUEST:
            if (connection->state & DETACH_SENT) {
                connection->error = HCI_LOCAL_HOST_TERMINATED;
                lmp_request(connection, "11", LMP_DETACH, HCI_LOCAL_HOST_TERMINATED);
            } else {
                lmp_emit_event(HCI_EVENT_HOST_CONNECTION, opcode_only, 0);
                connection->state =
                    (connection->state & ~(uint32_t)(CONNECTING | CONNECTED)) | CONNECTED;
            }
            break;
        case LMP_START_ENCRYPTION:
            lmp_start_accepted(connection);
            break;
        case LMP_STOP_ENCRYPTION:
            lmp_stop_accepted(connection);
            break;
        case LMP_SWITCH_REQUEST:
            if (connection->role_switch)
                slot_timer_set(lmp_role_timer(connection), lmp_switch_schedule, connection,
                               SWITCH_SETUP_SLOTS);
            break;
        default:
            break;
    }
}

static void rejected(LmpConnection *connection, const uint8_t *reply)
{
    switch (reply[0] << 1) {
        case LMP_SNIFF_REQUEST:
            sniff_refused(connection);
            break;
        case LMP_UNSNIFF_REQUEST:
            unsniff_refused(connection);
            break;
        case LMP_HOST_CONNECTION_REQUEST:
            lmp_detach(connection, reply[1]);
            break;
        case LMP_AU_RAND:
            lmp_challenge_rejected(connection, reply[1]);
            break;
        case LMP_IN_RAND:
            lmp_random_rejected(connection);
            break;
        case LMP_DHKEY_CHECK:
            lmp_detach(connection, HCI_ACCEPT_TIMEOUT);
            break;
        case LMP_SWITCH_REQUEST:
            switch_rejected(connection);
            break;
        default:
            break;
    }
}

/* The parameters are whitened with 0x55, Core Specification, volume 2, part C, 4.7.3. */
static void test_control(LmpConnection *connection, const uint8_t *payload)
{
    enum { WHITENING = 0x55, WHITENING_16 = 0x5555 };
    interrupt_lock();
    TestMode *test = connection->link->test;
    if (!test) {
        test = lmp_malloc(sizeof *test);
        connection->link->test = test;
        if (!test)
            cpu_assert_debug();
    }
    memset(test, 0, sizeof *test);
    test = connection->link->test;
    test->scenario = payload[0] ^ WHITENING;
    test->hopping = payload[1] ^ WHITENING;
    test->tx_frequency = payload[2] ^ WHITENING;
    test->rx_frequency = payload[3] ^ WHITENING;
    test->power_mode = payload[4] ^ WHITENING;
    test->poll_period = payload[5] ^ WHITENING;
    test->packet_type = payload[6] ^ WHITENING;
    test->data_length = bt_load16(payload + 7) ^ WHITENING_16;
    test->started = 0;
    lmp_response(connection, "D11", LMP_ACCEPTED, LMP_TEST_CONTROL >> 1);
    interrupt_unlock();
}

static void detached(LmpConnection *connection, uint8_t *payload)
{
    /* The host sees a timeout of the peer as a normal end of the link, and an
     * LMP timeout as the loss of the connection. */
    if (payload[0] == HCI_CONNECTION_TIMEOUT)
        payload[0] = HCI_REMOTE_USER_TERMINATED;
    else if (payload[0] == HCI_LMP_RESPONSE_TIMEOUT)
        payload[0] = HCI_CONNECTION_TIMEOUT;
    connection->error = payload[0];
    connection->state |= DETACH_SENT;
    task_delay(LMP_DETACH_TICKS);
}

/* An eSCO link keeps ACL packets as short as they are. */
static void slots_announced(LmpConnection *connection, uint8_t slots)
{
    RadioLink *link = connection->link;
    uint8_t current = link->max_slots;
    if (current == slots)
        return;
    if (current < slots && lmp_active_esco())
        lmp_request(connection, "11", LMP_MAX_SLOTS, current);
    else
        link->max_slots = slots;
}

static void slots_requested(LmpConnection *connection, uint8_t slots)
{
    RadioLink *link = connection->link;
    if (link->max_slots < slots && lmp_active_esco()) {
        lmp_reject(connection, LMP_MAX_SLOTS_REQUEST, HCI_INVALID_LMP_PARAMETERS);
    } else {
        link->max_slots = slots;
        lmp_accept(connection, LMP_MAX_SLOTS_REQUEST);
    }
}

static void setup_completed(LmpConnection *connection)
{
    lmp_setup_complete(connection);
    /* Snapshot the peer and its handle before the event can yield. */
    uint16_t handle = connection->handle;
    lmp_connection_complete(connection->link, 0, handle, LINK_TYPE_ACL);
    if (connection->role == 1 || connection->state & ROLE_SWITCH_DONE) {
        connection->state =
            (connection->state & ~(uint32_t)(CONNECTING | CONNECTED)) | SETUP_RECEIVED | CONNECTED;
        /* Connection completion yields before publishing the page scan mode. */
        RadioLink *link = connection->link;
        lmp_emit_event(HCI_EVENT_PAGE_SCAN_REPETITION, "A1", link->address, link->page_scan);
    }
}

/* Authentication, encryption and pairing. Returns false for any other opcode. */
static bool security_command(LmpConnection *connection, uint8_t opcode, uint8_t *payload)
{
    switch (opcode) {
        case LMP_IN_RAND:
            lmp_initial_random(connection, payload);
            return true;
        case LMP_COMB_KEY:
            lmp_cipher_open(connection);
            return true;
        case LMP_AU_RAND:
            lmp_receive_challenge(connection, payload);
            return true;
        case LMP_SRES:
            lmp_receive_response(connection, payload);
            return true;
        case LMP_TEMP_KEY:
            lmp_emit_event(HCI_EVENT_LINK_KEY_TYPE, "121", 0, connection->handle, 1);
            return true;
        case LMP_ENCRYPTION_MODE_REQUEST:
            lmp_receive_mode(connection);
            return true;
        case LMP_KEY_SIZE_REQUEST:
            lmp_receive_size(connection, payload[0]);
            return true;
        case LMP_START_ENCRYPTION:
            lmp_receive_start(connection, payload);
            return true;
        case LMP_STOP_ENCRYPTION:
            lmp_receive_stop(connection);
            return true;
        case LMP_KEY_SIZE_MASK_REQUEST:
            lmp_report_key_sizes(connection);
            return true;
        case LMP_ENCAPSULATED_PAYLOAD:
            lmp_receive_public_key(connection, payload);
            return true;
        case LMP_SIMPLE_PAIRING_CONFIRM:
            memcpy(connection->pairing->remote_commitment, payload,
                   sizeof connection->pairing->remote_commitment);
            connection->pairing->state |= PAIRING_COMMITTED;
            return true;
        case LMP_SIMPLE_PAIRING_NUMBER:
            memcpy(connection->pairing->remote_random, payload,
                   sizeof connection->pairing->remote_random);
            return true;
        case LMP_ENCAPSULATED_HEADER:
        case LMP_DHKEY_CHECK:
            /* The role machines answer them. */
            return true;
        default:
            return false;
    }
}

static void link_command(LmpConnection *connection, uint8_t opcode, uint8_t *payload)
{
    switch (opcode) {
        case LMP_DETACH:
            detached(connection, payload);
            break;
        case LMP_SWITCH_REQUEST:
            switch_request(connection, payload);
            break;
        case LMP_SNIFF_REQUEST:
            if (sniff_allowed(connection))
                sniff_peer_request(connection, payload);
            else
                lmp_reject(connection, LMP_SNIFF_REQUEST, HCI_LMP_PDU_NOT_ALLOWED);
            break;
        case LMP_UNSNIFF_REQUEST:
            sniff_peer_exit(connection);
            break;
        case LMP_INCREASE_POWER:
            lmp_power_increase(connection);
            break;
        case LMP_DECREASE_POWER: {
            uint8_t status = radio_set_power(connection->link, true, -1);
            if (status == POWER_AT_MINIMUM)
                lmp_response(connection, opcode_only, LMP_MIN_POWER);
            break;
        }
        case LMP_MAX_POWER:
            connection->link->power_control.flags |= LINK_POWER_MAXIMUM;
            break;
        case LMP_MIN_POWER:
            connection->link->power_control.flags |= LINK_POWER_MINIMUM;
            break;
        case LMP_QUALITY_OF_SERVICE_REQUEST:
            lmp_accept(connection, LMP_QUALITY_OF_SERVICE_REQUEST);
            break;
        case LMP_SCO_LINK_REQUEST:
            lmp_receive_sco(connection, payload);
            break;
        case LMP_MAX_SLOTS:
            slots_announced(connection, payload[0]);
            break;
        case LMP_MAX_SLOTS_REQUEST:
            slots_requested(connection, payload[0]);
            break;
        case LMP_SETUP_COMPLETE:
            setup_completed(connection);
            break;
        case LMP_HOST_CONNECTION_REQUEST:
            connection->state |= CONNECTING;
            lmp_emit_event(HCI_EVENT_HOST_CONNECTION, opcode_only, 0);
            if (connection->role != 1)
                cpu_assert_debug();
            break;
        case LMP_SLOT_OFFSET:
            lmp_role_open(connection);
            if (connection->role_switch)
                connection->role_switch->offset = bt_load16(payload);
            break;
        case LMP_SUPERVISION_TIMEOUT:
            lmp_emit_event(HCI_EVENT_SUPERVISION_TIMEOUT, "22", connection->handle,
                           bt_load16(payload));
            break;
        case LMP_TEST_ACTIVATE:
            lmp_reject(connection, LMP_TEST_ACTIVATE, HCI_INVALID_LMP_PARAMETERS);
            lmp_detach(connection, HCI_REMOTE_USER_TERMINATED);
            break;
        case LMP_TEST_CONTROL:
            test_control(connection, payload);
            break;
        case LMP_AUTO_RATE:
        case LMP_PREFERRED_RATE:
        case LMP_REMOVE_SCO_LINK_REQUEST:
        case LMP_TIMING_RESPONSE:
        case LMP_SET_AFH:
            break;
        default:
            lmp_reject(connection, opcode, HCI_UNSUPPORTED_REMOTE_FEATURE);
            break;
    }
}

static void standard_command(LmpConnection *connection, uint8_t opcode, uint8_t *payload,
                             uint8_t *extended)
{
    if (opcode == LMP_ACCEPTED) {
        *extended = payload[0] << 1;
        accepted(connection, payload[0] << 1);
    } else if (opcode == LMP_REJECTED) {
        *extended = payload[0] << 1;
        rejected(connection, payload);
    } else if (!lmp_information_command(connection, opcode, payload) &&
               !security_command(connection, opcode, payload)) {
        link_command(connection, opcode, payload);
    }
}

void lmp_decode(LmpConnection *connection, ReceivePacket *packet, uint8_t *opcode,
                uint8_t *extended, uint8_t *reason)
{
    uint8_t *data = packet->data;
    *opcode = data[0] & ~1u;
    connection->transaction = data[0] & 1;
    switch (*opcode) {
        case LMP_ESCAPE_1:
        case LMP_ESCAPE_2:
            break;
        case LMP_ESCAPE_VENDOR:
            *extended = data[1];
            lmp_vendor_command(connection, *extended, data + 2, reason);
            break;
        case LMP_ESCAPE_EXTENDED:
            *extended = data[1];
            lmp_extended_command(connection, *extended, data + 2, reason);
            break;
        case 0:
            if (!*extended)
                lmp_special_request(connection, data);
            break;
        default:
            standard_command(connection, *opcode, data + 1, extended);
            break;
    }
}

void lmp_connection_request(RadioLink *link, uint8_t link_type)
{
    lmp_emit_event(HCI_EVENT_CONNECTION_REQUEST, connection_request_fields, link->address,
                   link->device_class, link_type);
}
