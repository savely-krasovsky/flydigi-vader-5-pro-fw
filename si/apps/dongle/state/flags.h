#ifndef SI_SYSTEM_FLAGS_H
#define SI_SYSTEM_FLAGS_H

#include <stdbool.h>
#include <stdint.h>

/* What the link and the USB port are doing. */
enum {
    USB_HOST = 1u << 7,
    PEER_LINKED = 1u << 13,
    VENDOR_SESSION = 1u << 15,
    SWITCH_PAGE = 1u << 19,
    PEER_CONNECTING = 1u << 20,
    RESUME_CLASSIC = 1u << 27,
    CABLE_PRESENT = 1u << 28,
    RETRY_DISCONNECT = 1u << 29
};
/* What the console has asked for over USB. */
enum { SWITCH_DETACH = 1u << 18, SWITCH_SUSPEND = 1u << 19 };

/* report_flags(): a Bluetooth link is in sniff mode. */
enum { REPORT_SNIFF = 1u << 13 };

/* Two words of flags that the tasks and the USB and SPI interrupts share. A
 * change is a read and a write, as in 3.6.0.5: nothing keeps an interrupt out
 * between them. */
uint32_t link_flags(void);
bool link_flags_test(uint32_t mask);
void link_flags_set(uint32_t mask);
void link_flags_clear(uint32_t mask);
void link_flags_write(uint32_t flags);

uint32_t report_flags(void);
bool report_flags_test(uint32_t mask);
void report_flags_set(uint32_t mask);
void report_flags_clear(uint32_t mask);
void report_flags_write(uint32_t flags);

#endif
