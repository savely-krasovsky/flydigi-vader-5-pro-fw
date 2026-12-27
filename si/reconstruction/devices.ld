/* The device manager visits the registry in link order. */
. = ALIGN(4);
KEEP(*(.rodata.devices))
devices_end = .;
