#include "bluetooth/le_adv.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include <string.h>

void le_local_address(LeAddress *local, unsigned kind)
{
    local->kind = kind;
    switch (kind) {
        case LE_PUBLIC:
        case LE_PUBLIC_IDENTITY:
            memcpy(local->address, le_info.public_address, sizeof local->address);
            break;
        case LE_RANDOM:
        case LE_RANDOM_IDENTITY:
            memcpy(local->address, le_info.random_address, sizeof local->address);
            break;
    }
}

void le_adv_local(LeSlot *slot, LeAddress *local, unsigned kind)
{
    le_local_address(local, kind);
    le_control(slot, LE_SET_LOCAL, (unsigned)local->kind, local->address);
}
