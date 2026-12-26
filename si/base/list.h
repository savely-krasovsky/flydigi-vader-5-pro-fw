#ifndef SI_BASE_LIST_H
#define SI_BASE_LIST_H

/* Circular lists with a common two-pointer link. The scheduler has its
 * own list type with a sort key, cursor and owner. */
typedef struct ListHead ListHead;
struct ListHead {
    ListHead *next, *previous;
};

_Static_assert(sizeof(ListHead) == 8, "list head");

/* The power manager and the link layer each expose a tail insertion
 * entry point. Queue operations also use this inside a critical section. */
static inline void list_insert_tail(ListHead *entry, ListHead *head)
{
    ListHead *previous = head->previous;
    head->previous = entry;
    entry->next = head;
    entry->previous = previous;
    previous->next = entry;
}

static inline void list_connect(ListHead *next, ListHead *previous)
{
    next->previous = previous;
    previous->next = next;
}

static inline void list_unlink(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    list_connect(next, previous);
    entry->previous = entry->next = entry;
}

ListHead *list_add_tail(ListHead *entry, ListHead *head);
void list_join(ListHead *next, ListHead *previous);
ListHead *list_detach(ListHead *entry);

#endif
