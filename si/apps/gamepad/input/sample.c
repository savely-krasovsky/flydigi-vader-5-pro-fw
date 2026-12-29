#include "apps/gamepad/input/sample.h"
#include "apps/gamepad/link/wire.h"
#include "apps/gamepad/link/exchange.h"

enum { BATTERY_LEVEL_MASK = 15 };

unsigned sample_battery(void)
{
    return main_sample()->percent & BATTERY_LEVEL_MASK;
}

unsigned sample_lt(void)
{
    return main_sample()->lt;
}

unsigned sample_rt(void)
{
    return main_sample()->rt;
}

uint32_t sample_buttons(void)
{
    /* The mask starts at an odd byte in the SPI payload. */
    const volatile uint8_t *buttons = main_sample()->buttons;
    return buttons[0] | ((uint32_t)buttons[1] << 8) | ((uint32_t)buttons[2] << 16) |
           ((uint32_t)buttons[3] << 24);
}

/* The SPI receive IRQ can replace the Main frame between axis reads.
 * Repeat the same eight bits in both halves of the 16-bit range. */
static unsigned axis_word(unsigned axis)
{
    return axis | (axis << 8);
}

unsigned sample_lx(void)
{
    return axis_word(main_sample()->lx);
}

unsigned sample_ly(void)
{
    return axis_word(255u - main_sample()->ly);
}

unsigned sample_rx(void)
{
    return axis_word(main_sample()->rx);
}

unsigned sample_ry(void)
{
    return axis_word(255u - main_sample()->ry);
}

/* SPI can refresh each IMU word between reads of the Main frame. */
int sample_gyro_x(void)
{
    return main_sample()->gyro[0];
}

/* The board and Main have opposite Y axes. Narrow after negation so
 * that the most negative sample still represents -32768. */
int sample_gyro_y(void)
{
    return (int16_t)-main_sample()->gyro[1];
}

int sample_gyro_z(void)
{
    return main_sample()->gyro[2];
}

int sample_accel_x(void)
{
    return main_sample()->accel[0];
}

int sample_accel_y(void)
{
    return (int16_t)-main_sample()->accel[1];
}

int sample_accel_z(void)
{
    return main_sample()->accel[2];
}
