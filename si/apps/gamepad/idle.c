#include "apps/gamepad/include/app_action.h"
#include "system/apps.h"

static const char idle_app_name[] = "idle";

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

static const ApplicationOps idle_app_ops = {idle_transition, idle_event};

REGISTER_APPLICATION(idle_app) = {
    .state = APP_DESTROY,
    .action = ACTION_IDLE,
    .name = idle_app_name,
    .ops = &idle_app_ops,
};
