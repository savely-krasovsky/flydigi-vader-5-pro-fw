#ifndef SI_BASE_LIST_H
#define SI_BASE_LIST_H

/* Circular lists with a common two-pointer link. The scheduler has its
 * own list type with a sort key, cursor and owner. */
typedef struct ListHead ListHead;
struct ListHead {
    ListHead *next, *previous;
};

_Static_assert(sizeof(ListHead) == 8, "list head");

ListHead *list_add_tail(ListHead *entry, ListHead *head);
ListHead *list_detach(ListHead *entry);

#endif
