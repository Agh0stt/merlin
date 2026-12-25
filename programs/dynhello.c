#include "merlin.h"

void merlin_dynamic_hello(void)
{
    static const char message[] = "Hello from a dynamically loaded .dl library!\n";
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (3), "b" (message), "c" ((unsigned int)(sizeof(message) - 1))
        : "memory"
    );
    (void)result;
}
