#include "driver/charger.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"

uint8_t charger_control = 3;

/* Wake IRQs and timer callbacks share these register shadows. Reload the
 * updated byte for the transfer. Reading P33 itself would include live
 * comparator status in the next setting. */
#define WRITE_CHARGER_FIELD(reg, shadow, shift, width, value)                                      \
    do {                                                                                           \
        volatile uint8_t *setting = &(shadow);                                                     \
        unsigned mask = ~(~0u << (width));                                                         \
        *setting = (*setting & ~(mask << (shift))) | (((value) & mask) << (shift));                \
        p33_write((reg), *setting);                                                                \
    } while (0)

void charger_update(uint8_t address, unsigned shift, unsigned width, uint8_t value)
{
    switch (address) {
        case P3_CHG_WKUP:
            WRITE_CHARGER_FIELD(address, controller.charger_wakeup, shift, width, value);
            break;
        case P3_CHG_CON0:
            WRITE_CHARGER_FIELD(address, charger_control, shift, width, value);
            break;
        case P3_CHG_CON1:
            WRITE_CHARGER_FIELD(address, controller.charger_control1, shift, width, value);
            break;
        case P3_CHG_CON2:
            WRITE_CHARGER_FIELD(address, controller.charger_control2, shift, width, value);
            break;
    }
}

ChargerConfig charger_config = {
    .enabled = 1, .full_voltage = 8, .full_current = 4, .off_filter = 100};
