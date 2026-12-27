#ifndef SI_POWER_CLIENT_H
#define SI_POWER_CLIENT_H

#include "driver/power.h"
#include "system/heap.h"

/* Publish each client after installing the callbacks and their context.
 * The reset request may return after an allocation failure. */
static inline ListHead *power_client_add(ListHead *head, void *context, const PowerOps *ops)
{
    PowerClient *client = malloc(sizeof *client);
    if (!client) {
        power_reset();
        return NULL;
    }
    client->ops = ops;
    client->context = context;
    return list_add_tail(&client->link, head);
}

#endif
