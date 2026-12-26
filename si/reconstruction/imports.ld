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
flash_erase = 0x1e0ce2c;
vm_start = 0x1e0d322;
vm_read = 0x1e0d5c4;
vm_write = 0x1e0d8ea;
vm_rewrite = 0x1e0d8ee;
config_start = 0x1e29e6e;
config_read = 0x1e2a066;
config_read_index = 0x1e29fe0;
