#include "btctrler/lmp_vendor.h"
#include "base/state.h"
#include "btctrler/capabilities.h"
#include "btctrler/controller_mail.h"
#include "btctrler/format.h"
#include "btctrler/hci_codes.h"
#include "btctrler/lmp_opcode.h"
#include "btctrler/radio_config.h"
#include "btctrler/radio_frame.h"
#include "btctrler/transport.h"

enum { UPDATE_ACKNOWLEDGED = 1 << 1 };

/* The controller task ignores this message. */
enum { CONTROLLER_TEST_104 = 0x400009 };

static const char self_test_fields[] = "1111C0101";
static const char self_test_name[10] = "autotest";
static const char calibration_fields[] = "1111111111";

/* The RF offset transaction and the controller update acknowledgement
 * have separate owners. BR23 publishes update flags as a volatile word. */
MODULE_STATE uint8_t lmp_calibrating;
static volatile uint32_t lmp_update_flags;

static inline void accept(LmpConnection *connection, enum LmpVendorOpcode request)
{
    lmp_response(connection, "b04", LMP_ESCAPE_VENDOR, LMP_VENDOR_ACCEPTED, LMP_ESCAPE_VENDOR >> 1,
                 request);
}

/* The peer measured the frequency again after a correction. */
static void offset_result(LmpConnection *connection, const uint8_t *payload)
{
    if (!payload[0] && connection->capability) {
        connection->capability = 0;
        lmp_emit_event(HCI_EVENT_RADIO_TRIM, word_field, read_bt_osc_internal());
    }
    /* Recheck status after the trim notification. A successful
     * save leaves calibration active until a nonzero status. */
    if (payload[0])
        lmp_calibrating = 0;
    else if (lmp_calibrating)
        radio_save_offset();
    accept(connection, LMP_VENDOR_OFFSET_RESULT);
}

static void adjust_offset(LmpConnection *connection, const uint8_t *payload)
{
    enum { ALREADY_CALIBRATED = 43 };
    if (get_bt_osc_offset_flag()) {
        lmp_response(connection, "b05", LMP_ESCAPE_VENDOR, LMP_VENDOR_REJECTED,
                     LMP_ESCAPE_VENDOR >> 1, LMP_VENDOR_ADJUST_OFFSET, ALREADY_CALIBRATED);
        return;
    }
    /* The vendor command assembles its signed correction separately
     * from the unsigned LMP instant. Read it before publishing the flag. */
    int32_t delta =
        (int32_t)((uint32_t)payload[3] << 24 | payload[2] << 16 | payload[1] << 8 | payload[0]);
    lmp_calibrating = 1;
    bt_osc_offset_set(delta);
    radio_frame_calibrate(connection->link->frame);
    accept(connection, LMP_VENDOR_ADJUST_OFFSET);
}

static void self_test(LmpConnection *connection)
{
    enum { CALIBRATED = 255, NAME_LENGTH = 6 };
    unsigned calibrated = get_bt_osc_offset_flag() == 0 ? 0 : CALIBRATED;
    lmp_response(connection, self_test_fields, LMP_ESCAPE_VENDOR, LMP_VENDOR_SELF_TEST_RESPONSE,
                 calibrated, calibrated, self_test_name, NAME_LENGTH);
}

void lmp_vendor_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                        uint8_t *reason)
{
    switch (opcode) {
        case LMP_VENDOR_ACCEPTED:
            *reason = payload[1];
            if (payload[1] == LMP_VENDOR_UPDATE)
                lmp_update_flags |= UPDATE_ACKNOWLEDGED;
            return;
        case LMP_VENDOR_REJECTED:
            *reason = payload[1];
            return;
        case LMP_VENDOR_OFFSET_RESULT:
            offset_result(connection, payload);
            return;
        case LMP_VENDOR_ADJUST_OFFSET:
            adjust_offset(connection, payload);
            return;
        case LMP_VENDOR_TEST_CONNECTION:
            accept(connection, LMP_VENDOR_TEST_CONNECTION);
            connection->link->test_connection = 1;
            lmp_emit_event(HCI_EVENT_TEST_CONNECTION, "11", payload[0], 1);
            return;
        case LMP_VENDOR_101:
            accept(connection, LMP_VENDOR_101);
            lmp_emit_event(HCI_EVENT_LMP_TEST_101, "11", payload[0], 1);
            return;
        case LMP_VENDOR_104:
            lmp_emit_event(HCI_EVENT_LMP_TEST_104, "11", payload[0], 1);
            controller_post(CONTROLLER_TEST_104, 0);
            return;
        case LMP_VENDOR_SELF_TEST:
            self_test(connection);
            return;
        case LMP_VENDOR_REPORT_TRIM:
            connection->capability = 1;
            accept(connection, LMP_VENDOR_REPORT_TRIM);
            return;
        default:
            return;
    }
}

/* Opcode zero is not assigned. The test peer uses it to find the controller by
 * its address sum. The meaning of the other fields is unknown. */
void lmp_special_request(LmpConnection *connection, const uint8_t *packet)
{
    if (packet[1] == 4 && !packet[2] && packet[3] == hci_info.address_sum)
        lmp_request(connection, "1111", 1, 4, 0, 0);
    if (!packet[1] && packet[2] == 50 && packet[3] == 21)
        lmp_response(connection, calibration_fields, 0, 1, 50, 29, 0, 0, 0, 0, 0, 0);
}
