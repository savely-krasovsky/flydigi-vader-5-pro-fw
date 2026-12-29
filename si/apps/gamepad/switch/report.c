#include "apps/gamepad/switch/report.h"
#include "kernel/heap.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/hid_input.h"
#include "apps/gamepad/feedback/rumble.h"
#include "apps/gamepad/switch/motion.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/report_input.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/cable.h"
#include "system/pacing.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
#include "usb/endpoint.h"
#include "apps/gamepad/usb/hid.h"

typedef struct {
    HidInputHeader header;
    SwitchReport report;
    uint8_t padding[USB_PACKET_SIZE - sizeof(SwitchReport)];
} StandardPacket;

_Static_assert(sizeof(StandardPacket) == 74 && offsetof(StandardPacket, padding) == 59,
               "USB standard report");

const SwitchReport standard_report = {
    .id = SWITCH_STANDARD,
    .timestamp = 0xca,
    .battery = 0x60,
    .input = {.left_stick = {0x50, 0xf7, 0x7e}, .right_stick = {0x4b, 0x18, 0x7a}},
    .vibration = 9};

void switch_send_input(SwitchSession *session)
{
    StandardPacket *packet = malloc(SWITCH_PACKET_CAPACITY);
    session->hid_length = sizeof packet->report;
    hid_input_header(sizeof packet->report, &packet->header);
    const uint8_t *src = (const uint8_t *)&standard_report;
    uint8_t *out = (uint8_t *)packet;
    /* Latch IMU mode before the copy. Without motion the report keeps
     * all three samples from the template. */
    if (session->imu_enabled) {
        for (unsigned i = 0; i < sizeof packet->report; ++i)
            out[sizeof packet->header + i] = src[i];
        motion_pack(out);
    } else {
        for (unsigned i = 0; i < sizeof packet->report; ++i)
            out[sizeof packet->header + i] = src[i];
    }
    switch_fill_input(&packet->report);
    if (session->usb) {
        for (unsigned i = 0; i < sizeof packet->padding; ++i)
            packet->padding[i] = 0;
        packet->report.id = SWITCH_STANDARD;
        usb_send_report(out + sizeof packet->header, USB_PACKET_SIZE);
    } else {
        packet->report.id = SWITCH_STANDARD;
        hci_send_acl(out + 1, packet->header.acl_size[0] + SWITCH_ACL_HEADER);
        pacing_set_sent(pacing_state()->sent + 1);
    }
    free(packet);
}

typedef struct {
    HidInputHeader header;
    SwitchReport report;
    uint8_t mcu[MCU_DATA_SIZE];
    uint8_t checksum;
} ExtendedPacket;

_Static_assert(sizeof(ExtendedPacket) == 372 && offsetof(ExtendedPacket, mcu) == 59,
               "HID extended report");

enum { EXTENDED_CAPACITY = 400 };

/* CRC-8, polynomial x^8 + x^2 + x + 1, MSB first. */
static const uint8_t crc8_table[256] = {
    0x00, 0x07, 0x0e, 0x09, 0x1c, 0x1b, 0x12, 0x15, 0x38, 0x3f, 0x36, 0x31, 0x24, 0x23, 0x2a, 0x2d,
    0x70, 0x77, 0x7e, 0x79, 0x6c, 0x6b, 0x62, 0x65, 0x48, 0x4f, 0x46, 0x41, 0x54, 0x53, 0x5a, 0x5d,
    0xe0, 0xe7, 0xee, 0xe9, 0xfc, 0xfb, 0xf2, 0xf5, 0xd8, 0xdf, 0xd6, 0xd1, 0xc4, 0xc3, 0xca, 0xcd,
    0x90, 0x97, 0x9e, 0x99, 0x8c, 0x8b, 0x82, 0x85, 0xa8, 0xaf, 0xa6, 0xa1, 0xb4, 0xb3, 0xba, 0xbd,
    0xc7, 0xc0, 0xc9, 0xce, 0xdb, 0xdc, 0xd5, 0xd2, 0xff, 0xf8, 0xf1, 0xf6, 0xe3, 0xe4, 0xed, 0xea,
    0xb7, 0xb0, 0xb9, 0xbe, 0xab, 0xac, 0xa5, 0xa2, 0x8f, 0x88, 0x81, 0x86, 0x93, 0x94, 0x9d, 0x9a,
    0x27, 0x20, 0x29, 0x2e, 0x3b, 0x3c, 0x35, 0x32, 0x1f, 0x18, 0x11, 0x16, 0x03, 0x04, 0x0d, 0x0a,
    0x57, 0x50, 0x59, 0x5e, 0x4b, 0x4c, 0x45, 0x42, 0x6f, 0x68, 0x61, 0x66, 0x73, 0x74, 0x7d, 0x7a,
    0x89, 0x8e, 0x87, 0x80, 0x95, 0x92, 0x9b, 0x9c, 0xb1, 0xb6, 0xbf, 0xb8, 0xad, 0xaa, 0xa3, 0xa4,
    0xf9, 0xfe, 0xf7, 0xf0, 0xe5, 0xe2, 0xeb, 0xec, 0xc1, 0xc6, 0xcf, 0xc8, 0xdd, 0xda, 0xd3, 0xd4,
    0x69, 0x6e, 0x67, 0x60, 0x75, 0x72, 0x7b, 0x7c, 0x51, 0x56, 0x5f, 0x58, 0x4d, 0x4a, 0x43, 0x44,
    0x19, 0x1e, 0x17, 0x10, 0x05, 0x02, 0x0b, 0x0c, 0x21, 0x26, 0x2f, 0x28, 0x3d, 0x3a, 0x33, 0x34,
    0x4e, 0x49, 0x40, 0x47, 0x52, 0x55, 0x5c, 0x5b, 0x76, 0x71, 0x78, 0x7f, 0x6a, 0x6d, 0x64, 0x63,
    0x3e, 0x39, 0x30, 0x37, 0x22, 0x25, 0x2c, 0x2b, 0x06, 0x01, 0x08, 0x0f, 0x1a, 0x1d, 0x14, 0x13,
    0xae, 0xa9, 0xa0, 0xa7, 0xb2, 0xb5, 0xbc, 0xbb, 0x96, 0x91, 0x98, 0x9f, 0x8a, 0x8d, 0x84, 0x83,
    0xde, 0xd9, 0xd0, 0xd7, 0xc2, 0xc5, 0xcc, 0xcb, 0xe6, 0xe1, 0xe8, 0xef, 0xfa, 0xfd, 0xf4, 0xf3,
};

void switch_send_extended(const SwitchSession *session)
{
    ExtendedPacket *packet = malloc(EXTENDED_CAPACITY);
    hid_input_header(sizeof *packet - sizeof packet->header, &packet->header);
    const uint8_t *src = (const uint8_t *)&standard_report;
    uint8_t *out = (uint8_t *)packet;
    for (unsigned i = 0; i < sizeof packet->report; ++i)
        out[sizeof packet->header + i] = src[i];
    packet->report.id = SWITCH_EXTENDED;
    switch_fill_input(&packet->report);
    motion_pack(out);
    const uint8_t *mcu = (const uint8_t *)&session->mcu;
    for (unsigned i = 0; i < sizeof packet->mcu; ++i)
        packet->mcu[i] = mcu[i];
    uint8_t crc = 0;
    for (unsigned i = 0; i < sizeof packet->mcu; i++)
        crc = crc8_table[crc ^ packet->mcu[i]];
    packet->checksum = crc;
    packet->report.id = SWITCH_EXTENDED;
    hci_send_acl(out + 1, sizeof *packet - 1);
    pacing_set_sent(pacing_state()->sent + 1);
    report_set_timeout(PACING_TIMEOUT);
    free(packet);
}

static const uint8_t address_reply[USB_PACKET_SIZE] = {
    HANDSHAKE_REPLY, HANDSHAKE_ADDRESS, 0, 3, 0x92, 0x5b, 0, 0xff, 0xff, 0xff};

void switch_send_address(SwitchSession *session)
{
    enum { ADDRESS_OFFSET = 4 };
    rumble_set_motor(MOTOR_LEFT, 0);
    rumble_set_motor(MOTOR_RIGHT, 0);
    cable_set_phase(CABLE_ADDRESS_SENT);
    uint8_t *reply = gamepad_work_report()->bytes;
    for (unsigned i = 0; i < sizeof address_reply; i++)
        reply[i] = address_reply[i];
    for (unsigned i = 0; i < sizeof peers_state()->local_address; i++)
        reply[ADDRESS_OFFSET + i] = peers_state()->local_address[i];
    session->report_id = SWITCH_STANDARD;
    usb_send_report(reply, USB_PACKET_SIZE);
}
