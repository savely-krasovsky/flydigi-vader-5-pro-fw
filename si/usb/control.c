#include "usb/control.h"
#include "system/interrupt.h"
#include "usb/controller.h"

uint8_t usb_control_status(void)
{
    critical_enter();
    usb_select(0);
    uint8_t status = usb_read(USB_CSR0);
    interrupt_unlock();
    return status;
}

void usb_control_write(unsigned command)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_CSR0, command);
    interrupt_unlock();
}

void usb_ack_status(void)
{
    usb_control_write(USB_CLEAR_RX | USB_DATA_END);
}

void usb_ack_data(void)
{
    usb_control_write(USB_CLEAR_RX);
}

void usb_stall(void)
{
    usb_control_write(USB_CLEAR_RX | USB_SEND_STALL);
}

void usb_send_status(void)
{
    usb_control_write(USB_TX_READY | USB_DATA_END);
}
