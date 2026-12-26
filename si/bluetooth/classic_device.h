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

#endif
