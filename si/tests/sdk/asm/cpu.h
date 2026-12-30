#ifndef SI_BR23_TYPES_H
#define SI_BR23_TYPES_H

/* Import the integer types needed by the public interfaces. SI supplies
 * its own register map, interrupt routines and assertion handler. */
#include <stdint.h>
#include <machine/endian.h>

#define CPU_ENDIAN BYTE_ORDER

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef char s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

void p33_soft_reset(void);

#endif
