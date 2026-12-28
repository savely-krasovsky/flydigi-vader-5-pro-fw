#ifndef SI_VM_H
#define SI_VM_H

#include "kernel/mutex.h"
#include "storage/router.h"
#include <stddef.h>
#include <stdint.h>

enum { VM_KEYS = 128 };
enum {
    VM_CLOSED = -250,
    VM_NO_SPACE = -251,
    VM_NO_RECORD = -252,
    VM_TOO_LONG = -254,
    VM_BAD_KEY = -256
};

typedef struct {
    uint32_t start, size;
    uint16_t pending;
} VmBank;

typedef struct {
    VmBank banks[2];
    uint16_t offsets[VM_KEYS];
    Mutex lock;
    uint32_t next;
    uint8_t threshold;
    uint8_t open : 1;
    uint8_t active : 1;
    uint8_t small_pages : 1;
} VmState;

_Static_assert(sizeof(VmBank) == 12 && offsetof(VmBank, pending) == 8, "VM bank");
_Static_assert(sizeof(VmState) == 368 && offsetof(VmState, offsets) == 24 &&
                   offsetof(VmState, lock) == 280 && offsetof(VmState, next) == 360 &&
                   offsetof(VmState, threshold) == 364,
               "VM index");

int vm_start(void);
int vm_accept(RecordKey key);
int vm_read(RecordKey key, void *data, uint16_t size);
int vm_write(RecordKey key, const void *data, uint16_t size);
int vm_write_dma(RecordKey key, const void *data, uint16_t size);

/* Bank operations shared by startup recovery and appending records. */
void vm_enter(void);
void vm_leave(void);

#endif
