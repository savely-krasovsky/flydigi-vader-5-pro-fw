#include "app_charge.h"
#include "driver/p33.h"
#include "driver/regulator.h"
#include "power/battery.h"
#include "system/event.h"

/* A single missing supply sample changes the SPI reply. The debounced
 * charger events arrive later. Reinitialization clears only the flag
 * used by the user task and the Switch reports. */
static volatile uint8_t input_power, charge_active;

void charge_input_init(void)
{
    charge_active = 0;
}

void charge_input_power(uint8_t present)
{
    input_power = present;
    charge_active = present;
}

bool charger_input_present(void)
{
    return input_power;
}

bool charger_active(void)
{
    return charge_active;
}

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
    if (code == CHARGE_CLOSE) {
        p33_and_1byte(P3_ANA_KEEP, (uint8_t)~KEEP_PDIO);
        regulator_select(POWER_KEEP);
    }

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
