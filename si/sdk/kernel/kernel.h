#ifndef SI_KERNEL_H
#define SI_KERNEL_H

_Noreturn void kernel_start(void);
void app_task_init(void);
void app_core(void *arg);

#endif
