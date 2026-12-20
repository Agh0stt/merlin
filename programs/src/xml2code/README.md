# xml2code examples

`demo.xml` demonstrates all supported layout elements. Layout input files may
use `.xml`, `.mxml`, or `.mxui` (case-insensitive); the generator emits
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
the input path without its `.xml`, `.mxml`, or `.mxui` extension is the stem.

The generator validates XML structure, attributes, C-safe unique widget IDs,
colors, integer ranges, layout bounds, text-field limits, and the Merlin SDK's
control/window limits. Supported widgets are `Window`, `Rect`, `Label`,
`Button`, `CheckBox`, `RadioButton`, `TextField`, `ListBox`, and `ComboBox`.
`VBox` and `HBox` can contain widgets and nested layout containers. Direct
children omit `x` and `y`; the container assigns their positions. Containers
require `x`, `y`, `width`, and `height`, and accept optional `spacing` and
`padding` values (both default to zero). Child sizes remain explicit unless a
dimension is `fill`: a `VBox` distributes `height="fill"` space and stretches
`width="fill"` across its inner width; an `HBox` does the matching operation
for width and height. Multiple main-axis fill children share remaining space
equally, including any indivisible pixels. Fixed-size children that do not fit
are rejected during generation. Nested containers can also use `fill` for the
dimension controlled by their parent.
`bg` defaults to `0xC0C0C0`; `TextField` text defaults to empty and `max`
defaults to 80 bytes. Lists and combo boxes start empty; generated `add_*`
functions populate them.

Callbacks are weak no-op defaults. Interactive IDs receive `on_ID_click()`
and `on_ID_change()` hooks. A `TextField` may also set `onchange="function"`
to run an XML action function whenever its value changes; the regular weak
`on_ID_change()` callback still runs. Checkboxes and radio buttons support
`onclick`, `onchange`, and `checked="true|false"` (default false). Radio buttons
require a `group` identifier; selecting one automatically clears its peers in
the same group. Generated checkable bindings expose `*_get_ID_checked()` and
`*_set_ID_checked()` state accessors. Generated text setters support labels,
buttons, checkboxes, radio buttons, and text fields; list/combo bindings expose
`add_*` and `select_*` functions.

## XML actions

Buttons may use `onclick` to connect a click directly to a named XML function.
XML action functions currently take no arguments; keep the required
`parameters` value empty. Function bodies contain XML actions instead of
embedded C:

```xml
<Button id="hello" x="20" y="20" width="140" height="32"
        text="Say hello" onclick="greet" />

<function func-name="greet" parameters="">
  <call func-name="show_greeting"></call>
</function>

<function func-name="show_greeting" parameters="">
  <set-text id="status" value="Hello from XML actions!" />
</function>
```

`<call>` invokes another declared function and accepts either an empty paired
tag or a self-closing tag. `<set-text>` updates a `Label`, `Button`, or
`TextField` by its widget ID. `<add-item>` appends a labeled item and integer
value to a `ListBox` or `ComboBox`; `<select-item>` selects an item by its
zero-based index. The optional `Window onload="function_name"` hook runs after
all widgets are initialized and before the first draw, so it can populate
controls before the user sees them:

```xml
<Window title="Picker" width="360" height="240" onload="init">
  <ListBox id="items" x="12" y="12" width="180" height="120" />
  <ComboBox id="theme" x="204" y="12" width="140" />
  <function func-name="init" parameters="">
    <add-item id="items" text="First" value="10" />
    <add-item id="items" text="Second" value="20" />
    <add-item id="theme" text="Classic" value="0" />
    <add-item id="theme" text="Sunset" value="1" />
    <select-item id="theme" index="1" />
  </function>
</Window>
```

The generator checks function names, missing references, target widget types,
SDK item-label length, integer ranges, selection index bounds, and recursive
call cycles. The Merlin SDK enforces the per-control 64-item limit. A startup
action failure aborts UI initialization; a failed action during an event makes
the generated runner close with an error (split-mode callers receive the
error from `*_ui_handle_event`). A button without `onclick` keeps using its
weak `on_ID_click()` callback, so existing apps keep their behavior.

## TextField value binding

Use `${widget_id}` in an XML action's `value` or `text` attribute to insert a
current control value. `TextField` bindings insert the current text;
`CheckBox` and `RadioButton` bindings insert `true` or `false`. Binding names
are checked while generating C, and generated code reads the native control
directly, so there is no runtime XML or template parser. Bindings work in all
three output modes and in actions triggered by `onload`, `onclick`, or
`onchange`:

```xml
<Label id="status" x="20" y="70" color="0x202020" text="Enter your name." />
<TextField id="name" x="20" y="100" width="220" height="30"
           text="Merlin" onchange="update_greeting" />

<function func-name="update_greeting" parameters="">
  <set-text id="status" value="Hello, ${name}!" />
</function>
```

Use containers to keep related controls together and let them share available
space without hand-calculating every child coordinate:

```xml
<HBox x="20" y="100" width="520" height="36" spacing="8" padding="2">
  <TextField id="name" width="220" height="30" text="Merlin" />
  <Button id="save" width="fill" height="32" text="Save" />
  <Button id="cancel" width="fill" height="32" text="Cancel" />
</HBox>

<VBox x="20" y="150" width="520" height="104" spacing="8" padding="4">
  <Label id="section_title" width="fill" height="20"
         color="0x202020" text="Preferences" />
  <CheckBox id="updates" width="fill" height="28"
            text="Check for updates" />
</VBox>
```

The generator resolves container geometry at build time. Generated C keeps the
resulting static widget coordinates, so applications do not need a layout
engine or XML parser at runtime.

The example updates the label as the user types. Bindings may reference any
TextField, checkbox, or radio button in the same window. Generated formatting
checks its destination capacity, and the normal widget setter enforces that
widget's own size limit. For `add-item`, the generated label buffer also
enforces the SDK's 63-byte item-label limit.

Checkbox and radio values are also available to C through generated checked
state accessors. The split-mode names include the UI pointer, for example
`demo_ui_get_notifications_checked(&ui)`; default/direct modes use
`demo_ui_get_notifications_checked()`.
