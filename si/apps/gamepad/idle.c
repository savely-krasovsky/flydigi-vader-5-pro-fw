#include "apps/gamepad/include/app_action.h"
#include "kernel/message.h"
#include "system/app_core.h"

static const char idle_app_name[] = "idle";

static int idle_transition(struct application *app, enum app_state state, struct intent *intent)
{
    (void)app;
    if (state == APP_STA_START && intent && intent->action == ACTION_IDLE)
        task_flush();
    return 0;
}

static int idle_event(struct application *app, struct sys_event *event)
{
    (void)app;
    (void)event;
    return 0;
}

static const struct application_operation idle_app_ops = {
    .state_machine = idle_transition,
    .event_handler = idle_event,
};

REGISTER_APPLICATION(idle_app) = {
    .state = APP_STA_DESTROY,
    .action = ACTION_IDLE,
    .name = idle_app_name,
    .ops = &idle_app_ops,
};
