#ifndef SI_SYSTEM_INIT_H
#define SI_SYSTEM_INIT_H

typedef int (*StartupFunction)(void);
typedef unsigned (*EarlyFunction)(unsigned);
enum { EARLY_SERVICES = 1, SYSTEM_SERVICES = 3, STORAGE_SERVICES = 1 };

extern const EarlyFunction early_services[EARLY_SERVICES];

extern const StartupFunction system_services[SYSTEM_SERVICES];
extern const StartupFunction storage_services[STORAGE_SERVICES];

int radio_defaults(void);

#endif
