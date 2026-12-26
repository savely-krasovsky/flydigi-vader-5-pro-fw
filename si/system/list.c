#include "system/list.h"
#include "system/context.h"
#include "system/interrupt.h"

KERNEL_RAM(queue_init) void list_init(TaskList *list)
{
    list->cursor = &list->end;
    list->end.key = UINT32_MAX;
    list->end.next = &list->end;
    list->end.previous = &list->end;
    list->count = 0;
}

KERNEL_RAM(core) unsigned list_remove(TaskNode *node)
{
    critical_enter();
    TaskList *list = node->list;
    node->link.next->previous = node->link.previous;
    node->link.previous->next = node->link.next;
    if (list->cursor == &node->link)
        list->cursor = node->link.previous;
    node->list = NULL;
    list->count--;
    interrupt_unlock();
    return list->count;
}

/* Put the new task last in the current round, before the cursor. */
KERNEL_RAM(core) void list_append(TaskList *list, TaskNode *node)
{
    ListLink *cursor = list->cursor;
    node->link.next = cursor;
    node->link.previous = cursor->previous;
    cursor->previous->next = &node->link;
    cursor->previous = &node->link;
    node->list = list;
    list->count++;
}
