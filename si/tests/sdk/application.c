#include "field.h"
#include "system/app_core.h"
#include "system/os/os_api.h"
#include "system/task.h"
#include <stdint.h>

typedef void (*TaskEntry)(void *);

_Static_assert(_Generic(&task_create, int (*)(TaskEntry, void *, const char *): 1, default: 0),
               "task_create");
_Static_assert(_Generic(&task_kill, int (*)(const char *): 1, default: 0), "task_kill");
_Static_assert(_Generic(&os_task_create,
                   int (*)(TaskEntry, void *, uint8_t, uint32_t, int, const char *): 1,
                   default: 0),
               "os_task_create");
_Static_assert(_Generic(&os_task_del, int (*)(const char *): 1, default: 0), "os_task_del");
_Static_assert(_Generic(&os_current_task, const char *(*)(void): 1, default: 0), "os_current_task");
_Static_assert(_Generic(&os_time_dly, void (*)(int): 1, default: 0), "os_time_dly");
_Static_assert(_Generic(&os_taskq_post_msg, int (*)(const char *, int, ...): 1, default: 0),
               "os_taskq_post_msg");
_Static_assert(Q_MSG == 0x100000 && Q_CALLBACK == 0x300000, "task queue types");
_Static_assert(_Generic(&os_taskq_post_type, int (*)(const char *, int, int, int *): 1, default: 0),
               "os_taskq_post_type");
_Static_assert(_Generic(&os_taskq_del_type, int (*)(const char *, int): 1, default: 0),
               "os_taskq_del_type");

_Static_assert(sizeof(OS_SEM) == 80 && _Alignof(OS_SEM) == 4, "static semaphore");
_Static_assert(sizeof(OS_QUEUE) == 80 && _Alignof(OS_QUEUE) == 4, "static queue");
_Static_assert(sizeof(OS_MUTEX) == 80 && _Alignof(OS_MUTEX) == 4, "static mutex");
_Static_assert(_Generic(&os_sem_create, int (*)(OS_SEM *, int): 1, default: 0), "os_sem_create");
_Static_assert(_Generic(&os_sem_pend, int (*)(OS_SEM *, int): 1, default: 0), "os_sem_pend");
_Static_assert(_Generic(&os_sem_post, int (*)(OS_SEM *): 1, default: 0), "os_sem_post");
_Static_assert(_Generic(&os_mutex_create, int (*)(OS_MUTEX *): 1, default: 0), "os_mutex_create");
_Static_assert(_Generic(&os_mutex_pend, int (*)(OS_MUTEX *, int): 1, default: 0), "os_mutex_pend");
_Static_assert(_Generic(&os_mutex_post, int (*)(OS_MUTEX *): 1, default: 0), "os_mutex_post");
_Static_assert(OS_NO_ERR == 0 && OS_ERR_PEND_ISR == 3 && OS_TIMEOUT == 11, "wait results");

/* AC63 2.1.0 added a core selector in the padding byte after prio. */
_Static_assert(sizeof(struct task_info) == 12 && _Alignof(struct task_info) == 4, "task table");
FIELD(task_info, name, const char *, 0);
FIELD(task_info, prio, uint8_t, 4);
FIELD(task_info, stack_size, uint16_t, 6);
FIELD(task_info, qsize, uint16_t, 8);

_Static_assert(ACTION_BACK == 0x0a1b2c00 && ACTION_STOP == 0x0a1b2c01 &&
                   ACTION_CLASS_MASK == 0xfffff000u,
               "application actions");
_Static_assert(sizeof(struct intent) == 16 && _Alignof(struct intent) == 4, "application intent");
FIELD(intent, name, const char *, 0);
FIELD(intent, action, int, 4);
FIELD(intent, data, const char *, 8);
FIELD(intent, exdata, uint32_t, 12);
_Static_assert(_Generic(&start_app, int (*)(struct intent *): 1, default: 0), "start_app");
_Static_assert(_Generic(&get_current_app, struct application *(*)(void): 1, default: 0),
               "get_current_app");

_Static_assert(sizeof(struct application) == 32 && _Alignof(struct application) == 4,
               "application registry");
FIELD(application, state, uint8_t, 0);
FIELD(application, action, int, 4);
FIELD(application, data, char *, 8);
FIELD(application, name, const char *, 12);
_Static_assert(__builtin_offsetof(struct application, entry.next) == 16 &&
                   sizeof(((struct application *)0)->entry) == 8,
               "application list link");
FIELD(application, private_data, void *, 24);
FIELD(application, ops, const struct application_operation *, 28);

_Static_assert(APP_STA_CREATE == 0 && APP_STA_START == 1 && APP_STA_PAUSE == 2 &&
                   APP_STA_RESUME == 3 && APP_STA_STOP == 4 && APP_STA_DESTROY == 5,
               "application states");
_Static_assert(sizeof(struct application_operation) == 8, "application callbacks");
FIELD(application_operation, state_machine,
      int (*)(struct application *, enum app_state, struct intent *), 0);
/* The callback takes a pointer. AC63 and SI use different event layouts. */
FIELD(application_operation, event_handler, int (*)(struct application *, struct sys_event *), 4);
