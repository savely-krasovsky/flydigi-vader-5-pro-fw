#include "bluetooth/host_init.h"
#include "bluetooth/host_advertising.h"
#include "link/board.h"
#include "reconstruction/startup.h"

/* After LE disconnect the host issues the same four commands without
 * waiting for individual responses. The event starts at the HCI code. */
void host_resume_advertising(const HciDisconnection *event)
{
    enum { CONNECTION_TIMEOUT = 8, ADVERTISING_FINALIZE = 4, ADVERTISING_FINISHED = 5 };
    uint8_t peer[6];

    if ((controller.incoming_link == 1 || startup.board.pairing == PAIRING_INITIAL) &&
        event->reason == CONNECTION_TIMEOUT)
        controller.wired_requested = 0;
    uint16_t handle = event->link.handle[0] | event->link.handle[1] << 8;
    if (handle != controller.le_handle.value)
        return;
    controller.wired_requested = 0;

    uint8_t step = controller.advertising_step;
    while (step < ADVERTISING_FINISHED) {
        switch (step) {
            case ADVERTISING_FINALIZE:
            default:
                /* The fifth step publishes completion without sending HCI. */
                controller.advertising_step = step + 1;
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
                hci_command(&catalog.hci_commands[LE_SET_ADV_ENABLE], 1);
                controller.reconnect = 0;
                break;
        }
        /* The transport can change the current step during a command. */
        step = ++controller.advertising_step;
    }
}
