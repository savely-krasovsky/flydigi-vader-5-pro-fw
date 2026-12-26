#include "bluetooth/classic_device.h"
#include "reconstruction/literals.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include "system/heap.h"
#include <string.h>

/* The BR23 controller retains the earlier family name in its defaults. */
ClassicDevice classic_device = {
    .drift = 250,
    .jitter = 10,
    .name = "JL-BR22",
    .version = "br22xx\x11\x22\x33\x44\x55\x66\xaa\xbb",
    .supervision_timeout = 8000,
    .page_timeout = 8000,
    .response = {.repetition = 1, .enabled = 1, .packet_type = 3},
    .local = {0xcb, 0x35, 0x3a, 0x53, 0x98, 0xd7},
    .remote = {0x80, 0xba, 0xa3, 0x28, 0x97, 0xad},
};

static const char local_name_fields[] = "1C248";

static void write_local_name(const uint8_t *name)
{
    uint16_t length = strlen((const char *)name) + 1;
    if (length > sizeof classic_device.name) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memcpy(classic_device.name, name, length);
}

static void read_local_name(uint16_t opcode)
{
    enum { NAME_LENGTH = 248 };
    char *name = malloc(NAME_LENGTH);
    if (!name) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(name, 0, NAME_LENGTH);
    memcpy(name, classic_device.name, strlen(classic_device.name));
    hci_command_complete(opcode, local_name_fields, 0, name);
    free(name);
}

static void write_inquiry_response(const uint8_t *fields)
{
    enum { CAPACITY = 128 };
    uint8_t length = 0;
    while (fields[length])
        length += fields[length] + 1;
    if (length > CAPACITY) {
        cpu_assert_debug();
        for (;;) {
        }
    }

    InquiryResponse *response = &classic_device.response;
    response->length = length;
    response->packet_type = length >= 17 ? 10 : 3;
    if (!response->data)
        response->data = malloc(CAPACITY);
    if (!response->data) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    /* The controller clears just the first word on reuse. */
    memset(response->data, 0, sizeof(uint32_t));
    memcpy(response->data, fields, length);
}

static void host_buffer_size(const uint8_t *parameters)
{
    HostBufferSize *host = &hci_info.host;
    memcpy(host->acl_size, parameters, 2);
    host->sco_size[0] = parameters[2];
    host->sco_size[1] = 0;
    memcpy(host->acl_packets, parameters + 3, 2);
    memcpy(host->sco_packets, parameters + 5, 2);
}

int classic_baseband_command(uint16_t opcode, uint8_t *parameters)
{
    switch (opcode) {
        case 0x0c05: /* Set event filter */
        case 0x0c11: /* Write stored link key */
        case 0x0c3a: /* Write current IAC LAP */
        case 0x0c3f: /* Set AFH host channel classification */
        case 0x0c6d: /* Write LE host support */
            break;
        case 0x0c09:
            hci_command_complete(opcode, literals.opcode_reason, 0, classic_device.pin_type);
            return 1;
        case 0x0c0a:
            classic_device.pin_type = parameters[0];
            break;
        case 0x0c0d:
            hci_command_complete(opcode, literals.byte_two_words, 0, 0, 0);
            return 1;
        case 0x0c12:
            hci_command_complete(opcode, literals.byte_word_fields, 0, 0);
            return 1;
        case 0x0c13:
            write_local_name(parameters);
            break;
        case 0x0c14:
            read_local_name(opcode);
            return 1;
        case 0x0c15:
            /* This read also stores the two parameter bytes. */
            classic_device.accept_timeout = bt_read16(parameters, 0);
            hci_command_complete(opcode, literals.byte_word_fields, 0,
                                 classic_device.accept_timeout);
            return 1;
        case 0x0c16:
            classic_device.accept_timeout = bt_read16(parameters, 0);
            break;
        case 0x0c18:
            classic_device.page_timeout = bt_read16(parameters, 0);
            break;
        case 0x0c1a:
            hci_command_complete(opcode, opcode_only, 0);
            lmp_scan_enable(parameters[0]);
            return 1;
        case 0x0c1b:
            hci_command_complete(opcode, literals.byte_two_words, 0, classic_device.page_interval,
                                 classic_device.page_window);
            return 1;
        case 0x0c1c:
            classic_device.page_interval = bt_read16(parameters, 0);
            classic_device.page_window = bt_read16(parameters, 2);
            break;
        case 0x0c1d:
            hci_command_complete(opcode, literals.byte_two_words, 0,
                                 classic_device.inquiry_interval, classic_device.inquiry_window);
            return 1;
        case 0x0c1e:
            classic_device.inquiry_interval = bt_read16(parameters, 0);
            classic_device.inquiry_window = bt_read16(parameters, 2);
            break;
        case 0x0c1f:
            hci_command_complete(opcode, literals.opcode_reason, 0, classic_device.authentication);
            return 1;
        case 0x0c20:
            classic_device.authentication = parameters[0];
            break;
        case 0x0c23:
            hci_command_complete(opcode, literals.device_class_fields, 0,
                                 classic_device.device_class);
            return 1;
        case 0x0c24:
            classic_device.device_class = bt_join24(parameters[0], parameters[1], parameters[2]);
            break;
        case 0x0c25:
            hci_command_complete(opcode, literals.opcode_reason, 0, classic_device.voice);
            return 1;
        case 0x0c26:
            classic_device.voice = bt_read16(parameters, 0);
            break;
        case 0x0c27:
        case 0x0c28:
        case 0x0c37:
            hci_command_complete(opcode, literals.byte_handle_fields, 0, bt_read16(parameters, 0));
            return 1;
        case 0x0c2d:
            hci_command_complete(opcode, literals.status_fields, 0, bt_read16(parameters, 0), 8);
            return 1;
        case 0x0c2e:
        case 0x0c2f:
        case 0x0c31:
            return 1;
        case 0x0c33:
            host_buffer_size(parameters);
            break;
        case 0x0c36:
            hci_command_complete(opcode, literals.byte_handle_word, 0, bt_read16(parameters, 0), 0);
            return 1;
        case 0x0c38:
            hci_command_complete(opcode, literals.opcode_reason, 0, classic_device.supported_iac);
            return 1;
        case 0x0c39:
            /* The encoder receives the IAC address as its three-byte scalar. */
            hci_command_complete(opcode, literals.inquiry_access_fields, 0,
                                 classic_device.current_iac, (uintptr_t)classic_device.iac);
            return 1;
        case 0x0c43:
            classic_device.inquiry_scan_type = parameters[0];
            break;
        case 0x0c45:
            classic_device.inquiry_mode = parameters[0];
            break;
        case 0x0c46:
            hci_command_complete(opcode, opcode_only, 0, classic_device.page_scan_type);
            return 1;
        case 0x0c47:
            classic_device.page_scan_type = parameters[0];
            break;
        case 0x0c52:
            write_inquiry_response(parameters + 1);
            break;
        case 0x0c55:
            hci_command_complete(opcode, literals.opcode_reason, 0, hci_info.features[1][0] & 1);
            return 1;
        case 0x0c56:
            if (parameters[0])
                hci_info.features[1][0] |= 1;
            else
                hci_info.features[1][0] &= ~1u;
            break;
        case 0x0c58:
            hci_command_complete(opcode, literals.opcode_reason, 0, 0);
            return 1;
        default:
            return 0;
    }
    hci_command_complete(opcode, opcode_only, 0);
    return 1;
}
