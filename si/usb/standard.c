#include "usb/device.h"
#include "bluetooth/hci.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/task.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/hid.h"
#include "usb/interface.h"

enum { USB_RECIPIENT = 31, RECIPIENT_DEVICE = 0, RECIPIENT_ENDPOINT = 2 };
enum { USB_ENUMERATED = 1u << 8, USB_DATA_READY = 1u << 21, SECURITY_STRING = 1u << 14 };

static const struct {
    uint8_t length, type;
    uint16_t name[19];
} wireless_name = {40, USB_DESC_STRING, u"Wireless Controller"};

/* The last endpoint buffer ends at the allocator boundary. */
uint8_t usb_aux_tx[USB_PACKET_SIZE + 2];

#pragma code_seg(".text.usb_read_power")
static inline void reset_mode(void)
{
    if (controller.disconnect_pending)
        bluetooth_disconnect();
    task_delay(1);
    usb_request_reset();
}

static void set_configuration(void)
{
    usb_write_power(usb_read_power() | 1);
    controller.link_state = 1;
    volatile uint32_t *flags = &controller.flags;
    *flags |= USB_HOST;
    *flags |= USB_ENUMERATED;
    *flags |= USB_ADDRESS_SET;
    *flags |= USB_DATA_READY;
    controller.usb_phase = 0;
    usb_open_endpoint(USB_IN | 1, USB_INTERRUPT, false, usb_bulk.tx);
    if (controller.mode == MODE_USB_COMPOSITE)
        usb_open_endpoint(USB_IN | 2, USB_INTERRUPT, false, usb_aux_tx);
    controller.usb_rx[2] = hid_receive;
    usb_open_endpoint(2, USB_INTERRUPT, true, hid_rx);
    USB_CONTROL &= ~USB_EP_DISABLE(2);
    USB_CONTROL &= ~USB_EP_DISABLE(1);
    if (controller.mode == MODE_XINPUT)
        controller.flags |= PEER_LINKED;
}

/* Both feature paths and GET_STATUS reject a nonzero endpoint before
 * configuration. Other device states leave the current phase unchanged. */
static bool prepare_endpoint_request(UsbDevice *device)
{
    switch (device->state) {
        case USB_DEFAULT:
            device->phase = USB_STALL;
            return false;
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
    unsigned endpoint = request->index & 15;
    uint8_t *buffer = device->buffer;
    UsbEndpointRole role = usb_endpoint_role(endpoint);
    if (role == EP_CONTROL)
        return 0;
    /* Only GET_STATUS can succeed. Each feature request follows its
     * own state checks in the original board filter. */
    switch (request->request) {
        case USB_CLEAR_FEATURE:
            if (prepare_endpoint_request(device))
                goto stall;
            break;
        case USB_GET_STATUS:
            if (prepare_endpoint_request(device)) {
                if ((input && endpoint == 1) || usb_accepts_output(role, endpoint)) {
                    buffer[0] = 0;
                    buffer[1] = 0;
                    usb_stage(device, request, buffer, 2);
                } else
                    goto stall;
            }
            break;
        case USB_SET_FEATURE:
            if (prepare_endpoint_request(device))
                goto stall;
            break;
    }
    return 1;

stall:
    device->phase = USB_STALL;
    return 1;
}

/* Hosts use the device descriptor length to select the controller mode. */
static void detect_mode(const UsbRequest *request)
{
    if (request->value == ((USB_DESC_STRING << 8) | 4))
        controller.report_flags |= SECURITY_STRING;
    else if (request->value == (USB_DESC_DEVICE << 8)) {
        if (request->length == 8) {
            controller.mode_hold = 1;
            if (controller.mode != MODE_SWITCH)
                reset_mode();
        } else if (request->length == USB_CONTROL_PACKET) {
            if (controller.link_pending)
                reset_mode();
            controller.mode_hold = 0;
            controller.mode = MODE_SWITCH;
        }
    }
}

static unsigned device_setup(UsbDevice *device, const UsbRequest *request)
{
    switch (request->request) {
        case USB_GET_DESCRIPTOR:
            detect_mode(request);
            /* Mode detection can yield while EP0 receives another request. */
            if ((request->value & ~1u) == ((USB_DESC_STRING << 8) | 8) &&
                device->state != USB_DEFAULT) {
                usb_stage(device, request, &wireless_name, sizeof wireless_name);
                return 1;
            }
            break;
        case USB_GET_STATUS: {
            uint16_t status = 0;
            usb_stage(device, request, &status, sizeof status);
            return 1;
        }
        case USB_SET_CONFIGURATION:
            set_configuration();
            break;
    }
    return 0;
}

/* Handle board-specific requests before the generic EP0 state machine. */
unsigned usb_standard(UsbDevice *device, UsbRequest *request)
{
    switch (request->type & USB_RECIPIENT) {
        case RECIPIENT_DEVICE:
            return device_setup(device, request);
        case RECIPIENT_ENDPOINT:
            return endpoint_setup(device, request);
    }
    return 0;
}

#pragma code_seg()
