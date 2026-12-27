#include "reconstruction/catalog.h"
#include "usb/device.h"

/* String descriptors contain byte-aligned UTF-16LE text. The C terminator
 * supplies the high byte of the last code unit. */
#define USB_STRING(symbol, bytes)                                                                  \
    const struct {                                                                                 \
        uint8_t length, type;                                                                      \
        char text[sizeof(bytes)];                                                                  \
    } symbol = {sizeof(bytes) + 2, USB_DESC_STRING, bytes};                                        \
    _Static_assert(sizeof(symbol) == sizeof(catalog.symbol), "USB string descriptor")

USB_STRING(usb_manufacturer, "N\0i\0n\0t\0e\0n\0d\0o\0 \0C\0o\0.\0,\0 \0L\0t\0d\0.");
USB_STRING(usb_product, "P\0r\0o\0 \0C\0o\0n\0t\0r\0o\0l\0l\0e\0r");
USB_STRING(xinput_product, "X\0B\0O\0X\0 \0003\0006\0000\0 \0F\0o\0r\0 \0W\0i\0n\0d\0o\0w\0s");
USB_STRING(usb_serial, "0\0000\0000\0000\0000\0000\0000\0000\0000\0000\0000\0001");
USB_STRING(usb_os_string, "W\0i\0r\0e\0l\0e\0s\0s\0 \0C\0o\0n\0t\0r\0o\0l\0l\0e\0r");

typedef struct {
    uint8_t length, type;
    uint16_t usb;
    uint8_t device_class, subclass, protocol, packet_size;
    uint16_t vendor, product, release;
    uint8_t manufacturer, name, serial, configurations;
} DeviceDescriptor;

_Static_assert(sizeof(DeviceDescriptor) == 18 && offsetof(DeviceDescriptor, vendor) == 8,
               "USB device descriptor");

const DeviceDescriptor xinput_device = {sizeof(DeviceDescriptor),
                                        USB_DESC_DEVICE,
                                        0x110,
                                        255,
                                        255,
                                        255,
                                        USB_CONTROL_PACKET,
                                        0x045e,
                                        0x028e,
                                        0x0572,
                                        0,
                                        2,
                                        3,
                                        1};
const DeviceDescriptor switch_device = {sizeof(DeviceDescriptor),
                                        USB_DESC_DEVICE,
                                        0x110,
                                        0,
                                        0,
                                        0,
                                        USB_CONTROL_PACKET,
                                        0x057e,
                                        0x2009,
                                        0x0200,
                                        1,
                                        2,
                                        3,
                                        1};

_Static_assert(sizeof xinput_device == sizeof catalog.xinput_device &&
                   sizeof switch_device == sizeof catalog.switch_device,
               "USB identification records");
