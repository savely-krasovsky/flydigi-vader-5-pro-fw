#ifndef SI_JIELI_TYPES_H
#define SI_JIELI_TYPES_H

/* JieLi's offsetof is not a C11 constant expression. */
#include <stddef.h>
#pragma push_macro("offsetof")
#include <generic/typedef.h>
#pragma pop_macro("offsetof")

#endif
