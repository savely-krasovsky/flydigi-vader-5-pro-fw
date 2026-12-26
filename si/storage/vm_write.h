#ifndef SI_VM_WRITE_H
#define SI_VM_WRITE_H

#include "storage/vm.h"

/* The mark can advance from VM_COPYING to VM_COPIED to VM_CURRENT with only
 * one-to-zero bit transitions. The other bank is erased after VM_COPIED. */
enum { VM_COPYING = 0xddeebb77, VM_COPIED = 0xddeeaa55, VM_CURRENT = 0x55aaaa55 };

/* Bank operations shared by startup recovery and appending records. */
void vm_enter(void);
void vm_leave(void);
void vm_erase_bank(VmBank *bank);
void vm_format(void);
void vm_collect(void);
int vm_needs_collection(void);

#endif
