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
lmp_master_pair = 0x1e2848a;
lmp_slave_pair = 0x1e27af2;

/* The optional SDK supplies these adapters in the full controller tests. */
PROVIDE(ssp_public_key = 0x1e2ddf0);
PROVIDE(ssp_shared_secret = 0x1e2dd4e);
PROVIDE(classic_authenticate = 0x1e2159c);
PROVIDE(classic_encryption_key = 0x1e214ea);
PROVIDE(classic_initialization_key = 0x1e215ae);
PROVIDE(classic_combination_key = 0x1e2165c);
PROVIDE(f1_function = 0x1e2ded4);
PROVIDE(g_function = 0x1e2df68);
PROVIDE(f3_function = 0x1e2e036);
