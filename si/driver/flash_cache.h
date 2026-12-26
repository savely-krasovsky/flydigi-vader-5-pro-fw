#ifndef SI_FLASH_CACHE_H
#define SI_FLASH_CACHE_H

#include <stdint.h>

enum { CACHE_SETS = 128, CACHE_WAYS = 4, CACHE_LINE = 32 };
typedef uint32_t CacheSet[CACHE_WAYS];

_Static_assert(sizeof(CacheSet) * CACHE_SETS == 2048, "BR23 cache tags");

void flash_cache_drop(const void *address, unsigned length);
void flash_cache_configure(unsigned ways);

#endif
