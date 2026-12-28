#ifndef SI_CLOCK_CLIENT_H
#define SI_CLOCK_CLIENT_H

/* What has to stop while the system clock changes. */
typedef struct {
    void (*stop)(void);
    void (*restart)(void);
} ClockClient;

_Static_assert(sizeof(ClockClient) == 8, "clock change callbacks");

#define CLOCK_CRITICAL_HANDLE_REG(name, enter, exit)                                               \
    const ClockClient clock_##name                                                                 \
        __attribute__((section(".clock_critical_txt"), used)) = {enter, exit}

extern const ClockClient clock_clients[], clock_clients_end[];

#endif
