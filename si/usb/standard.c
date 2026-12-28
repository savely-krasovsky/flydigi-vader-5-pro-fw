#include "usb/standard.h"
#include "driver/br23.h"
#include "kernel/task.h"
#include "system/cable.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/device.h"
#include "usb/endpoint_config.h"
#include "usb/hid.h"
#include "usb/interface.h"
#include "usb/irq.h"
#include "usb/receive.h"
#include "usb/usb_state.h"

/* Bits of link_flags(), and SECURITY_STRING of report_flags(). */
enum { USB_ENUMERATED = 1u << 8, USB_DATA_READY = 1u << 21, SECURITY_STRING = 1u << 14 };
enum { SECURITY_STRING_INDEX = 4, NAME_STRING_INDEX = 8 };
/* The first request of a host may be for no more than these bytes. */
enum { DESCRIPTOR_HEAD = 8 };

static const struct {
    uint8_t length, type;
    uint16_t name[19];
} wireless_name = {40, USB_DESC_STRING, u"Wireless Controller"};

static inline void reset_mode(void)
{
    if (connection_state()->disconnect_pending)
        usb_release_radio();
    task_delay(1);
    usb_request_reset();
}

static void set_configuration(void)
{
    usb_write_power(usb_read_power() | USB_ENABLE_SUSPEND);
    cable_set_linked(1);
    link_flags_set(USB_HOST);
    link_flags_set(USB_ENUMERATED);
    link_flags_set(USB_ADDRESS_SET);
    link_flags_set(USB_DATA_READY);
    cable_set_phase(CABLE_CONFIGURED);
    usb_open_endpoint(USB_IN | USB_REPORT_IN, USB_INTERRUPT, false, usb_bulk.tx);
    if (mode_state()->mode == MODE_USB_COMPOSITE)
        usb_open_endpoint(USB_IN | USB_AUX_IN, USB_INTERRUPT, false, usb_aux_tx);
    usb_state.rx[USB_REPORT_OUT] = hid_receive;
    usb_open_endpoint(USB_REPORT_OUT, USB_INTERRUPT, true, hid_rx);
    USB_CONTROL &= ~USB_EP_DISABLE(USB_REPORT_OUT);
    USB_CONTROL &= ~USB_EP_DISABLE(USB_REPORT_IN);
    if (mode_state()->mode == MODE_XINPUT)
        link_flags_set(PEER_LINKED);
}

/* Both feature paths and GET_STATUS reject a nonzero endpoint before
 * configuration. Other device states leave the current phase unchanged. */
static bool prepare_endpoint_request(UsbDevice *device)
{
    switch (device->state) {
        case USB_DEFAULT:
        case USB_ADDRESSED:
            device->phase = USB_STALL;
            return false;
        case USB_CONFIGURED:
            return true;
        default:
            return false;
    }
}

static unsigned endpoint_setup(UsbDevice *device, const UsbRequest *request)
{
    bool input = (request->index & USB_IN) != 0;
    unsigned endpoint = request->index & USB_ENDPOINT_MASK;
    uint8_t *buffer = device->buffer;
    UsbEndpointRole role = usb_endpoint_role(endpoint);
    if (role == EP_CONTROL)
        return 0;
    /* Only GET_STATUS can succeed. */
    switch (request->request) {
        case USB_CLEAR_FEATURE:
        case USB_SET_FEATURE:
            if (prepare_endpoint_request(device))
                device->phase = USB_STALL;
            break;
        case USB_GET_STATUS:
            if (!prepare_endpoint_request(device))
                break;
            if ((input && endpoint == USB_REPORT_IN) || usb_accepts_output(role, endpoint)) {
                buffer[0] = 0;
                buffer[1] = 0;
                usb_stage(device, request->length, buffer, 2);
            } else
                device->phase = USB_STALL;
            break;
        default:
            break;
    }
    return 1;
}

/* Hosts use the device descriptor length to select the controller mode. */
static void detect_mode(const UsbRequest *request)
{
    if (request->value == ((USB_DESC_STRING << 8) | SECURITY_STRING_INDEX))
        report_flags_set(SECURITY_STRING);
    else if (request->value == (USB_DESC_DEVICE << 8)) {
        if (request->length == DESCRIPTOR_HEAD) {
            mode_state_set_hold(1);
            if (mode_state()->mode != MODE_SWITCH)
                reset_mode();
        } else if (request->length == USB_CONTROL_PACKET) {
            if (connection_state()->link_pending)
                reset_mode();
            mode_state_set_hold(0);
            mode_state_set_mode(MODE_SWITCH);
        }
    }
}

static unsigned device_setup(UsbDevice *device, const UsbRequest *request)
{
    switch (request->request) {
        case USB_GET_DESCRIPTOR:
            detect_mode(request);
            /* Mode detection can yield while EP0 receives another request. */
            if ((request->value & ~1u) == ((USB_DESC_STRING << 8) | NAME_STRING_INDEX) &&
                device->state != USB_DEFAULT) {
                usb_stage(device, request->length, &wireless_name, sizeof wireless_name);
                return 1;
            }
            break;
        case USB_GET_STATUS: {
            uint16_t status = 0;
            usb_stage(device, request->length, &status, sizeof status);
            return 1;
        }
        case USB_SET_CONFIGURATION:
            set_configuration();
            break;
        default:
            break;
    }
    return 0;
}

/* Handle board-specific requests before the generic EP0 state machine. */
unsigned usb_standard(UsbDevice *device, UsbRequest *request)
{
    switch (request->type & USB_RECIPIENT_MASK) {
        case USB_TO_DEVICE:
            return device_setup(device, request);
        case USB_TO_ENDPOINT:
            return endpoint_setup(device, request);
        default:
            return 0;
    }
}
