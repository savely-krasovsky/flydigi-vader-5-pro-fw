#ifndef SI_SYSTEM_INIT_H
#define SI_SYSTEM_INIT_H

typedef int (*StartupFunction)(void);
typedef unsigned (*EarlyFunction)(unsigned);
enum { EARLY_SERVICES = 1 };

#define early_initcall(fn)                                                                         \
    const StartupFunction __initcall_##fn __attribute__((section(".early.initcall"), used)) = fn
#define platform_initcall(fn)                                                                      \
    const StartupFunction __initcall_##fn __attribute__((section(".platform.initcall"), used)) = fn

extern const EarlyFunction early_services[EARLY_SERVICES];

extern const StartupFunction system_services[];
extern const StartupFunction storage_services[];

extern const EarlyFunction early_services_end[];
extern const StartupFunction system_services_end[], storage_services_end[];
extern const StartupFunction initcall_begin[], initcall_end[];
extern const StartupFunction module_initcall_begin[], module_initcall_end[];
extern const StartupFunction late_initcall_begin[], late_initcall_end[];

int radio_defaults(void);

#endif
