#include "stdio.h"
#include "string.h"

int main(void)
{
    static const char message[] = "Automatically linked Merlin C library";
    char copy[sizeof(message)];

    memcpy(copy, message, sizeof(message));
    if (strcmp(copy, message) != 0) {
        puts("Dynamic string import failed");
        return 1;
    }

    printf("Dynamic C imports OK; length=%u\n", strlen(copy));
    puts(copy);
    putchar('!');
    putchar('\n');
    return 0;
}
