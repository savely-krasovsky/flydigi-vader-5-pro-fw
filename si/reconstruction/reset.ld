/* BR23 loader contract. This board has no external RAM image. */
__ram_start = 0;
__ram_load = 0x1e2f288;
__ram_size = 0x6194;
__external_load = __ram_load + __ram_size;
__external_start = 0x800000;
__external_size = 0;

__bss_start = 0x6a00;
__bss_size = 0xafb4;
__extra_bss_start = 0x2cc00;
__extra_bss_size = 0;

/* BR23 ROM startup uses a 1 KiB system stack and a 1 KiB user stack. */
__rom_stacks = 0x10820;
__rom_ssp = __rom_stacks + 1024;
__rom_usp = __rom_ssp + 1024;
__rom_bss = 0x11340;
__rom_spi_port = 0x2bede;
__rom_boot_args = 0x2bee0;
__rom_boot_entry = 0x111f94;
