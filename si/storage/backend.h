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

_Static_assert(sizeof(RecordBackend) == 24 && offsetof(RecordBackend, accept) == 4 &&
                   offsetof(RecordBackend, read) == 8 && offsetof(RecordBackend, write) == 12 &&
                   offsetof(RecordBackend, write_dma) == 16 &&
                   offsetof(RecordBackend, read_index) == 20,
               "configuration storage");

/* BR23 walks the syscfg backends in descending priority order. */
#define REGISTER_SYSCFG(name, priority)                                                            \
    const RecordBackend name __attribute__((section(".syscfg." #priority ".ops"), used))

extern const RecordBackend stores[], stores_end[];
extern const RecordBackend vm_store, file_store;

#endif
