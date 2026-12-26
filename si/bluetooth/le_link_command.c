#include "bluetooth/le_link_command.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_pdu.h"
#include "system/fault.h"
#include <string.h>

#define FINISH(event)  (((event) << 8) | LL_END)
#define EXPECT(opcode) (LL_RECEIVE | (opcode))

static const uint16_t feature_exchange[] = {LL_FEATURE_REQ, EXPECT(LL_FEATURE_RSP),
                                            FINISH(COMPLETE_FEATURES)};
static const uint16_t terminate_link[] = {LL_TERMINATE_IND, LL_SENT, FINISH(COMPLETE_TERMINATE)};
static const uint16_t version_exchange[] = {LL_VERSION_IND, EXPECT(LL_VERSION_IND),
                                            FINISH(COMPLETE_VERSION)};
static const uint16_t refresh_encryption[] = {LL_PAUSE_ENC_REQ,
                                              EXPECT(LL_PAUSE_ENC_RSP),
                                              LL_PAUSE_ENC_RSP,
                                              LL_SENT,
                                              LL_ENC_REQ,
                                              EXPECT(LL_ENC_RSP),
                                              EXPECT(LL_START_ENC_REQ),
                                              LL_START_ENC_RSP,
                                              EXPECT(LL_START_ENC_RSP),
                                              FINISH(COMPLETE_REFRESH)};
static const uint16_t start_encryption[] = {
    LL_ENC_REQ,       EXPECT(LL_ENC_RSP),       EXPECT(LL_START_ENC_REQ),
    LL_START_ENC_RSP, EXPECT(LL_START_ENC_RSP), FINISH(COMPLETE_START)};
static const uint16_t refresh_reply[] = {LL_START_ENC_REQ, EXPECT(LL_START_ENC_RSP),
                                         LL_START_ENC_RSP, FINISH(COMPLETE_REFRESH_REPLY)};
static const uint16_t start_reply[] = {LL_START_ENC_REQ, EXPECT(LL_START_ENC_RSP), LL_START_ENC_RSP,
                                       FINISH(COMPLETE_KEY_REPLY)};
static const uint16_t length_exchange[] = {LL_LENGTH_REQ, EXPECT(LL_LENGTH_RSP),
                                           FINISH(COMPLETE_LENGTH)};

int le_link_control(uint16_t opcode, uint8_t *parameters)
{
    enum {
        READ_FEATURES = 0x16,
        START_ENCRYPTION = 0x19,
        KEY_REPLY,
        KEY_REJECT,
        SET_LENGTH = 0x22,
        VENDOR_CONTROL = 0x83,
        SET_HOLD = 0x84,
        DISCONNECT = 0x0406,
        READ_VERSION = 0x041d,
        UNSUPPORTED = 1,
        NO_CONNECTION = 2,
        KEY_MISSING = 6
    };
    unsigned group = opcode & 0xfc00;
    if (group == 0x2000 || group == 0xf800)
        opcode &= 0x3ff;
    switch (opcode) {
        case READ_FEATURES:
        case START_ENCRYPTION:
        case KEY_REPLY:
        case KEY_REJECT:
        case SET_LENGTH:
        case VENDOR_CONTROL:
        case SET_HOLD:
        case DISCONNECT:
        case READ_VERSION:
            break;
        default:
            return UNSUPPORTED;
    }
    if (opcode == VENDOR_CONTROL && !parameters)
        goto invalid;
    LeLink *link = le_find(bt_read16(parameters, 0));
    if (!link)
        return NO_CONNECTION;

    switch (opcode) {
        case READ_FEATURES:
            memcpy(le_info.feature_handle, parameters, sizeof le_info.feature_handle);
            if (link->role == 1)
                goto invalid;
            le_queue_procedure(link, feature_exchange);
            break;
        case START_ENCRYPTION:
            if (link->role == 1)
                goto invalid;
            memcpy(&le_info.encryption, parameters, sizeof le_info.encryption);
            le_start_response_timer(link);
            le_queue_procedure(link, link->encrypted ? refresh_encryption : start_encryption);
            break;
        case KEY_REPLY:
            if (link->role != 1)
                goto invalid;
            memcpy(&le_info.key_reply, parameters, sizeof le_info.key_reply);
            le_queue_procedure(link, link->encrypted ? refresh_reply : start_reply);
            break;
        case KEY_REJECT:
            if (link->role != 1)
                goto invalid;
            le_control_pdu(link, LL_REJECT_IND, opcode_only, KEY_MISSING);
            break;
        case SET_LENGTH:
            if (link->state != LE_ESTABLISHING && link->state != LE_ESTABLISHED)
                goto invalid;
            memcpy(&le_info.length, parameters, sizeof le_info.length);
            le_queue_procedure(link, length_exchange);
            break;
        case READ_VERSION:
            le_start_response_timer(link);
            memcpy(hci_info.version_handle, parameters, sizeof hci_info.version_handle);
            le_queue_procedure(link, version_exchange);
            break;
        case VENDOR_CONTROL:
            le_control_pdu(link, LL_VENDOR_CONTROL, opcode_only, parameters[2]);
            break;
        case SET_HOLD:
            le_control(link->slot, LE_SET_HOLD, (unsigned)bt_read16(parameters, 2));
            break;
        case DISCONNECT:
            if (link->state != LE_ESTABLISHING && link->state != LE_ESTABLISHED)
                goto invalid;
            le_start_response_timer(link);
            memcpy(hci_info.disconnect_handle, parameters, sizeof hci_info.disconnect_handle);
            hci_info.disconnect_reason = parameters[2];
            le_queue_procedure(link, terminate_link);
            break;
    }
    return 0;
invalid:
    cpu_assert_debug();
    for (;;) {
    }
}
