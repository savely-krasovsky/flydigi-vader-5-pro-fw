#include "base/list.h"

ListHead *list_add_tail(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
    return entry;
}

void list_join(ListHead *next, ListHead *previous)
{
    next->previous = previous;
    previous->next = next;
}

ListHead *list_detach(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    next->previous = previous;
    previous->next = next;
    entry->previous = entry->next = entry;
    return entry;
}
