#include "include/jieli_types.h"
#include "kernel/heap.h"
#include "usb/config.h"
#include <usb/device/usb_stack.h>

_Static_assert(sizeof(struct usb_ep_addr_t) == 104 && sizeof(struct usb_setup_t) == 584,
               "BR23 endpoint tables and setup state");

const char log_tag_const_d_USB = 0;

void *zalloc(unsigned long size)
{
    return heap_zero(size);
}
