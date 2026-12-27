#ifndef SI_SYSTEM_ASSERT_H
#define SI_SYSTEM_ASSERT_H

#include "driver/p33.h"
#include "system/fault.h"

extern const int config_asser;

/* The BR23 policy selects a failure handler before evaluating the test.
 * A register expression is sampled once, in the selected branch. */
#define BR23_ASSERT(condition)                                                                     \
    do {                                                                                           \
        if (config_asser) {                                                                        \
            if (!(condition))                                                                      \
                cpu_assert_debug();                                                                \
        } else if (!(condition)) {                                                                 \
            p33_reset();                                                                           \
        }                                                                                          \
    } while (0)

#endif
