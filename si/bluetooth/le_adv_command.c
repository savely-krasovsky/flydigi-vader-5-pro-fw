#pragma code_seg(".text.le.host")

#include "bluetooth/le_adv.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_service.h"
#include "system/assert.h"
#include <string.h>

enum { DISALLOWED = 12 };

static void le_adv_init(void)
{
    if (!advertising) {
        advertising = le_alloc_checked(sizeof *advertising);
        BR23_ASSERT(advertising);
    }
}

uint8_t le_adv_parameters(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    if (advertising->active)
        return DISALLOWED;
    memcpy(&advertising->parameters, parameters, sizeof advertising->parameters);
    return 0;
}

void le_adv_data(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    Advertiser *sender = advertising->sender;
    memset(&advertising->data, 0, sizeof advertising->data);
    advertising->data.length = parameters[0];
    memcpy(advertising->data.bytes, parameters + 1, parameters[0]);
    if (sender && sender->slot)
        le_control(sender->slot, LE_LOAD_ADV_DATA, parameters);
}

void le_scan_response(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    Advertiser *sender = advertising->sender;
    memset(&advertising->response, 0, sizeof advertising->response);
    advertising->response.length = parameters[0];
    memcpy(advertising->response.bytes, parameters + 1, parameters[0]);
    if (sender && sender->slot)
        le_control(sender->slot, LE_LOAD_SCAN_RESPONSE, parameters);
}

uint8_t le_adv_enable(void)
{
    if (!advertising)
        le_adv_init();
    if (advertising->sender)
        return DISALLOWED;
    Advertiser *sender = le_alloc_checked(sizeof *sender);
    if (!sender)
        return DISALLOWED;
    advertising->sender = sender;
    return le_start_advertiser(sender);
}
