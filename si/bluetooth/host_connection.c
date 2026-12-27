#include "bluetooth/hci.h"
#include "bluetooth/commands.h"
#include "reconstruction/ram.h"

unsigned bluetooth_connect(void)
{
    enum { ALLOW_ROLE_SWITCH = 1 };
    const uint8_t *peer = controller.peer_address;
    controller.flags &= ~PEER_CONNECTING;
    switch (controller.mode) {
        case MODE_FIXED_CLOCK:
            return hci_command(&create_connection, peer, 0xcc18, 1, 0, 0xe433, ALLOW_ROLE_SWITCH);
        case MODE_BLUETOOTH:
            return hci_command(&create_connection, peer, 0x3318, 0, 0, 0, ALLOW_ROLE_SWITCH);
        default:
            return hci_command(&create_connection, peer, 0x3306, 0, 0, 0, ALLOW_ROLE_SWITCH);
    }
}

unsigned bluetooth_disconnect(void)
{
    enum { REMOTE_USER_TERMINATED = 0x13 };
    return hci_command(&hci_commands[DISCONNECT], controller.connection_handle,
                       REMOTE_USER_TERMINATED);
}
