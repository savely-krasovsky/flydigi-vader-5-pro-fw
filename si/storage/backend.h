#ifndef SI_BACKEND_H
#define SI_BACKEND_H

#include <stddef.h>
#include "storage/router.h"

typedef struct {
    int (*start)(void);
    int (*accept)(RecordKey key);
    int (*read)(RecordKey key, void *data, unsigned size);
    int (*write)(RecordKey key, const void *data, unsigned size);
    int (*rewrite)(RecordKey key, const void *data, unsigned size);
    int (*read_index)(RecordKey key, void *data, unsigned size, unsigned index);
} RecordBackend;

_Static_assert(sizeof(RecordBackend) == 24 && offsetof(RecordBackend, read_index) == 20,
               "configuration storage");

enum { STORE_ADDRESS, STORE_VM, STORE_FILE, STORE_COUNT };
extern const RecordBackend stores[STORE_COUNT];

int address_start(void);
int address_accept(RecordKey key);
int address_read(RecordKey key, void *data, unsigned size);
int address_write(RecordKey key, const void *data, unsigned size);

int vm_start(void);
int vm_accept(RecordKey key);
int vm_read(RecordKey key, void *data, unsigned size);
int vm_write(RecordKey key, const void *data, unsigned size);
int vm_rewrite(RecordKey key, const void *data, unsigned size);

int config_start(void);
int config_accept(RecordKey key);
int config_read(RecordKey key, void *data, unsigned size);
int config_read_index(RecordKey key, void *data, unsigned size, unsigned index);

#endif
