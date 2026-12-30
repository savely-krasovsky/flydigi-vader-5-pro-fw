#include "base/list.h"

ListHead *list_link_tail(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
    return entry;
}

void list_join(ListHead *next, ListHead *previous)
{
    list_connect(next, previous);
}

ListHead *list_detach(ListHead *entry)
{
    list_unlink(entry);
    return entry;
}
