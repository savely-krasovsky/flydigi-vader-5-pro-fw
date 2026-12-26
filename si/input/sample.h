#ifndef SI_SAMPLE_H
#define SI_SAMPLE_H

#include <stdint.h>

uint32_t sample_buttons(void);
unsigned sample_battery(void);
unsigned sample_lx(void);
unsigned sample_ly(void);
unsigned sample_rx(void);
unsigned sample_ry(void);
int sample_gyro_x(void);
int sample_gyro_y(void);
int sample_gyro_z(void);
int sample_accel_x(void);
int sample_accel_y(void);
int sample_accel_z(void);
unsigned sample_lt(void);
unsigned sample_rt(void);

#endif
