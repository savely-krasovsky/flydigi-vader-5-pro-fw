#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/bytes.h"
#include <string.h>

const char word_field[] = "2";
const char local_name_fields[] = "1C248";
const char local_version_fields[] = "112122";
const char feature_page_fields[] = "111c08";
const char extended_features_fields[] = "1H11c08";
const char remote_version_fields[] = "1H122";
const char remote_feature_fields[] = "1Hc08";
const char qos_fields[] = "1H114444";

#define DECIMAL_PAIR(tens, ones) (10 * ((tens) - '0') + ((ones) - '0'))

/* A pointer argument takes one word. It is read as such, because callers
 * pass pointers to constants and to variables of several types. */
_Static_assert(sizeof(va_list) == sizeof(char *) && sizeof(const uint8_t *) == sizeof(unsigned),
               "PI32v2 pointer argument");

static inline const uint8_t *packet_bytes(va_list *cursor)
{
    const unsigned *slot = (const unsigned *)*cursor;
    const uint8_t *data;
    *cursor += sizeof data;
    __builtin_memcpy((void *)&data, slot, sizeof data);
    return data;
}

int packet_size(const char *format, va_list args)
{
    int length = 0;
    if (!format)
        return 0;
    for (; *format; ++format) {
        switch (*format) {
            case '1':
            case '2':
            case '3':
            case '4':
                length += *format - '0';
                (void)va_arg(args, unsigned);
                break;
            case 'H':
                length += 2;
                (void)va_arg(args, unsigned);
                break;
            case 'A':
                length += BT_ADDRESS_BYTES;
                (void)packet_bytes(&args);
                break;
            case 'l':
                length += va_arg(args, int) + 1;
                break;
            case 'L':
                length += va_arg(args, int);
                break;
            case 'B':
                (void)packet_bytes(&args);
                break;
            case 'C':
                length += 100 * (format[1] - '0');
                length += DECIMAL_PAIR(format[2], format[3]);
                (void)packet_bytes(&args);
                format += 3;
                break;
            case 'c':
                length += DECIMAL_PAIR(format[1], format[2]);
                (void)packet_bytes(&args);
                format += 2;
                break;
            case 'b':
                /* This replaces the running count. It comes first in
                 * the formats that have it. */
                length = DECIMAL_PAIR(format[1], format[2]);
                for (int i = length; i; --i)
                    (void)va_arg(args, unsigned);
                format += 2;
                break;
            default:
                break;
        }
    }
    return length;
}

int packet_encode(uint8_t *data, const char *format, va_list args)
{
    uint8_t *out = data;
    /* B is valid only after a length field. The internal descriptors
     * supply L (implicit size) or l (size prefix) before the payload. */
    int block = 0;
    for (; *format; ++format) {
        unsigned value;
        int count;
        switch (*format) {
            case '1':
            case '2':
                value = va_arg(args, unsigned);
                *out++ = value;
                if (*format == '2')
                    *out++ = value >> 8;
                break;
            case '3':
            case '4':
                value = va_arg(args, unsigned);
                *out++ = value;
                *out++ = value >> 8;
                *out++ = value >> 16;
                if (*format == '4')
                    *out++ = value >> 24;
                break;
            case 'H':
                value = va_arg(args, unsigned);
                *out++ = value;
                *out++ = value >> 8;
                break;
            case 'A':
                memcpy(out, packet_bytes(&args), BT_ADDRESS_BYTES);
                out += BT_ADDRESS_BYTES;
                break;
            case 'l':
                block = va_arg(args, int);
                *out++ = block;
                break;
            case 'L':
                block = va_arg(args, int);
                break;
            case 'B':
                memcpy(out, packet_bytes(&args), block);
                out += block;
                break;
            case 'C':
                count = 100 * (format[1] - '0') + DECIMAL_PAIR(format[2], format[3]);
                memcpy(out, packet_bytes(&args), count);
                out += count;
                format += 3;
                break;
            case 'c':
                count = DECIMAL_PAIR(format[1], format[2]);
                memcpy(out, packet_bytes(&args), count);
                out += count;
                format += 2;
                break;
            case 'b':
                count = DECIMAL_PAIR(format[1], format[2]);
                while (count--)
                    *out++ = va_arg(args, unsigned);
                format += 2;
                break;
            default:
                break;
        }
    }
    return out - data;
}
