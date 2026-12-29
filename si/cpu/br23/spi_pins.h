#ifndef SI_SPI_PINS_H
#define SI_SPI_PINS_H

#include "driver/spi.h"
#include "include_lib/driver/cpu/br23/asm/spi.h"
#include <stddef.h>
#include <stdint.h>

enum { SPI_NO_PIN = UINT8_MAX };

typedef enum { PIN_OUTPUT, PIN_INPUT } PinDirection;

typedef struct {
    uint8_t select, input, output, clock, data2, data3;
} SpiPins;

typedef struct {
    unsigned count;
    SpiPins group[2];
} SpiRoutes;

_Static_assert(sizeof(SpiPins) == 6 && offsetof(SpiPins, clock) == 3, "SPI signals");
_Static_assert(sizeof(SpiRoutes) == 16 && offsetof(SpiRoutes, group) == 4, "SPI routes");

extern const struct spi_platform_data *const spi_config[SPI_COUNT];
extern const SpiRoutes spi_routes[SPI_COUNT];

void spi_pin(uint8_t pin, PinDirection direction);

extern void (*const spi_mux[SPI_COUNT])(uint8_t group);

uint8_t spi_index(int device);
uint8_t spi_group(int device);
uint8_t spi_role(int device);

#endif
