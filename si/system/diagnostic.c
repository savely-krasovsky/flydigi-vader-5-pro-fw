#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

/* The BR23 diagnostic UART is disabled. Formatting still walks the
 * arguments and counts the characters that would have been transmitted. */
enum { LEFT = 1, ZERO = 2 };

static int skip_atoi(const char **format)
{
    unsigned value = 0;
    while ((uint8_t)(**format - '0') <= 9)
        value = 10 * value + *(*format)++ - '0';
    return value;
}

static int prints(const char *text, int width, int padding)
{
    int count = 0;
    if (width > 0) {
        int length = 0;
        for (const char *p = text; *p; ++p)
            ++length;
        width = length < width ? width - length : 0;
        if (!(padding & LEFT) && width > 0) {
            do {
                ++count;
            } while (width-- > 1);
        }
    }
    for (const char *p = text; *p; ++p)
        ++count;
    while (width > 0) {
        ++count;
        --width;
    }
    return count;
}

static int printi(int value, int base, int is_signed, int width, int padding, int letter)
{
    char buffer[12];
    if (!value) {
        buffer[0] = '0';
        buffer[1] = '\0';
        return prints(buffer, width, padding);
    }
    bool negative = is_signed && base == 10 && value < 0;
    unsigned number = negative ? 0u - (unsigned)value : (unsigned)value;
    char *text = buffer + sizeof buffer - 1;
    *text = '\0';
    while (number) {
        int digit = number % base;
        if (digit > 9)
            digit += letter - '0' - 10;
        *--text = '0' + digit;
        number /= base;
    }
    int count = 0;
    if (negative) {
        if (width && (padding & ZERO)) {
            ++count;
            width = (int)((unsigned)width - 1);
        } else {
            *--text = '-';
        }
    }
    return count + prints(text, width, padding);
}

int vprintf(const char *format, va_list args)
{
    unsigned count = 0;
    char character[2];
    for (; *format; ++format) {
        if (*format == '%') {
            ++format;
            if (!*format)
                break;
            if (*format == '%')
                goto literal;
            int padding = 0;
            if (*format == '-') {
                padding = LEFT;
                ++format;
            }
            while (*format == '0') {
                padding |= ZERO;
                ++format;
            }
            int width = -1;
            if ((uint8_t)(*format - '0') <= 9)
                width = skip_atoi(&format);
            if (*format == '.') {
                ++format;
                if ((uint8_t)(*format - '0') <= 9)
                    skip_atoi(&format);
                else if (*format == '*') {
                    (void)va_arg(args, int);
                    ++format;
                }
            }
            switch ((unsigned char)*format) {
                case 's': {
                    const char *text = va_arg(args, const char *);
                    count += prints(text ? text : "(null)", width, padding);
                    break;
                }
                case 'd':
                    count += printi(va_arg(args, int), 10, true, width, padding, 'a');
                    break;
                case 'p':
                    count +=
                        printi((uintptr_t)va_arg(args, void *), 16, false, width, padding, 'a');
                    break;
                case 'x':
                    count += printi(va_arg(args, unsigned), 16, false, width, padding, 'a');
                    break;
                case 'X':
                    count += printi(va_arg(args, unsigned), 16, false, width, padding, 'A');
                    break;
                case 'u':
                    count += printi(va_arg(args, unsigned), 10, false, width, padding, 'a');
                    break;
                case 'c':
                    character[0] = va_arg(args, int);
                    character[1] = '\0';
                    count += prints(character, width, padding);
                    break;
                case 'l':
                    /* A long long occupies two argument words. The number
                     * converter uses only the low word, even for signed output. */
                    if (format[1] == 'd') {
                        count += printi(va_arg(args, long), 10, true, width, padding, 'a');
                        format += 1;
                    } else if (format[1] == 'l' && format[2] == 'd') {
                        count += printi(va_arg(args, long long), 10, true, width, padding, 'a');
                        format += 2;
                    } else if (format[1] == 'x') {
                        count +=
                            printi(va_arg(args, unsigned long), 16, false, width, padding, 'a');
                        format += 1;
                    } else if (format[1] == 'u') {
                        count +=
                            printi(va_arg(args, unsigned long), 10, false, width, padding, 'a');
                        format += 1;
                    } else if (format[1] == 'l' && format[2] == 'u') {
                        count += printi(va_arg(args, unsigned long long), 10, false, width, padding,
                                        'a');
                        format += 2;
                    }
                    break;
                case 'L':
                    if (format[1] == 'X') {
                        count +=
                            printi(va_arg(args, unsigned long), 16, false, width, padding, 'A');
                        ++format;
                    }
                    break;
            }
            continue;
        }
    literal:
        ++count;
    }
    return count;
}

int perror(const char *format, ...)
{
    (void)format;
    return 0;
}
