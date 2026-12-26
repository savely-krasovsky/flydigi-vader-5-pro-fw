#ifndef SI_BLUETOOTH_FORMAT_H
#define SI_BLUETOOTH_FORMAT_H

#include <stdarg.h>
#include <stdint.h>

extern const char interval_window[];
extern const char word_field[];
extern const char buffer_size_fields[];
extern const char remote_version_fields[];
extern const char offset_fields[];
extern const char address_fields[];
extern const char extended_fields[];
extern const char remove_esco_fields[];
extern const char version_fields[];
extern const char feature_fields[];
extern const char remote_feature_fields[];
extern const char page_complete_fields[];
extern const char role_fields[];
extern const char ll_vendor_fields[];
extern const char block_fields[];
extern const char byte_word_fields[];
extern const char byte_two_words[];
extern const char byte_handle_fields[];
extern const char byte_handle_word[];

/* Controller format strings are internal descriptors. Each scalar and
 * pointer occupies a single argument word. A B field follows L or l. */
int packet_size(const char *format, va_list args);
int packet_encode(uint8_t *data, const char *format, va_list args);

#endif
