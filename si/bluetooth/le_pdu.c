#include "bluetooth/le_pdu.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_tx.h"
#include "driver/crypto.h"
#include "system/fault.h"
#include <string.h>

static const char ll_feature_fields[] = "c08";
static const char ll_vendor_fields[] = "111";
static const char ll_version_fields[] = "122";
static const char ll_length_fields[] = "2222";

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...)
{
    enum { CONTROL_LLID = 3 };
    va_list args;
    va_start(args, format);
    unsigned size = packet_size(format, args);
    va_end(args);
    if (size >= sizeof link->control_packet) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    link->control_packet[0] = opcode;
    unsigned length = 1;
    if (format) {
        va_start(args, format);
        length += packet_encode(link->control_packet + 1, format, args);
        va_end(args);
    }
    le_send_control(link->slot, NULL, CONTROL_LLID, link->control_packet, length);
}

static void start_key_reply(LeLink *link)
{
    uint8_t iv[8], diversifier[16], result[16];
    memcpy(iv, link->master_iv, 4);
    memcpy(iv + 4, link->slave_iv, 4);
    le_control(link->slot, LE_SET_IV, iv);
    memcpy(diversifier, link->master_diversifier, 8);
    memcpy(diversifier + 8, link->slave_diversifier, 8);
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

    /* Outgoing operations use the handle from the saved HCI parameters.
     * The procedure that consumes the step stays on the original link. */
    unsigned opcode = (uint8_t)action;
    LeLink *target;
    switch (opcode) {
        case LL_TERMINATE_IND:
            target = le_find(bt_read16(hci_info.disconnect_handle, 0));
            if (target)
                le_control_pdu(target, opcode, opcode_only, hci_info.disconnect_reason);
            break;
        case LL_START_ENC_REQ:
            target = le_find(bt_read16(le_info.key_reply.handle, 0));
            if (target)
                start_key_reply(target);
            break;
        case LL_FEATURE_REQ:
            target = le_find(bt_read16(le_info.feature_handle, 0));
            if (target)
                le_control_pdu(target, target->role == 1 ? LL_PERIPHERAL_FEATURE_REQ : opcode,
                               ll_feature_fields, le_info.features);
            break;
        case LL_VERSION_IND:
            target = le_find(bt_read16(hci_info.version_handle, 0));
            if (target)
                le_control_pdu(target, opcode, ll_version_fields, le_info.version,
                               le_info.manufacturer, le_info.subversion);
            break;
        case LL_LENGTH_REQ:
            target = le_find(bt_read16(le_info.length.handle, 0));
            if (target) {
                LeDataLength *length = &target->length;
                length->local_tx = bt_read16(le_info.length.octets, 0);
                length->local_tx_time = bt_read16(le_info.length.time, 0);
                le_control_pdu(target, opcode, ll_length_fields, length->local_rx,
                               length->local_rx_time, length->local_tx, length->local_tx_time);
            }
            break;
        case LL_VENDOR_REQUEST:
            target = le_find(1);
            if (target)
                le_control_pdu(target, opcode, ll_vendor_fields, 6, 1, 0);
            break;
    }
    le_control_action(opcode, link, packet);
}

void le_queue_procedure(LeLink *link, const uint16_t *actions)
{
    LeProcedure *procedure = &link->procedures[link->write];
    procedure->actions = actions;
    procedure->step = 0;
    link->write = link->write == LE_PROCEDURE_SLOTS - 1 ? 0 : link->write + 1;
    le_run_procedure(link, NULL);
}
