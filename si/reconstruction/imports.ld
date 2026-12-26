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
classic_rx_irq = 0x1e2432a;
radio_drain_rx = 0x1e229ea;
radio_voice_tick = 0x1e2605a;
lmp_master_key = 0x1e280b2;
lmp_master_pin = 0x1e282d0;
lmp_master_pair = 0x1e2848a;
lmp_master_encrypt = 0x1e281e8;
lmp_slave = 0x1e1e152;
lmp_receive_public_key = 0x1e1cfaa;
radio_tx_empty = 0x1e2258c;

/* The optional SDK supplies these adapters in the full controller tests. */
PROVIDE(classic_authenticate = 0x1e2159c);
PROVIDE(classic_encryption_key = 0x1e214ea);
