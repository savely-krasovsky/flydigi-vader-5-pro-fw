#include "system/apps.h"
#include "driver/charger.h"
#include "reconstruction/ram.h"

const char dongle_name[] = "dongle";
static const char idle_app_name[] = "idle";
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

static int dongle_event(Application *app, SystemEvent *event)
{
    (void)app;
    if (event->type != EVENT_DEVICE || event->source != SOURCE_CHARGER)
        return 0;
    switch (event->device.code) {
        case CHARGE_START:
            controller.charge_status = CHARGE_STATUS_STARTED;
            break;
        case CHARGE_CLOSE:
            controller.charge_status = CHARGE_STATUS_CLOSED;
            break;
        case CHARGE_FULL:
            controller.charge_status = CHARGE_STATUS_FULL;
            break;
        case CHARGE_INPUT:
            post_otg(OTG_CONNECT);
            controller.charge_status = CHARGE_STATUS_INPUT;
            break;
        case CHARGE_KEEP:
            controller.charge_status = CHARGE_STATUS_KEEP;
            post_otg(OTG_DISCONNECT);
            break;
        case CHARGE_OFF:
            controller.charge_status = CHARGE_STATUS_OFF;
            break;
        default:
            controller.charge_status = CHARGE_STATUS_UNKNOWN;
            break;
    }
    return 0;
}

static int idle_transition(Application *app, AppState state, const Intent *intent)
{
    (void)app;
    if (state == APP_START && intent && intent->action == ACTION_IDLE)
        task_flush();
    return 0;
}

static int idle_event(Application *app, SystemEvent *event)
{
    (void)app;
    (void)event;
    return 0;
}

static const ApplicationOps dongle_ops = {dongle_transition, dongle_event};
static const ApplicationOps idle_app_ops = {idle_transition, idle_event};

REGISTER_APPLICATION(dongle_app) = {
    .state = APP_DESTROY,
    .action = ACTION_DONGLE,
    .name = dongle_name,
    .ops = &dongle_ops,
};

REGISTER_APPLICATION(idle_app) = {
    .state = APP_DESTROY,
    .action = ACTION_IDLE,
    .name = idle_app_name,
    .ops = &idle_app_ops,
};
