#ifndef SI_JIELI_TYPES_H
#define SI_JIELI_TYPES_H

/* JieLi declares bool as a typedef and CHIP_ID as a register. Its offsetof
 * is not a C11 constant expression. Keep the caller's macros across the
 * first inclusion of the SDK types. */
#include <stddef.h>
#pragma push_macro("bool")
#pragma push_macro("CHIP_ID")
#pragma push_macro("offsetof")
#undef bool
#undef CHIP_ID
#include <generic/typedef.h>
#pragma pop_macro("offsetof")
#pragma pop_macro("CHIP_ID")
#pragma pop_macro("bool")

#endif
