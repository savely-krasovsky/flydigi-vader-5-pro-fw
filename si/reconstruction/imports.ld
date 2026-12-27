INCLUDE reconstruction/rom.ld

/* The optional SDK supplies these adapters in the full controller tests. */
PROVIDE(ssp_public_key = 0x1e2ddf0);
PROVIDE(ssp_shared_secret = 0x1e2dd4e);
PROVIDE(function_E1 = 0x1e2159c);
PROVIDE(function_E3 = 0x1e214ea);
PROVIDE(function_E22 = 0x1e215ae);
PROVIDE(function_E21 = 0x1e2165c);
PROVIDE(classic_initialization_key = 0x1e215ae);
PROVIDE(classic_combination_key = 0x1e2165c);
PROVIDE(f1_function = 0x1e2ded4);
PROVIDE(f2_function = 0x1e2e14e);
PROVIDE(g_function = 0x1e2df68);
PROVIDE(f3_function = 0x1e2e036);
