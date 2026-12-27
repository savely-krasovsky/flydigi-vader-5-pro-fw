#pragma code_seg(".text.le.host")

#include "bluetooth/le_link_command.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_pdu.h"
#include "bluetooth/le_service.h"
#include "system/assert.h"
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

void le_queue_procedure(LeLink *link, const uint16_t *actions)
{
    LeProcedure *procedure = &link->procedures[link->write];
    procedure->actions = actions;
    procedure->step = 0;
    link->write = link->write == LE_PROCEDURE_SLOTS - 1 ? 0 : link->write + 1;
    le_run_procedure(link, NULL);
}

void le_start_response_timer(LeLink *link)
{
    enum { RESPONSE_MS = 40000 };
    link->response_timer = le_timer_start(RESPONSE_MS, le_response_expired);
    BR23_ASSERT(link->response_timer);
    le_timer_bind(link->response_timer, link);
}

/* The handle starts at byte zero of a packed HCI command. */
#define COMMAND_HANDLE(bytes) ((bytes)[0] | (bytes)[1] << 8)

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
    /* The same dispatcher accepts HCI opcodes and local command numbers.
     * Normalize the LE and controller-specific groups before dispatch. */
    if ((opcode & 0xfc00) == 0x2000)
        opcode &= 0x3ff;
    if ((opcode & 0xfc00) == 0xf800)
        opcode &= 0x3ff;

    LeLink *link;
    switch (opcode) {
        case READ_FEATURES:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            memcpy(le_info.feature_handle, parameters, sizeof le_info.feature_handle);
            BR23_ASSERT(link->role != 1);
            le_queue_procedure(link, feature_exchange);
            break;
        case START_ENCRYPTION:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            BR23_ASSERT(link->role != 1);
            memcpy(&le_info.encryption, parameters, sizeof le_info.encryption);
            le_start_response_timer(link);
            le_queue_procedure(link, link->encrypted ? refresh_encryption : start_encryption);
            break;
        case KEY_REPLY:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            BR23_ASSERT(link->role == 1);
            memcpy(&le_info.key_reply, parameters, sizeof le_info.key_reply);
            le_queue_procedure(link, link->encrypted ? refresh_reply : start_reply);
            break;
        case KEY_REJECT:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            BR23_ASSERT(link->role == 1);
            le_control_pdu(link, LL_REJECT_IND, opcode_only, KEY_MISSING);
            break;
        case SET_LENGTH:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            BR23_ASSERT(link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED);
            memcpy(&le_info.length, parameters, sizeof le_info.length);
            le_queue_procedure(link, length_exchange);
            break;
        case READ_VERSION:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            le_start_response_timer(link);
            memcpy(hci_info.version_handle, parameters, sizeof hci_info.version_handle);
            le_queue_procedure(link, version_exchange);
            break;
        case VENDOR_CONTROL:
            BR23_ASSERT(parameters);
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            le_control_pdu(link, LL_VENDOR_CONTROL, opcode_only, parameters[2]);
            break;
        case SET_HOLD: {
            /* The controller mailbox supplies two aligned halfwords for
             * this vendor command. HCI handles arrive in byte order. */
            const uint16_t *words = (const uint16_t *)parameters;
            link = le_find(words[0]);
            if (!link)
                return NO_CONNECTION;
            le_control(link->slot, LE_SET_HOLD, (unsigned)words[1]);
            break;
        }
        case DISCONNECT:
            link = le_find(COMMAND_HANDLE(parameters));
            if (!link)
                return NO_CONNECTION;
            BR23_ASSERT(link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED);
            le_start_response_timer(link);
            memcpy(&hci_info.disconnect, parameters, sizeof hci_info.disconnect);
            le_queue_procedure(link, terminate_link);
            break;
        default:
            return UNSUPPORTED;
    }
    return 0;
}
