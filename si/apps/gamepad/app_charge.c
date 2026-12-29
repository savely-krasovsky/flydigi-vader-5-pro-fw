#include "apps/gamepad/app_charge.h"
#include "apps/gamepad/power/battery.h"
#include "system/event.h"

static const char otg_port[] = "s:0";

static void post_otg(unsigned code)
{
    /* The queue copies the complete record, including padding. */
    SystemEvent event = {.type = 0};
    event.type = EVENT_DEVICE;
    event.source = SOURCE_OTG;
    event.device.code = code;
    event.device.value = (int)otg_port;
    event_post(&event);
}

void charger_notify(ChargeEvent code)
{
    SystemEvent event;
    event.type = EVENT_DEVICE;
    event.source = SOURCE_CHARGER;
    event.device.code = code;
    event.device.value = 0;
    event_post(&event);
}

/* A connect event precedes the new charge status. A disconnect event
 * follows it. The OTG listener can observe the status in either case. */
void app_charge_event(ChargeEvent code)
{
    switch (code) {
        case CHARGE_START:
            battery_set_charge_status(CHARGE_STATUS_STARTED);
            break;
        case CHARGE_CLOSE:
            battery_set_charge_status(CHARGE_STATUS_CLOSED);
            break;
        case CHARGE_FULL:
            battery_set_charge_status(CHARGE_STATUS_FULL);
            break;
        case CHARGE_INPUT:
            post_otg(OTG_CONNECT);
            battery_set_charge_status(CHARGE_STATUS_INPUT);
            break;
        case CHARGE_KEEP:
            battery_set_charge_status(CHARGE_STATUS_KEEP);
            post_otg(OTG_DISCONNECT);
            break;
        case CHARGE_OFF:
            battery_set_charge_status(CHARGE_STATUS_OFF);
            break;
        default:
            battery_set_charge_status(CHARGE_STATUS_UNKNOWN);
            break;
    }
}
