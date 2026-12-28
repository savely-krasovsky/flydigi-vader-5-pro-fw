#include "profile/report.h"
#include "bluetooth/notification.h"
#include "profile/flashplay_state.h"
#include "profile/mapper.h"
#include "system/connection.h"
#include "system/pacing.h"
#include <string.h>

typedef struct {
    uint8_t x, middle, y;
} Coordinate;

typedef struct {
    uint8_t axes[4], buttons[2], triggers[2], extra, system, reserved;
    Coordinate gyro, origin;
    uint8_t flags, marker, end;
} DirectReport;

_Static_assert(sizeof(DirectReport) == 20 && offsetof(DirectReport, buttons) == 4 &&
                   offsetof(DirectReport, triggers) == 6 && offsetof(DirectReport, gyro) == 11 &&
                   offsetof(DirectReport, origin) == 14 && offsetof(DirectReport, flags) == 17,
               "Direct input report");

/* The gyro pair is signed. The anchor uses unsigned screen coordinates.
 * Each field contributes twelve bits, with the middle byte shared. */
static inline Coordinate pack_origin(uint16_t x, uint16_t y)
{
    return (Coordinate){x, ((x >> 8) & 15) | ((uint32_t)(int16_t)y << 4), y >> 4};
}

static inline Coordinate pack_gyro(int16_t x, int16_t y)
{
    return (Coordinate){x, (((uint16_t)x >> 8) & 15) | ((uint32_t)y << 4), y >> 4};
}

void flashplay_send(const uint8_t *data, unsigned length)
{
    if (!connection_state()->interrupt_state ||
        pacing_state()->le_outstanding >= FLASHPLAY_PENDING_LIMIT)
        return;
    flashplay_state.idle = 0;
    pacing_set_le_outstanding(pacing_state()->le_outstanding + 1);
    att_notify_input(data, length);
}

void flashplay_send_direct(void)
{
    const FlashplayInput *input = &flashplay_state.input;
    /* Buttons belong to the sample preceding the two ROM copies.
     * The gyro and anchor can change during those transfers. */
    uint32_t buttons = input->buttons;
    DirectReport report;
    memcpy(report.axes, input->axes, sizeof report.axes);
    report.buttons[0] = buttons;
    report.buttons[1] = buttons >> 8;
    memcpy(report.triggers, input->triggers, sizeof report.triggers);
    report.extra = (buttons >> 24) & 0x7f;
    report.system = buttons >> 16;
    report.reserved = 0;
    report.gyro = pack_gyro(input->gyro_x, input->gyro_y);

    const MotionAnchor *anchor = &mapper.state.anchor;
    Coordinate position = {0, 0, 0};
    uint8_t flags = 0;
    if (anchor->locked == 1) {
        position = pack_origin(anchor->x, anchor->y);
        flags = anchor->pressed == 1 ? 3 : 1;
    }
    report.origin = position;
    report.flags = flags;
    report.marker = 0xfe;
    report.end = 0;
    flashplay_send((const uint8_t *)&report, sizeof report);
}
