#ifndef SI_SYSTEM_ASSERT_H
#define SI_SYSTEM_ASSERT_H

#include "system/fault.h"

#define BR23_ASSERT(condition)                                                                     \
    do {                                                                                           \
        if (!(condition))                                                                          \
            cpu_assert_debug();                                                                    \
    } while (0)

#endif
