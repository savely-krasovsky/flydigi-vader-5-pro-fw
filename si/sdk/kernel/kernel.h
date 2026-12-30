#ifndef SI_KERNEL_H
#define SI_KERNEL_H

/* Earphone omits this declaration. */
void memory_init(void); // NOLINT(readability-redundant-declaration)
_Noreturn void kernel_start(void);
void app_task_init(void);
void app_core(void *arg);

#endif
