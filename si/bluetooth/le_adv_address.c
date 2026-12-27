#include "bluetooth/le_adv.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_control.h"
#include "system/fault.h"
#include <string.h>

void le_directed_peer(Advertiser *sender)
{
    if (!advertising)
        goto missing;
    const AdvParameters *params = &advertising->parameters;
    if (params->mode != LE_ADV_DIRECTED_HIGH && params->mode != LE_ADV_DIRECTED_LOW)
        return;
    sender->peer.kind = params->peer.kind;
    memcpy(sender->peer.address, params->peer.address, sizeof sender->peer.address);
    bt_format_address(sender->peer.address);
    if (!advertising)
        goto missing;
    unsigned local = advertising->parameters.address_kind;
    if (local >= LE_PUBLIC_IDENTITY && local <= LE_RANDOM_IDENTITY)
        sender->peer.kind = local;
    le_control(sender->slot, LE_SET_PEER, (unsigned)sender->peer.kind, sender->peer.address);
    le_control(sender->slot, LE_SET_FILTER_ADDRESS, (unsigned)sender->peer.kind,
               sender->peer.address);
    return;

missing:
    cpu_assert_debug();
    for (;;) {
    }
}
