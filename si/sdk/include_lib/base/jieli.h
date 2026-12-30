#ifndef SI_JIELI_H
#define SI_JIELI_H

/* Read BR23 register names and the SDK's bool typedef before SI's register
 * macros and stdbool.h. Keep C11 offsetof for compile-time layout checks. */
#include <stddef.h>
#pragma push_macro("offsetof")
#include "system/generic/typedef.h"
#pragma pop_macro("offsetof")

#endif
