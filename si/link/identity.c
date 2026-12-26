#include "link/identity.h"
#include "link/frame.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include <string.h>

enum { MAIN_FALLBACK = 0x7121, SI_VERSION = 0x3605 };

uint8_t identity_model(void)
{
    if (!controller.model_loaded)
        records_load_model();
    return controller.identity.model;
}

uint16_t main_version = MAIN_FALLBACK;

void identity_receive(const Frame *frame)
{
    const uint8_t *version = frame->identify.version;
    uint16_t reported = version[0] | (version[1] << 8);
    main_version = reported ? reported : MAIN_FALLBACK;
    uint8_t model = frame->identify.model;
    if (model <= MODEL_LAST && identity_model() != model) {
        controller.identity.model = model;
        records_write(RECORD_MODEL, &controller.identity, sizeof controller.identity);
    }
    memcpy(controller.serial, frame->identify.serial, sizeof controller.serial);

    Frame reply;
    frame_init(&reply, IDENTIFY);
    reply.identity.version[0] = SI_VERSION & 0xff;
    reply.identity.version[1] = SI_VERSION >> 8;
    reply.identity.ready = 0;
    frame_send(&reply);
}
