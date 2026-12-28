#include "driver/power_state.h"
#include "kernel/heap.h"

/* Publish each client after installing the callbacks and their context.
 * The reset request may return after an allocation failure. */
static ListHead *add(ListHead *head, void *context, const PowerOps *ops)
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

ListHead *power_add_client(void *context, const PowerOps *ops)
{
    return add(&power.clients, context, ops);
}

ListHead *power_add_system_client(void *context, const PowerOps *ops)
{
    return add(&power.system, context, ops);
}
