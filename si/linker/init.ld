/* The BR23 runs the service stages in a different order from their
 * registration sections. Keep the bounds of empty stages too. */
.rodata.lib_version ALIGN(4) : {
    lib_version_begin = .;
    KEEP(*(.lib_version))
    lib_version_end = .;
}
.initcall : {
    initcall_begin = .;
    KEEP(*(.initcall))
    initcall_end = .;
}
.rodata.system_services : {
    system_services = .;
    KEEP(*/bluetooth/radio_defaults.o(.early.initcall))
    KEEP(*/system/event_registry.o(.early.initcall))
    KEEP(*(.early.initcall))
    system_services_end = .;
}
.late.initcall : {
    late_initcall_begin = .;
    KEEP(*(.late.initcall))
    late_initcall_end = .;
}
.rodata.storage_services : {
    storage_services = .;
    KEEP(*(.platform.initcall))
    storage_services_end = .;
}
.module.initcall : {
    module_initcall_begin = .;
    KEEP(*(.module.initcall))
    module_initcall_end = .;
}
