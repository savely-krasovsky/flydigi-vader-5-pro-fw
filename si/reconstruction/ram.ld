/* Keep the shared addresses visible to DMA and the IRQ handlers. */
.bss.main_rx 0x6a0c (NOLOAD) : { *(.bss.main_rx) }
.bss.main_tx 0x6a2c (NOLOAD) : { *(.bss.main_tx) }
.bss.pattern_buffer 0x6a4c (NOLOAD) : { *(.bss.pattern_buffer) }
.bss.color_buffer 0x6bdc (NOLOAD) : { *(.bss.color_buffer) }
.bss.led_dma 0x6c40 (NOLOAD) : { *(.bss.led_dma) }
.bss.lock_depth 0x11964 (NOLOAD) : { *(.bss.lock_depth) }
.bss.rates 0x119a4 (NOLOAD) : { *(.bss.rates) }
