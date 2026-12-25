#include "merlin.h"

static int current_pid(void)
{
    int pid;
    __asm__ volatile (
        "int $0x80"
        : "=a" (pid)
        : "0" (28)
        : "memory"
    );
    return pid;
}

int main(void)
{
    int pid = current_pid();
    unsigned int count = 0;
    for (;;) {
        printf("spin %d %u\n", pid, count++);
        __asm__ volatile (
            "int $0x80"
            :
            : "a" (31), "b" (100)
            : "memory"
        );
    }
}
