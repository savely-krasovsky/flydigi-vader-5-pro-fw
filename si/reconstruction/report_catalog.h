#ifndef SI_REPORT_CATALOG_H
#define SI_REPORT_CATALOG_H

#include "switch/calibration.h"
#include <stddef.h>
#include <stdint.h>

/* The BR23 merge pass addresses both USB report maps from the XInput
 * descriptor. The intervening constants remain in their owning drivers.
 * The Switch descriptor terminates the table on an odd byte boundary. */
typedef struct {
    uint8_t xinput_report_descriptor[120];
    uint8_t xinput_interfaces[130];
    SwitchFactory factory_defaults;
    uint8_t touch_report[196];
    uint8_t switch_report_descriptor[203];
} ReportCatalog;

_Static_assert(offsetof(ReportCatalog, xinput_interfaces) == 120 &&
                   offsetof(ReportCatalog, factory_defaults) == 250 &&
                   offsetof(ReportCatalog, touch_report) == 442 &&
                   offsetof(ReportCatalog, switch_report_descriptor) == 638,
               "BR23 report maps");

extern const ReportCatalog report_catalog;

#endif
