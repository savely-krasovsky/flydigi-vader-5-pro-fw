#ifndef SI_BR23_CLOCK_H
#define SI_BR23_CLOCK_H

/* The rate in Hz, or a negative value if the name is unknown. */
int clk_get(const char *name);
void clock_dump(void);

/* What has to stop while the system clock changes. */
struct clock_critical_handler {
    void (*enter)(void);
    void (*exit)(void);
};

_Static_assert(sizeof(struct clock_critical_handler) == 8, "clock change callbacks");

#define CLOCK_CRITICAL_HANDLE_REG(name, enter, exit)                                               \
    const struct clock_critical_handler clock_##name                                               \
        __attribute__((section(".clock_critical_txt"), used)) = {enter, exit}

#endif
