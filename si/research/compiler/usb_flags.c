#include <stdint.h>

/* Compare a private flag with one whose representation is observable. */
static uint8_t suspend_state;
#ifdef VOLATILE_LINK
static volatile uint8_t detached = 1;
#else
static uint8_t detached = 1;
#endif

void usb_suspend_changed(uint8_t state)
{
    suspend_state = state;
}

void usb_attached(void)
{
    detached = 0;
}

void usb_detached(void)
{
    detached = 1;
}

extern void write_report(const uint8_t *data, uint8_t size);

void submit_report(const uint8_t *data, uint8_t size)
{
    if (suspend_state != 1 && !detached)
        write_report(data, size);
}
