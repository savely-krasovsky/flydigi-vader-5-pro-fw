#ifndef SI_STORAGE_VM_STORE_H
#define SI_STORAGE_VM_STORE_H

#include "storage/vm.h"
#include <stdint.h>

typedef struct {
    VmState state;
    volatile uint8_t busy;
} VmStore;

extern VmStore vm_volume;

#endif
