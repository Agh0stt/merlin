#include "merlin.h"

typedef struct merlin_int_array {
    unsigned int length;
    unsigned int type;
    int values[64];
} merlin_int_array;

static int spawn_counter(merlin_int_array *arguments, unsigned int lines)
{
    static const char path[] = "counter.xf";
    unsigned int pos = 0;
    unsigned int i;
    int result;
    arguments->length = 64;
    arguments->type = 0;
    for (i = 0; path[i] != '\0'; i++) {
        arguments->values[pos++] = path[i];
    }
    arguments->values[pos++] = 0;
    arguments->values[pos++] = (int)('0' + (lines % 10));
    arguments->values[pos++] = 0;
    arguments->values[pos++] = '0';
    arguments->values[pos++] = 0;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (26), "b" (arguments), "c" (pos), "d" (3), "S" (0)
        : "memory"
    );
    return result;
}

static int wait_for_child(int pid)
{
    int status = -1;
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (27), "b" (pid), "c" (&status)
        : "memory"
    );
    return result < 0 ? -1 : status;
}

int main(void)
{
    merlin_int_array arguments;
    int children[40];
    unsigned int count = 0;
    unsigned int i;
    int pid;

    while (count < 40) {
        pid = spawn_counter(&arguments, 2);
        if (pid < 0) {
            break;
        }
        children[count++] = pid;
    }
    printf("process table full after %u children (spawn result %d)\n", count, pid);
    for (i = 0; i < count; i++) {
        if (wait_for_child(children[i]) < 0) {
            puts("wait failed while reaping the process table");
            return 1;
        }
    }

    for (i = 0; i < 100; i++) {
        pid = spawn_counter(&arguments, 0);
        if (pid < 0 || wait_for_child(pid) < 0) {
            printf("spawn/exit cycle failed at %u\n", i);
            return 2;
        }
    }
    puts("100 spawn/exit cycles passed");
    return 0;
}
