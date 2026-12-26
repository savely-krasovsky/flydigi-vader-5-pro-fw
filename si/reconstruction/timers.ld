/* The SDK emits static high-priority timers immediately before the
 * application registry. No timer is registered at link time here. */
.hi_timer 0x4f74 : AT(__ram_load + ADDR(.hi_timer)) {
    static_hi_timer_begin = .;
    KEEP(*(.hi_timer))
    static_hi_timer_end = .;
}
ASSERT(SIZEOF(.hi_timer) == 0, "Unexpected high-priority timers")
