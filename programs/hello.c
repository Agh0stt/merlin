#include "merlin.h"

int main(void)
{
    const char *message = "Hello from the MerlinOS C library!";
    char *copy = (char *)malloc(strlen(message) + 1);
    if (copy == 0) {
        puts("C heap allocation failed");
        return 1;
    }

    memcpy(copy, message, strlen(message) + 1);
    printf("%s Return code: %d (hex %x)\n", copy, 0, 0u);
    free(copy);
    return 0;
}
