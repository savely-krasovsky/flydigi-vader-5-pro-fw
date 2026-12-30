#ifndef SI_DEBUG_H
#define SI_DEBUG_H

#include <stdint.h>

/* From ram.ld and image.ld. */
extern uint8_t __irq_stack_bottom[], __irq_stack_top[];
extern uint8_t __ram_code_start[], __ram_code_end[];
extern uint8_t __flash_start[], __flash_end[];

extern uint32_t __irq_stack_guard[4];

void debug_init(void);
void fault_entry(void);
void fault_reset(void);

#endif
