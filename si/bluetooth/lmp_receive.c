#include "bluetooth/lmp_receive.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_role.h"
#include "bluetooth/lmp_switch.h"
#include "bluetooth/lmp_voice.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/radio_tx.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff.h"
#include "bluetooth/sniff_schedule.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"
#include "system/fault.h"
#include "system/task.h"
#include <string.h>

enum {
    ACCEPTED_EXT = 1,
    REJECTED_EXT = 2,
    UPDATE_ACKNOWLEDGED = 1 << 1,
    PACKET_TYPE_TABLE = 11,
    ESCO_LINK_REQUEST = 12,
    INVALID_PARAMETERS = 30,
    ROLE_CHANGE_NOT_ALLOWED = 33,
    TRANSACTION_COLLISION = 36,
    FEATURE_NOT_SUPPORTED = 26,
    CONNECTION_REQUEST = 4,
    CONNECTING = 1,
    CONNECTED = 2,
    SWITCH_DONE = 1 << 13,
    NAME_LENGTH = 248,
    NAME_FRAGMENT = 14,
};

static const char connection_request_fields[] = "A31";
const char remote_page_fields[] = "AC008";
const char name_complete_fields[] = "1AC064";
const char name_fragment_fields[] = "111C014";
const char autotest_fields[] = "1111C0101";
static const char autotest_name[10] = "autotest";
const char calibration_fields[] = "1111111111";

/* The RF offset transaction and the controller update acknowledgement
 * have separate owners. BR23 publishes update flags as a volatile word. */
uint8_t lmp_calibrating;
volatile uint32_t lmp_update_flags;

void lmp_power_increase(LmpConnection *connection)
{
    enum { MAXIMUM = 2 };
    uint8_t status = radio_set_power(connection->link, true, 1);
    RadioLink *link = connection->link;
    /* Test mode reports the limit without touching the transmit queues. */
    if (link->test) {
        if (status == MAXIMUM)
            lmp_response(connection, opcode_only, LMP_MAX_POWER);
    } else if (status == MAXIMUM && radio_tx_empty(link)) {
        lmp_response(connection, opcode_only, LMP_MAX_POWER);
    }
}

void lmp_report_key_sizes(LmpConnection *connection)
{
    if (connection->role)
        lmp_response(connection, literals.byte_word_fields, 118, 0xffff);
    else
        lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED, 58,
                     FEATURE_NOT_SUPPORTED);
}

static void name_response(LmpConnection *connection, const uint8_t *payload)
{
    if (!connection->remote_name) {
        connection->remote_name = lmp_malloc(NAME_LENGTH);
        if (!connection->remote_name)
            cpu_assert_debug();
        memset(connection->remote_name, 0, NAME_LENGTH);
    }
    memcpy(connection->remote_name + payload[0], payload + 2, NAME_FRAGMENT);
    /* Check the fragment header again once its name bytes are in place. */
    unsigned next = payload[0] + NAME_FRAGMENT;
    if (payload[1] > next) {
        lmp_response(connection, catalog.literals.opcode_reason, 2, next);
    } else {
        lmp_emit_event(7, catalog.name_complete_fields, 0, connection->link->address,
                       connection->remote_name);
        lmp_free(connection->remote_name);
        connection->remote_name = NULL;
    }
}

static void switch_request(LmpConnection *connection, const uint8_t *payload)
{
    if (!(connection->policy & 1)) {
        lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, 19,
                     TRANSACTION_COLLISION);
        return;
    }
    radio_link_clock(connection->link);
    if (!(hci_info.features[0][0] & 32)) {
        lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, 19,
                     ROLE_CHANGE_NOT_ALLOWED);
        lmp_role_changed(connection->role, connection->link, ROLE_CHANGE_NOT_ALLOWED);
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
        lmp_response(connection, catalog.literals.offset_fields, 104,
                     radio_slot_offset(connection->link), hci_info.address);
    lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, 19);
    slot_timer_set(connection->role_switch->timer, lmp_switch_schedule, connection, 4);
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
    change->state = 3;
    if (radio_multiple_links()) {
        connection->transaction = 0;
        lmp_detach(connection, 19);
        return;
    }
    if (!(connection->state & CONNECTED)) {
        connection->transaction = 0;
        lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, 51);
        lmp_setup_complete(connection);
    }
    lmp_role_changed(connection->role, connection->link, ROLE_CHANGE_NOT_ALLOWED);
    connection->role_switch->state = 4;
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
            lmp_emit_event(27, catalog.literals.handle_slots_fields, connection->handle,
                           connection->link->max_slots);
            break;
        case LMP_HOST_CONNECTION_REQUEST:
            if (connection->state & DETACH_SENT) {
                connection->error = 22;
                lmp_request(connection, catalog.literals.opcode_reason, 14, 22);
            } else {
                lmp_emit_event(249, catalog.opcode_only, 0);
                connection->state = (connection->state & ~3u) | CONNECTED;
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
                slot_timer_set(lmp_role_timer(connection), lmp_switch_schedule, connection, 4);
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
            lmp_detach(connection, 16);
            break;
        case LMP_SWITCH_REQUEST:
            switch_rejected(connection);
            break;
    }
}

static void vendor(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                   uint8_t *reason)
{
    switch (opcode) {
        case ACCEPTED_EXT:
            *reason = payload[1];
            if (payload[1] == 102)
                lmp_update_flags |= UPDATE_ACKNOWLEDGED;
            return;
        case REJECTED_EXT:
            *reason = payload[1];
            return;
        case 3:
            if (!payload[0] && connection->capability) {
                connection->capability = 0;
                lmp_emit_event(251, catalog.word_field, radio_read_trim());
            }
            /* Recheck status after the trim notification. A successful
             * save leaves calibration active until a nonzero status. */
            if (payload[0])
                lmp_calibrating = 0;
            else if (lmp_calibrating)
                radio_save_offset();
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_VENDOR,
                         ACCEPTED_EXT, 126, 3);
            return;
        case 99: {
            if (radio_calibrated()) {
                lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_VENDOR,
                             REJECTED_EXT, 126, 99, 43);
                return;
            }
            /* The vendor command assembles its signed correction separately
             * from the unsigned LMP instant. Read it before publishing the flag. */
            int32_t delta =
                (uint32_t)payload[3] << 24 | payload[2] << 16 | payload[1] << 8 | payload[0];
            lmp_calibrating = 1;
            radio_adjust_offset(delta);
            radio_frame_calibrate(connection->link->frame);
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_VENDOR,
                         ACCEPTED_EXT, 126, 99);
            return;
        }
        case 100:
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_VENDOR,
                         ACCEPTED_EXT, 126, 100);
            connection->link->test_connection = 1;
            lmp_emit_event(254, catalog.literals.opcode_reason, payload[0], 1);
            return;
        case 101:
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_VENDOR,
                         ACCEPTED_EXT, 126, 101);
            lmp_emit_event(252, catalog.literals.opcode_reason, payload[0], 1);
            return;
        case 104:
            lmp_emit_event(253, catalog.literals.opcode_reason, payload[0], 1);
            controller_post(0x400009, 0);
            return;
        case 105: {
            unsigned calibrated = radio_calibrated() == 0 ? 0 : 255;
            lmp_response(connection, catalog.autotest_fields, LMP_ESCAPE_VENDOR, 107, calibrated,
                         calibrated, autotest_name, 6);
            return;
        }
        case 120:
            connection->capability = 1;
            lmp_response(connection, catalog.literals.remove_esco_fields, LMP_ESCAPE_VENDOR,
                         ACCEPTED_EXT, 126, 120);
            return;
        default:
            return;
    }
}

enum {
    SCO = 0,
    ESCO = 2,
    NEGOTIATING = 1,
    FAILED = 4,
    INVALID_VOICE_PARAMETERS = 32,
};

const uint16_t sco_lengths[] = {10, 20, 30};

static void receive_sco(LmpConnection *connection, const uint8_t *payload)
{
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoConnection *voice = connection->esco;
    if (!voice) {
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = SCO;
        voice->state = NEGOTIATING;
    }
    EscoParameters *parameters = &voice->parameters;
    parameters->handle = payload[0];
    parameters->timing = payload[1];
    parameters->offset = payload[2];
    parameters->interval = payload[3];
    parameters->tx_type = payload[4];
    parameters->rx_type = payload[4];
    parameters->air_mode = payload[5];
    parameters->tx_length = catalog.sco_lengths[payload[4]];
    parameters->rx_length = catalog.sco_lengths[payload[4]];
}

static void receive_esco(LmpConnection *connection, const uint8_t *payload)
{
    EscoConnection *voice = connection->esco;
    if (!voice) {
        controller_voice_request();
        voice = lmp_esco_open(connection);
        connection->esco = voice;
        voice->link_type = ESCO;
        voice->state = NEGOTIATING;
    }
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
    EscoParameters *parameters = &voice->parameters;
    parameters->handle = payload[0];
    parameters->lt_address = payload[1];
    parameters->timing = payload[2];
    parameters->offset = payload[3];
    uint8_t interval = payload[4];
    parameters->interval = interval;
    parameters->window = payload[5];
    parameters->tx_type = payload[6];
    uint8_t type = payload[7];
    parameters->rx_type = type;
    parameters->tx_length = payload[8] | payload[9] << 8;
    parameters->rx_length = payload[10] | payload[11] << 8;
    parameters->air_mode = payload[12];
    parameters->negotiation = payload[13];

    uint8_t features = hci_info.features[0][5];
    bool unsupported_ev5 = (type == ESCO_2_EV5 && !(features & ESCO_2_MBPS)) ||
                           (type == ESCO_3_EV5 && !(features & ESCO_3_MBPS));
    if ((type == ESCO_2_EV3 && !(features & ESCO_2_MBPS)) || unsupported_ev5 ||
        (type == ESCO_3_EV3 && !(features & ESCO_3_MBPS))) {
        lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                     REJECTED_EXT, 127, ESCO_LINK_REQUEST, FEATURE_NOT_SUPPORTED);
    } else {
        if (type != ESCO_EV3 || interval == 6)
            return;
        lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                     REJECTED_EXT, 127, ESCO_LINK_REQUEST, INVALID_VOICE_PARAMETERS);
    }
    connection->esco->state = FAILED;
}

static void extended_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                             uint8_t *reason)
{
    switch (opcode) {
        case ACCEPTED_EXT:
            *reason = payload[1];
            if (payload[1] == PACKET_TYPE_TABLE) {
                radio_frame_edr(connection->link->frame, true);
                radio_acl_enable(connection->link);
            }
            break;
        case REJECTED_EXT:
            *reason = payload[1];
            if (payload[1] == ESCO_LINK_REQUEST)
                lmp_esco_close(connection, payload[2]);
            else if (payload[1] == PACKET_TYPE_TABLE)
                radio_acl_enable(connection->link);
            else if (payload[1] == 25 && payload[2])
                lmp_authentication_complete(connection->handle, payload[2]);
            break;
        case 3: {
            unsigned page = payload[0];
            uint8_t *features =
                page ? connection->extended_features + (page - 1) * 8 : connection->features;
            memcpy(features, payload + 2, 8);
            /* Choose the local reply page after the remote features have
             * been published, using the packet as it stands now. */
            page = payload[0];
            lmp_response(connection, catalog.extended_fields, LMP_ESCAPE_EXTENDED, 4, page,
                         LAST_FEATURE_PAGE, hci_info.features[page]);
            break;
        }
        case 4:
            if (payload[0]) {
                memcpy(connection->extended_features + (payload[0] - 1) * 8, payload + 2, 8);
                if (!(connection->state & CONNECTING))
                    lmp_emit_event(61, catalog.remote_page_fields, connection->link->address,
                                   connection->extended_features);
            }
            break;
        case PACKET_TYPE_TABLE:
            if (payload[0])
                lmp_response(connection, catalog.literals.four_bytes, LMP_ESCAPE_EXTENDED,
                             ACCEPTED_EXT, 127, PACKET_TYPE_TABLE);
            else
                lmp_response(connection, catalog.literals.extended_reject_fields,
                             LMP_ESCAPE_EXTENDED, REJECTED_EXT, 127, PACKET_TYPE_TABLE,
                             INVALID_PARAMETERS);
            break;
        case ESCO_LINK_REQUEST:
            receive_esco(connection, payload);
            break;
        case 23:
            lmp_receive_pause(connection);
            break;
        case 24:
            lmp_receive_resume(connection);
            break;
        case 25:
            connection->pairing = lmp_malloc(sizeof *connection->pairing);
            if (!connection->pairing)
                cpu_assert_debug();
            connection->pairing->state |= 4;
            lmp_receive_capability(connection, payload);
            lmp_emit_event(49, catalog.address_fields, connection->link->address);
            break;
        case 13:
        case 16:
        case 21:
        case 26:
        case 30:
        case 31:
        case 32:
            break;
        default:
            lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                         REJECTED_EXT, 127, opcode, FEATURE_NOT_SUPPORTED);
            break;
    }
}

static void test_control(LmpConnection *connection, const uint8_t *payload)
{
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
    test->scenario = payload[0] ^ 0x55;
    test->hopping = payload[1] ^ 0x55;
    test->tx_frequency = payload[2] ^ 0x55;
    test->rx_frequency = payload[3] ^ 0x55;
    test->power_mode = payload[4] ^ 0x55;
    test->poll_period = payload[5] ^ 0x55;
    test->packet_type = payload[6] ^ 0x55;
    test->data_length = (payload[7] | payload[8] << 8) ^ 0x5555;
    test->started = 0;
    lmp_response(connection, catalog.literals.test_fields, LMP_ACCEPTED, 57);
    interrupt_unlock();
}

static void special_request(LmpConnection *connection, const uint8_t *packet)
{
    if (packet[1] == 4 && !packet[2] && packet[3] == hci_info.address_sum)
        lmp_request(connection, catalog.literals.four_bytes, 1, 4, 0, 0);
    if (!packet[1] && packet[2] == 50 && packet[3] == 21)
        lmp_response(connection, catalog.calibration_fields, 0, 1, 50, 29, 0, 0, 0, 0, 0, 0);
}

static void standard_command(LmpConnection *connection, uint8_t opcode, uint8_t *payload,
                             uint8_t *extended)
{
    switch (opcode) {
        case LMP_ACCEPTED:
            *extended = payload[0] << 1;
            accepted(connection, payload[0] << 1);
            break;
        case LMP_REJECTED:
            *extended = payload[0] << 1;
            rejected(connection, payload);
            break;
        case LMP_NAME_REQUEST: {
            uint8_t offset = payload[0];
            lmp_response(connection, catalog.name_fragment_fields, 4, offset,
                         strlen(classic_device.name), classic_device.name + offset);
            break;
        }
        case LMP_NAME_RESPONSE:
            name_response(connection, payload);
            break;
        case LMP_CLOCK_OFFSET_REQUEST:
            lmp_response(connection, catalog.literals.byte_word_fields, 12,
                         (radio_clock_offset(connection->link) >> 1) & 0x7fff);
            break;
        case LMP_CLOCK_OFFSET_RESPONSE:
            lmp_emit_event(28, catalog.literals.byte_two_words, 0, connection->handle,
                           payload[0] | payload[1] << 8);
            break;
        case LMP_DETACH:
            if (payload[0] == 8)
                payload[0] = 19;
            else if (payload[0] == 34)
                payload[0] = 8;
            connection->error = payload[0];
            connection->state |= DETACH_SENT;
            task_delay(20);
            break;
        case LMP_IN_RAND:
            lmp_initial_random(connection, payload);
            break;
        case LMP_COMB_KEY:
            lmp_cipher_open(connection);
            break;
        case LMP_AU_RAND:
            lmp_receive_challenge(connection, payload);
            break;
        case LMP_SRES:
            lmp_receive_response(connection, payload);
            break;
        case LMP_TEMP_KEY:
            lmp_emit_event(10, catalog.literals.buffer_size_fields, 0, connection->handle, 1);
            break;
        case LMP_ENCRYPTION_MODE_REQUEST:
            lmp_receive_mode(connection);
            break;
        case LMP_KEY_SIZE_REQUEST:
            lmp_receive_size(connection, payload[0]);
            break;
        case LMP_START_ENCRYPTION:
            lmp_receive_start(connection, payload);
            break;
        case LMP_STOP_ENCRYPTION:
            lmp_receive_stop(connection);
            break;
        case LMP_SWITCH_REQUEST:
            switch_request(connection, payload);
            break;
        case LMP_SNIFF_REQUEST:
            if (sniff_allowed(connection))
                sniff_peer_request(connection, payload);
            else
                lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, 23,
                             TRANSACTION_COLLISION);
            break;
        case LMP_UNSNIFF_REQUEST:
            sniff_peer_exit(connection);
            break;
        case LMP_INCREASE_POWER:
            lmp_power_increase(connection);
            break;
        case LMP_DECREASE_POWER: {
            uint8_t status = radio_set_power(connection->link, true, -1);
            if (status == 1)
                lmp_response(connection, catalog.opcode_only, 68);
            break;
        }
        case LMP_MAX_POWER:
            connection->link->power_control.flags |= LINK_POWER_MAXIMUM;
            break;
        case LMP_MIN_POWER:
            connection->link->power_control.flags |= LINK_POWER_MINIMUM;
            break;
        case LMP_VERSION_REQUEST:
            lmp_response(connection, catalog.literals.version_fields, 76, hci_info.lmp_version,
                         hci_info.manufacturer, hci_info.lmp_subversion);
            break;
        case LMP_VERSION_RESPONSE:
            lmp_emit_event(12, catalog.remote_version_fields, 0, connection->handle, payload[0],
                           bt_read16(payload, 1), bt_read16(payload, 3));
            break;
        case LMP_FEATURES_REQUEST:
            memcpy(connection->features, payload, 8);
            lmp_response(connection, catalog.feature_fields, 80, hci_info.features[0]);
            break;
        case LMP_FEATURES_RESPONSE:
            memcpy(connection->features, payload, 8);
            break;
        case LMP_QUALITY_OF_SERVICE_REQUEST:
            lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, 42);
            break;
        case LMP_SCO_LINK_REQUEST:
            receive_sco(connection, payload);
            break;
        case LMP_MAX_SLOTS: {
            RadioLink *link = connection->link;
            uint8_t slots = payload[0];
            uint8_t current = link->max_slots;
            if (current == slots)
                break;
            if (current < slots && lmp_active_esco())
                lmp_request(connection, catalog.literals.opcode_reason, LMP_MAX_SLOTS, current);
            else
                link->max_slots = slots;
            break;
        }
        case LMP_MAX_SLOTS_REQUEST: {
            RadioLink *link = connection->link;
            uint8_t slots = payload[0];
            if (link->max_slots < slots && lmp_active_esco()) {
                lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, 46,
                             INVALID_PARAMETERS);
            } else {
                link->max_slots = slots;
                lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, 46);
            }
            break;
        }
        case LMP_TIMING_REQUEST:
            lmp_response(connection, catalog.literals.ll_vendor_fields, 96, classic_device.drift,
                         classic_device.jitter);
            break;
        case LMP_SETUP_COMPLETE: {
            lmp_setup_complete(connection);
            /* Snapshot the peer and its handle before the event can yield. */
            uint16_t handle = connection->handle;
            lmp_connection_complete(connection->link, 0, handle, 1);
            if (connection->role == 1 || connection->state & SWITCH_DONE) {
                connection->state = (connection->state & ~0x43u) | 0x42;
                /* Connection completion yields before publishing the page scan mode. */
                RadioLink *link = connection->link;
                lmp_emit_event(32, catalog.literals.peer_scan_fields, link->address,
                               link->page_scan);
            }
            break;
        }
        case LMP_HOST_CONNECTION_REQUEST:
            connection->state |= CONNECTING;
            lmp_emit_event(249, catalog.opcode_only, 0);
            if (connection->role != 1)
                cpu_assert_debug();
            break;
        case LMP_SLOT_OFFSET:
            lmp_role_open(connection);
            if (connection->role_switch)
                connection->role_switch->offset = payload[0] | payload[1] << 8;
            break;
        case LMP_SUPERVISION_TIMEOUT:
            lmp_emit_event(56, catalog.literals.interval_window, connection->handle,
                           payload[0] | payload[1] << 8);
            break;
        case LMP_TEST_ACTIVATE:
            lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, 56,
                         INVALID_PARAMETERS);
            lmp_detach(connection, 19);
            break;
        case LMP_TEST_CONTROL:
            test_control(connection, payload);
            break;
        case LMP_KEY_SIZE_MASK_REQUEST:
            lmp_report_key_sizes(connection);
            break;
        case LMP_ENCAPSULATED_PAYLOAD:
            lmp_receive_public_key(connection, payload);
            break;
        case LMP_SIMPLE_PAIRING_CONFIRM:
            memcpy(connection->pairing->remote_commitment, payload, 16);
            connection->pairing->state |= 16;
            break;
        case LMP_SIMPLE_PAIRING_NUMBER:
            memcpy(connection->pairing->remote_random, payload, 16);
            break;
        case LMP_AUTO_RATE:
        case LMP_PREFERRED_RATE:
        case LMP_REMOVE_SCO_LINK_REQUEST:
        case LMP_TIMING_RESPONSE:
        case LMP_SET_AFH:
        case LMP_ENCAPSULATED_HEADER:
        case LMP_DHKEY_CHECK:
            break;
        default:
            lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, opcode >> 1,
                         FEATURE_NOT_SUPPORTED);
            break;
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
            vendor(connection, *extended, data + 2, reason);
            break;
        case LMP_ESCAPE_EXTENDED:
            *extended = data[1];
            extended_command(connection, *extended, data + 2, reason);
            break;
        case 0:
            if (!*extended)
                special_request(connection, data);
            break;
        default:
            standard_command(connection, *opcode, data + 1, extended);
            break;
    }
}

void lmp_connection_request(RadioLink *link, uint8_t link_type)
{
    lmp_emit_event(CONNECTION_REQUEST, connection_request_fields, link->address, link->device_class,
                   link_type);
}
