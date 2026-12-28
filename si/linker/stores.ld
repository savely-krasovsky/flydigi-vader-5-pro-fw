/* The BR23 syscfg registry visits the address slots, then VM, then
 * the configuration file. Preserve that order in every link. */
. = ALIGN(4);
stores = .;
KEEP(*(.syscfg.2.ops))
KEEP(*(.syscfg.1.ops))
KEEP(*(.syscfg.0.ops))
stores_end = .;
ASSERT(address_store == stores && vm_store == stores + 24 &&
       file_store == stores + 48 && stores_end == stores + 72, "Record backend order");
