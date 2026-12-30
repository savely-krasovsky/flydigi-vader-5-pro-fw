#include "driver/charger.h"
#include "cpu/br23/charger_state.h"
#include "driver/p33.h"

volatile uint8_t charger_control = CHARGE_ENABLE | CHARGE_BANDGAP;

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

void chg_reg_set(uint8_t address, uint8_t shift, uint8_t width, uint8_t value)
{
    switch (address) {
        case P3_CHG_WKUP:
            WRITE_CHARGER_FIELD(address, charger_state.wakeup, shift, width, value);
            break;
        case P3_CHG_CON0:
            WRITE_CHARGER_FIELD(address, charger_control, shift, width, value);
            break;
        case P3_CHG_CON1:
            WRITE_CHARGER_FIELD(address, charger_state.control1, shift, width, value);
            break;
        case P3_CHG_CON2:
            WRITE_CHARGER_FIELD(address, charger_state.control2, shift, width, value);
            break;
        default:
            break;
    }
}
