#ifndef SI_BR23_USB_REGS_H
#define SI_BR23_USB_REGS_H

/* Indirect register addresses. Registers from TXMAXP onwards refer to
 * the endpoint selected by INDEX. */
enum {
    USB_FADDR = 0,
    USB_POWER = 1,
    USB_INTRTX = 2,
    USB_INTRRX = 4,
    USB_INTRUSB = 6,
    USB_INTRTXE = 7,
    USB_INTRRXE = 9,
    USB_INTRUSBE = 11,
    USB_INDEX = 14,
    USB_TXMAXP = 16,
    USB_CSR0 = 17,
    USB_TXCSR_L = 17,
    USB_TXCSR_H = 18,
    USB_RXMAXP = 19,
    USB_RXCSR_L = 20,
    USB_RXCSR_H = 21,
    USB_RXCOUNT_L = 22,
    USB_RXCOUNT_H = 23
};

void usb_write(unsigned reg, unsigned value);
void usb_select(unsigned endpoint);
unsigned usb_read(unsigned reg);

#endif
