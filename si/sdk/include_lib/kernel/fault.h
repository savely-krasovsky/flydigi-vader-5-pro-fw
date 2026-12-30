#ifndef SI_FAULT_H
#define SI_FAULT_H

/* The SDK omits _Noreturn. SI always stops on assertion failure. */
_Noreturn void cpu_assert_debug(void); // NOLINT(readability-redundant-declaration)
void wake_pin_fault(void);
void buffer_fault(void);
void memory_layout_fault(void);
void page_map_fault(void);
void page_release_fault(void);
void allocation_fault(void);
void stack_fault(void);

#endif
