#include "sdk/btctrler/inquiry_event.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/acl_receive.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/dispatch.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_command.h"
#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include <string.h>

/* The parameters of the commands that name a peer by its address. */
typedef struct {
    uint8_t address[6];
    union {
        uint8_t key[16];
        struct {
            uint8_t length, data[16];
        } pin;
        struct {
            uint8_t capability, oob, authentication;
        } io;
        uint8_t role, repetition;
        struct {
            uint8_t packet_types[2], repetition;
        } page;
    };
} AddressCommand;

_Static_assert(sizeof(AddressCommand) == 23 && offsetof(AddressCommand, pin.data) == 7 &&
                   offsetof(AddressCommand, page.repetition) == 8,
               "HCI link control parameters");

static void read_clock_offset(uint16_t opcode, unsigned handle)
{
    HCI_COMMAND_STATUS(opcode, 0);
    LmpConnection *connection = lmp_by_handle(handle);
    if (!connection)
        return;
    if (connection->link->link_flags & LINK_SLAVE) {
        RadioFrame *frame = connection->link->frame;
        uint32_t offset = (uint32_t)frame->clock_offset_high << 16;
        offset |= frame->clock_offset_low;
        lmp_emit_event(HCI_EVENT_CLOCK_OFFSET, "122", 0, handle, offset);
    } else {
        lmp_request(connection, opcode_only, LMP_CLOCK_OFFSET_REQUEST);
    }
}

/* A status callback can change the active connection, so the handle is resolved
 * again after it. Returns false if there was no such connection before. */
static bool begin_query(uint16_t opcode, unsigned handle, LmpConnection **connection)
{
    if (!lmp_by_handle(handle)) {
        HCI_COMMAND_STATUS(opcode, HCI_UNKNOWN_CONNECTION);
        return false;
    }
    HCI_COMMAND_STATUS(opcode, 0);
    *connection = lmp_by_handle(handle);
    if (!*connection)
        cpu_assert_debug();
    return true;
}

static void start_inquiry(uint16_t opcode, const uint8_t *parameters)
{
    HCI_COMMAND_STATUS(opcode, 0);
    uint32_t lap = bt_read24(parameters, 0);
    radio_start_inquiry((uint8_t *)&lap, parameters[3] * INQUIRY_UNIT_MS, parameters[4]);
}

static void complete_reply(uint16_t opcode, const uint8_t *address)
{
    hci_command_complete(opcode, "1A", 0, address);
}

/* The commands that the role machine of the link carries out. Returns false for
 * any other opcode. */
static bool forward_command(uint16_t opcode, const uint8_t *parameters)
{
    const AddressCommand *command = (const AddressCommand *)parameters;
    LmpRequest request;
    switch (opcode) {
        case HCI_ACCEPT_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            request.option = command->role;
            lmp_address_request(command->address, &request);
            return true;
        /* Copy both positive replies before acknowledging them to the host.
         * The address request uses the saved payload after the callback. */
        case HCI_LINK_KEY_REPLY:
            request.opcode = opcode;
            memcpy(request.key, command->key, sizeof request.key);
            break;
        case HCI_PIN_REPLY:
            request.opcode = opcode;
            request.pin.length = command->pin.length;
            memcpy(request.pin.data, command->pin.data, sizeof request.pin.data);
            break;
        case HCI_IO_CAPABILITY_REPLY:
            request.opcode = opcode;
            request.io.capability = command->io.capability;
            request.io.oob = command->io.oob;
            request.io.authentication = command->io.authentication;
            break;
        case HCI_LINK_KEY_NEGATIVE_REPLY:
        case HCI_PIN_REJECT:
        case HCI_USER_CONFIRMATION_REPLY:
            request.opcode = opcode;
            break;
        case HCI_AUTHENTICATION_REQUESTED:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            lmp_handle_request(parameters, &request);
            return true;
        case HCI_SET_CONNECTION_ENCRYPTION:
            HCI_COMMAND_STATUS(opcode, 0);
            request.opcode = opcode;
            request.option = parameters[2];
            lmp_handle_request(parameters, &request);
            return true;
        /* These replies supply only an opcode. The remaining bytes in
         * the request frame keep their previous contents. */
        case HCI_SEND_KEYPRESS_NOTIFICATION:
        case HCI_USER_PASSKEY_REPLY:
        case HCI_USER_CONFIRMATION_NEGATIVE_REPLY:
        case HCI_USER_PASSKEY_NEGATIVE_REPLY:
            request.opcode = opcode;
            lmp_address_request(command->address, &request);
            complete_reply(opcode, command->address);
            return true;
        default:
            return false;
    }
    complete_reply(opcode, command->address);
    lmp_address_request(command->address, &request);
    return true;
}

int classic_link_control(uint16_t opcode, uint8_t *parameters)
{
    const AddressCommand *command = (const AddressCommand *)parameters;
    LmpConnection *connection;
    unsigned handle;
    switch (opcode) {
        case HCI_INQUIRY:
            start_inquiry(opcode, parameters);
            return 1;
        case HCI_INQUIRY_CANCEL:
            hci_command_complete(opcode, opcode_only, 0);
            inquiry_cancel();
            hci_event(HCI_EVENT_INQUIRY_COMPLETE, opcode_only, 0);
            return 1;
        case HCI_CREATE_CONNECTION:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_page(false, command->address, command->page.repetition, 0);
            return 1;
        case HCI_REMOTE_NAME_REQUEST:
            HCI_COMMAND_STATUS(opcode, 0);
            lmp_remote_name(command->address, command->repetition);
            return 1;
        case HCI_READ_REMOTE_FEATURES:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            if (begin_query(opcode, handle, &connection))
                hci_event(HCI_EVENT_REMOTE_FEATURES, remote_feature_fields, 0, handle,
                          connection->features);
            return 1;
        case HCI_READ_REMOTE_EXTENDED_FEATURES:
            handle = bt_read16(parameters, 0) & HANDLE_MASK;
            if (begin_query(opcode, handle, &connection))
                hci_event(HCI_EVENT_REMOTE_EXTENDED_FEATURES, extended_features_fields, 0, handle,
                          1, 1, connection->extended_features);
            return 1;
        case HCI_READ_CLOCK_OFFSET:
            read_clock_offset(opcode, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        default:
            return forward_command(opcode, parameters);
    }
}

static inline void forward_request(LmpConnection *connection, const LmpRequest *request)
{
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    lmp_process(connection, NULL, &request->opcode);
}

void lmp_address_request(const uint8_t *address, const LmpRequest *request)
{
    forward_request(lmp_by_address(address), request);
}

void lmp_handle_request(const uint8_t *parameters, const LmpRequest *request)
{
    unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
    forward_request(lmp_by_handle(handle), request);
}
