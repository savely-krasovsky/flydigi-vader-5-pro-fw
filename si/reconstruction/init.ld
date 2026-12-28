/* The BR23 runs the service stages in a different order from their
 * registration sections. Keep the bounds of empty stages too. */
.rodata.early_services ALIGN(4) : {
    KEEP(*(.rodata.early_services))
    early_services_end = .;
}
.initcall : {
    initcall_begin = .;
    KEEP(*(.initcall))
    initcall_end = .;
}
.rodata.system_services : {
    system_services = .;
    KEEP(*/system/*.o(.early.initcall))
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
