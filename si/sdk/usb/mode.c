#include "usb/mode.h"
#include "driver/gpio.h"
#include "driver/usb.h"
#include "kernel/sleep.h"
#include "usb/config.h"
#include "usb/mass.h"
#include "usb/standard.h"
#include "usb/usb_state.h"
#include "system/os/os_api.h"

enum {
    USB_PRIORITY = 3,
    DISCONNECT_TICKS = 15 /* Long enough for a host to see the lines go away. */
};

uint8_t control_dma[USB_DMA_STRIDE] __attribute__((section(".usb_ep0")));
UsbBulkBuffers usb_bulk __attribute__((section(".usb_msd_dma")));

static void disconnect(uint8_t port)
{
    unsigned dm = USB_DM + 2 * port, dp = USB_DP + 2 * port;
    gpio_input(dm);
    gpio_set_pull_up(dm, false);
    gpio_set_pull_down(dm, false);
    gpio_set_die(dm, false);

    gpio_input(dp);
    gpio_set_pull_up(dp, false);
    gpio_set_pull_down(dp, false);
    gpio_set_die(dp, false);

    os_time_dly(DISCONNECT_TICKS);
    gpio_set_die(dm, true);
    gpio_set_die(dp, true);
    mass_stop();
    usb_clr_intr_txe(0, -1);
    usb_clr_intr_rxe(0, -1);
    gpio_set_die(dm, true);
    gpio_set_die(dp, true);
    usb_phy_stop();
    usb_release(port);
}

void usb_mode(uint8_t port, unsigned classes)
{
    if (!classes) {
        disconnect(port);
        return;
    }
    usb_select_classes(port, classes);
    usb_config(port);
    gpio_set_die(USB_DM + 2 * port, true);
    gpio_set_die(USB_DP + 2 * port, true);
    usb_phy_start();
    /* All DMA channels start on the control endpoint buffer. */
    for (unsigned endpoint = 0; endpoint <= USB_ENDPOINTS; endpoint++)
        usb_set_dma_raddr(port, endpoint, control_dma);
    usb_write_intr_usbe(0, USB_EVENT_SUSPEND | USB_EVENT_RESUME | USB_EVENT_RESET);
    usb_set_intr_txe(0, 0);
    usb_set_intr_rxe(0, 0);
    usb_state.idle = 0;
    usb_g_isr_reg(port, USB_PRIORITY, 0);
    if (usb_state.workspace)
        usb_state.workspace->device.setup = usb_standard;
}

static uint8_t usb_idle(void)
{
    return usb_state.idle;
}

static const char usb_name[] = "usb";
REGISTER_IDLE_TARGET(usb_idle_target) = {usb_name, usb_idle};
