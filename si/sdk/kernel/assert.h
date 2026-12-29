#ifndef SI_KERNEL_ASSERT_H
#define SI_KERNEL_ASSERT_H

#include "kernel/fault.h"

#define BR23_ASSERT(condition)                                                                     \
    do {                                                                                           \
        if (!(condition))                                                                          \
            cpu_assert_debug();                                                                    \
    } while (0)

#endif
