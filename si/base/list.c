#include "base/list.h"

ListHead *list_add_tail(ListHead *entry, ListHead *head)
{
    ListHead *previous = head->previous;
    head->previous = entry;
    entry->next = head;
    entry->previous = previous;
    previous->next = entry;
    return entry;
}

ListHead *list_detach(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    next->previous = previous;
    previous->next = next;
    entry->previous = entry->next = entry;
    return entry;
}
