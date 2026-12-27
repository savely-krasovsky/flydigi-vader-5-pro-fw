#ifndef SI_REPORT_CATALOG_H
#define SI_REPORT_CATALOG_H

#include "switch/calibration.h"
#include "bluetooth/inquiry_data.h"
#include <stddef.h>
#include <stdint.h>

/* The BR23 merge pass addresses both USB report maps from the XInput
 * descriptor. The intervening constants remain in their owning drivers.
 * Inquiry responses, the MCU checksum and the AES S-box follow on
 * an odd byte boundary, with no padding after the Switch descriptor. */
typedef struct {
    uint8_t xinput_report_descriptor[120];
    uint8_t xinput_interfaces[130];
    SwitchFactory factory_defaults;
    uint8_t touch_report[196];
    uint8_t switch_report_descriptor[203];
    DeviceResponse xbox_response;
    NameResponse blank_response, gamepad_response, switch_response;
    uint8_t crc8_table[256];
    uint8_t sbox[256];
} ReportCatalog;

_Static_assert(offsetof(ReportCatalog, xinput_interfaces) == 120 &&
                   offsetof(ReportCatalog, factory_defaults) == 250 &&
                   offsetof(ReportCatalog, touch_report) == 442 &&
                   offsetof(ReportCatalog, switch_report_descriptor) == 638 &&
                   offsetof(ReportCatalog, xbox_response) == 841 &&
                   offsetof(ReportCatalog, crc8_table) == 1865 &&
                   offsetof(ReportCatalog, sbox) == 2121,
               "BR23 report maps");

extern const ReportCatalog report_catalog;

#endif
