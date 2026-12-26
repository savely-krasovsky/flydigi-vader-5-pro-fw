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
usb_device_dispatch = 0x1e01c54;
gamepad_service = 0x1e084b8;
host_task = 0x1e1311c;
bluetooth_task = 0x1e0b4c6;
classic_rx_irq = 0x1e2432a;
radio_drain_rx = 0x1e229ea;
radio_voice_tick = 0x1e2605a;
lmp_master_pair = 0x1e2848a;
lmp_slave_pair = 0x1e27af2;
lmp_receive_public_key = 0x1e1cfaa;

/* The optional SDK supplies these adapters in the full controller tests. */
PROVIDE(classic_authenticate = 0x1e2159c);
PROVIDE(classic_encryption_key = 0x1e214ea);
PROVIDE(classic_initialization_key = 0x1e215ae);
PROVIDE(classic_combination_key = 0x1e2165c);
