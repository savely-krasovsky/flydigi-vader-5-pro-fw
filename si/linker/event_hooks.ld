/* The highest-priority static handlers see each system event first. */
. = ALIGN(4);
event_hooks = .;
KEEP(*(.sys_event.4.handler))
KEEP(*(.sys_event.3.handler))
KEEP(*(.sys_event.2.handler))
KEEP(*(.sys_event.1.handler))
KEEP(*(.sys_event.0.handler))
event_hooks_end = .;
