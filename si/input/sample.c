#include "input/sample.h"
#include "reconstruction/ram.h"

unsigned sample_battery(void)
{
    return controller.sample.percent & 15;
}

/* Repeat the same eight bits in both halves of the 16-bit range. */
unsigned sample_lx(void)
{
    unsigned axis = controller.sample.lx;
    return axis | (axis << 8);
}

unsigned sample_ly(void)
{
    unsigned axis = 255 - controller.sample.ly;
    return axis | (axis << 8);
}

unsigned sample_rx(void)
{
    unsigned axis = controller.sample.rx;
    return axis | (axis << 8);
}

unsigned sample_ry(void)
{
    unsigned axis = 255 - controller.sample.ry;
    return axis | (axis << 8);
}

int sample_gyro_x(void)
{
    return controller.sample.gyro[0];
}

/* The board and Main have opposite Y axes. Narrow after negation so
 * that the most negative sample still represents -32768. */
int sample_gyro_y(void)
{
    return (int16_t)-controller.sample.gyro[1];
}

int sample_gyro_z(void)
{
    return controller.sample.gyro[2];
}

int sample_accel_x(void)
{
    return controller.sample.accel[0];
}

int sample_accel_y(void)
{
    return (int16_t)-controller.sample.accel[1];
}

int sample_accel_z(void)
{
    return controller.sample.accel[2];
}

unsigned sample_lt(void)
{
    return controller.sample.lt;
}

unsigned sample_rt(void)
{
    return controller.sample.rt;
}

uint32_t sample_buttons(void)
{
    /* The mask starts at an odd byte in the SPI payload. */
    const uint8_t *buttons = controller.sample.buttons;
    return buttons[0] | ((uint32_t)buttons[1] << 8) | ((uint32_t)buttons[2] << 16) |
           ((uint32_t)buttons[3] << 24);
}
