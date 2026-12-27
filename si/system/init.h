#ifndef SI_SYSTEM_INIT_H
#define SI_SYSTEM_INIT_H

typedef int (*StartupFunction)(void);
typedef unsigned (*EarlyFunction)(unsigned);
enum { EARLY_SERVICES = 1, SYSTEM_SERVICES = 3, STORAGE_SERVICES = 1 };

extern const EarlyFunction early_services[EARLY_SERVICES];

extern const StartupFunction system_services[SYSTEM_SERVICES];
extern const StartupFunction storage_services[STORAGE_SERVICES];

extern const EarlyFunction early_services_end[];
extern const StartupFunction system_services_end[], storage_services_end[];
extern const StartupFunction initcall_begin[], initcall_end[];
extern const StartupFunction module_initcall_begin[], module_initcall_end[];
extern const StartupFunction late_initcall_begin[], late_initcall_end[];

int radio_defaults(void);

#endif
