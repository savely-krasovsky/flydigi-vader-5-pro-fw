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
    *(.bss .bss.* COMMON)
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
__heap_start = __heap_low_pages ? __heap_end - __heap_low_pages * 128 : ALIGN(128);
ASSERT(. <= __heap_start, "BR23 static data overlaps the page pool")

/* The interrupt vectors occupy the last 256 bytes of low RAM.
 * The TLB starts on a 16 KiB boundary in the second bank.
 * The bootloader reserves the last 128 bytes for update state. */
.mmu_tlb 0x2c000 (NOLOAD) : { *(.mmu_tlb_segment) }
__heap_end = ADDR(.mmu_tlb) - 0x100;
__heap_high_start = ALIGN(32);
__heap_high_end = 0x30000 - 0x80;
ASSERT(__heap_end == _IRQ_MEM_ADDR, "BR23 interrupt vectors")
ASSERT((ADDR(.mmu_tlb) & 0x3fff) == 0, "BR23 MMU table alignment")
ASSERT(__heap_start <= __heap_end, "BR23 buffers overlap interrupt vectors")
ASSERT(__heap_high_start <= __heap_high_end, "BR23 MMU table overlaps update state")
