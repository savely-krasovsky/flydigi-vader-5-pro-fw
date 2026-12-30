#ifndef SI_VM_WRITE_H
#define SI_VM_WRITE_H

#include "storage/vm.h"
#include "system/syscfg_id.h"

/* The mark can advance from VM_COPYING to VM_COPIED to VM_CURRENT with only
 * one-to-zero bit transitions. The other bank is erased after VM_COPIED. */
enum { VM_COPYING = 0xddeebb77, VM_COPIED = 0xddeeaa55, VM_CURRENT = 0x55aaaa55 };

int vm_write(RecordKey key, uint8_t *data, uint16_t size);
int vm_write_dma(RecordKey key, uint8_t *data, uint16_t size);
const struct syscfg_operataions *get_syscfg_vm_ops(void);
void syscfg_vm_enable(void);
void vm_collect(void);
int vm_needs_collection(void);

#endif
