#include "base/list.h"

void list_add_tail(ListHead *entry, ListHead *head)
{
    ListHead *previous = head->previous;
    head->previous = entry;
    entry->next = head;
    entry->previous = previous;
    previous->next = entry;
}
