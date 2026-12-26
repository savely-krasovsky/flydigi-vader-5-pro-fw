/* VFS walks the registered operations until the first byte after the
 * table. SDFILE is the sole filesystem in this firmware. */
. = ALIGN(4);
file_systems = .;
KEEP(*(.rodata.sdfile_ops))
file_systems_end = .;
ASSERT(sdfile_ops == file_systems && file_systems_end == file_systems + 100,
       "SDFILE operations table");
