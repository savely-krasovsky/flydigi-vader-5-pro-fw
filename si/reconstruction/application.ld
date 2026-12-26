/* Independent offline link. The image uses the BR23 loader addresses
 * and resolves every application service, including Bluetooth, here. */
INCLUDE reconstruction/rom.ld
INCLUDE reconstruction/reset.ld
ENTRY(si_reset)
SECTIONS
{
    INCLUDE reconstruction/ram.ld
    . = 0x40;
    INCLUDE reconstruction/ramcode.ld
    .kernel : AT(__ram_load + ADDR(.kernel)) {
        *(.text.mmu_map .text.mmu_unmap .text.mmu_trim .text.mmu_move .text.mmu_extend)
        *(.text.context_irq .text.stack_switch .text.stack_base .text.interrupt_masked)
        *(.text.scheduler_yield)
        *.lto.o(.text.scheduler_* .text.timeout_* .text.task_current .text.task_find .text.task_delay)
        *.lto.o(.text.delay_current .text.make_ready .text.update_deadline .text.find_in_list .text.remove_ready)
        *.lto.o(.text.list_init .text.list_insert .text.list_append .text.list_remove)
        */system/task.o(.text.*)
        *.lto.o(.text.queue_* .text.enqueue .text.dequeue .text.wake_waiters)
        */system/mutex.o(.text.*)
        */system/semaphore.o(.text.*)
        */system/mailbox.o(.text.*)
        */system/message.o(.text.*)
        *.lto.o(.text.idle_* .text.reclaim_tasks)
        *(.text.mass_wait .text.mass_lock_destroy)
    }
    ASSERT(. <= 0x28de, "Kernel overlaps scheduler data")
    INCLUDE reconstruction/data.ld
    .startup __flash_start : AT(__flash_start) {
        KEEP(*(.text.si_reset))
        *libc.a:*(.text)
        *libcompiler-rt.a:*(.text)
    }
    /* Listener IDs are CRCs over the registration record. Its callback
     * and registering task name are part of that record on this board. */
    .core_name 0x1e1488f : AT(ADDR(.core_name)) { *(.rodata.core_name) }
    .application 0x1e01c54 : AT(ADDR(.application)) {
        *(.text.usb_device_dispatch)
        */base/*.o(.text .text.*)
        */driver/*.o(.text .text.*)
        */feedback/*.o(.text .text.*)
        */input/*.o(.text .text.*)
        */lighting/*.o(.text .text.*)
        */link/*.o(.text .text.*)
        */profile/*.o(.text .text.*)
        */storage/*.o(.text .text.*)
        */switch/*.o(.text .text.*)
        */usb/*.o(.text .text.*)
        */bluetooth/host*.o(.text .text.*)
        *(.rodata .rodata.*)
    }
    .radio (ADDR(.core_name) + SIZEOF(.core_name)) : AT(ADDR(.radio)) {
        */bluetooth/*.o(.text .text.*)
        *(.crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code)
    }
    .system 0x1e2b18c : AT(ADDR(.system)) {
        *(.text.application_event)
        *(.text .text.* .system.printf.text)
    }
    .tws_calls : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }
    .rodata : AT(ADDR(.rodata)) {
        *(.rodata .rodata.* .crypto_const .classic_lmp_auth_const .classic_lmp_const .uECC_const)
    }
    ASSERT(. <= __flash_end, "Code overlaps RAM image")
}
