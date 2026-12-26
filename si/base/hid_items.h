#ifndef SI_HID_ITEMS_H
#define SI_HID_ITEMS_H

/* HID short items shared by the USB and Bluetooth report maps. */
#define PAGE(page)          0x05, (page)
#define USAGE(id)           0x09, (id)
#define DESKTOP_USAGE(id)   0x0b, (id), 0, 1, 0
#define COLLECTION(type)    0xa1, (type)
#define END_COLLECTION      0xc0
#define REPORT(id)          0x85, (id)
#define BITS(width, count)  0x75, (width), 0x95, (count)
#define LOGICAL(low, high)  0x15, (low), 0x25, (high)
#define PHYSICAL_MAX(value) 0x35, 0, 0x46, (value) & 255, (value) >> 8
#define BUTTONS(low, high)  PAGE(9), 0x19, (low), 0x29, (high)
#define INPUT(flags)        0x81, (flags)
#define OUTPUT(flags)       0x91, (flags)

enum {
    DESKTOP = 1,
    JOYSTICK = 4,
    GAMEPAD = 5,
    POINTER = 1,
    X = 0x30,
    Y,
    Z,
    RX,
    RY,
    RZ,
    HAT = 0x39
};
enum { PHYSICAL, APPLICATION };
enum { VARIABLE = 2, CONSTANT = 3, NULL_STATE = 0x40, VOLATILE = 0x80 };

#endif
