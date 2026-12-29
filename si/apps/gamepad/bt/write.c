#include "include_lib/btstack/gatt.h"
#include "apps/gamepad/bt/gatt_database.h"
#include "apps/gamepad/bt/serial.h"
#include "apps/gamepad/profile/frame.h"
#include "base/state.h"
#include "system/connection.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"

_Static_assert(FLASHPLAY_SERIAL_SIZE <= ATT_TRANSFER_SIZE, "Flashplay serial reply");

/* Both writes share a live frame. A command leaves the frame pending.
 * A request consumes the current frame after its acknowledgement. */
MODULE_STATE SerialFrame serial_write;
MODULE_STATE volatile uint8_t serial_received;

static void store_write(const uint8_t *value, int length)
{
    /* The length uses one byte of the L2CAP size less a header and can
     * be negative. Publish the flag only after copying the last byte. */
    for (int i = 0; i < length; ++i)
        serial_write.bytes[i] = value[i];
    serial_received = 1;
}

void gatt_write_request(uint16_t handle, const uint8_t *value, int length)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        store_write(value, length);
        att_write_complete();
        att_subscribe();
        report_set_pause_count(0);
        if (serial_received) {
            serial_received = 0;
            serial_receive(&serial_write);
        }
    } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
        /* The answer goes first. A write of zero, which ends the
         * notifications, counts as one that starts them. */
        att_write_complete();
        switch (handle) {
            case HID_UART_CCCD:
                connection_set_peer(1);
                connection_set_interrupt_state(1);
                break;
            case HID_BATTERY_CCCD:
                att_control_ready();
                break;
            default:
                connection_set_peer(1);
                break;
        }
    }
    att_update_parameters();
}

void gatt_write_command(const uint8_t *value, int length, uint8_t transfer[ATT_TRANSFER_SIZE])
{
    store_write(value, length);
    att_subscribe();
    flashplay_command(serial_write.bytes, length, transfer);
}
