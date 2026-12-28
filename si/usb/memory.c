#include "kernel/heap.h"
#include "usb/bus.h"
#include "usb/mass.h"
#include "usb/mass_state.h"
#include "usb/media.h"

enum { SECTOR_BUFFER = 2 * BANK_SIZE };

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
    if (mass_state.storage)
        return 0;

    mass_state.storage = heap_zero(sizeof(MassStorage));
    if (!mass_state.storage)
        return -1;
    mass_state.storage->buffer = malloc(SECTOR_BUFFER);
    if (!mass_state.storage->buffer)
        return -1;
    mass_state.storage->media = NULL;
    return 0;
}

int mass_stop(void)
{
    if (mass_state.storage) {
        if (mass_state.storage->buffer) {
            free(mass_state.storage->buffer);
            mass_state.storage->buffer = NULL;
        }
        free(mass_state.storage);
        mass_state.storage = NULL;
    }
    return 0;
}
