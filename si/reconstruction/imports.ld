/* BR23 mask ROM. Calls from flash use the instruction bus alias. */
memcpy = 0x1127a8;
memcmp = 0x1127b0;
memset = 0x1127b4;
strcmp = 0x1127b8;
nvram_set_boot_state = 0x1127f0;

/* Shared addresses in the 3.6.0.5 RAM layout. */
boot_info = 0x69c0;
next_mode = 0x6d38;
controller = 0x7310;

/* Unrecovered services. The test runner must account for each call. */
bluetooth_disconnect = 0x1e01d38;
event_post = 0x1e2a1f8;
file_open = 0x1e2b43a;
file_attributes = 0x1e2b51a;
file_close = 0x1e2b54e;
file_flash_offset = 0x1e2b5d4;
file_seek = 0x1e2b5e4;
file_write = 0x1e2b630;
nor_read = 0x7e6;
nor_program = 0x938;
nor_invalidate = 0x9bc;
nor_erase = 0xa06;
nor_read_id = 0xb04;
vm_start = 0x1e0d322;
vm_read = 0x1e0d5c4;
vm_write = 0x1e0d8ea;
vm_rewrite = 0x1e0d8ee;
