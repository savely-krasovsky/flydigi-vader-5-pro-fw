#include "input/sample.h"
#include "reconstruction/ram.h"

unsigned sample_battery(void)
{
    return controller.sample.percent & 15;
}

/* The SPI receive IRQ can replace the Main frame between axis reads.
 * Repeat the same eight bits in both halves of the 16-bit range. */
unsigned sample_lx(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = input->lx;
    return axis | (axis << 8);
}

unsigned sample_ly(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = 255 - input->ly;
    return axis | (axis << 8);
}

unsigned sample_rx(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = input->rx;
    return axis | (axis << 8);
}

unsigned sample_ry(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = 255 - input->ry;
    return axis | (axis << 8);
}

unsigned sample_lt(void)
{
    return controller.sample.lt;
}

unsigned sample_rt(void)
{
    return controller.sample.rt;
}
