#include "bluetooth/host_advertising.h"
#include "bluetooth/host_init.h"
#include "bluetooth/le_session.h"
#include "link/board.h"
#include "system/connection.h"

/* After LE disconnect the host issues the same four commands without
 * waiting for individual responses. The event starts at the HCI code. */
void host_resume_advertising(const HciDisconnection *event)
{
    enum { CONNECTION_TIMEOUT = 8, ADVERTISING_FINALIZE = 4, ADVERTISING_FINISHED = 5 };
    uint8_t peer[6];

    if ((connection_state()->incoming == 1 || board_pairing() == PAIRING_INITIAL) &&
        event->reason == CONNECTION_TIMEOUT)
        connection_set_wired_requested(0);
    uint16_t handle = event->link.handle[0] | event->link.handle[1] << 8;
    if (handle != connection_state()->le_handle.value)
        return;
    connection_set_wired_requested(0);

    uint8_t step = le_session.advertising_step;
    while (step < ADVERTISING_FINISHED) {
        switch (step) {
            case ADVERTISING_FINALIZE:
            default:
                /* The fifth step publishes completion without sending HCI. */
                le_session.advertising_step = step + 1;
                step = ADVERTISING_FINISHED;
                continue;
            case 0:
                advertising_parameters(peer);
                break;
            case 1:
                advertising_data();
                break;
            case 2:
                scan_response();
                break;
            case 3:
                hci_command(&hci_commands[LE_SET_ADV_ENABLE], 1);
                connection_set_reconnect(0);
                break;
        }
        /* The transport can change the current step during a command. */
        step = ++le_session.advertising_step;
    }
}
