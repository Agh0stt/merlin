#include "merlin.h"

typedef void (*dynamic_hello_fn)(void);

int main(void)
{
    void *library = merlin_dlopen("libhello.dl");
    dynamic_hello_fn dynamic_hello;
    if (library == 0) {
        puts("could not load libhello.dl");
        return 1;
    }
    dynamic_hello = (dynamic_hello_fn)merlin_dlsym(library, "merlin_dynamic_hello");
    if (dynamic_hello == 0) {
        puts("export merlin_dynamic_hello was not found");
        merlin_dlclose(library);
        return 2;
    }
    dynamic_hello();
    merlin_dlclose(library);
    return 0;
}
