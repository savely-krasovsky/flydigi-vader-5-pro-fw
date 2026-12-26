#include "driver/power.h"
#include "driver/p33.h"

PowerState power;

void watchdog_set(uint8_t value)
{
    p33_write(P3_WDT_CON, value);
}

uint32_t power_timeout(ListHead *head)
{
    uint32_t limit = UINT32_MAX;
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (!client->ops || !client->ops->timeout)
            continue;
        uint32_t usec = client->ops->timeout(client->context);
        if (!usec)
            return 0;
        if (usec < limit)
            limit = usec;
    }
    return limit == UINT32_MAX ? 0 : limit;
}

void power_suspend(ListHead *head, uint32_t usec)
{
    /* Every client gets to prepare before any clocks are suspended. */
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->prepare)
            client->ops->prepare(client->context);
    }
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->suspend)
            client->ops->suspend(client->context, usec);
    }
}

void power_resume(uint32_t usec)
{
    power.suspended = 0;
    ListHead *link = power.system.next;
    while (link != &power.system) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops)
            client->ops->resume(client->context, usec);
    }
}

void power_resume_clients(uint32_t usec)
{
    power.suspended = 0;
    /* Clients can remove themselves in a callback. Resume all of them
     * before running any of the second-stage callbacks. */
    ListHead *link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->resume)
            client->ops->resume(client->context, usec);
    }
    link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->finish)
            client->ops->finish(client->context, usec);
    }
}
