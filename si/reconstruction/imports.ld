/* BR23 mask ROM. Calls from flash use the instruction bus alias. */
memcpy = 0x1127a8;
memcmp = 0x1127b0;
memset = 0x1127b4;
strcmp = 0x1127b8;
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
records_read = 0x1e29a7e;
records_write = 0x1e29b48;
semaphore_create = 0x2424;
semaphore_wait = 0x2442;
semaphore_post = 0x1ef2;
led_ready = 0x7b5c;
