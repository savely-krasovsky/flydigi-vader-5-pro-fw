#ifndef SI_USB_REPORTS_H
#define SI_USB_REPORTS_H

#include <stdint.h>

extern const uint8_t hid_interface[32], xinput_interfaces[130];

extern const uint8_t vibration_capabilities[8];
extern const uint8_t hid_input_reply[9];
extern const uint8_t input_capabilities[20];
extern const uint8_t xinput_compatible_id[40];
extern const uint8_t hid_feature_reply[64];
extern const uint8_t xinput_report_descriptor[120];
extern const uint8_t switch_report_descriptor[203];

#endif
