#include "link/identity.h"
#include "reconstruction/startup.h"
#include "link/frame.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include <string.h>

static ModelRecord *model_record(void)
{
    if (!controller.model_loaded)
        records_load_model();
    return &controller.identity;
}

uint8_t identity_model(void)
{
    return model_record()->model;
}

void identity_receive(const Frame *frame)
{
    const uint8_t *version = frame->identify.version;
    uint16_t reported = version[0] | (version[1] << 8);
    startup.runtime.main_version = MAIN_FALLBACK;
    if (reported)
        startup.runtime.main_version = reported;

    uint8_t model = frame->identify.model;
    if (model <= MODEL_LAST) {
        ModelRecord *record = model_record();
        if (record->model != model) {
            record->model = model;
            records_write(RECORD_MODEL, record, sizeof *record);
        }
    }
    memcpy(controller.serial, frame->identify.serial, sizeof controller.serial);

    Frame reply;
    frame_init(&reply, IDENTIFY);
    reply.identity.version[0] = SI_VERSION & 0xff;
    reply.identity.version[1] = SI_VERSION >> 8;
    reply.identity.ready = 0;
    frame_send(&reply);
}
