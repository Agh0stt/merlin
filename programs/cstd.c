#include "ctype.h"
#include "errno.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

static int cstd_errno_value;

int *__errno_location(void)
{
    return &cstd_errno_value;
}

static int cstd_is_digit_for_base(int character, unsigned int base)
{
    unsigned int digit;
    if (character >= '0' && character <= '9') {
        digit = (unsigned int)(character - '0');
    } else if (character >= 'a' && character <= 'z') {
        digit = (unsigned int)(character - 'a' + 10);
    } else if (character >= 'A' && character <= 'Z') {
        digit = (unsigned int)(character - 'A' + 10);
    } else {
        return -1;
    }
    return digit < base ? (int)digit : -1;
}

static unsigned long long cstd_divmod_small(unsigned long long value,
    unsigned int divisor, unsigned int *remainder)
{
    unsigned long long quotient = 0;
    unsigned int rem = 0;
    int bit;
    for (bit = 63; bit >= 0; bit--) {
        rem = (rem << 1) | (unsigned int)((value >> bit) & 1u);
        if (rem >= divisor) {
            rem -= divisor;
            quotient |= 1ull << bit;
        }
    }
    *remainder = rem;
    return quotient;
}

static unsigned long long cstd_parse_unsigned(const char *text, char **end,
    int base, int *negative, int *overflow, unsigned long long limit)
{
    const char *cursor = text;
    unsigned long long value = 0;
    unsigned long long limit_quotient;
    unsigned int limit_remainder;
    int digit;
    int any = 0;

    *negative = 0;
    *overflow = 0;
    if (text == 0) {
        if (end != 0) { *end = 0; }
        errno = EINVAL;
        return 0;
    }
    while (isspace((unsigned char)*cursor)) { cursor++; }
    if (*cursor == '+' || *cursor == '-') {
        *negative = *cursor == '-';
        cursor++;
    }
    if (base != 0 && (base < 2 || base > 36)) {
        errno = EINVAL;
        if (end != 0) { *end = (char *)text; }
        return 0;
    }
    if ((base == 0 || base == 16) && cursor[0] == '0' &&
        (cursor[1] == 'x' || cursor[1] == 'X') &&
        cstd_is_digit_for_base((unsigned char)cursor[2], 16) >= 0) {
        base = 16;
        cursor += 2;
    } else if (base == 0) {
        base = cursor[0] == '0' ? 8 : 10;
    }
    limit_quotient = cstd_divmod_small(limit, (unsigned int)base,
        &limit_remainder);
    while ((digit = cstd_is_digit_for_base((unsigned char)*cursor,
        (unsigned int)base)) >= 0) {
        any = 1;
        if (!*overflow) {
            if (value > limit_quotient ||
                (value == limit_quotient &&
                    (unsigned int)digit > limit_remainder)) {
                *overflow = 1;
            } else {
                value = value * (unsigned int)base + (unsigned int)digit;
            }
        }
        cursor++;
    }
    if (end != 0) { *end = (char *)(any ? cursor : text); }
    if (!any) { return 0; }
    return value;
}

long long strtoll(const char *text, char **end, int base)
{
    int negative;
    int overflow;
    unsigned long long limit = 0x7fffffffffffffffull;
    unsigned long long magnitude;
    if (text != 0) {
        const char *cursor = text;
        while (isspace((unsigned char)*cursor)) { cursor++; }
        if (*cursor == '-') { limit++; }
    }
    magnitude = cstd_parse_unsigned(text, end, base, &negative, &overflow,
        limit);
    if (overflow) {
        errno = ERANGE;
        return negative ? (-0x7fffffffffffffffll - 1ll) :
            0x7fffffffffffffffll;
    }
    if (negative) {
        if (magnitude == 0x8000000000000000ull) {
            return (-0x7fffffffffffffffll - 1ll);
        }
        return -(long long)magnitude;
    }
    return (long long)magnitude;
}

unsigned long long strtoull(const char *text, char **end, int base)
{
    int negative;
    int overflow;
    unsigned long long value = cstd_parse_unsigned(text, end, base,
        &negative, &overflow, 0xffffffffffffffffull);
    if (overflow) {
        errno = ERANGE;
        return 0xffffffffffffffffull;
    }
    return negative ? 0ull - value : value;
}

long strtol(const char *text, char **end, int base)
{
    int negative;
    int overflow;
    unsigned long long limit = 0x7fffffffull;
    unsigned long long magnitude;
    if (text != 0) {
        const char *cursor = text;
        while (isspace((unsigned char)*cursor)) { cursor++; }
        if (*cursor == '-') { limit++; }
    }
    magnitude = cstd_parse_unsigned(text, end, base, &negative, &overflow,
        limit);
    if (overflow) {
        errno = ERANGE;
        return negative ? (-2147483647L - 1L) : 2147483647L;
    }
    if (negative) {
        if (magnitude == 0x80000000ull) { return (-2147483647L - 1L); }
        return -(long)magnitude;
    }
    return (long)magnitude;
}

unsigned long strtoul(const char *text, char **end, int base)
{
    int negative;
    int overflow;
    unsigned long long value = cstd_parse_unsigned(text, end, base,
        &negative, &overflow, 0xffffffffull);
    if (overflow) {
        errno = ERANGE;
        return 0xfffffffful;
    }
    return negative ? 0ul - (unsigned long)value : (unsigned long)value;
}

int atoi(const char *text)
{
    return (int)strtol(text, 0, 10);
}

long atol(const char *text)
{
    return strtol(text, 0, 10);
}

long long atoll(const char *text)
{
    return strtoll(text, 0, 10);
}

double strtod(const char *text, char **end)
{
    const char *cursor = text;
    double value = 0.0;
    double scale = 1.0;
    int negative = 0;
    int any = 0;
    int exponent = 0;
    int exponent_negative = 0;
    if (text == 0) {
        if (end != 0) { *end = 0; }
        errno = EINVAL;
        return 0.0;
    }
    while (isspace((unsigned char)*cursor)) { cursor++; }
    if (*cursor == '+' || *cursor == '-') {
        negative = *cursor == '-';
        cursor++;
    }
    while (isdigit((unsigned char)*cursor)) {
        any = 1;
        value = value * 10.0 + (double)(*cursor - '0');
        cursor++;
    }
    if (*cursor == '.') {
        cursor++;
        while (isdigit((unsigned char)*cursor)) {
            any = 1;
            scale *= 0.1;
            value += (double)(*cursor - '0') * scale;
            cursor++;
        }
    }
    if (!any) {
        if (end != 0) { *end = (char *)text; }
        return 0.0;
    }
    if (*cursor == 'e' || *cursor == 'E') {
        const char *exp_start = cursor;
        const char *exp_digits;
        cursor++;
        if (*cursor == '+' || *cursor == '-') {
            exponent_negative = *cursor == '-';
            cursor++;
        }
        exp_digits = cursor;
        while (isdigit((unsigned char)*cursor)) {
            if (exponent < 10000) {
                exponent = exponent * 10 + (*cursor - '0');
                if (exponent > 10000) { exponent = 10000; }
            }
            cursor++;
        }
        if (cursor == exp_digits) { cursor = exp_start; }
    }
    if (end != 0) { *end = (char *)cursor; }
    if (exponent_negative) {
        while (exponent-- > 0) { value *= 0.1; }
    } else {
        while (exponent-- > 0) { value *= 10.0; }
    }
    return negative ? -value : value;
}

double atof(const char *text)
{
    return strtod(text, 0);
}

int abs(int value)
{
    return value < 0 ? -value : value;
}

long labs(long value)
{
    return value < 0 ? -value : value;
}

long long llabs(long long value)
{
    return value < 0 ? -value : value;
}

div_t div(int numerator, int denominator)
{
    div_t result;
    result.quot = numerator / denominator;
    result.rem = numerator % denominator;
    return result;
}

ldiv_t ldiv(long numerator, long denominator)
{
    ldiv_t result;
    result.quot = numerator / denominator;
    result.rem = numerator % denominator;
    return result;
}

lldiv_t lldiv(long long numerator, long long denominator)
{
    lldiv_t result;
    unsigned long long numerator_magnitude = numerator < 0 ?
        0ull - (unsigned long long)numerator : (unsigned long long)numerator;
    unsigned long long denominator_magnitude = denominator < 0 ?
        0ull - (unsigned long long)denominator : (unsigned long long)denominator;
    unsigned long long quotient = 0;
    unsigned long long remainder = 0;
    int bit;
    if (denominator_magnitude == 0) {
        result.quot = 0;
        result.rem = 0;
        errno = EDOM;
        return result;
    }
    for (bit = 63; bit >= 0; bit--) {
        unsigned long long old_remainder = remainder;
        remainder = (remainder << 1) |
            ((numerator_magnitude >> bit) & 1ull);
        if (remainder < old_remainder || remainder >= denominator_magnitude) {
            remainder -= denominator_magnitude;
            quotient |= 1ull << bit;
        }
    }
    result.quot = ((numerator < 0) != (denominator < 0)) ?
        -(long long)quotient : (long long)quotient;
    result.rem = numerator < 0 ? -(long long)remainder : (long long)remainder;
    return result;
}

static unsigned int cstd_random_state = 1;

int rand(void)
{
    cstd_random_state = cstd_random_state * 1103515245u + 12345u;
    return (int)((cstd_random_state >> 1) & RAND_MAX);
}

void srand(unsigned int seed)
{
    cstd_random_state = seed;
}

static void cstd_swap_bytes(unsigned char *left, unsigned char *right,
    size_t size)
{
    size_t i;
    for (i = 0; i < size; i++) {
        unsigned char temporary = left[i];
        left[i] = right[i];
        right[i] = temporary;
    }
}

static void cstd_sift_down(unsigned char *base, size_t start, size_t end,
    size_t size, int (*compare)(const void *, const void *))
{
    size_t root = start;
    while (root <= (end - 1u) / 2u) {
        size_t child = root * 2u + 1u;
        if (child >= end) { return; }
        if (child + 1u < end &&
            compare(base + child * size, base + (child + 1u) * size) < 0) {
            child++;
        }
        if (compare(base + root * size, base + child * size) >= 0) {
            return;
        }
        cstd_swap_bytes(base + root * size, base + child * size, size);
        root = child;
    }
}

void qsort(void *memory, size_t count, size_t size,
    int (*compare)(const void *, const void *))
{
    unsigned char *base = (unsigned char *)memory;
    size_t start;
    size_t end;
    if (base == 0 || compare == 0 || size == 0 || count < 2 ||
        count > 0xffffffffu / size) { return; }
    start = count / 2u;
    while (start > 0) {
        start--;
        cstd_sift_down(base, start, count, size, compare);
    }
    end = count;
    while (end > 1) {
        end--;
        cstd_swap_bytes(base, base + end * size, size);
        cstd_sift_down(base, 0, end, size, compare);
    }
}

void *bsearch(const void *key, const void *memory, size_t count, size_t size,
    int (*compare)(const void *, const void *))
{
    const unsigned char *base = (const unsigned char *)memory;
    size_t low = 0;
    size_t high = count;
    if (key == 0 || base == 0 || compare == 0 || size == 0 ||
        count > 0xffffffffu / size) { return 0; }
    while (low < high) {
        size_t middle = low + (high - low) / 2u;
        const unsigned char *item = base + middle * size;
        int order = compare(key, item);
        if (order < 0) {
            high = middle;
        } else if (order > 0) {
            low = middle + 1u;
        } else {
            return (void *)item;
        }
    }
    return 0;
}

void _Exit(int status)
{
    __asm__ volatile ("int $0x80" : : "a" (2), "b" (status) : "memory");
    for (;;) { __asm__ volatile ("hlt"); }
}

extern void __merlin_run_fini_array(void) __attribute__((weak));

void exit(int status)
{
    if (__merlin_run_fini_array != 0) { __merlin_run_fini_array(); }
    _Exit(status);
}

void abort(void)
{
    _Exit(134);
}

typedef struct cstd_format_output {
    char *buffer;
    size_t capacity;
    size_t count;
} cstd_format_output;

static void cstd_format_char(cstd_format_output *output, char character)
{
    if (output->capacity != 0 && output->count < output->capacity - 1u) {
        output->buffer[output->count] = character;
    }
    if (output->count < 0xffffffffu) { output->count++; }
}

static void cstd_format_repeat(cstd_format_output *output, char character,
    size_t count)
{
    while (count-- != 0) { cstd_format_char(output, character); }
}

static unsigned int cstd_format_number(cstd_format_output *output,
    unsigned long long value, unsigned int base, int uppercase,
    int is_signed, int negative, int plus, int space, int alternate,
    int left, int zero, int width, int precision)
{
    char reversed[65];
    char prefix[3];
    unsigned int digits = 0;
    unsigned int prefix_length = 0;
    unsigned int zeros;
    unsigned int padding;
    unsigned int body_length;
    unsigned int remainder;
    unsigned int i;
    const char *alphabet = uppercase ? "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ" :
        "0123456789abcdefghijklmnopqrstuvwxyz";
    if (value != 0 || precision != 0) {
        do {
            value = cstd_divmod_small(value, base, &remainder);
            reversed[digits++] = alphabet[remainder];
        } while (value != 0 && digits < sizeof(reversed));
    }
    if (negative) {
        prefix[prefix_length++] = '-';
    } else if (is_signed && plus) {
        prefix[prefix_length++] = '+';
    } else if (is_signed && space) {
        prefix[prefix_length++] = ' ';
    }
    if (alternate && base == 16 && digits != 0) {
        prefix[prefix_length++] = '0';
        prefix[prefix_length++] = uppercase ? 'X' : 'x';
    } else if (alternate && base == 8 &&
        (digits == 0 || reversed[digits - 1] != '0')) {
        prefix[prefix_length++] = '0';
    }
    zeros = precision > (int)digits ? (unsigned int)precision - digits : 0;
    body_length = prefix_length + zeros + digits;
    padding = width > (int)body_length ? (unsigned int)width - body_length : 0;
    if (!left && !(zero && precision < 0)) {
        cstd_format_repeat(output, ' ', padding);
    }
    for (i = 0; i < prefix_length; i++) { cstd_format_char(output, prefix[i]); }
    if (!left && zero && precision < 0) {
        cstd_format_repeat(output, '0', padding);
    }
    cstd_format_repeat(output, '0', zeros);
    while (digits != 0) { cstd_format_char(output, reversed[--digits]); }
    if (left) { cstd_format_repeat(output, ' ', padding); }
    return 0;
}

static unsigned long long cstd_format_unsigned_arg(va_list *args, int length)
{
    switch (length) {
    case 1: return (unsigned char)__builtin_va_arg(*args, unsigned int);
    case 2: return (unsigned short)__builtin_va_arg(*args, unsigned int);
    case 3: return (unsigned long)__builtin_va_arg(*args, unsigned long);
    case 4: return __builtin_va_arg(*args, unsigned long long);
    case 5: return __builtin_va_arg(*args, size_t);
    case 6: return (unsigned int)__builtin_va_arg(*args, unsigned int);
    case 7: return __builtin_va_arg(*args, unsigned long long);
    default: return __builtin_va_arg(*args, unsigned int);
    }
}

int vsnprintf(char *destination, size_t capacity, const char *format,
    va_list input_args)
{
    cstd_format_output output;
    va_list args;
    const char *cursor;
    if (format == 0 || (destination == 0 && capacity != 0)) {
        errno = EINVAL;
        return -1;
    }
    output.buffer = destination;
    output.capacity = capacity;
    output.count = 0;
    __builtin_va_copy(args, input_args);
    cursor = format;
    while (*cursor != '\0' && output.count < 0x7fffffffu) {
        int left = 0;
        int plus = 0;
        int space = 0;
        int alternate = 0;
        int zero = 0;
        int width = 0;
        int precision = -1;
        int length = 0;
        char specifier;
        if (*cursor != '%') {
            cstd_format_char(&output, *cursor++);
            continue;
        }
        cursor++;
        if (*cursor == '%') {
            cstd_format_char(&output, '%');
            cursor++;
            continue;
        }
        for (;;) {
            if (*cursor == '-') { left = 1; }
            else if (*cursor == '+') { plus = 1; }
            else if (*cursor == ' ') { space = 1; }
            else if (*cursor == '#') { alternate = 1; }
            else if (*cursor == '0') { zero = 1; }
            else { break; }
            cursor++;
        }
        if (*cursor == '*') {
            width = __builtin_va_arg(args, int);
            cursor++;
            if (width < 0) { left = 1; width = -width; }
        } else {
            while (isdigit((unsigned char)*cursor)) {
                if (width < 1000000) { width = width * 10 + (*cursor - '0'); }
                cursor++;
            }
        }
        if (*cursor == '.') {
            cursor++;
            precision = 0;
            if (*cursor == '*') {
                precision = __builtin_va_arg(args, int);
                cursor++;
                if (precision < 0) { precision = -1; }
            } else {
                while (isdigit((unsigned char)*cursor)) {
                    if (precision < 1000000) {
                        precision = precision * 10 + (*cursor - '0');
                    }
                    cursor++;
                }
            }
        }
        if (*cursor == 'h') {
            cursor++;
            length = *cursor == 'h' ? (cursor++, 1) : 2;
        } else if (*cursor == 'l') {
            cursor++;
            length = *cursor == 'l' ? (cursor++, 4) : 3;
        } else if (*cursor == 'z') { cursor++; length = 5; }
        else if (*cursor == 't') { cursor++; length = 6; }
        else if (*cursor == 'j') { cursor++; length = 7; }
        specifier = *cursor;
        if (specifier == '\0') { break; }
        cursor++;
        if (specifier == 'd' || specifier == 'i') {
            long long signed_value;
            unsigned long long magnitude;
            int negative;
            switch (length) {
            case 1: signed_value = (signed char)__builtin_va_arg(args, int); break;
            case 2: signed_value = (short)__builtin_va_arg(args, int); break;
            case 3: signed_value = __builtin_va_arg(args, long); break;
            case 4: signed_value = __builtin_va_arg(args, long long); break;
            case 5: signed_value = (int)__builtin_va_arg(args, size_t); break;
            case 6: signed_value = __builtin_va_arg(args, int); break;
            case 7: signed_value = __builtin_va_arg(args, long long); break;
            default: signed_value = __builtin_va_arg(args, int); break;
            }
            negative = signed_value < 0;
            magnitude = negative ? 0ull - (unsigned long long)signed_value :
                (unsigned long long)signed_value;
            cstd_format_number(&output, magnitude, 10, 0, 1, negative,
                plus, space, 0, left, zero, width, precision);
        } else if (specifier == 'u' || specifier == 'o' ||
            specifier == 'x' || specifier == 'X') {
            unsigned int base = specifier == 'o' ? 8u :
                ((specifier == 'x' || specifier == 'X') ? 16u : 10u);
            cstd_format_number(&output, cstd_format_unsigned_arg(&args, length),
                base, specifier == 'X', 0, 0, 0, 0, alternate, left,
                zero, width, precision);
        } else if (specifier == 'p') {
            unsigned long long pointer = (unsigned int)
                __builtin_va_arg(args, void *);
            cstd_format_number(&output, pointer, 16, 0, 0, 0, 0, 0, 1,
                left, zero, width, precision);
        } else if (specifier == 'c') {
            char character = (char)__builtin_va_arg(args, int);
            int padding = width > 1 ? width - 1 : 0;
            if (!left) { cstd_format_repeat(&output, ' ', (size_t)padding); }
            cstd_format_char(&output, character);
            if (left) { cstd_format_repeat(&output, ' ', (size_t)padding); }
        } else if (specifier == 's') {
            const char *text = __builtin_va_arg(args, const char *);
            size_t text_length;
            size_t padding;
            if (text == 0) { text = "(null)"; }
            text_length = precision < 0 ? strlen(text) :
                strnlen(text, (size_t)precision);
            padding = width > (int)text_length ?
                (size_t)width - text_length : 0;
            if (!left) { cstd_format_repeat(&output, ' ', padding); }
            while (text_length-- != 0) { cstd_format_char(&output, *text++); }
            if (left) { cstd_format_repeat(&output, ' ', padding); }
        } else if (specifier == 'n') {
            switch (length) {
            case 1: *__builtin_va_arg(args, signed char *) =
                (signed char)output.count; break;
            case 2: *__builtin_va_arg(args, short *) =
                (short)output.count; break;
            case 3: *__builtin_va_arg(args, long *) =
                (long)output.count; break;
            case 4: *__builtin_va_arg(args, long long *) =
                (long long)output.count; break;
            case 5: *__builtin_va_arg(args, size_t *) = output.count; break;
            default: *__builtin_va_arg(args, int *) = (int)output.count; break;
            }
        } else if (specifier == 'a' || specifier == 'A' ||
            specifier == 'e' || specifier == 'E' || specifier == 'f' ||
            specifier == 'F' || specifier == 'g' || specifier == 'G') {
            (void)__builtin_va_arg(args, double);
            __builtin_va_end(args);
            errno = ENOSYS;
            if (capacity != 0) {
                size_t terminator = output.count < capacity ? output.count :
                    capacity - 1u;
                destination[terminator] = '\0';
            }
            return -1;
        } else {
            cstd_format_char(&output, '%');
            cstd_format_char(&output, specifier);
        }
    }
    __builtin_va_end(args);
    if (capacity != 0) {
        size_t terminator = output.count < capacity ? output.count : capacity - 1u;
        destination[terminator] = '\0';
    }
    if (*cursor != '\0' || output.count > 0x7fffffffU) {
        errno = EOVERFLOW;
        return -1;
    }
    return (int)output.count;
}

int isdigit(int character)
{
    return character >= '0' && character <= '9';
}

int islower(int character)
{
    return character >= 'a' && character <= 'z';
}

int isupper(int character)
{
    return character >= 'A' && character <= 'Z';
}

int isalpha(int character)
{
    return islower(character) || isupper(character);
}

int isalnum(int character)
{
    return isalpha(character) || isdigit(character);
}

int isblank(int character)
{
    return character == ' ' || character == '\t';
}

int iscntrl(int character)
{
    return (character >= 0 && character < 32) || character == 127;
}

int isspace(int character)
{
    return character == ' ' || (character >= '\t' && character <= '\r');
}

int isprint(int character)
{
    return character >= 32 && character <= 126;
}

int isgraph(int character)
{
    return character >= 33 && character <= 126;
}

int ispunct(int character)
{
    return isgraph(character) && !isalnum(character);
}

int isxdigit(int character)
{
    return isdigit(character) ||
        (character >= 'a' && character <= 'f') ||
        (character >= 'A' && character <= 'F');
}

int tolower(int character)
{
    return isupper(character) ? character + ('a' - 'A') : character;
}

int toupper(int character)
{
    return islower(character) ? character - ('a' - 'A') : character;
}

int strncmp(const char *left, const char *right, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        unsigned char a = (unsigned char)left[i];
        unsigned char b = (unsigned char)right[i];
        if (a != b) { return (int)a - (int)b; }
        if (a == 0) { return 0; }
    }
    return 0;
}

void *memchr(const void *memory, int character, size_t count)
{
    const unsigned char *bytes = (const unsigned char *)memory;
    unsigned char wanted = (unsigned char)character;
    size_t i;
    for (i = 0; i < count; i++) {
        if (bytes[i] == wanted) { return (void *)(bytes + i); }
    }
    return 0;
}

size_t strnlen(const char *text, size_t maximum)
{
    size_t length = 0;
    while (length < maximum && text[length] != '\0') { length++; }
    return length;
}

char *strcat(char *destination, const char *source)
{
    size_t offset = strlen(destination);
    size_t i = 0;
    do {
        destination[offset + i] = source[i];
    } while (source[i++] != '\0');
    return destination;
}

char *strncat(char *destination, const char *source, size_t count)
{
    size_t offset = strlen(destination);
    size_t i = 0;
    while (i < count && source[i] != '\0') {
        destination[offset + i] = source[i];
        i++;
    }
    destination[offset + i] = '\0';
    return destination;
}

char *strchr(const char *text, int character)
{
    unsigned char wanted = (unsigned char)character;
    while ((unsigned char)*text != wanted) {
        if (*text == '\0') { return 0; }
        text++;
    }
    return (char *)text;
}

char *strrchr(const char *text, int character)
{
    const char *last = 0;
    unsigned char wanted = (unsigned char)character;
    for (;;) {
        if ((unsigned char)*text == wanted) { last = text; }
        if (*text == '\0') { break; }
        text++;
    }
    return (char *)last;
}

char *strstr(const char *text, const char *substring)
{
    size_t length;
    if (*substring == '\0') { return (char *)text; }
    length = strlen(substring);
    while (*text != '\0') {
        if (*text == *substring && strncmp(text, substring, length) == 0) {
            return (char *)text;
        }
        text++;
    }
    return 0;
}

static int cstd_in_set(unsigned char character, const char *set)
{
    while (*set != '\0') {
        if ((unsigned char)*set++ == character) { return 1; }
    }
    return 0;
}

size_t strspn(const char *text, const char *accept)
{
    size_t length = 0;
    while (text[length] != '\0' &&
        cstd_in_set((unsigned char)text[length], accept)) { length++; }
    return length;
}

size_t strcspn(const char *text, const char *reject)
{
    size_t length = 0;
    while (text[length] != '\0' &&
        !cstd_in_set((unsigned char)text[length], reject)) { length++; }
    return length;
}

char *strpbrk(const char *text, const char *accept)
{
    while (*text != '\0') {
        if (cstd_in_set((unsigned char)*text, accept)) { return (char *)text; }
        text++;
    }
    return 0;
}

char *strtok_r(char *text, const char *delimiters, char **state)
{
    char *start;
    if (state == 0 || delimiters == 0) { return 0; }
    if (text == 0) { text = *state; }
    if (text == 0) { return 0; }
    text += strspn(text, delimiters);
    if (*text == '\0') {
        *state = text;
        return 0;
    }
    start = text;
    text += strcspn(text, delimiters);
    if (*text != '\0') { *text++ = '\0'; }
    *state = text;
    return start;
}

char *strtok(char *text, const char *delimiters)
{
    static char *state;
    return strtok_r(text, delimiters, &state);
}

char *strerror(int error_number)
{
    switch (error_number) {
    case 0: return "No error";
    case EPERM: return "Operation not permitted";
    case ENOENT: return "No such file or directory";
    case EIO: return "Input/output error";
    case EBADF: return "Bad file descriptor";
    case ENOMEM: return "Out of memory";
    case EACCES: return "Permission denied";
    case EEXIST: return "File exists";
    case ENOTDIR: return "Not a directory";
    case EISDIR: return "Is a directory";
    case EINVAL: return "Invalid argument";
    case ENFILE: return "File table full";
    case EMFILE: return "Too many open files";
    case ESPIPE: return "Invalid seek";
    case ERANGE: return "Result out of range";
    case ENOSYS: return "Function not implemented";
    case EOVERFLOW: return "Value too large";
    case EILSEQ: return "Invalid byte sequence";
    case EDOM: return "Domain error";
    default: return "Unknown error";
    }
}
