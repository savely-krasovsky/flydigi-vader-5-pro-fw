#include "profile/report.h"
#include "bluetooth/notification.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { MAX_PENDING = 5 };

static uint8_t touch_delay = 30;

typedef struct {
    uint8_t x, middle, y;
} Coordinate;

typedef struct {
    uint8_t axes[4], buttons[2], triggers[2], extra, system, reserved;
    Coordinate gyro, origin;
    uint8_t flags, marker, end;
} DirectReport;

_Static_assert(sizeof(DirectReport) == 20 && offsetof(DirectReport, gyro) == 11 &&
                   offsetof(DirectReport, flags) == 17,
               "Direct input report");

static Coordinate pack(uint16_t x, uint16_t y)
{
    return (Coordinate){x, ((x >> 8) & 15) | (y << 4), y >> 4};
}

void flashplay_send(const uint8_t *data, unsigned length)
{
    if (!controller.interrupt_state || controller.le_outstanding >= MAX_PENDING)
        return;
    controller.le_idle = 0;
    controller.le_outstanding++;
    att_notify_input(data, length);
}

void flashplay_send_direct(void)
{
    const FlashplayInput *input = &controller.flashplay_input;
    uint32_t buttons = input->buttons;
    DirectReport report = {.buttons = {buttons, buttons >> 8},
                           .extra = (buttons >> 24) & 0x7f,
                           .system = buttons >> 16,
                           .gyro = pack(input->gyro_x, input->gyro_y),
                           .marker = 0xfe};
    memcpy(report.axes, input->axes, sizeof report.axes);
    memcpy(report.triggers, input->triggers, sizeof report.triggers);
    const MappingState *state = &controller.mapping;
    if (state->anchor.locked == 1) {
        report.origin = pack(state->anchor.x, state->anchor.y);
        report.flags = state->anchor.pressed == 1 ? 3 : 1;
    }
    flashplay_send((const uint8_t *)&report, sizeof report);
}

void flashplay_send_touch(const uint8_t *report)
{
    if (touch_delay) {
        touch_delay--;
        return;
    }
    if (controller.le_outstanding >= MAX_PENDING)
        return;
    controller.le_idle = 0;
    controller.le_outstanding++;
    att_notify_touch(report, TOUCH_REPORT_SIZE);
}
