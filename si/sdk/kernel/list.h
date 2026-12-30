#ifndef SI_LIST_H
#define SI_LIST_H

#include "kernel/queue_types.h"

typedef struct Task Task;

typedef struct {
    ListLink link;
    Task *task;
    TaskList *list;
} TaskNode;

_Static_assert(sizeof(ListLink) == 12 && offsetof(ListLink, next) == 4, "list link");
_Static_assert(sizeof(TaskList) == 20 && offsetof(TaskList, end) == 8, "sentinel");
_Static_assert(sizeof(TaskNode) == 20 && offsetof(TaskNode, task) == 12 &&
                   offsetof(TaskNode, list) == 16,
               "task membership");

void vListInitialise(TaskList *list);
void vListInsertEnd(TaskList *list, TaskNode *node);
void vListInsert(TaskList *list, TaskNode *node);
unsigned uxListRemove(TaskNode *node);

#endif
