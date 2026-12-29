#include "apps/gamepad/link/identity.h"
#include "base/state.h"
#include "include_lib/btstack/product.h"
#include "apps/gamepad/link/frame.h"
#include "apps/gamepad/settings/settings.h"
#include <string.h>

MODULE_STATE uint8_t main_serial_number[SERIAL_SIZE];
MODULE_STATE uint16_t version_of_main = MAIN_FALLBACK;

uint8_t identity_model(void)
{
    return settings_model();
}

void identity_receive(const Frame *frame)
{
    const uint8_t *version = frame->identify.version;
    uint16_t reported = (uint16_t)(version[0] | (version[1] << 8));
    version_of_main = MAIN_FALLBACK;
    if (reported)
        version_of_main = reported;

    uint8_t model = frame->identify.model;
    if (model <= MODEL_LAST)
        settings_save_model(model);
    memcpy(main_serial_number, frame->identify.serial, sizeof main_serial_number);

    Frame reply;
    frame_init(&reply, IDENTIFY);
    reply.identity.version[0] = SI_VERSION & 0xff;
    reply.identity.version[1] = SI_VERSION >> 8;
    reply.identity.ready = 0;
    frame_send(&reply);
}

const uint8_t *main_serial(void)
{
    return main_serial_number;
}

uint16_t main_version(void)
{
    return version_of_main;
}
