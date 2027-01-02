#ifndef SI_CLASSIC_DEVICE_H
#define SI_CLASSIC_DEVICE_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t repetition, enabled, length, packet_type;
    uint8_t *data;
} InquiryResponse;

typedef struct {
    uint8_t authentication : 1;
    uint8_t pin_type : 1;
    uint8_t inquiry_scan_type : 1;
    uint8_t page_scan_type : 1;
    uint8_t inquiry_mode : 2;
    uint8_t default_policy, tws_clock_adjust, tws_address;
    uint8_t drift, jitter, pin_length;
    char name[32], version[16];
    uint8_t pin[4];
    uint16_t supervision_timeout, page_timeout;
    uint16_t page_interval, page_window, inquiry_interval, inquiry_window;
    uint16_t accept_timeout, voice;
    uint32_t clock_base, tws_clock, device_class;
    uint8_t iac[3], supported_iac, current_iac;
    InquiryResponse response;
    uint32_t wait_connect;
    uint8_t local[6], remote[6];
} ClassicDevice;

_Static_assert(sizeof(InquiryResponse) == 8 && offsetof(InquiryResponse, data) == 4,
               "Extended inquiry response");
_Static_assert(sizeof(ClassicDevice) == 120 && offsetof(ClassicDevice, name) == 7 &&
                   offsetof(ClassicDevice, page_timeout) == 62 &&
                   offsetof(ClassicDevice, clock_base) == 76 &&
                   offsetof(ClassicDevice, device_class) == 84 &&
                   offsetof(ClassicDevice, response) == 96,
               "Classic device parameters");

extern ClassicDevice classic_device;

/* HCI opcodes of the controller and baseband group. */
enum HciBasebandCommand {
    HCI_SET_EVENT_FILTER = 0x0c05,
    HCI_READ_PIN_TYPE = 0x0c09,
    HCI_WRITE_PIN_TYPE = 0x0c0a,
    HCI_READ_STORED_KEY = 0x0c0d,
    HCI_WRITE_STORED_KEY = 0x0c11,
    HCI_DELETE_STORED_KEY = 0x0c12,
    HCI_WRITE_LOCAL_NAME = 0x0c13,
    HCI_READ_LOCAL_NAME = 0x0c14,
    HCI_READ_ACCEPT_TIMEOUT = 0x0c15,
    HCI_WRITE_ACCEPT_TIMEOUT = 0x0c16,
    HCI_WRITE_PAGE_TIMEOUT = 0x0c18,
    HCI_WRITE_SCAN_ENABLE = 0x0c1a,
    HCI_READ_PAGE_SCAN_ACTIVITY = 0x0c1b,
    HCI_WRITE_PAGE_SCAN_ACTIVITY = 0x0c1c,
    HCI_READ_INQUIRY_SCAN_ACTIVITY = 0x0c1d,
    HCI_WRITE_INQUIRY_SCAN_ACTIVITY = 0x0c1e,
    HCI_READ_AUTHENTICATION = 0x0c1f,
    HCI_WRITE_AUTHENTICATION = 0x0c20,
    HCI_READ_DEVICE_CLASS = 0x0c23,
    HCI_WRITE_DEVICE_CLASS = 0x0c24,
    HCI_READ_VOICE_SETTING = 0x0c25,
    HCI_WRITE_VOICE_SETTING = 0x0c26,
    HCI_READ_FLUSH_TIMEOUT = 0x0c27,
    HCI_WRITE_FLUSH_TIMEOUT = 0x0c28,
    HCI_READ_TRANSMIT_POWER = 0x0c2d,
    HCI_READ_SYNC_FLOW_CONTROL = 0x0c2e,
    HCI_WRITE_SYNC_FLOW_CONTROL = 0x0c2f,
    HCI_SET_HOST_FLOW_CONTROL = 0x0c31,
    HCI_HOST_BUFFER_SIZE = 0x0c33,
    HCI_HOST_COMPLETED_PACKETS = 0x0c35,
    HCI_READ_SUPERVISION_TIMEOUT = 0x0c36,
    HCI_WRITE_SUPERVISION_TIMEOUT = 0x0c37,
    HCI_READ_IAC_COUNT = 0x0c38,
    HCI_READ_CURRENT_IAC = 0x0c39,
    HCI_WRITE_CURRENT_IAC = 0x0c3a,
    HCI_SET_CHANNEL_CLASSIFICATION = 0x0c3f,
    HCI_WRITE_INQUIRY_SCAN_TYPE = 0x0c43,
    HCI_WRITE_INQUIRY_MODE = 0x0c45,
    HCI_READ_PAGE_SCAN_TYPE = 0x0c46,
    HCI_WRITE_PAGE_SCAN_TYPE = 0x0c47,
    HCI_WRITE_INQUIRY_RESPONSE = 0x0c52,
    HCI_READ_SIMPLE_PAIRING = 0x0c55,
    HCI_WRITE_SIMPLE_PAIRING = 0x0c56,
    HCI_READ_INQUIRY_POWER = 0x0c58,
    HCI_WRITE_LE_HOST_SUPPORT = 0x0c6d,
    /* Private to the BR23 host, which posts them to the controller task. */
    HCI_VENDOR_LMP_103 = 0x0cfc, /* Sends LMP_VENDOR_103, whose meaning is unknown. */
    HCI_VENDOR_CANCEL_PAGE = 0x0cfd,
    HCI_VENDOR_DISCONNECT = 0x0cfe,
};

#endif
