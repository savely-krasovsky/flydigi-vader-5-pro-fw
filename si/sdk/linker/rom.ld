/* BR23 mask ROM. Calls from flash use the instruction bus alias. */
memcpy = 0x1127a8;
memcmp = 0x1127b0;
memset = 0x1127b4;
strcmp = 0x1127b8;
strcpy = 0x1127bc;
strlen = 0x1127c0;
sfc_suspend = 0x1127d4;
sfc_resume = 0x1127d8;
nvram_set_boot_state = 0x1127f0;
_IRQ_MEM_ADDR = 0x2bf00;
