/* BR23 keeps both stack guards and the boot handoff outside cleared BSS. */
.irq_stack ALIGN(32) (NOLOAD) : AT(ADDR(.irq_stack)) {
    KEEP(*(.stack_magic))
    __irq_stack_bottom = .;
    KEEP(*(.stack))
    __irq_stack_top = .;
    KEEP(*(.stack_magic0))
    KEEP(*(.boot_info))
}
ASSERT(__irq_stack_top - __irq_stack_bottom == 2048, "BR23 interrupt stack")

/* The radio addresses the bulk buffers in words. Its two pools have
 * separate bounds, even when the rest of the BSS changes size. */
.bss ALIGN(32) (NOLOAD) : {
    *(.bd_base)
    /* Leave the SDK RX/TX workspace before the pools. The radio sees
     * offsets relative to the exchange base in each frame. */
    . += 2048;
    /* Applications that never start the controller leave both ranges empty. */
    PROVIDE(acl_tx_pool = .);
    *(.bss.acl_tx_pool)
    acl_tx_pool_end = .;
    PROVIDE(acl_rx_pool = .);
    *(.bss.acl_rx_pool)
    acl_rx_pool_end = .;
    *(.hci_controller_bss .ble_ll_bss .os_bss .mem_bss .clock_bss)
    *(.non_volatile_ram .bss .bss.* COMMON)
    . = ALIGN(4);
}
ASSERT(acl_rx_pool_end - ADDR(.bss) <= 0x7fff, "BR23 radio DMA offsets")
__bss_start = ABSOLUTE(ADDR(.bss));
__bss_size = SIZEOF(.bss);

/* USB DMA must survive reset. */
.bss.usb_dma (NOLOAD) : {
    *(.usb_ep0) *(.usb_msd_dma) *(.usb_hid_dma)
}

/* Use all remaining whole pages unless the board specifies a pool size. */
PROVIDE(__heap_low_pages = 0);
HEAP_BEGIN = __heap_low_pages ? HEAP_END - __heap_low_pages * 128 : ALIGN(128);
ASSERT(. <= HEAP_BEGIN, "BR23 static data overlaps the page pool")

/* The interrupt vectors occupy the last 256 bytes of low RAM.
 * The TLB starts on a 16 KiB boundary in the second bank.
 * The bootloader reserves the last 128 bytes for update state. */
.mmu_tlb 0x2c000 (NOLOAD) : { *(.mmu_tlb_segment) }
HEAP_END = ADDR(.mmu_tlb) - 0x100;
HEAP1_BEGIN = ALIGN(32);
HEAP1_END = 0x30000 - 0x80;
ASSERT(HEAP_END == _IRQ_MEM_ADDR, "BR23 interrupt vectors")
ASSERT((ADDR(.mmu_tlb) & 0x3fff) == 0, "BR23 MMU table alignment")
ASSERT(HEAP_BEGIN <= HEAP_END, "BR23 buffers overlap interrupt vectors")
ASSERT(HEAP1_BEGIN <= HEAP1_END, "BR23 MMU table overlaps update state")
