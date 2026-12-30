/* The BR23 syscfg registry visits the address slots, then VM, then
 * the configuration file. Preserve that order in every link. */
. = ALIGN(4);
syscfg_ops_begin = .;
KEEP(*(.syscfg.2.ops))
KEEP(*(.syscfg.1.ops))
KEEP(*(.syscfg.0.ops))
syscfg_ops_end = .;
ASSERT(cfg_btif == syscfg_ops_begin && cfg_vm == syscfg_ops_begin + 28 &&
       cfg_bin == syscfg_ops_begin + 56 && syscfg_ops_end == syscfg_ops_begin + 84,
       "Record backend order");
