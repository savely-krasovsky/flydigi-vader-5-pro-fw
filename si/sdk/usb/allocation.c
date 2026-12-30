#include "base/jieli.h"
#include "driver/usb.h"
#include "usb/config.h"
#include <usb/device/usb_stack.h>

_Static_assert(sizeof(struct usb_ep_addr_t) == 104 && sizeof(struct usb_setup_t) == 584,
               "BR23 endpoint tables and setup state");

_Static_assert(offsetof(struct usb_ep_addr_t, ep_taddr) == 8 &&
                   offsetof(struct usb_ep_addr_t, ep_dual_taddr) == 24 &&
                   offsetof(struct usb_ep_addr_t, ep_raddr) == 40 &&
                   offsetof(struct usb_ep_addr_t, ep_dual_raddr) == 56 &&
                   offsetof(struct usb_ep_addr_t, ep_tsize) == 72 &&
                   offsetof(struct usb_ep_addr_t, ep_rsize) == 88,
               "BR23 endpoint state");

const char log_tag_const_d_USB = 0;
