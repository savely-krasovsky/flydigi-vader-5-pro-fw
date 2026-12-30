#include "kernel/list.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"

KERNEL_RAM(core) unsigned uxListRemove(TaskNode *node)
{
    critical_enter();
    TaskList *list = node->list;
    node->link.next->previous = node->link.previous;
    node->link.previous->next = node->link.next;
    if (list->cursor == &node->link)
        list->cursor = node->link.previous;
    node->list = NULL;
    list->count--;
    local_irq_enable();
    return list->count;
}

/* Put the new task last in the current round, before the cursor. */
KERNEL_RAM(core) void vListInsertEnd(TaskList *list, TaskNode *node)
{
    ListLink *cursor = list->cursor;
    node->link.next = cursor;
    node->link.previous = cursor->previous;
    cursor->previous->next = &node->link;
    cursor->previous = &node->link;
    node->list = list;
    list->count++;
}

KERNEL_RAM(core) void vListInitialise(TaskList *list)
{
    list->cursor = &list->end;
    list->end.key = UINT32_MAX;
    list->end.next = &list->end;
    list->end.previous = &list->end;
    list->count = 0;
}

/* Delay and event lists preserve FIFO order for identical keys. */
KERNEL_RAM(core) void vListInsert(TaskList *list, TaskNode *node)
{
    ListLink *previous;
    if (node->link.key == UINT32_MAX)
        previous = list->end.previous;
    else {
        previous = &list->end;
        while (previous->next->key <= node->link.key)
            previous = previous->next;
    }

    node->link.next = previous->next;
    node->link.next->previous = &node->link;
    node->link.previous = previous;
    previous->next = &node->link;
    node->list = list;
    list->count++;
}
