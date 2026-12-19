# ECC headers

ECC expands quoted and angle-bracket `#include` directives before parsing. It
searches beside the including file for quoted headers, then `-I DIR` paths,
`include/`, and `/include/`. Repeated files are included once. Source size,
include depth, and included-file count are bounded.

The supported SDK header subset includes function prototypes (including
variadic prototypes), pointer parameters using declared `typedef` names,
integer enum constants, and literal numeric `#define` constants. Struct typedef
bodies are skipped so their pointer types can appear in prototypes; ECC does
not yet support struct field access or struct-valued locals.

ECC is not a complete C preprocessor: function-like macros and conditional
`#if` evaluation are not implemented. The Merlin SDK header works with this
subset, so an app can include `merlin.h` and call the declared SDK APIs without
copying `extern` declarations.

```c
#include "merlin.h"

int main(void)
{
    int window = merlin_window_open("ECC app", 320, 180);
    if (window < 0) return 1;
    merlin_gui_draw_text(12, 12, MERLIN_GUI_TEXT_PRIMARY, "Hello from ECC");
    merlin_gui_present();
    merlin_window_close();
    return 0;
}
```

With Merlin's SDK header installed at `/include/merlin.h`, compile with:

```sh
ecc -target merlin-i386 -o hello.xf hello.c
```

Use `-I DIR` to search another header directory.
