#include "switch/report.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "input/motion.h"
#include "kernel/heap.h"
#include "switch/report_input.h"
#include "switch/session_state.h"
#include "system/pacing.h"
#include "usb/endpoint.h"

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

void switch_send_standard(void)
{
    StandardPacket *packet = malloc(SWITCH_PACKET_CAPACITY);
    switch_session.hid_length = sizeof packet->report;
    hid_input_header(sizeof packet->report, &packet->header);
    const uint8_t *src = (const uint8_t *)&standard_report;
    uint8_t *out = (uint8_t *)packet;
    /* Latch IMU mode before the copy. Without motion the report keeps
     * all three samples from the template. */
    if (switch_session.imu_enabled) {
        for (unsigned i = 0; i < sizeof packet->report; ++i)
            out[sizeof packet->header + i] = src[i];
        motion_pack(out);
    } else {
        for (unsigned i = 0; i < sizeof packet->report; ++i)
            out[sizeof packet->header + i] = src[i];
    }
    switch_fill_input(&packet->report);
    if (switch_session.usb) {
        for (unsigned i = 0; i < sizeof packet->padding; ++i)
            packet->padding[i] = 0;
        packet->report.id = SWITCH_STANDARD;
        usb_send_report(out + sizeof packet->header, USB_PACKET_SIZE);
    } else {
        packet->report.id = SWITCH_STANDARD;
        hci_send_acl(out + 1, packet->header.acl_size[0] + 4);
        pacing_set_sent(pacing_state()->sent + 1);
    }
    free(packet);
}
