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
