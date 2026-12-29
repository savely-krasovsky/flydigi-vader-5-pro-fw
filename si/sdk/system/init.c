#include "system/init.h"
#include "kernel/init.h"
#include "kernel/kernel.h"
#include "system/application.h"

int app_version_check(void)
{
    for (const VersionFunction *version = lib_version_begin; version < lib_version_end; ++version)
        (*version)(1);
    return 0;
}

static void run_initcalls(const StartupFunction *begin, const StartupFunction *end)
{
    for (const StartupFunction *service = begin; service < end; ++service)
        (*service)();
}

void app_core(void)
{
    app_version_check();
    run_initcalls(system_services, system_services_end);
    run_initcalls(storage_services, storage_services_end);
    board_init();
    run_initcalls(initcall_begin, initcall_end);
    run_initcalls(module_initcall_begin, module_initcall_end);
    run_initcalls(late_initcall_begin, late_initcall_end);
    application_start();

    TaskInbox inbox;
    for (;;)
        if (application_wait(&inbox.message) == MESSAGE_RECEIVED)
            application_message(&inbox.message);
}
