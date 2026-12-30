/* Reset copies this code and the initialized data after it from flash. */
.data_magic __ram_code_start : AT(__ram_load) { *(.data_magic) }

.ram_code : {
    *(.ram_code .ram_code.* .volatile_ram_code .os_code .os_critical_code)
    /* The idle hook feeds the watchdog before flash is available after wake. */
    *(.text.watchdog_clear)
}
