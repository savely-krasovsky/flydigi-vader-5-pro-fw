#ifndef SI_BLUETOOTH_FORMAT_H
#define SI_BLUETOOTH_FORMAT_H

#include <stdarg.h>
#include <stdint.h>

extern const char word_field[];
extern const char remote_version_fields[];
extern const char address_fields[];
extern const char extended_fields[];
extern const char feature_fields[];
extern const char remote_feature_fields[];
extern const char page_complete_fields[];

/* Controller format strings are internal descriptors. Each scalar and
 * pointer occupies a single argument word. A B field follows L or l. */
int packet_size(const char *format, va_list args);
int packet_encode(uint8_t *data, const char *format, va_list args);

extern const char local_name_fields[6];
extern const char sniff_fields[7];
extern const char local_version_fields[7];
extern const char feature_page_fields[7];
extern const char extended_features_fields[8];
extern const char qos_fields[9];

#endif
