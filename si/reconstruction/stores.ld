/* The BR23 syscfg registry visits the address slots, then VM, then
 * the configuration file. Preserve that order in every link. */
. = ALIGN(4);
stores = .;
KEEP(*(.rodata.address_store))
KEEP(*(.rodata.vm_store))
KEEP(*(.rodata.file_store))
stores_end = .;
ASSERT(address_store == stores && vm_store == stores + 24 &&
       file_store == stores + 48 && stores_end == stores + 72, "Record backend order");
