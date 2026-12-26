#ifndef SI_LITERALS_H
#define SI_LITERALS_H

#include <stddef.h>
#include <stdint.h>

/* HCI transmits sixteen bytes starting at a four-byte PIN in the BR23
 * constant pool. Model the complete objects that overlap that read so
 * the command encoder stays within a single C object in both links. */
typedef struct {
    uint8_t pin[4];
    char uart[5], plnk[5];
    uint8_t wake_pd[5];
} SharedLiterals;

_Static_assert(offsetof(SharedLiterals, uart) == 4 && offsetof(SharedLiterals, plnk) == 9 &&
                   offsetof(SharedLiterals, wake_pd) == 14 && sizeof(SharedLiterals) == 19,
               "BR23 PIN reply and adjacent literals");

extern const SharedLiterals shared_literals;

#endif
