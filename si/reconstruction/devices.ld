/* The device manager visits the registry in link order. */
. = ALIGN(4);
devices = .;
KEEP(*(.device))
devices_end = .;
