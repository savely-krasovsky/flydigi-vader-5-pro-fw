/* Only the code is executable. Reset copies it and the initialized data
 * in one pass. The SDK groups its zero-initialized records with the data. */
__ram_code_end = ABSOLUTE(.);
.os_data : { *(.os_data) }
.ble_ll_data : { *(.ble_ll_data) }
.classic_lmp_data : { *(.classic_lmp_data) }
.classic_rf_data : { *(.classic_rf_data) }
.data : { *(.clock_data .data .data.* .bt_rf_data) }
/* AC63 2.x puts initialized controller data in a section named like BSS.
 * It needs the reset copy from flash, outside the range cleared to zero. */
.classic_lmp_bss : { *(.classic_lmp_bss) }

/* BR23 places .hi_timer before .app. SI has no intervening CPU timer,
 * system configuration or FAT registrations. */
.hi_timer ALIGN(4) : {
    static_hi_timer_begin = .;
    KEEP(*(.hi_timer))
    static_hi_timer_end = .;
}
ASSERT(ALIGNOF(.hi_timer) <= 4 && SIZEOF(.hi_timer) % 16 == 0,
       "Invalid BR23 high-priority timer registry")
.data.applications : {
    applications = .;
    KEEP(*(.app))
    applications_end = .;
}
ASSERT(ALIGNOF(.data.applications) <= 4 && SIZEOF(.data.applications) % 32 == 0,
       "Invalid BR23 application registry")
.data.allocator : { *(.mem_data) . = ALIGN(4); }
__ram_size = ABSOLUTE(.);
