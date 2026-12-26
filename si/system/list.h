#ifndef SI_LIST_H
#define SI_LIST_H

#include <stddef.h>
#include <stdint.h>

typedef struct Task Task;
typedef struct ListLink ListLink;

/* The sentinel has links and a sort key but no owner. */
struct ListLink {
    uint32_t key;
    ListLink *next, *previous;
};

typedef struct {
    unsigned count;
    ListLink *cursor;
    ListLink end;
} TaskList;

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
