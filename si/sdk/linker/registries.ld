/* Match the BR23 registration sections. KEEP is needed when the only
 * reference to a table is the pair of symbols around it. */
device_node_begin = .;
KEEP(*(.device))
device_node_end = .;

/* Address slots, then VM, then the configuration file. */
syscfg_ops_begin = .;
KEEP(*(.syscfg.2.ops))
KEEP(*(.syscfg.1.ops))
KEEP(*(.syscfg.0.ops))
syscfg_ops_end = .;
ASSERT(cfg_btif == syscfg_ops_begin && cfg_vm == syscfg_ops_begin + 28 &&
       cfg_bin == syscfg_ops_begin + 56 && syscfg_ops_end == syscfg_ops_begin + 84,
       "Record backend order");

sys_event_handler_begin = .;
KEEP(*(.sys_event.4.handler))
KEEP(*(.sys_event.3.handler))
KEEP(*(.sys_event.2.handler))
KEEP(*(.sys_event.1.handler))
KEEP(*(.sys_event.0.handler))
sys_event_handler_end = .;

vfs_ops_begin = .;
KEEP(*(.vfs_operations))
vfs_ops_end = .;
ASSERT(sdfile_ops == vfs_ops_begin && vfs_ops_end == vfs_ops_begin + 100,
       "SDFILE operations table");

/* Sort the one- and two-digit channel numbers separately. The BR23
 * linker sorts these sections by name even with SORT_BY_INIT_PRIORITY. */
tws_sync_channel_begin = .;
KEEP(*(SORT_BY_NAME(.tws_sync_channel.[0-9])))
KEEP(*(SORT_BY_NAME(.tws_sync_channel.1[0-3])))
tws_sync_channel_end = .;

lp_target_begin = .;
KEEP(*(.lp_target))
lp_target_end = .;

clock_critical_handler_begin = .;
KEEP(*(.clock_critical_txt))
clock_critical_handler_end = .;

tws_sync_call_begin = .;
KEEP(*(.tws_sync_call))
tws_sync_call_end = .;

lib_version_begin = .;
KEEP(*(.lib_version))
lib_version_end = .;

/* The boot code also walks empty stages. */
initcall_begin = .;
KEEP(*(.initcall))
initcall_end = .;

early_initcall_begin = .;
KEEP(*(.early.initcall))
early_initcall_end = .;

late_initcall_begin = .;
KEEP(*(.late.initcall))
late_initcall_end = .;

platform_initcall_begin = .;
KEEP(*(.platform.initcall))
platform_initcall_end = .;

module_initcall_begin = .;
KEEP(*(.module.initcall))
module_initcall_end = .;
