#ifndef SI_SWITCH_REQUEST_H
#define SI_SWITCH_REQUEST_H

/* Bits of report_flags(). */
enum {
    MCU_RESUME = 1u << 0,
    STANDARD_REQUEST = 1u << 1,
    MCU_READY = 1u << 2,
    EXTENDED_REQUEST = 1u << 3,
    MCU_PENDING = 1u << 7
};

void switch_requests(void);

#endif
