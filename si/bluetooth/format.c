#include "bluetooth/format.h"
#include <string.h>

#define DECIMAL_PAIR(tens, ones) (10 * ((tens) - '0') + ((ones) - '0'))

/* Addresses, read-only constants and writable payloads all occupy one
 * PI32v2 word. Read the slot without imposing one C pointer type on
 * callers of the variadic controller event API. */
_Static_assert(sizeof(va_list) == sizeof(char *) && sizeof(const uint8_t *) == sizeof(unsigned),
               "PI32v2 pointer argument");

static inline const uint8_t *packet_bytes(va_list *cursor)
{
    const unsigned *slot = (const unsigned *)*cursor;
    const uint8_t *data;
    *cursor += sizeof data;
    __builtin_memcpy(&data, slot, sizeof data);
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
                length += 6;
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
                /* The controller replaces the running count here. Its
                 * variable list of byte arguments normally comes first. */
                length = DECIMAL_PAIR(format[1], format[2]);
                for (int i = length; i; --i)
                    (void)va_arg(args, unsigned);
                format += 2;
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
    int block;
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
                memcpy(out, packet_bytes(&args), 6);
                out += 6;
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
                count = 100 * (format[1] - '0') + 10 * (format[2] - '0') + (format[3] - '0');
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
        }
    }
    return out - data;
}
