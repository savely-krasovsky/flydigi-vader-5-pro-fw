#include "sdk/btctrler/lmp_machine.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/transport.h"

static const char stop_fields[] = "ev1";

void lmp_encryption_enabled(unsigned handle)
{
    lmp_emit_event(HCI_EVENT_ENCRYPTION_CHANGE, "1H1", 0, (uint16_t)handle, 1);
}

void lmp_pause_encryption(LmpConnection *connection)
{
    if (connection->encryption & ENCRYPTED)
        lmp_request(connection, "11", LMP_ESCAPE_EXTENDED, LMP_EXT_PAUSE_ENCRYPTION);
}

void lmp_stop_encryption(LmpConnection *connection)
{
    lmp_response(connection, stop_fields, ENCRYPT_TX, LINK_ENCRYPTION_STOP, LMP_STOP_ENCRYPTION);
}

void lmp_set_handler(LmpConnection *connection, LmpHandler handler)
{
    connection->role_handler = handler;
}
