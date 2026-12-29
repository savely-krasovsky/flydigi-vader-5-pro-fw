#ifndef SI_SYSTEM_INITCALL_H
#define SI_SYSTEM_INITCALL_H

typedef int (*initcall_t)(void);

#define early_initcall(fn)                                                                         \
    const initcall_t __initcall_##fn __attribute__((section(".early.initcall"), used)) = fn
#define platform_initcall(fn)                                                                      \
    const initcall_t __initcall_##fn __attribute__((section(".platform.initcall"), used)) = fn

#endif
