#ifndef SI_VM_WRITE_H
#define SI_VM_WRITE_H

#include "storage/vm.h"

/* Bank operations shared by startup recovery and appending records. */
void vm_enter(void);
void vm_leave(void);
void vm_erase_bank(VmBank *bank);
void vm_collect(void);
int vm_needs_collection(void);

#endif
