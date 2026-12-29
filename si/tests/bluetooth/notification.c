/* Format the test sensor report as an ATT Handle Value Notification. */
#include "include_lib/btstack/notification.h"
#include <string.h>

const uint8_t *sample_notification(uint16_t handle, uint32_t report, uint16_t mean)
{
    static uint8_t packet[9];

    packet[0] = ATT_NOTIFY;
    memcpy(packet + 1, &handle, sizeof handle);
    memcpy(packet + 3, &report, sizeof report);
    memcpy(packet + 7, &mean, sizeof mean);
    return packet;
}
