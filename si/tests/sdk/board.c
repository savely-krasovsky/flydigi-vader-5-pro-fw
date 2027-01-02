#include "btctrler/hci_transport.h"
#include "driver/cpu/br23/asm/charge.h"
#include "driver/cpu/br23/asm/power/p33.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/cpu/br23/asm/spi.h"
#include "driver/cpu/br23/asm/adc_api.h"
#include "driver/cpu/br23/asm/efuse.h"
#include "field.h"
#include <stdint.h>

_Static_assert(SPI_ROLE_MASTER == 0 && SPI_ROLE_SLAVE == 1 && SPI_MODE_BIDIR_1BIT == 0,
               "SPI role and mode");
_Static_assert(sizeof(struct spi_platform_data) == 8 && _Alignof(struct spi_platform_data) == 4,
               "SPI platform data");
FIELD(spi_platform_data, port, uint8_t, 0);
FIELD(spi_platform_data, mode, uint8_t, 1);
FIELD(spi_platform_data, role, uint8_t, 2);
FIELD(spi_platform_data, clk, uint32_t, 4);

_Static_assert(CHARGE_FULL_V_4202 == 8 && CHARGE_FULL_mA_15 == 4 && CHARGE_mA_20 == 0,
               "Charger settings");
_Static_assert(sizeof(struct charge_platform_data) == 8 &&
                   _Alignof(struct charge_platform_data) == 2,
               "Charger platform data");
FIELD(charge_platform_data, charge_en, uint8_t, 0);
FIELD(charge_platform_data, charge_poweron_en, uint8_t, 1);
FIELD(charge_platform_data, charge_full_V, uint8_t, 2);
FIELD(charge_platform_data, charge_full_mA, uint8_t, 3);
FIELD(charge_platform_data, charge_mA, uint8_t, 4);
FIELD(charge_platform_data, ldo5v_pulldown_en, uint8_t, 5);
FIELD(charge_platform_data, ldo5v_off_filter, uint16_t, 6);

_Static_assert(sizeof(struct clock_critical_handler) == 8 &&
                   _Alignof(struct clock_critical_handler) == 4,
               "Clock change callbacks");
FIELD(clock_critical_handler, enter, void (*)(void), 0);
FIELD(clock_critical_handler, exit, void (*)(void), 4);

_Static_assert(_Generic(&get_vbat_trim, uint16_t (*)(void): 1, default: 0), "get_vbat_trim");
_Static_assert(_Generic(&get_vbg_trim, uint16_t (*)(void): 1, default: 0), "get_vbg_trim");

typedef void (*P33Field)(uint16_t, uint8_t, uint8_t, uint8_t);
typedef void (*ChargeField)(uint8_t, uint8_t, uint8_t, uint8_t);
_Static_assert(_Generic(&P33_CON_SET, P33Field: 1, default: 0), "P33_CON_SET");
_Static_assert(_Generic(&chg_reg_set, ChargeField: 1, default: 0), "chg_reg_set");
_Static_assert(_Generic(&p33_buf, uint8_t (*)(uint8_t): 1, default: 0), "p33_buf");

typedef void (*IrqRequest)(uint8_t, uint8_t, void (*)(void), uint8_t);
_Static_assert(_Generic(&request_irq, IrqRequest: 1, default: 0), "request_irq");

/* The channel encoding and queue depth vary by release. */
typedef uint32_t (*AdcChannelFunction)(uint32_t);
_Static_assert(_Generic(&adc_init, void (*)(void): 1, default: 0), "adc_init");
_Static_assert(_Generic(&adc_add_sample_ch, AdcChannelFunction: 1, default: 0),
               "adc_add_sample_ch");
_Static_assert(_Generic(&adc_get_voltage, AdcChannelFunction: 1, default: 0), "adc_get_voltage");
_Static_assert(_Generic(&adc_get_value, AdcChannelFunction: 1, default: 0), "adc_get_value");
_Static_assert(_Generic(&adc_pmu_detect_en, void (*)(uint32_t): 1, default: 0),
               "adc_pmu_detect_en");
_Static_assert(_Generic(&adc_pmu_ch_select, void (*)(uint32_t): 1, default: 0),
               "adc_pmu_ch_select");
_Static_assert(_Generic(&power_set_wvdd, void (*)(uint8_t): 1, default: 0), "power_set_wvdd");

/* The core and the peripheral bus both use word accesses for these registers. */
TYPE_FIELD(JL_MMU_TypeDef, TLB1_END, uint32_t, 8);
TYPE_FIELD(JL_TypeDef_q32DSP, TTMR_CON, uint32_t, 0xec);
TYPE_FIELD(JL_TypeDef_q32DSP, ILAT_CLR, uint32_t, 0x1a4);
TYPE_FIELD(JL_TIMER_TypeDef, PRD, uint32_t, 8);
TYPE_FIELD(JL_CRC_TypeDef, REG, uint32_t, 4);
TYPE_FIELD(JL_P33_TypeDef, SPI_DAT, uint32_t, 12);
TYPE_FIELD(JL_SFC_TypeDef, BAUD, uint32_t, 4);
TYPE_FIELD(JL_SFCENC_TypeDef, UNENC_ADRL, uint32_t, 12);

/* The in-process H4 link uses the first seven slots. */
_Static_assert(sizeof(hci_transport_t) == 40 && _Alignof(hci_transport_t) == 4, "HCI transport");
typedef void (*PacketHandler)(int, const uint8_t *, int);
TYPE_FIELD(hci_transport_t, name, const char *, 0);
TYPE_FIELD(hci_transport_t, init, void (*)(const void *), 4);
TYPE_FIELD(hci_transport_t, open, int (*)(void), 8);
TYPE_FIELD(hci_transport_t, close, int (*)(void), 12);
TYPE_FIELD(hci_transport_t, register_packet_handler, void (*)(PacketHandler), 16);
TYPE_FIELD(hci_transport_t, can_send_packet_now, int (*)(uint8_t), 20);
TYPE_FIELD(hci_transport_t, send_packet, int (*)(int, const uint8_t *, int), 24);
