#include "bluetooth/format.h"
#include <string.h>

static int decimal_pair(const char *digits)
{
    return 10 * (digits[0] - '0') + digits[1] - '0';
}

static int decimal_triple(const char *digits)
{
    return 100 * (digits[0] - '0') + decimal_pair(digits + 1);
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
                (void)va_arg(args, const uint8_t *);
                break;
            case 'l':
                length += va_arg(args, int) + 1;
                break;
            case 'L':
                length += va_arg(args, int);
                break;
            case 'B':
                (void)va_arg(args, const uint8_t *);
                break;
            case 'C':
                length += decimal_triple(format + 1);
                (void)va_arg(args, const uint8_t *);
                format += 3;
                break;
            case 'c':
                length += decimal_pair(format + 1);
                (void)va_arg(args, const uint8_t *);
                format += 2;
                break;
            case 'b':
                /* The controller replaces the running count here. Its
                 * variable list of byte arguments normally comes first. */
                length = decimal_pair(format + 1);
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
                memcpy(out, va_arg(args, const uint8_t *), 6);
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
                memcpy(out, va_arg(args, const uint8_t *), block);
                out += block;
                break;
            case 'C':
                count = decimal_triple(format + 1);
                memcpy(out, va_arg(args, const uint8_t *), count);
                out += count;
                format += 3;
                break;
            case 'c':
                count = decimal_pair(format + 1);
                memcpy(out, va_arg(args, const uint8_t *), count);
                out += count;
                format += 2;
                break;
            case 'b':
                count = decimal_pair(format + 1);
                while (count--)
                    *out++ = va_arg(args, unsigned);
                format += 2;
                break;
        }
    }
    return out - data;
}
