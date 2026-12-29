#ifndef SI_FAULT_H
#define SI_FAULT_H

extern const int config_asser;

_Noreturn void cpu_assert_debug(void);
void wake_pin_fault(void);
void buffer_fault(void);
void memory_layout_fault(void);
void page_map_fault(void);
void page_release_fault(void);
void allocation_fault(void);
void stack_fault(void);

#endif
