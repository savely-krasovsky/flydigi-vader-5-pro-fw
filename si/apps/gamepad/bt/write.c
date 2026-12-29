#include "include_lib/btstack/gatt.h"
#include "apps/gamepad/bt/gatt_database.h"
#include "include_lib/btstack/flashplay.h"
#include "include_lib/btstack/serial.h"
#include "system/connection.h"
#include "system/pacing.h"
#include "system/peers.h"

_Static_assert(FLASHPLAY_SERIAL_SIZE <= ATT_TRANSFER_SIZE, "Flashplay serial reply");

void gatt_write_request(uint16_t handle, const uint8_t *value, int length)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        att_store_write(value, length);
        att_write_complete();
        att_subscribe();
        pacing_set_pause_count(0);
        const SerialFrame *frame = att_take_write();
        if (frame)
            serial_receive(frame);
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
    const SerialFrame *frame = att_store_write(value, length);
    att_subscribe();
    flashplay_command(frame->bytes, length, transfer);
}
