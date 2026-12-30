#ifndef SI_USB_CONFIG_H
#define SI_USB_CONFIG_H

#include <stdint.h>

/* The dispatcher passes the SI device to completions without inspecting it. */
struct UsbDevice;
typedef void (*UsbCompletion)(struct UsbDevice *device, unsigned endpoint);

unsigned usb_config(uint8_t port);
unsigned usb_release(uint8_t port);
void usb_isr(uint8_t port);
void usb_g_isr_reg(uint8_t port, uint8_t priority, uint8_t cpu);
unsigned usb_set_completion(uint8_t port, unsigned endpoint, UsbCompletion handler);

struct UsbDevice *usb_control_irq(unsigned events, unsigned tx);
void usb_var_init(uint8_t port, void *storage);
void usb_setup_init(uint8_t port, void *storage);

#endif
