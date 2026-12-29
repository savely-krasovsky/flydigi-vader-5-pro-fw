#include "sdk/btctrler/le_pdu.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_control.h"
#include "driver/crypto.h"
#include <string.h>

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...)
{
    LE_SEND_PDU(link, NULL, opcode, format);
}

static void start_key_reply(LeLink *link)
{
    uint8_t result[16], diversifier[16], iv[8];
    memcpy(iv, link->master_iv, sizeof link->master_iv);
    memcpy(iv + sizeof link->master_iv, link->slave_iv, sizeof link->slave_iv);
    le_control(link->slot, LE_SET_IV, iv);
    memcpy(diversifier, link->master_diversifier, sizeof link->master_diversifier);
    memcpy(diversifier + sizeof link->master_diversifier, link->slave_diversifier,
           sizeof link->slave_diversifier);
    memcpy(link->key, le_info.key_reply.key, sizeof link->key);
    aes_encrypt_block(link->key, diversifier, result);
    bt_reverse(result, diversifier, sizeof result);
    le_control(link->slot, LE_SET_KEY, diversifier);
    le_control(link->slot, LE_RX_ENCRYPTION, 1u);
    le_control_pdu(link, LL_START_ENC_REQ, NULL);
}

void le_run_procedure(LeLink *link, const struct LeReceive *packet)
{
    LeProcedure *procedure = &link->procedures[link->read];
    if (!procedure->actions)
        return;
    uint16_t action = procedure->actions[procedure->step];
    if (action & (LL_RECEIVE | LL_SENT))
        return;

    /* A PDU goes to the link that the last HCI command named, even if the
     * procedure belongs to another one. */
    unsigned opcode = (uint8_t)action;
    LeLink *target;
    switch (opcode) {
        case LL_TERMINATE_IND:
            target = le_find(LE_COMMAND_HANDLE(hci_info.disconnect.handle));
            if (target)
                le_control_pdu(target, LL_TERMINATE_IND, opcode_only, hci_info.disconnect.reason);
            break;
        case LL_START_ENC_REQ:
            target = le_find(le_info.key_reply.handle);
            if (target)
                start_key_reply(target);
            break;
        case LL_FEATURE_REQ:
            target = le_find(le_info.feature_handle);
            if (target) {
                if (target->role == LE_ROLE_PERIPHERAL)
                    le_control_pdu(target, LL_PERIPHERAL_FEATURE_REQ, "c08", le_info.features);
                else
                    le_control_pdu(target, LL_FEATURE_REQ, "c08", le_info.features);
            }
            break;
        case LL_VERSION_IND:
            target = le_find(LE_COMMAND_HANDLE(hci_info.version_handle));
            if (target)
                le_control_pdu(target, LL_VERSION_IND, "122", le_info.version, le_info.manufacturer,
                               le_info.subversion);
            break;
        case LL_LENGTH_REQ:
            target = le_find(le_info.length.handle);
            if (target) {
                LeDataLength *length = &target->length;
                length->local_tx = le_info.length.octets;
                length->local_tx_time = le_info.length.time;
                le_control_pdu(target, LL_LENGTH_REQ, "2222", length->local_rx,
                               length->local_rx_time, length->local_tx, length->local_tx_time);
            }
            break;
        case LL_VENDOR_REQUEST:
            target = le_find(1);
            if (target)
                le_control_pdu(target, LL_VENDOR_REQUEST, "111", 6, 1, 0);
            break;
        default:
            break;
    }
    le_control_action(opcode, link, packet);
}
