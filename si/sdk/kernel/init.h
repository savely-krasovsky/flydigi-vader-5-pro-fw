#ifndef SI_KERNEL_INIT_H
#define SI_KERNEL_INIT_H

#include "system/init.h"

typedef int (*VersionFunction)(int);
int app_version_check(void);

/* The startup calls each of these before the early initcalls. Nothing prints
 * the versions. */
#define MODULE_VERSION_EXPORT(module, value)                                                       \
    int module##_version(int print)                                                                \
    {                                                                                              \
        (void)print;                                                                               \
        return (value);                                                                            \
    }                                                                                              \
    const VersionFunction __version_##module __attribute__((section(".lib_version"), used)) =      \
        module##_version

extern const VersionFunction lib_version_begin[], lib_version_end[];

extern const initcall_t system_services[];
extern const initcall_t storage_services[];

extern const initcall_t system_services_end[], storage_services_end[];
extern const initcall_t initcall_begin[], initcall_end[];
extern const initcall_t module_initcall_begin[], module_initcall_end[];
extern const initcall_t late_initcall_begin[], late_initcall_end[];

#endif
