#ifndef SI_KERNEL_H
#define SI_KERNEL_H

void memory_init(void);
_Noreturn void kernel_start(void);
void app_core(void);

#endif
