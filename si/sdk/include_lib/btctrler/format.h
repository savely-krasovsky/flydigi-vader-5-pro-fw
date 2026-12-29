#ifndef SI_BLUETOOTH_FORMAT_H
#define SI_BLUETOOTH_FORMAT_H

#include <stdarg.h>
#include <stdint.h>

/* The parameters of a controller packet, one letter for each field:
 *   1 2 3 4  an integer of so many bytes
 *   H        a connection handle, 2 bytes
 *   A        a device address, 6 bytes
 *   cNN CNNN a block of so many bytes
 *   bNN      so many separate byte arguments
 *   L l      the length of the block B that follows, which l also sends
 * Each argument takes one word. */
int packet_size(const char *format, va_list args);
int packet_encode(uint8_t *data, const char *format, va_list args);

/* The formats that several files use. */
extern const char word_field[2];
extern const char local_name_fields[6];
extern const char local_version_fields[7];
extern const char feature_page_fields[7];
extern const char extended_features_fields[8];
extern const char remote_version_fields[6];
extern const char remote_feature_fields[6];
extern const char qos_fields[9];
/* lmp.c */
extern const char extended_fields[];
extern const char feature_fields[];
/* lmp_event.c */
extern const char address_fields[];
/* sniff.c */
extern const char sniff_fields[7];

#endif
