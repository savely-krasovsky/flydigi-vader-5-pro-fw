#ifndef SI_BLUETOOTH_FORMAT_H
#define SI_BLUETOOTH_FORMAT_H

#include <stdarg.h>
#include <stdint.h>

/* Controller format strings are internal descriptors. Each scalar and
 * pointer occupies a single argument word. A B field follows L or l. */
int packet_size(const char *format, va_list args);
int packet_encode(uint8_t *data, const char *format, va_list args);

#endif
