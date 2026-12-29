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

void list_init(TaskList *list);
void list_append(TaskList *list, TaskNode *node);
void list_insert(TaskList *list, TaskNode *node);
unsigned list_remove(TaskNode *node);

#endif
