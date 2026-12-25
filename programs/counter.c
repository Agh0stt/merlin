#include "merlin.h"

static unsigned int parse_number(const char *text, unsigned int fallback)
{
    unsigned int value = 0;
    if (text == 0 || *text == '\0') {
        return fallback;
    }
    while (*text >= '0' && *text <= '9') {
        value = value * 10u + (unsigned int)(*text - '0');
        text++;
    }
    return value;
}

static void sleep_ms(unsigned int milliseconds)
{
    __asm__ volatile (
        "int $0x80"
        :
        : "a" (31), "b" ((int)milliseconds)
        : "memory"
    );
}

int main(int argc, char **argv)
{
    unsigned int lines = argc > 1 ? parse_number(argv[1], 5) : 5;
    int exit_code = argc > 2 ? (int)parse_number(argv[2], 0) : 0;
    unsigned int i;
    if (lines > 1000) {
        lines = 1000;
    }
    for (i = 0; i < lines; i++) {
        printf("counter %u/%u\n", i + 1, lines);
        sleep_ms(50);
    }
    return exit_code & 255;
}
