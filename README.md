# MerlinOS

MerlinOS is a bare-metal 32-bit x86 operating system written mostly in
[Falcon](falcon/), a custom C-like language. Its kernel is called **Kestrel**.
The kernel's boot banner identifies the current code as **Stage 8**.

## Build and run

Run the full build from this directory on Linux or WSL:

```sh
make all          # build ISO and refresh apps/libraries in merlinos.img
make all-iso      # compatibility alias for make all
make run          # boot the ISO in QEMU using the SDL window
make run-direct   # boot kestrel.elf directly with QEMU -kernel using SDL
make run-headless # boot the ISO with serial output and no display
make smoke        # clean build, install tests on a disposable disk, run QEMU checks
make clean        # remove generated build files
```

`make all` builds the assembly objects, C and Falcon executables, static and
dynamic libraries, desktop apps, kernel, and bootable ISO in one command. It
also installs all `.xf` apps into `/bin`, runtime libraries and archives into
`/lib`, and CRT objects/linker scripts into `/ld` on `merlinos.img`. A missing
image is created and formatted; an existing MerlinFS image is updated in place,
replacing matching system files while preserving other files. An existing
nonblank, unrecognized image is left untouched and causes the install step to
stop. Shut down QEMU before running the command so it is not using the image.
The image also receives the `.xins` installer demo and the reusable wizard
library. `make all` builds ECC from `programs/src/ecc/` and installs its
executable as `/bin/ecc.xf`, with `/home/hello.c` as a starter source file.
Run `ecc -target merlin-i386 -o /home/hello.xf /home/hello.c` in Merlin to
compile that sample into a runnable Merlin executable. It also builds
`programs/src/ecc/gui.c` with ECC itself and installs the GUI demo as
`/bin/ecc_gui.xf`, with an editable copy at `/home/ecc_gui.c`. Run
`ecc -target merlin-i386 -o /home/ecc_gui.xf /home/ecc_gui.c` to compile the
GUI demo again inside Merlin. `make all-iso` remains an alias, and individual
`install-*` targets remain available for selective updates.

The Makefile builds `falcon/falconc` from `falcon/falconc.c` when needed.
Required tools are GCC, GNU binutils with 32-bit x86 support (`as`, `ld`, and
`objcopy`), `make`, GRUB tools (`grub-mkrescue`), `xorriso`, `mtools`, and
`qemu-system-i386` for running the OS.

On Debian or Ubuntu, the packages are typically installed with:

```sh
sudo apt install build-essential grub-pc-bin grub-common xorriso mtools qemu-system-x86
```

## Current implementation

- Multiboot entry point, kernel stack, and linker script loading the kernel at
  1 MiB.
- VGA text fallback and a 1024x768 framebuffer desktop with a graphical terminal,
  a single bottom taskbar, and a keyboard-operated Start menu when GRUB supplies
  32-bit RGB video. The UI uses licensed antialiased DejaVu Sans and Sans Mono fonts.
- A line-editing PS/2 keyboard driver; the terminal accepts the same shell input
  as the text-mode console.
- A PS/2 mouse pointer with a clickable Start menu, terminal taskbar button,
  draggable terminal title bar, and working minimize, maximize, and close/reopen
  controls.
- Start-menu power controls using the bundled red shutdown, green restart, and
  red cancel icons, operable with keyboard and mouse.
- Desktop right-click actions for choosing a wallpaper, switching between the
  Classic and Sunset themes, and adding a persistent file icon. Theme selection
  and desktop settings are stored in `/etc/desktop.cfg`.
- Ring-3 File Manager, Notepad, Processes, and PNG Image Viewer applications
  built on the public Merlin GUI and filesystem SDK.
- Merlin App Manager for launching, setting up, and safely removing installed
  `.xf` applications and `.xins` installer packages.
- GDT, TSS, IDT exception handlers, remapped PIC, and a 100 Hz PIT timer.
- A page-frame bitmap allocator, a free-list kernel heap, and a shared
  supervisor-only kernel map with private user address spaces.
- Falcon user shell loaded automatically at boot and entered in ring 3, with
  separate user code, stack, and heap pages.
- PCI bus enumeration using configuration mechanism 1.
- A polled RTL8139 driver with Ethernet, ARP, IPv4 ICMP echo, and DHCP.
- Automatic DHCP configuration at boot when an RTL8139 is available; the shell
  `dhcp` command retries if the boot request fails.
- ATA PIO reads and writes, plus MerlinFS with path-based directories and files.
- A DPL-3 `int 0x80` gate for kernel services. The shell runs in ring 3;
  its drivers and filesystem operations run in ring 0 through 49 syscalls.
- A round-robin, 32-slot process scheduler with timer preemption, sleep, wait,
  kill, blocking input, per-process page directories, guarded kernel stacks,
  per-process heaps, and process-local dynamic libraries.

The ring-3 shell supports `help`, `clear`, `echo`, `uptime`, `free`, `mem`, `df`,
`du [path]`, `pci`, `ps`, `kill <pid>`, `wait <pid>`, `retcode`, `net`, `dhcp`,
`ping <IPv4>`, `cd`, `pwd`, `ls [path]`, `mkdir`, `rmdir`, `rm`, `touch`, `cp`,
`mv`, `write <path> <text>`, `cat <path>`, `file <path>`, `format CONFIRM`,
`reboot`, and `exit`. Programs run in the foreground by default; add `&` to start
one in the background. The standard directories `/bin`, `/ld`, `/boot`, `/home`,
`/etc`, and `/lib` are reserved and appear under `/`; they do not use table slots.
`mkdir` creates additional directories. Old files stored in the root remain
accessible without changing their disk entries.

Move an executable into `/bin` and run it by its filename or basename:
`mv hello_falcon.xf /bin`, then `hello_falcon` or `hello_falcon.xf`. Explicit paths such as
`./hello_falcon.xf` and `/bin/hello_falcon.xf` also work. Dynamic libraries are searched in `/lib`
first, with root-level lookup retained for older disks. `cp` and `mv` currently operate on files;
`rmdir` only removes empty directories and protects the current directory. Use `format CONFIRM`
on a blank disk image before creating files. `write notes.txt hello` saves text and
`cat notes.txt` reads it back. `exit` from the shell halts the machine; a program's exit
returns to the shell.

Networking currently supports DHCP configuration, ARP address resolution, and IPv4 ICMP echo.
At boot, MerlinOS makes a bounded DHCP request when it finds an RTL8139. If that
request fails, run `dhcp` to retry. Run `net` to inspect the adapter's address, then
`ping 10.0.2.2` to ping QEMU's user-network gateway. `ping` sends four probes and reports reply size,
sequence, TTL, round-trip time, and packet loss. Timing uses the 100 Hz system tick, so
sub-10 ms replies display as `<10 ms`. TCP and DNS clients are not implemented yet. The
QEMU `make run` targets attach an RTL8139 with user-mode networking.

### Processes and address spaces

The shell is the init process (PID 1). Programs launched in the foreground run
as child processes and return their exit status to the shell; a trailing `&`
starts a background child. `ps`, `kill <pid>`, `wait <pid>`, and `retcode`
inspect or control those processes. The fixed process table has 32 slots,
including the idle task and init shell.

Each process has a private page directory. The supervisor-only kernel identity
map is shared from 0 through 1 GiB; physical RAM above 1 GiB is ignored. User
virtual memory occupies `0x40000000` through `0xBFFFFFFF`:

| Region | Address range | Use |
|---|---:|---|
| Program image and BSS | starts at `0x40000000` | Private writable `.xf` image |
| Heap | `0x50000000`–`0x6EFFFFFF` | Grows and shrinks through `brk` |
| Dynamic library | starts at `0x70000000` | One process-local `.dl` mapping |
| User stack | grows down from `0xC0000000` | Private stack with `argc` and `argv` |

The 100 Hz timer preempts ring-3 code after a five-tick time slice. Kernel code
is deliberately non-preemptible: a timer interrupt received in ring 0 records
that rescheduling is needed, and the switch occurs when returning to ring 3 or
when a task blocks. Syscalls enter with interrupts disabled; only explicit
blocking waits temporarily enable them. Keyboard input belongs to the
foreground process, and a read with no completed line blocks until the keyboard
IRQ wakes that process. A CPU fault in a user process reports its vector,
error code, instruction address, page-fault address when applicable, PID, and
name, then terminates that process. A ring-0 fault remains a kernel panic.

The shell is respawned if init exits. `SYS_EXEC` replaces the calling process's
image while keeping its PID; the interactive shell uses spawn plus wait so it
can collect the child's status.

### First assembly program

`programs/hello.s` is a standalone 32-bit assembly program. The kernel enters
its `entry` symbol; `entry` calls the ordinary `main` function. `main` prints
through syscall 3 and returns. Before syscall 2, `entry` puts its exit status
in `EBX`; the shell saves the low 8 bits and returns to the prompt without an
extra message. Enter `retcode` to print the last program's exit status. For
example, run `./hello.xf`, then `retcode` to see `0`. The build makes
`programs/hello.xf` with this 28-byte little-endian v1 header: `MRLN` magic,
version, header size, image size, entry offset, BSS size, and stack size.

`make install-hello` adds the sample to the root of the existing disk image.
After closing QEMU, run that target, boot again, then run `./hello.xf`. You can
also move it to `/bin` and run `hello` or `hello.xf`. The install target refuses
to format the disk or replace an existing filename. Choose another image with
`make install-hello DISK_IMAGE=path/to/image.img`.

### C programs and relocatable objects

Merlin `.obj` files are unlinked ELF32 relocatable objects, like Linux `.o`
files. `make programs/objects` builds separate objects for `crt0`, `crtbegin`,
`crtend`, the C sample, and the small runtime. These files cannot be run on
their own. `make programs/hello_c.xf` links the objects into a program image
and packages it as `.xf`. The startup code runs init functions, calls C's
`main`, runs fini functions, and passes `main`'s return value to the shell.

The C runtime provides memory and string routines, allocation, keyboard and
console I/O, `FILE` streams, formatted input/output, and the Merlin SDK. The
formatted input family now includes `scanf`, `fscanf`, `sscanf` and their
`va_list` variants. Floating-point input is supported; floating-point output
formatting is still unavailable. To run the C sample, shut QEMU down, run
`make install-hello-c`, boot again, then enter `./hello_c.xf`. Use `retcode` to
display its return status.

`programs/merlin.h` is the public C SDK. The framebuffer functions
`merlin_gui_get_info`, `merlin_gui_fill_rect`, `merlin_gui_draw_line`,
`merlin_gui_draw_text`, `merlin_gui_present`, and `merlin_gui_reset_desktop`
use `0xRRGGBB` colors and syscall 41. Drawing calls are bounds-checked in the
kernel, and user programs never receive the physical framebuffer address.

The managed window API adds `merlin_window_open`, `merlin_window_poll_event`,
`merlin_window_wait_event`, `merlin_window_close`, `merlin_yield`, and
`merlin_sleep_ms`. Each process can own one window; the kernel supports eight
application windows with independent drawing surfaces, focus and z-order,
taskbar restore, title-bar dragging, minimize, maximize/restore, and close.
Mouse coordinates in `merlin_window_event` are client-local. Keyboard events
carry ASCII in `key` for printable key-downs, modifiers in `modifiers`, and a
Set-1 scancode in `scancode` (extended keys have the `0xE000` prefix). Event
types and modifier flags are declared in `merlin.h`. The queue has 31 usable
slots, coalesces adjacent pointer-motion events, and reports dropped events in
`dropped_events`.

The SDK also includes `merlin_gui_draw_pixels` for bounded RGB pixel blits;
`merlin_fs_list`, `merlin_fs_read`, `merlin_fs_write`, `merlin_fs_mkdir`,
`merlin_fs_remove`, `merlin_fs_copy`, `merlin_fs_move`, and `merlin_fs_type`;
process inspection and termination; `merlin_spawn`; and desktop icon and
wallpaper settings. The included File Manager browses MerlinFS, creates and
removes files and folders, copies and moves files with C/X then V, opens
programs and images, and is also used by the desktop pickers. Notepad edits and
saves small text files. Processes lists live tasks and can end user processes.

`NewButton` preserves its original fields and click behavior. The extended API
adds initialization, push/toggle/checkbox/radio types, hover and held states,
disabled and non-clickable states, checked state, and radio-group selection.
`programs/gui_demo.c` shows the original button beside the new states.

`NewDialog`/`MakeDialog` and `NewPopup`/`MakePopup` add reusable UI
overlays inside a managed application window. A dialog title, body, size,
button labels, result values, default action, and cancel action are
configured by the application. A popup accepts labeled items, app-defined
return values, separators, and disabled items. `DialogRun` and `PopupRun`
handle keyboard and mouse input; redraw the app after they return. The APIs
are declared in `programs/merlin.h` and included in `libmerlin.lib` and
`libc.dl`. For example:

```c
MerlinDialog *dialog = NewDialog("Save changes?",
    "Save before closing this document?", 360, 190);
DialogAddButton(dialog, "Save", 1);
DialogAddButton(dialog, "Discard", 2);
DialogAddButton(dialog, "Cancel", 3);
DialogSetDefaultButton(dialog, 0);
DialogSetCancelButton(dialog, 2);
int choice = DialogRun(dialog);
DialogDestroy(dialog);
```

Use `PopupAddItem(popup, "Open", 10)` to add a popup action;
`PopupRun` returns its configured value or `MERLIN_UI_DISMISSED`.

The form-control API adds editable single-line text fields, scrollable list
boxes, combo boxes, and a shared `MerlinUIContext` for keyboard focus. Register
controls in tab order with `UIAdd*`, call `UIHandleEvent` for each window event,
and redraw using `UIDraw`; Tab and Shift+Tab move focus, Enter/Space activate
controls, and the optional activation output identifies the activated control.
Text fields support cursor navigation, insertion, Backspace and Delete. Lists
support selection, scrolling, Home/End and page navigation; combo boxes open
with Enter/Space or Alt+Down and support keyboard and mouse selection. Text
fields are limited to `MERLIN_UI_TEXT_MAX_CAPACITY` bytes and list/combo boxes
to `MERLIN_UI_MAX_ITEMS` entries. A context owns only its registration table;
applications destroy each widget separately, then call `UIDestroy`.

```c
merlin_window_event event;
int activated = -1;
MerlinTextField *name = NewTextField(24, 24, 240, 24, "", 80);
MerlinListBox *choices = NewListBox(24, 64, 240, 120);
MerlinComboBox *mode = NewComboBox(24, 200, 240);
MerlinUIContext *ui = NewUIContext();
ListBoxAddItem(choices, "First choice", 10);
ComboBoxAddItem(mode, "Standard", 1);
UIAddTextField(ui, name);
UIAddListBox(ui, choices);
UIAddComboBox(ui, mode);
UISetFocus(ui, 0);
/* In the window loop, feed each event through UIHandleEvent, then call UIDraw. */
merlin_window_wait_event(&event);
UIHandleEvent(ui, &event, &activated);
UIDraw(ui);
```
`CreateNewWizard` SDK builds a multi-page managed window with custom text and
button labels, optional license acceptance, checkboxes, radio groups, and
editable text fields. Link against `programs/wizard.lib` after
`programs/libmerlin.lib`.

An `.xins` installer is a runnable program image with the normal validated
layout and an `XINS` magic header. `tools/mkxf.py --xins` writes that marker;
the kernel accepts it through the normal process loader. The bundled
`programs/installer_demo.xins` copies `/bin/hello.xf` into `/home` or adds a
desktop shortcut. Open App Manager from Start to run an app or set up an
installer; the installer can also be launched as `installer_demo.xins`.

PNG decoding uses the upstream [LodePNG](https://github.com/lvandeve/lodepng)
decoder, with its license retained in `programs/LODEPNG-LICENSE.txt`. The Image
Viewer accepts bounded in-memory PNGs (up to 1 MiB and 1024x768 pixels). The
desktop settings format stores a wallpaper path, theme, and up to eight file
icons in `/etc/desktop.cfg` on the persistent MerlinFS disk; first boot creates
that file with the default theme when the disk is mounted. Applying a custom
PNG wallpaper through the picker is currently unreliable; the built-in gradient
remains the dependable wallpaper. Run
`make install-desktop-apps` after building to put the four applications in
`/bin` and update `/lib/libc.dl` on the existing disk image; shut QEMU down
first so the image is not open.

Closing the title-bar X or calling `merlin_window_close()` exits the owning
ring-3 process with status 0, releases its window surface and event queue, and
returns control to the parent process. Minimize only hides the window; the
process stays alive and can be restored from its taskbar button. Maximize
resizes the client surface and sends `MERLIN_EVENT_RESIZE`; restore returns to
the saved size. `programs/gui_demo.c` is an interactive SDK example that draws
its own window, responds to keyboard/mouse events, and demonstrates resize.
Build it with `make programs/gui_demo.xf`; `make install-gui-demo` updates both
the installed `/lib/libc.dl` SDK exports and `/bin/gui_demo.xf` on the selected
disk image (use `DISK_IMAGE=path/to/image.img` to select another image).

The C GUI SDK includes the NewButton type and merlin_gui_new_button() /
merlin_gui_button_event() helpers. NewButton draws a classic raised Merlin
button, can include the Merlin logo with MERLIN_BUTTON_MERLIN_LOGO, tracks a
mouse press and release inside the control, and draws a sunken bevel while
pressed. gui_demo.c shows the original hand-drawn teal button and a separate
NewButton beside it; both update the click counter. Applications call
merlin_gui_present() after drawing and again after button input changes.

Click Start to open Terminal, Files, Notepad, Processes, or About. Right-click
an empty area of the desktop for wallpaper, theme, and icon actions. File
Manager and Notepad can also be opened from the taskbar. Use the Network desktop
shortcut or `F3` to run `net` in the terminal.
The title bar can be dragged;
its right-side buttons minimize, maximize/restore, and close the terminal window.
Click the Terminal taskbar button or Start > Terminal to reopen it. `F1` or `Esc`
opens the menu from the keyboard, with arrows and Enter for menu navigation;
`F2` opens Files, `F3` opens Network in the terminal, `F4` opens Processes, and
`F5` opens Notepad.

`programs/libmerlin.lib` is a symbol-indexed static library archive, and
`programs/runtime.ar` is a general archive of `.obj` files. Both use the
standard `ar` container format; `.lib` is linked into programs, while `.ar`
can bundle object files without linking them.

The C runtime is being extended as an additive standard C subset alongside
the Merlin-specific declarations in `programs/merlin.h`. `programs/stdio.h`,
`programs/stdlib.h`, `programs/string.h`, `programs/ctype.h`, and
`programs/errno.h` provide familiar headers. The additions include `FILE`
streams for regular MerlinFS files and console streams, formatted output
(`snprintf`, `fprintf` and their `va_list` forms), formatted input (`scanf`,
`fscanf`, `sscanf` and their `va_list` forms), file read/write/seek, character
classification, string search/tokenization, numeric conversions,
sorting/searching, random numbers, and the existing heap routines.

The scanner supports assignment suppression and field widths; integer bases,
signs and the `hh`, `h`, `l`, `ll`, `j`, `z`, and `t` length modifiers; decimal
and hexadecimal floating input; byte strings, characters, scansets and `%n`;
and the standard whitespace, literal-match, and assignment-count behavior.
Wide-character scans accept the current byte stream as individual code points;
Merlin does not yet provide locale-dependent multibyte conversion.

```c
char name[32];
int age;

if (scanf("%31s %d", name, &age) == 2) {
    printf("Hello %s, age %d\n", name, age);
}
```

Streams are unbuffered; `setvbuf` accepts `_IONBF` and reports unsupported
buffering modes. File paths follow MerlinFS limits (31 bytes), and each file
operation is split into the kernel's 4096-byte I/O requests. Floating-point
format specifiers in the new formatter return `-1` with `errno` set to
`ENOSYS`. This is a practical C library subset, not a claim of complete ISO C
conformance.

Both `programs/libmerlin.lib` and `programs/libc.dl` include these routines.
The `.dl` exports let dynamically linked programs use the functions too;
`errno` is exposed through `__errno_location()` so it works with Merlin's
dynamic export format. `hello_auto.c` remains the small linker-resolved import
example. On a new disk, shut QEMU down and run
`make install-libc install-hello-auto`. If those files are already installed,
run `make replace-libc replace-hello-auto` to update those entries while
keeping the MerlinFS format and other files intact. Boot again, run
`./hello_auto.xf`, then `retcode`.

### Falcon programs

`programs/hello_falcon.fl` is the first Falcon program packaged for MerlinOS.
The host-side Falcon compiler emits 32-bit assembly, which the build assembles,
links with Merlin's C startup files, and packages as `.xf`. The Merlin-specific
`programs/merlin_std.fl` helpers use `libc.dl` for text and integer output, so
the executable automatically imports `puts` and `printf`.
Build it with `make programs/hello_falcon.xf`. After closing QEMU, run
`make install-hello-falcon` if it is new on the disk, or
`make replace-hello-falcon` to update an existing copy. Boot, run
`./hello_falcon.xf`, and check `retcode` (the sample returns 7).

This first step builds Falcon programs on Linux or WSL for MerlinOS. It does
not yet run the Falcon compiler inside MerlinOS; the generated program itself
runs in ring 3 and uses Merlin's `.xf` loader and `.dl` library imports.

The loader currently loads one fixed-address `.dl` at a time. Programs can
import several functions from that library, but dynamic libraries cannot yet
relocate or import symbols from another library. The separate `hello_dl.xf`
example still demonstrates explicit `merlin_dlopen`/`merlin_dlsym` calls with
`libhello.dl`.

### Ring-3 syscall interface

The shell and user programs invoke these 49 kernel calls through `int 0x80`:

| Number | Name | Purpose |
|---:|---|---|
| 1 | `write_char` | Print one character |
| 2 | `exit` | Exit the current process with a status code |
| 3 | `write` | Print a user string |
| 4 | `read_line` | Read one keyboard line |
| 5 | `clear` | Clear the active text or graphical terminal |
| 6 | `fs_list` | List a directory |
| 7 | `fs_format` | Format MerlinFS |
| 8 | `fs_write` | Create or replace a file |
| 9 | `fs_read` | Read file bytes into user memory |
| 10 | `uptime` | Return uptime in seconds |
| 11 | `mem_info` | Print memory statistics |
| 12 | `pci_scan` | Enumerate PCI devices |
| 13 | `reboot` | Restart the machine |
| 14 | `exec` | Load an `.xf` program by path or search `/bin` |
| 15 | `dlopen` | Load a `.dl` module from `/lib` or the legacy root |
| 16 | `dlsym` | Find an exported function in the loaded module |
| 17 | `dlclose` | Unload the current module |
| 18 | `getcwd` | Copy the current directory into user memory |
| 19 | `chdir` | Change the current directory |
| 20 | `mkdir` | Create a directory |
| 21 | `rm` | Remove a file |
| 22 | `rmdir` | Remove an empty directory |
| 23 | `touch` | Create an empty file |
| 24 | `cp` | Copy a file |
| 25 | `mv` | Move or rename a file |
| 26 | `spawn` | Start an `.xf` child with `argv` and optional foreground ownership |
| 27 | `waitpid` | Wait for a child and copy out its exit status |
| 28 | `getpid` | Return the current process ID |
| 29 | `getppid` | Return the parent process ID |
| 30 | `yield` | Voluntarily give up the current time slice |
| 31 | `sleep` | Block for a number of milliseconds |
| 32 | `kill` | Terminate a process by PID (init is protected) |
| 33 | `process_info` | Read process state and name for `ps` |
| 34 | `brk` | Set or query the process heap end |
| 35 | `fs_stats` | Return MerlinFS capacity, allocated sectors, and file count |
| 36 | `fs_du` | Return allocated bytes for a file or directory tree |
| 37 | `fs_type` | Resolve a path and report file versus directory |
| 38 | `net_info` | Copy NIC, MAC, IPv4, netmask, and gateway information |
| 39 | `net_dhcp` | Request an IPv4 lease using DHCP |
| 40 | `net_ping` | Send an IPv4 ICMP echo request |
| 41 | `gui` | Query display info and draw validated GUI primitives |
| 42 | `fs_enum` | Return structured directory entries for GUI applications |
| 43 | `clock_info` | Return the RTC day count and seconds within the day |
| 44 | `fd_open` | Open a regular file with read/write/create/truncate/append flags |
| 45 | `fd_close` | Close a process-local file descriptor |
| 46 | `fd_read` | Read up to 4 KiB at the descriptor's current offset |
| 47 | `fd_write` | Write up to 4 KiB at the descriptor's current offset |
| 48 | `fd_seek` | Move the descriptor offset relative to start/current/end |
| 49 | `fd_stat` | Return file size, type, offset and open flags for a descriptor |
| 50 | `fd_open_cstr` | Open using a validated NUL-terminated C path |

The descriptor SDK is `merlin_fd_open/close/read/write/seek/stat` in
`programs/merlin.h`; descriptors 3–18 are private to each process and are
closed automatically when that process exits. Reads and writes use raw byte
buffers, unlike the older Falcon-array `fs_read`/`fs_write` interface. Each
descriptor transfer is capped at 4 KiB. `programs/fd_demo.c` demonstrates
create, write, seek, read, stat and close; `make all` builds it as
`programs/fd_demo.xf`. Run `make install-fd-demo` to add it to the existing
disk image without formatting the image. Syscall 44 retains the Falcon-array
path ABI for older programs; the C SDK uses syscall 50 with an ordinary C
string path.

## Persistent disk image

`make run` and `make run-direct` attach `merlinos.img` as the primary-master
IDE disk used by the ATA driver. The Makefile creates a blank 64 MiB image the
first time it is needed and reuses it on later runs. Writes are flushed by the
ATA driver. Normal VM reboots and closing QEMU keep the files in this image.
`make clean` deliberately leaves it alone. Keep `merlinos.img` to keep your
files; deleting that image deletes the stored MerlinFS data.

Formatting erases MerlinFS's file table. The OS will not format an unknown disk
automatically: it requires the explicit `format CONFIRM` command. Do not run
that command if you want to keep the files already on the disk.

## Source layout

```text
falcon/                 Vendored Falcon compiler, runtime, and examples
boot/boot.s             Multiboot header, entry point, and kernel stack
boot/glue.s             GDT/IDT setup and interrupt dispatch stubs
boot/idt_stubs.s        CPU exception and hardware IRQ entry stubs
boot/paging.s           Initial identity map and paging setup
boot/tasking.s          Kernel task context switching
boot/ata.s              Primary-master ATA PIO sector operations
boot/netio.s            Width-correct I/O port helpers for RTL8139
boot/usermode.s         TSS, ring-3 transition, and syscall entry
boot/link.ld            Kernel linker script
boot/grub.cfg           GRUB menu entry
kernel/kernel.fl        Kestrel initialization and boot-time checks
kernel/kstd.fl          Freestanding string and memory helpers
kernel/kmalloc.fl       Free-list heap allocator
kernel/vga.fl           VGA text-mode driver
kernel/graphics.fl      Stable facade for the framebuffer graphics modules
kernel/gfx/core.fl      Framebuffer, drawing primitives, input, and redraw engine
kernel/gfx/theme.fl     Shared desktop palette and window/taskbar chrome
kernel/gfx/desktop.fl   Desktop canvas, shortcuts, and icon selection
kernel/gfx/taskbar.fl   Translucent taskbar and open-application tabs
kernel/gfx/window.fl    SDK windows, stacking, decorations, and input routing
kernel/gfx/terminal.fl  Built-in terminal window frame and placement
kernel/gfx/menus.fl     Start menu, context menu, and About dialog
kernel/gfx/icons.fl     Native desktop, folder, and executable icon artwork
kernel/gfx/wallpaper.fl Cached lavender wallpaper and PNG composition
kernel/gui_font.s       Embedded 8x16 DejaVu Sans Mono console font
kernel/interrupts.fl    Exception and IRQ handlers
kernel/pic.fl           PIC remapping and PIT setup
kernel/keyboard.fl      PS/2 keyboard input and line editing
kernel/pmm.fl           Physical page-frame allocator
kernel/vmm.fl           Page mapping and identity-map extension
kernel/tasking.fl       PCB table, process loader, scheduler, and lifecycle
kernel/pci.fl           PCI device enumeration
kernel/net.fl           RTL8139, Ethernet, ARP, DHCP, IPv4 ICMP
kernel/fs.fl            MerlinFS operations
kernel/shell.fl         Disk initialization and ring-3 shell launch
kernel/syscall.fl       Syscall dispatch and ring-3 shell loader
user/                   Falcon shell, syscall wrappers, and user heap
programs/hello.s        First standalone MerlinOS assembly program
programs/hello.c        First standalone MerlinOS C program
programs/gui_demo.c     C example using the ring-3 framebuffer SDK
programs/fileman.c      MerlinFS file manager and desktop file picker
programs/notepad.c      Small editable text application using the GUI/FS SDK
programs/processes.c    Process list and end-task application
programs/imageview.c    PNG viewer using the bundled LodePNG decoder
programs/lodepng.c      Upstream LodePNG decoder source
programs/LODEPNG-LICENSE.txt  LodePNG license
programs/hello_dl.c     C program that loads a `.dl` module at runtime
programs/hello_auto.c   C program with a linker-resolved `printf` import
programs/cstd.c         Character, string, conversion, sorting, and format routines
programs/stdio.c        Unbuffered console and MerlinFS `FILE` streams
programs/hello_falcon.fl Falcon sample compiled into a MerlinOS `.xf`
programs/merlin_std.fl  Falcon output helpers backed by `libc.dl`
programs/stdio.h        Declarations for the dynamic stdio functions
programs/string.h       Declarations for the dynamic memory/string functions
programs/stdlib.h       Allocation, conversion, random, and search declarations
programs/ctype.h        ASCII character classification declarations
programs/errno.h        Merlin C runtime error values and accessor
programs/import_stubs.s Link-time slots patched by the `.xf` loader
programs/crt*.s         C startup and init/fini array support
programs/libc.c         Freestanding memory, string, heap, and console routines
programs/merlin.h       Public declarations for the Merlin C library subset
assets/fonts/           Licensed DejaVu raster fonts for the terminal and desktop
tools/make_console_font.py  Rebuild the packed font atlases (requires Pillow and DejaVu fonts)
programs/*.obj          Unlinked ELF32 relocatable objects
programs/libmerlin.lib  Indexed static library archive
programs/runtime.ar     General archive of unlinked objects
programs/libhello.dl    MDL1 dynamic library sample
programs/libc.dl        MDL1 dynamic C stdio library
programs/hello.ld       Fixed-address linker script for `.xf` programs
tools/mkxf.py           Build MRLN v1/v2 executable headers
tools/mfsput.py         Add or replace a file in an existing MerlinFS image
tools/mfsformat.py      Create an image; format only new or completely blank images
tools/smoke.sh          Clean build and run the disposable-disk QEMU acceptance suite
tools/smoke.py          Drive QEMU through its monitor and check serial output
```

## Memory and Falcon runtime notes

`kernel/kmalloc.fl` provides the freestanding `_flr_alloc` and `_flr_free`
functions using a 12 MiB heap region and an address-sorted first-fit free list.
Adjacent free blocks are coalesced so repeated process creation and exit return
the allocator to its previous free-byte count. `kernel/kstd.fl` contains the
byte-level string and memory helpers needed by the kernel.

Falcon's freestanding build does not apply global variable initializers. Kernel
state that needs a starting value must be set explicitly by an initialization
function.

## Storage limits and next work

The ATA driver reads and writes one sector at a time on the primary master
using 28-bit LBA. It checks device status, bounds its polling loops, uses
`IDENTIFY DEVICE` to get the actual sector count, and flushes the drive cache
after each sector write.

MerlinFS uses a fixed 64-entry table for files and user-created directories.
Its system directories are virtual. A persistent bitmap tracks data sectors;
the bitmap is stored at the end of the filesystem, and legacy images gain it
on first mount after their live extents are checked. `rm` returns a file's
sectors to the allocator, and shrinking or replacing a file releases unused
sectors after the new table entry is saved. `cp` allocates a new contiguous
extent, while `mv` changes a file's path without moving its data. File growth
uses adjacent free sectors when possible, or allocates another contiguous
extent and releases the old one after the update. The host-side `mfsput.py`
installer uses the bitmap when available and keeps legacy allocations below
the future bitmap area. To upgrade an older 32 MiB image while keeping its
files, run `make resize-disk`; the tool creates a
`merlinos.img.before-resize` backup before replacing the image.
When MerlinFS is not found, the shell reports that it needs formatting instead
of changing the disk. Names are limited to 31 characters. Shell input is
limited to 127 characters, paths are limited to 31 bytes, and `cat` displays
at most 4096 bytes.

Persistence covers normal OS reboots and normal QEMU shutdown. It cannot protect
against deleting the image, host storage failure, or powering off the host while
a write is still in progress.

## HTTPS networking

The C SDK includes `merlin_https_get()` through `/lib/libc.dl`; `curl` and
PGet also links the HTTPS client directly. The client uses vendored Mbed TLS
4.2.0, TLS 1.2, and the CA bundle installed as `/etc/cacert.pem`. It verifies
the certificate chain and hostname. A machine without a working x86 RDRAND
instruction fails closed instead of using weak TLS randomness. QEMU run targets
enable the `max` CPU model for this feature. HTTPS errors retain their failing
stage (DNS, TCP, TLS negotiation, or certificate verification), and
`merlin_http_error_string()` turns those return codes into readable messages.
After a TLS-specific error, `merlin_tls_last_error_code()` and
`merlin_tls_last_error_message()` expose Mbed TLS's underlying detail.

```sh
curl https://example.com
pget repo https://packages.example.com
pget update
```

The current HTTP client supports IPv4 and one system-wide TCP connection at a
time. It performs GET requests and does not follow redirects. Replace
`programs/src/mbedtls/cacert.pem` with an updated CA bundle and run `make all`
to install it in the next disk image. See
`programs/src/mbedtls/README.md` for the port profile and licensing details.
