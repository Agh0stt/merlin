# ECC headers

ECC expands quoted and angle-bracket `#include` directives before parsing. It
searches beside the including file for quoted headers, then `-I DIR` paths,
`include/`, and `/include/`. Repeated files are processed again, so conventional
include guards control duplicate declarations. Source size, include depth, and
the number of unique included files are bounded.

The preprocessor supports object-like `#define` and `#undef`, nested `#if`,
`#ifdef`, `#ifndef`, `#elif`, `#else`, and `#endif`, plus `defined(NAME)` and
`defined NAME`. Conditional expressions support integer constants, expanded
object-like macros, parentheses, unary `+`, `-`, `!`, and `~`, arithmetic,
shifts, comparisons, bitwise operators, logical operators, and `?:`. Undefined
identifiers in `#if` expressions evaluate to zero. Function-like macros support
parameter substitution, nested calls, balanced parenthesized arguments, commas
inside strings, variadic `...`/`__VA_ARGS__`, stringification with `#`, and
token pasting with `##`. Stringification collapses comments and whitespace and
escapes quotes and backslashes; token pasting must produce exactly one valid
preprocessing token. Backslash-newline continuations are spliced before
preprocessing, so macro definitions and invocations can span physical lines
when explicitly continued. Uncontinued function-like macro calls remain
line-bounded. `#pragma` is ignored; `#error` stops compilation when its branch
is active.

The supported SDK header subset includes function prototypes (including
variadic prototypes), pointer parameters using declared `typedef` names, and
integer enum constants. Struct typedef bodies are skipped so their pointer
types can appear in prototypes; ECC does not yet support struct field access or
struct-valued locals.

```c
#include "merlin.h"

#define JOIN(a, b) a ## b
#define STRINGIFY(value) #value

int main(void)
{
    int value42 = 42;
    printf("%s: %d\n", STRINGIFY(hello world), JOIN(value, 42));
    return 0;
}
```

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
