/* BR23 mask ROM. Calls from flash use the instruction bus alias. */
memcpy = 0x1127a8;
memcmp = 0x1127b0;
memset = 0x1127b4;
nvram_set_boot_state = 0x1127f0;

/* Shared addresses in the 3.6.0.5 RAM layout. */
board = 0x2960;
next_mode = 0x6d38;
controller = 0x7310;

/* Unrecovered services. The test runner must account for each call. */
p33_write = 0x58;
p33_read = 0xe0;
p33_reset = 0x198;
task_delay = 0x1908;
task_post = 0x259e;
bluetooth_disconnect = 0x1e01d38;
animation_select = 0x1e02a42;
animation_loop = 0x1e02ac0;
records_read = 0x1e29a7e;
records_write = 0x1e29b48;
spi_open = 0x1e028d0;
interrupt_register = 0x1e299d2;
