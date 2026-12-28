#ifndef SI_KERNEL_INIT_H
#define SI_KERNEL_INIT_H

typedef int (*StartupFunction)(void);
typedef int (*VersionFunction)(int);

/* This build has no version logging. The SDK still calls each export
 * with the print flag set before it starts the early initcalls. */
#define MODULE_VERSION_EXPORT(module, value)                                                       \
    int module##_version(int print)                                                                \
    {                                                                                              \
        (void)print;                                                                               \
        return (value);                                                                            \
    }                                                                                              \
    const VersionFunction __version_##module __attribute__((section(".lib_version"), used)) =      \
        module##_version

#define early_initcall(fn)                                                                         \
    const StartupFunction __initcall_##fn __attribute__((section(".early.initcall"), used)) = fn
#define platform_initcall(fn)                                                                      \
    const StartupFunction __initcall_##fn __attribute__((section(".platform.initcall"), used)) = fn

extern const VersionFunction lib_version_begin[], lib_version_end[];

extern const StartupFunction system_services[];
extern const StartupFunction storage_services[];

extern const StartupFunction system_services_end[], storage_services_end[];
extern const StartupFunction initcall_begin[], initcall_end[];
extern const StartupFunction module_initcall_begin[], module_initcall_end[];
extern const StartupFunction late_initcall_begin[], late_initcall_end[];

int radio_defaults(void);

#endif
