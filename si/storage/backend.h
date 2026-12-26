#ifndef SI_BACKEND_H
#define SI_BACKEND_H

#include <stddef.h>
#include "storage/router.h"

typedef struct {
    int (*start)(void);
    int (*accept)(RecordKey key);
    int (*read)(RecordKey key, void *data, uint16_t size);
    int (*write)(RecordKey key, const void *data, uint16_t size);
    int (*write_dma)(RecordKey key, const void *data, uint16_t size);
    int (*read_index)(RecordKey key, void *data, uint16_t size, uint8_t index);
} RecordBackend;

_Static_assert(sizeof(RecordBackend) == 24 && offsetof(RecordBackend, read_index) == 20,
               "configuration storage");

enum { STORE_ADDRESS, STORE_VM, STORE_FILE, STORE_COUNT };
extern const RecordBackend stores[STORE_COUNT];

#endif
