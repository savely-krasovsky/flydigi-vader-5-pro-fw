/* Reset copies this code and the initialized data after it from flash. */
.data_magic __ram_code_start : AT(__ram_load) { *(.data_magic) }

.ram_code : {
    *(.ram_code .ram_code.* .volatile_ram_code .os_code .os_critical_code)
    /* The idle hook feeds the watchdog before flash is available after wake. */
    *(.text.watchdog_clear)
    /* A task switch moves the pages of the stack with interrupts disabled.
     * Main does not wait for a fetch from flash in that time. The page
     * allocator of Soundbox shares this section with its heap entry points. */
    *(.mem_code)
}
