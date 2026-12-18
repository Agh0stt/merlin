# xml2code examples

`demo.xml` demonstrates all supported layout elements. The generator emits
ordinary C source using the Merlin SDK from `programs/merlin.h`; XML is read
only by the host-side generator.

Build the host utility from the Merlin repository root:

```sh
make tools/xml2code
```

Generate a ViewBinding-style pair. The app supplies `main()` and callbacks;
the generated runner owns the window and input loop:

```sh
./tools/xml2code programs/src/xml2code/demo.xml -o build/demo
# Produces build/demo_ui.h and build/demo_ui.c
# Compile build/demo_ui.c and programs/src/xml2code/default_app.c with the
# normal Merlin C flags and link them with libmerlin.lib.
```

Widget-only mode leaves window creation and the event loop to the app:

```sh
./tools/xml2code -use-direct-gen programs/src/xml2code/demo.xml -o build/demo
# Produces build/demo_ui.h and build/demo_ui.c, including demoUI bindings.
# See split_app.c for the caller-owned loop and generated callbacks.
```

Single-file mode emits `build/demo.c` with `build_ui()`, weak callback stubs,
an event loop, and `main()`:

```sh
./tools/xml2code -gen-direct programs/src/xml2code/demo.xml -o build/demo.c
```

`-o` is a filename stem in every mode; a trailing `.c` is optional. Paired
modes append `_ui.h` and `_ui.c`; single-file mode appends `.c`. Without `-o`,
the input path without its `.xml` extension is the stem.

The generator validates XML structure, attributes, C-safe unique widget IDs,
colors, integer ranges, layout bounds, text-field limits, and the Merlin SDK's
control/window limits. Supported widgets are `Window`, `Rect`, `Label`,
`Button`, `TextField`, `ListBox`, and `ComboBox`. `bg` defaults to `0xC0C0C0`;
`TextField` text defaults to empty and `max` defaults to 80 bytes. Lists and
combo boxes start empty; generated `add_*` functions populate them.

Callbacks are weak no-op defaults. Interactive IDs receive `on_ID_click()`
and `on_ID_change()` hooks. Generated setters support labels, buttons, and
text fields; list/combo bindings expose `add_*` and `select_*` functions.
