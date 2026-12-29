#include "sdk/btctrler/le_link_command.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_pdu.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/link_control.h"
#include "kernel/assert.h"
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

static void read_features(LeLink *link, const uint8_t *parameters)
{
    memcpy(&le_info.feature_handle, parameters, sizeof le_info.feature_handle);
    BR23_ASSERT(link->role != LE_ROLE_PERIPHERAL);
    le_queue_procedure(link, feature_exchange);
}

static void encrypt_link(LeLink *link, const uint8_t *parameters)
{
    BR23_ASSERT(link->role != LE_ROLE_PERIPHERAL);
    memcpy(&le_info.encryption, parameters, sizeof le_info.encryption);
    le_start_response_timer(link);
    le_queue_procedure(link, link->encrypted ? refresh_encryption : start_encryption);
}

static void reply_key(LeLink *link, const uint8_t *parameters)
{
    BR23_ASSERT(link->role == LE_ROLE_PERIPHERAL);
    memcpy(&le_info.key_reply, parameters, sizeof le_info.key_reply);
    le_queue_procedure(link, link->encrypted ? refresh_reply : start_reply);
}

static void reject_key(LeLink *link, const uint8_t *parameters)
{
    (void)parameters;
    BR23_ASSERT(link->role == LE_ROLE_PERIPHERAL);
    le_control_pdu(link, LL_REJECT_IND, opcode_only, HCI_KEY_MISSING);
}

static void set_length(LeLink *link, const uint8_t *parameters)
{
    BR23_ASSERT(link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED);
    memcpy(&le_info.length, parameters, sizeof le_info.length);
    le_queue_procedure(link, length_exchange);
}

static void read_version(LeLink *link, const uint8_t *parameters)
{
    le_start_response_timer(link);
    memcpy(hci_info.version_handle, parameters, sizeof hci_info.version_handle);
    le_queue_procedure(link, version_exchange);
}

static void disconnect(LeLink *link, const uint8_t *parameters)
{
    BR23_ASSERT(link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED);
    le_start_response_timer(link);
    memcpy(&hci_info.disconnect, parameters, sizeof hci_info.disconnect);
    le_queue_procedure(link, terminate_link);
}

static void send_vendor_control(LeLink *link, const uint8_t *parameters)
{
    le_control_pdu(link, LL_VENDOR_CONTROL, opcode_only, parameters[2]);
}

static void set_hold(LeLink *link, const uint8_t *parameters)
{
    /* This command only comes from the mailbox, as two aligned halfwords. */
    const uint16_t *words = (const uint16_t *)parameters;
    le_control(link->slot, LE_SET_HOLD, (unsigned)words[1]);
}

typedef void (*LinkCommand)(LeLink *link, const uint8_t *parameters);

static LinkCommand find_command(uint16_t opcode)
{
    /* The commands of the two LE groups are known by their number alone. */
    if (HCI_OPCODE_GROUP(opcode) == HCI_GROUP_LE || HCI_OPCODE_GROUP(opcode) == HCI_GROUP_LE_VENDOR)
        opcode = HCI_OPCODE_COMMAND(opcode);
    switch (opcode) {
        case LE_HCI_READ_REMOTE_FEATURES:
            return read_features;
        case LE_HCI_START_ENCRYPTION:
            return encrypt_link;
        case LE_HCI_KEY_REPLY:
            return reply_key;
        case LE_HCI_KEY_NEGATIVE_REPLY:
            return reject_key;
        case LE_HCI_SET_DATA_LENGTH:
            return set_length;
        case LE_HCI_VENDOR_CONTROL:
            return send_vendor_control;
        case LE_HCI_VENDOR_HOLD:
            return set_hold;
        case HCI_READ_REMOTE_VERSION:
            return read_version;
        case HCI_DISCONNECT:
            return disconnect;
        default:
            return NULL;
    }
}

/* The parameters of each command begin with the handle. */
uint8_t le_link_control(uint16_t opcode, uint8_t *parameters)
{
    LinkCommand command = find_command(opcode);
    if (!command)
        return HCI_UNKNOWN_COMMAND;
    BR23_ASSERT(command != send_vendor_control || parameters);
    LeLink *link = le_find(LE_COMMAND_HANDLE(parameters));
    if (!link)
        return HCI_UNKNOWN_CONNECTION;
    command(link, parameters);
    return HCI_SUCCESS;
}
