#include "sdk/btctrler/le_procedure.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_disconnect.h"
#include "sdk/btctrler/le_meta.h"
#include "sdk/btctrler/le_watchdog.h"
#include "sdk/btctrler/le_window.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"

_Static_assert(sizeof(LeProcedure) == 8 && offsetof(LeProcedure, step) == 4 &&
                   offsetof(LeLink, read) == 104 && offsetof(LeLink, write) == 105 &&
                   offsetof(LeLink, instant) == 114,
               "LE procedure queue");

/* The status of a procedure that the peer can only leave unanswered. */
static unsigned timeout_or(LeResult result, unsigned status)
{
    if (result == LE_SUCCESS)
        return status;
    BR23_ASSERT(result == LE_RESPONSE_TIMEOUT);
    return HCI_LMP_RESPONSE_TIMEOUT;
}

static void version_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    unsigned status = timeout_or(result, HCI_SUCCESS);
    const uint8_t *version = packet->payload + 1;
    hci_event(HCI_EVENT_REMOTE_VERSION, remote_version_fields, status, link->handle, version[0],
              bt_read16(version, 1), bt_read16(version, 3));
}

void le_finish_procedure(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    LeProcedure *procedure = &link->procedures[link->read];
    uint8_t step = procedure->step;
    uint16_t action = procedure->actions[step];
    if ((uint8_t)action != LL_END) {
        /* An early response or timeout skips the rest of the exchange. */
        while ((uint8_t)action != LL_END)
            action = procedure->actions[++step];
        le_control(link->slot, LE_BLOCK_DATA, 0u);
        le_control(link->slot, LE_BLOCK_CONTROL, 0u);
    }

    switch ((uint8_t)(action >> 8)) {
        case COMPLETE_UPDATE:
        case COMPLETE_PARAMETERS:
            le_update_complete(link, packet, result);
            break;
        case APPLY_PARAMETERS: {
            LeSlot *slot = link->slot;
            unsigned instant = link->instant;
            le_control(slot, LE_SET_INSTANT, instant);
            le_at_event(link, le_apply_update, instant - 1u);
            le_after_event(link, le_update_success, instant);
            break;
        }
        case APPLY_CHANNELS: {
            LeSlot *slot = link->slot;
            unsigned instant = link->instant;
            le_control(slot, LE_SET_INSTANT, instant);
            le_at_event(link, le_apply_channels, instant - 1u);
            break;
        }
        case COMPLETE_FEATURES:
        case COMPLETE_PERIPHERAL_FEATURES:
            le_features_complete(link, packet, result);
            break;
        case COMPLETE_VERSION:
            version_complete(link, packet, result);
            break;
        case COMPLETE_START:
        case COMPLETE_KEY_REPLY:
            le_control(link->slot, LE_BLOCK_DATA, 0u);
            le_encryption_change(link, packet, result);
            break;
        case COMPLETE_REFRESH:
        case COMPLETE_REFRESH_REPLY:
            le_control(link->slot, LE_BLOCK_DATA, 0u);
            le_refresh_complete(link, packet, result);
            break;
        case COMPLETE_TERMINATE:
            le_disconnected(link, timeout_or(result, HCI_LOCAL_HOST_TERMINATED));
            break;
        default:
            break;
    }
    procedure->actions = NULL;
    link->read = link->read == LE_PROCEDURE_SLOTS - 1 ? 0 : link->read + 1;
}

void le_response_expired(void *context)
{
    LeLink *link = context;
    if (link) {
        le_cancel_response(link);
        le_finish_procedure(link, NULL, LE_RESPONSE_TIMEOUT);
        le_disconnected(link, HCI_LMP_RESPONSE_TIMEOUT);
    }
}

static LeResult procedure_result(uint16_t action)
{
    switch (action) {
        case LL_RECEIVE | LL_REJECT_IND:
        default:
            return LE_REJECT;
        case LL_RECEIVE | LL_REJECT_EXT_IND:
            return LE_REJECT_EXTENDED;
        case LL_RECEIVE | LL_UNKNOWN_RSP:
            return LE_UNKNOWN_RESPONSE;
        case 0:
            return LE_SUCCESS;
    }
}

void le_control_action(uint16_t action, LeLink *link, const struct LeReceive *packet)
{
    LeProcedure *procedure = &link->procedures[link->read];
    if (!procedure->actions)
        return;
    switch (action) {
        case LL_RECEIVE | LL_REJECT_IND:
            le_cancel_response(link);
            le_finish_procedure(link, packet, procedure_result(action));
            return;
        case LL_RECEIVE | LL_UNKNOWN_RSP:
        case LL_RECEIVE | LL_REJECT_EXT_IND: {
            /* Read the rejected opcode before rewinding the procedure.
             * A mismatch leaves the cursor at that earlier action. */
            uint8_t rejected = packet->payload[1];
            --procedure->step;
            if (rejected == (uint8_t)procedure->actions[procedure->step]) {
                le_cancel_response(link);
                le_finish_procedure(link, packet, procedure_result(action));
                return;
            }
            break;
        }
        default:
            break;
    }
    if (procedure->actions[procedure->step] != action)
        return;
    ++procedure->step;
    if ((uint8_t)procedure->actions[procedure->step] == LL_END) {
        le_cancel_response(link);
        le_finish_procedure(link, packet, procedure_result(0));
    }
}
