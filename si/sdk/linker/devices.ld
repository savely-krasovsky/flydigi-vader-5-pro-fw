/* The device manager visits the registry in link order. */
. = ALIGN(4);
device_node_begin = .;
KEEP(*(.device))
device_node_end = .;
