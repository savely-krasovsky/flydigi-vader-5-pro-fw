/* BR23 mask ROM. Calls from flash use the instruction bus alias. */
memcpy = 0x1127a8;
memcmp = 0x1127b0;
memset = 0x1127b4;
strcmp = 0x1127b8;
strcpy = 0x1127bc;
strlen = 0x1127c0;
nvram_set_boot_state = 0x1127f0;
rom_sfc_suspend = 0x1127d4;
rom_sfc_resume = 0x1127d8;

/* Shared addresses in the 3.6.0.5 RAM layout. */
boot_info = 0x69c0;
next_mode = 0x6d38;
controller = 0x7310;

/* Unrecovered services. The test runner must account for each call. */
event_post = 0x1e2a1f8;
file_open = 0x1e2b43a;
file_attributes = 0x1e2b51a;
file_close = 0x1e2b54e;
file_flash_offset = 0x1e2b5d4;
file_seek = 0x1e2b5e4;
file_write = 0x1e2b630;
lmp_event = 0x1e1f980;
lmp_command = 0x1e1fe4a;
lmp_connection_command = 0x1e1fef2;
classic_link_control = 0x1e20106;
classic_link_policy = 0x1e203d6;
radio_start_page = 0x1e23b8e;
radio_start_page_scan = 0x1e235fc;
radio_start_inquiry_scan = 0x1e236c6;
classic_baseband_command = 0x1e206d4;
classic_rx_irq = 0x1e2432a;
radio_random_page = 0x1e21c3e;
radio_fcc_parameters = 0x1e26c2a;
