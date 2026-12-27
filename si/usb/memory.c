#include "usb/bus.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "usb/mass.h"

enum { SECTOR_BUFFER = 2 * BANK_SIZE };

/* usb_mode uses a short call back across the descriptor and power helpers. */
#pragma code_seg(".text.mass_start")
bool usb_reserve_memory(UsbPort *port)
{
    if (!port->memory)
        port->memory = heap_zero(sizeof(UsbAllocation));
    return port->memory != NULL;
}

void usb_free_memory(UsbPort *port)
{
    if (port->memory) {
        free(port->memory);
        port->memory = NULL;
    }
}

int mass_start(void)
{
    if (controller.mass)
        return 0;

    controller.mass = heap_zero(sizeof(MassStorage));
    if (!controller.mass)
        return -1;
    controller.mass->buffer = malloc(SECTOR_BUFFER);
    if (!controller.mass->buffer)
        return -1;
    controller.mass->media = NULL;
    return 0;
}
#pragma code_seg()

int mass_stop(void)
{
    if (controller.mass) {
        if (controller.mass->buffer) {
            free(controller.mass->buffer);
            controller.mass->buffer = NULL;
        }
        free(controller.mass);
        controller.mass = NULL;
    }
    return 0;
}
