#include "ctype.h"
#include "errno.h"
#include "stdio.h"
#include "stdlib.h"

typedef struct merlin_scan_source {
    FILE *stream;
    const char *text;
    size_t text_offset;
    size_t consumed;
    unsigned char pushback[8];
    unsigned int pushback_count;
    int input_failure;
} merlin_scan_source;

enum {
    MERLIN_SCAN_LEN_DEFAULT = 0,
    MERLIN_SCAN_LEN_HH,
    MERLIN_SCAN_LEN_H,
    MERLIN_SCAN_LEN_L,
    MERLIN_SCAN_LEN_LL,
    MERLIN_SCAN_LEN_J,
    MERLIN_SCAN_LEN_Z,
    MERLIN_SCAN_LEN_T,
    MERLIN_SCAN_LEN_CAP_L
};

static int merlin_scan_get(merlin_scan_source *source)
{
    int character;
    if (source->pushback_count != 0) {
        character = source->pushback[--source->pushback_count];
    } else if (source->stream != 0) {
        character = fgetc(source->stream);
    } else if (source->text[source->text_offset] != '\0') {
        character = (unsigned char)source->text[source->text_offset++];
    } else {
        character = EOF;
    }
    if (character == EOF) {
        source->input_failure = 1;
        return EOF;
    }
    source->consumed++;
    return (unsigned char)character;
}

static int merlin_scan_get_limited(merlin_scan_source *source,
    unsigned int width, unsigned int *used)
{
    if (width != 0 && *used >= width) { return EOF; }
    {
        int character = merlin_scan_get(source);
        if (character != EOF) { (*used)++; }
        return character;
    }
}

static int merlin_scan_unget(merlin_scan_source *source, int character,
    unsigned int *used)
{
    if (character == EOF || source->consumed == 0 ||
        source->pushback_count >= sizeof(source->pushback)) { return EOF; }
    source->pushback[source->pushback_count++] = (unsigned char)character;
    source->consumed--;
    source->input_failure = 0;
    if (used != 0 && *used != 0) { (*used)--; }
    return character;
}

static void merlin_scan_skip_space(merlin_scan_source *source)
{
    int character;
    do {
        character = merlin_scan_get(source);
    } while (character != EOF && isspace((unsigned char)character));
    if (character != EOF) { (void)merlin_scan_unget(source, character, 0); }
}

static int merlin_scan_digit(int character, unsigned int base)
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

static unsigned long long merlin_scan_divmod_small(unsigned long long value,
    unsigned int divisor, unsigned int *remainder)
{
    unsigned long long quotient = 0;
    unsigned int rem = 0;
    int bit;
    for (bit = 63; bit >= 0; bit--) {
        rem = (rem << 1) | (unsigned int)((value >> bit) & 1ull);
        if (rem >= divisor) {
            rem -= divisor;
            quotient |= 1ull << bit;
        }
    }
    *remainder = rem;
    return quotient;
}

static int merlin_scan_integer(merlin_scan_source *source,
    unsigned int width, unsigned int base_mode, int is_signed,
    unsigned long long *magnitude, int *negative, int *overflow)
{
    unsigned int used = 0;
    unsigned int base = base_mode;
    unsigned int digit_count = 0;
    unsigned long long limit;
    unsigned long long quotient_limit;
    unsigned int remainder_limit;
    unsigned long long value = 0;
    int character;
    int digit;

    *negative = 0;
    *overflow = 0;
    character = merlin_scan_get_limited(source, width, &used);
    if (character == '+' || character == '-') {
        *negative = character == '-';
        character = merlin_scan_get_limited(source, width, &used);
    }
    if (character == EOF) { return 0; }
    limit = is_signed ? (*negative ? 0x8000000000000000ull :
        0x7fffffffffffffffull) : 0xffffffffffffffffull;
    if (base == 0) { base = character == '0' ? 8u : 10u; }

    /* A 0x prefix only belongs to the conversion if a hex digit follows it. */
    if (character == '0' && (base_mode == 0 || base_mode == 16) &&
        (width == 0 || used < width)) {
        int prefix = merlin_scan_get_limited(source, width, &used);
        if (prefix == 'x' || prefix == 'X') {
            int after_prefix = merlin_scan_get_limited(source, width, &used);
            int after_digit = merlin_scan_digit(after_prefix, 16);
            if (after_digit >= 0) {
                base = 16;
                character = after_prefix;
            } else {
                if (after_prefix != EOF) {
                    (void)merlin_scan_unget(source, after_prefix, &used);
                }
                (void)merlin_scan_unget(source, prefix, &used);
                /* Leave the initial zero as a valid conversion. */
                character = '0';
                base = base_mode == 0 ? 8u : 16u;
            }
        } else if (prefix != EOF) {
            (void)merlin_scan_unget(source, prefix, &used);
        }
    }

    quotient_limit = merlin_scan_divmod_small(limit, base, &remainder_limit);
    for (;;) {
        digit = merlin_scan_digit(character, base);
        if (digit < 0) {
            if (digit_count == 0) {
                if (character != EOF) {
                    (void)merlin_scan_unget(source, character, &used);
                }
                return 0;
            }
            if (character != EOF) {
                (void)merlin_scan_unget(source, character, &used);
            }
            break;
        }
        if (!*overflow) {
            if (value > quotient_limit || (value == quotient_limit &&
                (unsigned int)digit > remainder_limit)) {
                *overflow = 1;
            } else {
                value = value * base + (unsigned int)digit;
            }
        }
        digit_count++;
        if (width != 0 && used >= width) { break; }
        character = merlin_scan_get_limited(source, width, &used);
    }
    if (digit_count == 0) { return 0; }
    *magnitude = value;
    return 1;
}

static long long merlin_scan_signed_value(unsigned long long magnitude,
    int negative, int overflow)
{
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

static long long merlin_scan_clamp_signed(long long value,
    long long minimum, long long maximum)
{
    if (value < minimum) { errno = ERANGE; return minimum; }
    if (value > maximum) { errno = ERANGE; return maximum; }
    return value;
}

static void merlin_scan_store_signed(va_list *args, int length,
    long long value)
{
    switch (length) {
    case MERLIN_SCAN_LEN_HH:
        *(__builtin_va_arg(*args, signed char *)) =
            (signed char)merlin_scan_clamp_signed(value, -128, 127);
        break;
    case MERLIN_SCAN_LEN_H:
        *(__builtin_va_arg(*args, short *)) =
            (short)merlin_scan_clamp_signed(value, -32768, 32767);
        break;
    case MERLIN_SCAN_LEN_L:
        *(__builtin_va_arg(*args, long *)) = (long)merlin_scan_clamp_signed(
            value, (-2147483647ll - 1ll), 2147483647ll);
        break;
    case MERLIN_SCAN_LEN_LL:
    case MERLIN_SCAN_LEN_J:
        *__builtin_va_arg(*args, long long *) = value;
        break;
    case MERLIN_SCAN_LEN_Z:
    case MERLIN_SCAN_LEN_T:
        *__builtin_va_arg(*args, int *) = (int)merlin_scan_clamp_signed(
            value, (-2147483647ll - 1ll), 2147483647ll);
        break;
    default:
        *__builtin_va_arg(*args, int *) = (int)merlin_scan_clamp_signed(
            value, (-2147483647ll - 1ll), 2147483647ll);
        break;
    }
}

static void merlin_scan_store_unsigned(va_list *args, int length,
    unsigned long long value)
{
    switch (length) {
    case MERLIN_SCAN_LEN_HH:
        *__builtin_va_arg(*args, unsigned char *) = (unsigned char)value;
        break;
    case MERLIN_SCAN_LEN_H:
        *__builtin_va_arg(*args, unsigned short *) = (unsigned short)value;
        break;
    case MERLIN_SCAN_LEN_L:
        *__builtin_va_arg(*args, unsigned long *) = (unsigned long)value;
        break;
    case MERLIN_SCAN_LEN_LL:
    case MERLIN_SCAN_LEN_J:
        *__builtin_va_arg(*args, unsigned long long *) = value;
        break;
    case MERLIN_SCAN_LEN_Z:
    case MERLIN_SCAN_LEN_T:
        *__builtin_va_arg(*args, unsigned int *) = (unsigned int)value;
        break;
    default:
        *__builtin_va_arg(*args, unsigned int *) = (unsigned int)value;
        break;
    }
}

static int merlin_scan_float(merlin_scan_source *source, unsigned int width,
    long double *result)
{
    unsigned int used = 0;
    unsigned int radix;
    unsigned int kept = 0;
    unsigned int integer_digits = 0;
    unsigned int digit_index = 0;
    unsigned int first_nonzero = 0;
    unsigned int digit_limit;
    unsigned int exponent_digits = 0;
    unsigned int rollback[8];
    unsigned int rollback_count = 0;
    int negative = 0;
    int hex = 0;
    int point_seen = 0;
    int saw_nonzero = 0;
    int exponent_negative = 0;
    int exponent = 0;
    int power;
    int character;
    long double significand = 0.0L;
    long double value;
    int special_kind = 0;

    character = merlin_scan_get_limited(source, width, &used);
    if (character == '+' || character == '-') {
        negative = character == '-';
        rollback[rollback_count++] = (unsigned int)character;
        character = merlin_scan_get_limited(source, width, &used);
    }
    if (character == EOF) { goto no_conversion; }

    if (tolower((unsigned char)character) == 'i' ||
        tolower((unsigned char)character) == 'n') {
        int first = tolower((unsigned char)character);
        int second;
        int third;
        rollback[rollback_count++] = (unsigned int)character;
        second = merlin_scan_get_limited(source, width, &used);
        if (second == EOF) { character = EOF; goto no_conversion; }
        rollback[rollback_count++] = (unsigned int)second;
        third = merlin_scan_get_limited(source, width, &used);
        if (third == EOF) { character = EOF; goto no_conversion; }
        rollback[rollback_count++] = (unsigned int)third;
        if (tolower((unsigned char)second) != (first == 'i' ? 'n' : 'a') ||
            tolower((unsigned char)third) != (first == 'i' ? 'f' : 'n')) {
            character = EOF;
            goto no_conversion;
        }
        special_kind = first == 'i' ? 1 : 2;
        if (special_kind == 1) {
            static const char suffix[] = "inity";
            unsigned int suffix_read[5];
            unsigned int suffix_count = 0;
            unsigned int i;
            int complete = 1;
            for (i = 0; i < 5 && (width == 0 || used < width); i++) {
                int next = merlin_scan_get_limited(source, width, &used);
                if (next == EOF) { complete = 0; break; }
                suffix_read[suffix_count++] = (unsigned int)next;
                if (tolower((unsigned char)next) != suffix[i]) {
                    complete = 0;
                    break;
                }
            }
            if (i != 5) { complete = 0; }
            if (!complete) {
                while (suffix_count != 0) {
                    (void)merlin_scan_unget(source,
                        (int)suffix_read[--suffix_count], &used);
                }
            }
        }
        *result = special_kind == 1 ? __builtin_huge_vall() :
            __builtin_nanl("");
        if (negative) { *result = -*result; }
        return 1;
    }

    radix = 10;
    digit_limit = 18;
    if (character == '0' && (width == 0 || used < width)) {
        int prefix = merlin_scan_get_limited(source, width, &used);
        if (prefix == 'x' || prefix == 'X') {
            int after_prefix = merlin_scan_get_limited(source, width, &used);
            if (after_prefix == '.' ||
                merlin_scan_digit(after_prefix, 16) >= 0) {
                hex = 1;
                radix = 16;
                digit_limit = 16;
                character = after_prefix;
            } else {
                if (after_prefix != EOF) {
                    (void)merlin_scan_unget(source, after_prefix, &used);
                }
                (void)merlin_scan_unget(source, prefix, &used);
                character = '0';
            }
        } else {
            if (prefix != EOF) {
                (void)merlin_scan_unget(source, prefix, &used);
            }
            character = '0';
        }
    }

    for (;;) {
        int digit = merlin_scan_digit(character, radix);
        if (digit >= 0) {
            if (digit != 0 && !saw_nonzero) {
                saw_nonzero = 1;
                first_nonzero = digit_index;
            }
            if (saw_nonzero && kept < digit_limit) {
                significand = significand * (long double)radix +
                    (long double)digit;
                kept++;
            }
            if (!point_seen && integer_digits < 1000000u) {
                integer_digits++;
            }
            if (digit_index < 1000000u) { digit_index++; }
        } else if (character == '.' && !point_seen) {
            point_seen = 1;
        } else {
            if (character != EOF) {
                (void)merlin_scan_unget(source, character, &used);
            }
            character = EOF;
            break;
        }
        if (width != 0 && used >= width) { break; }
        character = merlin_scan_get_limited(source, width, &used);
    }
    if (digit_index == 0) {
        if (point_seen) { (void)merlin_scan_unget(source, '.', &used); }
        goto no_conversion;
    }

    character = merlin_scan_get_limited(source, width, &used);
    if ((!hex && (character == 'e' || character == 'E')) ||
        (hex && (character == 'p' || character == 'P'))) {
        unsigned int exponent_start_used = used;
        int marker = character;
        int exponent_sign = 0;
        character = merlin_scan_get_limited(source, width, &used);
        if (character == '+' || character == '-') {
            exponent_sign = character;
            exponent_negative = character == '-';
            character = merlin_scan_get_limited(source, width, &used);
        }
        while (character != EOF && isdigit((unsigned char)character)) {
            if (exponent < 100000) {
                exponent = exponent * 10 + (character - '0');
                if (exponent > 100000) { exponent = 100000; }
            }
            exponent_digits++;
            if (width != 0 && used >= width) { character = EOF; break; }
            character = merlin_scan_get_limited(source, width, &used);
        }
        if (exponent_digits == 0) {
            if (character != EOF) {
                (void)merlin_scan_unget(source, character, &used);
            }
            if (exponent_sign != 0) {
                (void)merlin_scan_unget(source, exponent_sign, &used);
            }
            (void)merlin_scan_unget(source, marker, &used);
            used = exponent_start_used - 1u;
            exponent = 0;
            exponent_negative = 0;
        } else if (character != EOF) {
            (void)merlin_scan_unget(source, character, &used);
        }
    } else if (character != EOF) {
        (void)merlin_scan_unget(source, character, &used);
    }

    if (!saw_nonzero) {
        value = 0.0L;
    } else {
        long long digit_power = (long long)integer_digits -
            (long long)first_nonzero - (long long)kept;
        if (hex) { digit_power *= 4; }
        if (digit_power > 100000) { digit_power = 100000; }
        if (digit_power < -100000) { digit_power = -100000; }
        power = (int)digit_power;
        if (exponent_digits != 0) {
            if (exponent_negative) { power -= exponent; }
            else { power += exponent; }
        }
        if (power > (hex ? 20000 : 6000)) {
            value = __builtin_huge_vall();
            errno = ERANGE;
        } else if (power < (hex ? -20000 : -6000)) {
            value = 0.0L;
            errno = ERANGE;
        } else {
            value = significand;
            while (power > 0) {
                value *= hex ? 2.0L : 10.0L;
                power--;
            }
            while (power < 0) {
                value /= hex ? 2.0L : 10.0L;
                power++;
            }
            if (value == __builtin_huge_vall() || value == 0.0L) {
                errno = ERANGE;
            }
        }
    }
    *result = negative ? -value : value;
    return 1;

no_conversion:
    if (character != EOF) {
        (void)merlin_scan_unget(source, character, &used);
    }
    while (rollback_count != 0) {
        (void)merlin_scan_unget(source,
            (int)rollback[--rollback_count], &used);
    }
    return 0;
}

static int merlin_scan_scanset(const char **format, unsigned char *members,
    int *invert)
{
    const char *cursor = *format;
    int first = 1;
    unsigned int i;
    for (i = 0; i < 256; i++) { members[i] = 0; }
    *invert = 0;
    if (*cursor == '^') { *invert = 1; cursor++; }
    if (*cursor == ']') {
        members[(unsigned char)']'] = 1;
        cursor++;
        first = 0;
    }
    while (*cursor != '\0' && *cursor != ']') {
        unsigned char start = (unsigned char)*cursor++;
        if (*cursor == '-' && cursor[1] != '\0' && cursor[1] != ']') {
            unsigned char end = (unsigned char)cursor[1];
            unsigned int character;
            cursor += 2;
            if (start <= end) {
                for (character = start; character <= end; character++) {
                    members[character] = 1;
                }
            } else {
                members[start] = 1;
                members[(unsigned char)'-'] = 1;
                members[end] = 1;
            }
        } else {
            members[start] = 1;
        }
        first = 0;
    }
    if (*cursor != ']') { return 0; }
    if (first) { return 0; }
    *format = cursor + 1;
    return 1;
}

static int merlin_scan_set_contains(const unsigned char *members,
    int invert, int character)
{
    int found = members[(unsigned char)character] != 0;
    return invert ? !found : found;
}

static int merlin_scan_conversion_failed(merlin_scan_source *source,
    int assignments, int conversion_completed)
{
    return !conversion_completed && source->input_failure ? EOF : assignments;
}

static int merlin_vscan_impl(merlin_scan_source *source, const char *format,
    va_list input_args)
{
    va_list args;
    int assignments = 0;
    int conversion_completed = 0;
    if (format == 0 || (source->stream == 0 && source->text == 0)) {
        errno = EINVAL;
        return EOF;
    }
    __builtin_va_copy(args, input_args);
    while (*format != '\0') {
        if (isspace((unsigned char)*format)) {
            while (isspace((unsigned char)*format)) { format++; }
            merlin_scan_skip_space(source);
            continue;
        }
        if (*format != '%') {
            int input = merlin_scan_get(source);
            if (input == EOF) {
                __builtin_va_end(args);
                return merlin_scan_conversion_failed(source, assignments,
                    conversion_completed);
            }
            if (input != (unsigned char)*format) {
                (void)merlin_scan_unget(source, input, 0);
                __builtin_va_end(args);
                return assignments;
            }
            format++;
            continue;
        }
        format++;
        if (*format == '%') {
            int input = merlin_scan_get(source);
            if (input == EOF) {
                __builtin_va_end(args);
                return merlin_scan_conversion_failed(source, assignments,
                    conversion_completed);
            }
            if (input != '%') {
                (void)merlin_scan_unget(source, input, 0);
                __builtin_va_end(args);
                return assignments;
            }
            format++;
            continue;
        }
        {
            int suppress = 0;
            unsigned int width = 0;
            int length = MERLIN_SCAN_LEN_DEFAULT;
            char specifier;
            if (*format == '*') { suppress = 1; format++; }
            while (isdigit((unsigned char)*format)) {
                unsigned int digit = (unsigned int)(*format - '0');
                if (width <= (0xffffffffu - digit) / 10u) {
                    width = width * 10u + digit;
                } else {
                    width = 0xffffffffu;
                }
                format++;
            }
            if (*format == 'h') {
                format++;
                length = *format == 'h' ? (format++, MERLIN_SCAN_LEN_HH) :
                    MERLIN_SCAN_LEN_H;
            } else if (*format == 'l') {
                format++;
                length = *format == 'l' ? (format++, MERLIN_SCAN_LEN_LL) :
                    MERLIN_SCAN_LEN_L;
            } else if (*format == 'j') {
                format++;
                length = MERLIN_SCAN_LEN_J;
            } else if (*format == 'z') {
                format++;
                length = MERLIN_SCAN_LEN_Z;
            } else if (*format == 't') {
                format++;
                length = MERLIN_SCAN_LEN_T;
            } else if (*format == 'L') {
                format++;
                length = MERLIN_SCAN_LEN_CAP_L;
            }
            specifier = *format;
            if (specifier == '\0') {
                __builtin_va_end(args);
                errno = EINVAL;
                return assignments;
            }
            format++;

            if (specifier == 'n') {
                if (length == MERLIN_SCAN_LEN_CAP_L) {
                    __builtin_va_end(args);
                    errno = EINVAL;
                    return assignments;
                }
                if (!suppress) {
                    long long count = (long long)source->consumed;
                    merlin_scan_store_signed(&args, length, count);
                }
                conversion_completed = 1;
                continue;
            }
            if (specifier == 'c' || specifier == 's' || specifier == '[') {
                unsigned int count = 0;
                unsigned int maximum = width == 0 ?
                    (specifier == 'c' ? 1u : 0xffffffffu) : width;
                int wide = length == MERLIN_SCAN_LEN_L;
                unsigned char scanset[256];
                int invert = 0;
                char *destination = 0;
                wchar_t *wide_destination = 0;
                if (length != MERLIN_SCAN_LEN_DEFAULT && !wide) {
                    __builtin_va_end(args);
                    errno = EINVAL;
                    return assignments;
                }
                if (specifier == '[' && !merlin_scan_scanset(&format,
                    scanset, &invert)) {
                    __builtin_va_end(args);
                    errno = EINVAL;
                    return assignments;
                }
                if (specifier == 's') { merlin_scan_skip_space(source); }
                if (!suppress) {
                    if (wide) { wide_destination = __builtin_va_arg(args, wchar_t *); }
                    else { destination = __builtin_va_arg(args, char *); }
                    if ((wide && wide_destination == 0) ||
                        (!wide && destination == 0)) {
                        __builtin_va_end(args);
                        errno = EINVAL;
                        return assignments;
                    }
                }
                while (count < maximum) {
                    int input = merlin_scan_get(source);
                    int matches;
                    if (input == EOF) { break; }
                    if (specifier == 'c') {
                        matches = 1;
                    } else if (specifier == 's') {
                        matches = !isspace((unsigned char)input);
                    } else {
                        matches = merlin_scan_set_contains(scanset, invert,
                            input);
                    }
                    if (!matches) {
                        (void)merlin_scan_unget(source, input, 0);
                        break;
                    }
                    if (!suppress) {
                        if (wide) { wide_destination[count] = (wchar_t)input; }
                        else { destination[count] = (char)input; }
                    }
                    count++;
                }
                if (count == 0 || (specifier == 'c' && count != maximum)) {
                    __builtin_va_end(args);
                    return merlin_scan_conversion_failed(source, assignments,
                        conversion_completed);
                }
                conversion_completed = 1;
                if (!suppress) {
                    if (specifier != 'c') {
                        if (wide) { wide_destination[count] = (wchar_t)0; }
                        else { destination[count] = '\0'; }
                    }
                    if (assignments < 0x7fffffff) { assignments++; }
                }
                continue;
            }
            if (specifier == 'd' || specifier == 'i' || specifier == 'u' ||
                specifier == 'o' || specifier == 'x' || specifier == 'X' ||
                specifier == 'p') {
                unsigned int base = specifier == 'd' || specifier == 'u' ? 10u :
                    specifier == 'o' ? 8u :
                    specifier == 'i' ? 0u : 16u;
                int signed_conversion = specifier == 'd' || specifier == 'i';
                int negative;
                int overflow;
                unsigned long long magnitude;
                unsigned long long value;
                merlin_scan_skip_space(source);
                if (length == MERLIN_SCAN_LEN_CAP_L ||
                    (specifier == 'p' && length != MERLIN_SCAN_LEN_DEFAULT)) {
                    __builtin_va_end(args);
                    errno = EINVAL;
                    return assignments;
                }
                if (!merlin_scan_integer(source, width, base,
                    signed_conversion, &magnitude, &negative, &overflow)) {
                    __builtin_va_end(args);
                    return merlin_scan_conversion_failed(source, assignments,
                        conversion_completed);
                }
                conversion_completed = 1;
                if (signed_conversion) {
                    long long signed_value = merlin_scan_signed_value(
                        magnitude, negative, overflow);
                    if (!suppress) {
                        merlin_scan_store_signed(&args, length, signed_value);
                        if (assignments < 0x7fffffff) { assignments++; }
                    }
                } else {
                    if (overflow) { errno = ERANGE; value = magnitude; }
                    else { value = negative ? 0ull - magnitude : magnitude; }
                    if (!suppress) {
                        if (specifier == 'p') {
                            *(__builtin_va_arg(args, void **)) =
                                (void *)(unsigned int)value;
                        } else {
                            merlin_scan_store_unsigned(&args, length, value);
                        }
                        if (assignments < 0x7fffffff) { assignments++; }
                    }
                }
                continue;
            }
            if (specifier == 'a' || specifier == 'A' || specifier == 'e' ||
                specifier == 'E' || specifier == 'f' || specifier == 'F' ||
                specifier == 'g' || specifier == 'G') {
                long double value;
                merlin_scan_skip_space(source);
                if (length != MERLIN_SCAN_LEN_DEFAULT &&
                    length != MERLIN_SCAN_LEN_L &&
                    length != MERLIN_SCAN_LEN_CAP_L) {
                    __builtin_va_end(args);
                    errno = EINVAL;
                    return assignments;
                }
                if (!merlin_scan_float(source, width, &value)) {
                    __builtin_va_end(args);
                    return merlin_scan_conversion_failed(source, assignments,
                        conversion_completed);
                }
                conversion_completed = 1;
                if (!suppress) {
                    if (length == MERLIN_SCAN_LEN_CAP_L) {
                        *__builtin_va_arg(args, long double *) = value;
                    } else if (length == MERLIN_SCAN_LEN_L) {
                        double converted = (double)value;
                        if ((value != 0.0L && converted == 0.0) ||
                            ((value != __builtin_huge_vall() &&
                                value != -__builtin_huge_vall()) &&
                                converted == __builtin_huge_val())) {
                            errno = ERANGE;
                        }
                        *__builtin_va_arg(args, double *) = converted;
                    } else {
                        float converted = (float)value;
                        if ((value != 0.0L && converted == 0.0f) ||
                            ((value != __builtin_huge_vall() &&
                                value != -__builtin_huge_vall()) &&
                                converted == __builtin_huge_valf())) {
                            errno = ERANGE;
                        }
                        *__builtin_va_arg(args, float *) = converted;
                    }
                    if (assignments < 0x7fffffff) { assignments++; }
                }
                continue;
            }
            __builtin_va_end(args);
            errno = EINVAL;
            return assignments;
        }
    }
    __builtin_va_end(args);
    return assignments;
}

static int merlin_vscan(merlin_scan_source *source, const char *format,
    va_list args)
{
    int result = merlin_vscan_impl(source, format, args);
    unsigned int i;
    if (source->stream != 0) {
        /* The scanner's bounded lookahead must remain available after return. */
        for (i = 0; i < source->pushback_count; i++) {
            if (ungetc(source->pushback[i], source->stream) == EOF) {
                errno = EIO;
                break;
            }
        }
        source->pushback_count = 0;
    }
    return result;
}

int vfscanf(FILE *stream, const char *format, va_list args)
{
    merlin_scan_source source;
    if (stream == 0) { errno = EINVAL; return EOF; }
    source.stream = stream;
    source.text = 0;
    source.text_offset = 0;
    source.consumed = 0;
    source.pushback_count = 0;
    source.input_failure = 0;
    return merlin_vscan(&source, format, args);
}

int vscanf(const char *format, va_list args)
{
    return vfscanf(stdin, format, args);
}

int vsscanf(const char *input, const char *format, va_list args)
{
    merlin_scan_source source;
    if (input == 0) { errno = EINVAL; return EOF; }
    source.stream = 0;
    source.text = input;
    source.text_offset = 0;
    source.consumed = 0;
    source.pushback_count = 0;
    source.input_failure = 0;
    return merlin_vscan(&source, format, args);
}

int fscanf(FILE *stream, const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vfscanf(stream, format, args);
    __builtin_va_end(args);
    return result;
}

int scanf(const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vscanf(format, args);
    __builtin_va_end(args);
    return result;
}

int sscanf(const char *input, const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vsscanf(input, format, args);
    __builtin_va_end(args);
    return result;
}
