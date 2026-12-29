#include "system/apps.h"

void app_main(void)
{
    Intent intent = {.name = dongle_name, .action = ACTION_DONGLE};
    application_submit(&intent);
}
