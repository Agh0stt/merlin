#include "merlin.h"
#include <stdio.h>

int main(void)
{
    unsigned int count = 0;
    for (;;) {
        printf("bg_heartbeat: alive, tick=%u, uptime=%u seconds\n",
            count++, merlin_uptime_seconds());
        merlin_sleep_ms(5000);
    }
}
