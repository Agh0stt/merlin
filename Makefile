# Makefile — MerlinOS / Kestrel
#
# Requires: gcc, binutils (as/ld, 32-bit support), grub-mkrescue, xorriso,
# mtools, qemu-system-i386 (for `make run`).
#
#   sudo apt install build-essential grub-pc-bin grub-common xorriso mtools qemu-system-x86

FALCON_SRC = falcon/falconc.c
FALCONC    = falcon/falconc
AS         = as --32
LD         = ld -m elf_i386
CC         = gcc
HOSTCC     ?= gcc
AR         = ar
CFLAGS     = -m32 -march=i386 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables -fno-unwind-tables -mpreferred-stack-boundary=2 -mincoming-stack-boundary=2 -O0 -Wall -Wextra
DISK_IMAGE ?= merlinos.img
DISK_SECTORS ?= 229376
OTA_DISK_SECTORS ?= 262144
OTA_BASE_IMAGE ?= build/merlinos-ota-mfs.img
OTA_VERSION ?= 0.1.1
OTA_BUILD ?= local
OTA_RELEASE_DIR ?= build/pget-publish/ota/update
MBEDTLS_BUILD_DIR = build/mbedtls-i386-cmake-v420
MBEDTLS_LINK_ROOT = /tmp/merlin-mbedtls-$(shell printf '%s' "$(CURDIR)" | sha256sum | cut -c1-12)
TLS_CPPFLAGS = -Iprograms -Iprograms/src/mbedtls -Ithird_party/mbedtls/include -Ithird_party/mbedtls/tf-psa-crypto/include -Ithird_party/mbedtls/tf-psa-crypto/drivers/builtin/include -DMBEDTLS_CONFIG_FILE=\"merlin_config.h\" -DTF_PSA_CRYPTO_CONFIG_FILE=\"merlin_crypto_config.h\"
LIBGCC32 = $(shell $(CC) -m32 -print-libgcc-file-name)

.PHONY: all all-iso all-ota build-ota-image run-ota ota-package build iso run run-direct run-headless smoke clean falconc disk resize-disk install-all-apps install-all-apps-mfs install-hello install-hello-c install-fd-demo install-hello-dl install-hello-auto replace-hello-auto install-hello-falcon replace-hello-falcon install-libhello install-libc replace-libc install-test-programs install-gui-demo install-desktop-apps install-system-apps install-appmanager install-wizard-demo programs/objects programs/libraries

QEMU_NET = -netdev user,id=net0 -device rtl8139,netdev=net0

ALL_BUILD_TARGETS = kestrel.elf programs/hello.xf programs/hello_c.xf programs/ecc.xf programs/ecc_gui.xf programs/fd_demo.xf programs/hello_dl.xf programs/hello_auto.xf programs/hello_falcon.xf programs/libhello.dl programs/libc.dl programs/spin.xf programs/counter.xf programs/nullderef.xf programs/badop.xf programs/stress.xf programs/execprobe.xf programs/gui_demo.xf programs/fileman.xf programs/notepad.xf programs/processes.xf programs/imageview.xf programs/calculator.xf programs/network.xf programs/sysinfo.xf programs/settings.xf programs/trash.xf programs/appmanager.xf programs/installer_demo.xins programs/libraries
ALL_BUILD_TARGETS += tools/xml2code
ALL_BUILD_TARGETS += programs/xml2code_demo.xf
ALL_BUILD_TARGETS += programs/pget.xf programs/curl.xf
ALL_BUILD_TARGETS += programs/mzygote.xf programs/bg_heartbeat.xf
ALL_BUILD_TARGETS += tools/bfalcon/falconc programs/flvm.xf build/fbc/hello.fbc
ALL_BUILD_TARGETS += tools/fbc2abf tools/acabfp programs/fbc2abf.xf programs/abfrt.xf programs/acabfp.xf build/abf/hello.abf build/aot/hello.xf
ALL_BUILD_TARGETS += programs/sysupdate.xf programs/ota-recovery.xf
ALL_BUILD_TARGETS += programs/xz_crc32.obj programs/xz_dec_lzma2.obj programs/xz_dec_stream.obj

build: $(ALL_BUILD_TARGETS)

# The normal MerlinOS image is OTA-capable. `make all` refreshes its filesystems,
# both kernel slots, the VGA recovery kernel, and the boot ISO.
all: iso

# Keep explicit full-build aliases for compatibility.
all-iso: all
all-ota: all

build-ota-image: build kestrel-recovery.elf
	mkdir -p build/ota-iso/boot/grub
	@if [ -f "$(DISK_IMAGE)" ]; then \
		bytes=$$(wc -c < "$(DISK_IMAGE)"); \
		if [ "$$bytes" -eq $$(( $(DISK_SECTORS) * 512 )) ]; then \
			python3 tools/mfsformat.py --sectors "$(DISK_SECTORS)" --table-sectors 32 "$(DISK_IMAGE)"; \
		fi; \
		python3 tools/ota_image.py clone "$(DISK_IMAGE)" "$(OTA_BASE_IMAGE)"; \
	else \
		python3 tools/mfsformat.py --sectors "$(DISK_SECTORS)" --table-sectors 32 "$(OTA_BASE_IMAGE)"; \
	fi
	$(MAKE) DISK_IMAGE="$(OTA_BASE_IMAGE)" install-all-apps-mfs
	python3 tools/ota_image.py build --mfs "$(OTA_BASE_IMAGE)" --kernel kestrel.elf --recovery-kernel kestrel-recovery.elf --output "$(DISK_IMAGE)"

run-ota: run

.PHONY: xml2code
xml2code: tools/xml2code

tools/xml2code: tools/xml2code.c programs/lodepng.c programs/lodepng.h
	$(HOSTCC) -std=c99 -O2 -Wall -Wextra -Wpedantic -o $@ tools/xml2code.c programs/lodepng.c

.PHONY: install-xml2code-demo
install-xml2code-demo: programs/xml2code_demo.xf
	python3 tools/mfsput.py --replace --name /bin/xml2code_demo.xf "$(DISK_IMAGE)" programs/xml2code_demo.xf

programs/xml2code_demo_ui.obj: tools/xml2code programs/src/xml2code/demo.xml programs/merlin.h
	mkdir -p build/xml2code
	./tools/xml2code programs/src/xml2code/demo.xml -o build/xml2code/demo
	$(CC) $(CFLAGS) -Iprograms -Ibuild/xml2code -c build/xml2code/demo_ui.c -o $@

programs/xml2code_demo_app.obj: programs/src/xml2code/default_app.c programs/xml2code_demo_ui.obj programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -Ibuild/xml2code -c programs/src/xml2code/default_app.c -o $@

programs/xml2code_demo.elf: programs/crt0.obj programs/crtbegin.obj programs/xml2code_demo_app.obj programs/xml2code_demo_ui.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/xml2code_demo_app.obj programs/xml2code_demo_ui.obj programs/libmerlin.lib programs/crtend.obj -o $@

programs/xml2code_demo.xf: programs/xml2code_demo.elf tools/mkxf.py
	python3 tools/mkxf.py programs/xml2code_demo.elf programs/xml2code_demo.xf

falconc: $(FALCONC)

$(FALCONC): $(FALCON_SRC)
	gcc -O2 -w -o $(FALCONC) $(FALCON_SRC)

# Vendored BFalcon FBC compiler and interpreter. The host compiler emits the
# portable FBC sample; the Merlin target builds the same VM against Merlin's C
# library so the shell can dispatch .fbc programs to /bin/flvm.xf.
tools/bfalcon/falconc: tools/bfalcon/falconc.c tools/bfalcon/fbc_emit.inc tools/bfalcon/fbc.h
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -o $@ tools/bfalcon/falconc.c

tools/bfalcon/flvm: programs/src/flvm/flvm.c programs/src/flvm/fbc.h
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Iprograms/src/flvm -o $@ programs/src/flvm/flvm.c -lm

build/fbc/hello.fbc: programs/src/flvm/hello.fl tools/bfalcon/falconc
	mkdir -p build/fbc
	./tools/bfalcon/falconc --emit fbc $< -o $@

programs/flvm_app.obj: programs/src/flvm/flvm.c programs/src/flvm/fbc.h programs/merlin.h programs/stdio.h
	$(CC) $(CFLAGS) -DMERLINOS -Iprograms -Iprograms/src/flvm -c programs/src/flvm/flvm.c -o $@

programs/flvm.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/flvm_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/flvm_app.obj programs/libmerlin.lib $(LIBGCC32) programs/crtend.obj -o $@

programs/flvm.xf: programs/flvm.elf tools/mkxf.py
	python3 tools/mkxf.py programs/flvm.elf programs/flvm.xf

# ABF is emitted from verified FBC with a fixed-width register instruction
# stream. The Merlin runtime shares Falcon's checked value/object engine, while
# ACABFP emits an actual MRLN i386 executable for its supported native ops.
tools/fbc2abf: programs/src/abf/fbc2abf.c programs/src/abf/abf.h programs/src/flvm/flvm.c programs/src/flvm/fbc.h
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -o $@ programs/src/abf/fbc2abf.c -lm

tools/acabfp: programs/src/abf/acabfp.c programs/src/abf/abfrt.c programs/src/abf/abf.h programs/src/flvm/flvm.c programs/src/flvm/fbc.h
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -o $@ programs/src/abf/acabfp.c -lm

programs/fbc2abf_app.obj: programs/src/abf/fbc2abf.c programs/src/abf/abf.h programs/src/flvm/flvm.c programs/src/flvm/fbc.h programs/merlin.h programs/stdio.h
	$(CC) $(CFLAGS) -DMERLINOS -Iprograms -Iprograms/src/abf -Iprograms/src/flvm -c programs/src/abf/fbc2abf.c -o $@

programs/fbc2abf.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/fbc2abf_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/fbc2abf_app.obj programs/libmerlin.lib $(LIBGCC32) programs/crtend.obj -o $@

programs/fbc2abf.xf: programs/fbc2abf.elf tools/mkxf.py
	python3 tools/mkxf.py programs/fbc2abf.elf programs/fbc2abf.xf

programs/abfrt_app.obj: programs/src/abf/abfrt.c programs/src/abf/abf.h programs/src/flvm/flvm.c programs/src/flvm/fbc.h programs/merlin.h programs/stdio.h
	$(CC) $(CFLAGS) -DMERLINOS -Iprograms -Iprograms/src/abf -Iprograms/src/flvm -c programs/src/abf/abfrt.c -o $@

programs/abfrt.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/abfrt_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/abfrt_app.obj programs/libmerlin.lib $(LIBGCC32) programs/crtend.obj -o $@

programs/abfrt.xf: programs/abfrt.elf tools/mkxf.py
	python3 tools/mkxf.py programs/abfrt.elf programs/abfrt.xf

programs/acabfp_app.obj: programs/src/abf/acabfp.c programs/src/abf/abfrt.c programs/src/abf/abf.h programs/src/flvm/flvm.c programs/src/flvm/fbc.h programs/merlin.h programs/stdio.h
	$(CC) $(CFLAGS) -DMERLINOS -Iprograms -Iprograms/src/abf -Iprograms/src/flvm -c programs/src/abf/acabfp.c -o $@

programs/acabfp.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/acabfp_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/acabfp_app.obj programs/libmerlin.lib $(LIBGCC32) programs/crtend.obj -o $@

programs/acabfp.xf: programs/acabfp.elf tools/mkxf.py
	python3 tools/mkxf.py programs/acabfp.elf programs/acabfp.xf

build/abf/hello.abf: build/fbc/hello.fbc tools/fbc2abf
	mkdir -p build/abf
	./tools/fbc2abf -o $@ $<

build/aot/hello.xf: build/abf/hello.abf tools/acabfp
	mkdir -p build/aot
	./tools/acabfp $< -o $@

.PHONY: flvm-host
flvm-host: tools/bfalcon/flvm

user/shell.s: user/shell.fl $(FALCONC)
	$(FALCONC) user/shell.fl --freestanding -o user/shell.s

user/entry.o: user/entry.s
	$(AS) user/entry.s -o user/entry.o

user/syscalls.o: user/syscalls.s
	$(AS) user/syscalls.s -o user/syscalls.o

user/alloc.o: user/alloc.s
	$(AS) user/alloc.s -o user/alloc.o

user/shell.o: user/shell.s
	$(AS) user/shell.s -o user/shell.o

user/shell.elf: user/entry.o user/shell.o user/syscalls.o user/alloc.o user/link.ld
	$(LD) -T user/link.ld user/entry.o user/shell.o user/syscalls.o user/alloc.o -o user/shell.elf

user/shell.bin: user/shell.elf
	objcopy -O binary user/shell.elf user/shell.bin

programs/hello.o: programs/hello.s
	$(AS) programs/hello.s -o programs/hello.o

programs/hello.elf: programs/hello.o programs/hello.ld
	$(LD) -T programs/hello.ld programs/hello.o -o programs/hello.elf

programs/hello.xf: programs/hello.elf tools/mkxf.py
	python3 tools/mkxf.py programs/hello.elf programs/hello.xf

programs/crt0.obj: programs/crt0.s
	$(AS) programs/crt0.s -o programs/crt0.obj

programs/crtbegin.obj: programs/crtbegin.s
	$(AS) programs/crtbegin.s -o programs/crtbegin.obj

programs/crtend.obj: programs/crtend.s
	$(AS) programs/crtend.s -o programs/crtend.obj

# ECC is compiled as a native Merlin application and packages generated
# Merlin-targeted C source directly into .xf executables.
ECC_CFLAGS = $(CFLAGS) -Os -ffunction-sections -fdata-sections

programs/ecc_main.obj: programs/src/ecc/ecc.c programs/src/ecc/xfpack.h programs/stdio.h programs/stdlib.h programs/string.h
	$(CC) $(ECC_CFLAGS) -Iprograms -Iprograms/src/ecc -c programs/src/ecc/ecc.c -o programs/ecc_main.obj

programs/ecc_xfpack.obj: programs/src/ecc/xfpack.c programs/src/ecc/xfpack.h programs/stdio.h programs/stdlib.h programs/string.h programs/ctype.h
	$(CC) $(ECC_CFLAGS) -Iprograms -Iprograms/src/ecc -c programs/src/ecc/xfpack.c -o programs/ecc_xfpack.obj

# Build a host-side ECC driver so make all can use ECC to compile its GUI demo.
programs/ecc-host: programs/src/ecc/ecc.c programs/src/ecc/xfpack.c programs/src/ecc/xfpack.h
	$(HOSTCC) -std=c99 -O2 -Wall -Wextra -Iprograms/src/ecc programs/src/ecc/ecc.c programs/src/ecc/xfpack.c -o programs/ecc-host

programs/ecc_gui.xf: programs/ecc-host programs/src/ecc/gui.c programs/merlin.h
	./programs/ecc-host -I programs -target merlin-i386 -o programs/ecc_gui.xf programs/src/ecc/gui.c

programs/hello_c.obj: programs/hello.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/hello.c -o programs/hello_c.obj

programs/fd_demo.obj: programs/fd_demo.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/fd_demo.c -o programs/fd_demo.obj

programs/gui_demo.obj: programs/gui_demo.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/gui_demo.c -o programs/gui_demo.obj

programs/appmanager.obj: programs/appmanager.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/appmanager.c -o programs/appmanager.obj

programs/wizard.obj: programs/wizard.c programs/wizard.h programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/wizard.c -o programs/wizard.obj

programs/installer_demo.obj: programs/installer_demo.c programs/wizard.h programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/installer_demo.c -o programs/installer_demo.obj

programs/fileman.obj: programs/fileman.c programs/merlin.h programs/trash_api.h
	$(CC) $(CFLAGS) -Iprograms -c programs/fileman.c -o programs/fileman.obj

programs/notepad.obj: programs/notepad.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/notepad.c -o programs/notepad.obj

programs/processes.obj: programs/processes.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/processes.c -o programs/processes.obj

programs/imageview.obj: programs/imageview.c programs/merlin.h programs/lodepng.h
	$(CC) $(CFLAGS) -Iprograms -c programs/imageview.c -o programs/imageview.obj

programs/calculator.obj: programs/calculator.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/calculator.c -o programs/calculator.obj

programs/network.obj: programs/network.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/network.c -o programs/network.obj

programs/sysinfo.obj: programs/sysinfo.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/sysinfo.c -o programs/sysinfo.obj

programs/settings.obj: programs/settings.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/settings.c -o programs/settings.obj

programs/trash.obj: programs/trash.c programs/trash_api.h programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/trash.c -o programs/trash.obj

programs/trash_api.obj: programs/trash_api.c programs/trash_api.h programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/trash_api.c -o programs/trash_api.obj

programs/lodepng.obj: programs/lodepng.c programs/lodepng.h
	$(CC) $(CFLAGS) -DLODEPNG_NO_COMPILE_ENCODER -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_ANCILLARY_CHUNKS -DLODEPNG_NO_COMPILE_ERROR_TEXT -Iprograms -c programs/lodepng.c -o programs/lodepng.obj

programs/libc.obj: programs/libc.c programs/merlin.h programs/stdio.h
	$(CC) $(CFLAGS) -Iprograms -c programs/libc.c -o programs/libc.obj

programs/cstd.obj: programs/cstd.c programs/ctype.h programs/errno.h programs/stdlib.h programs/string.h programs/stdio.h
	$(CC) $(CFLAGS) -Iprograms -c programs/cstd.c -o programs/cstd.obj

programs/stdio.obj: programs/stdio.c programs/merlin.h programs/stdio.h programs/stdlib.h programs/errno.h programs/string.h
	$(CC) $(CFLAGS) -Iprograms -c programs/stdio.c -o programs/stdio.obj

programs/scanf.obj: programs/scanf.c programs/stdio.h programs/stdlib.h programs/ctype.h programs/errno.h
	$(CC) $(CFLAGS) -Iprograms -c programs/scanf.c -o programs/scanf.obj

programs/dialogs.obj: programs/dialogs.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/dialogs.c -o programs/dialogs.obj

programs/controls.obj: programs/controls.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/controls.c -o programs/controls.obj

programs/hello_dl.obj: programs/hello_dl.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/hello_dl.c -o programs/hello_dl.obj

programs/hello_auto.obj: programs/hello_auto.c programs/stdio.h programs/string.h
	$(CC) $(CFLAGS) -Iprograms -c programs/hello_auto.c -o programs/hello_auto.obj

programs/spin.obj: programs/spin.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/spin.c -o programs/spin.obj

programs/counter.obj: programs/counter.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/counter.c -o programs/counter.obj

programs/nullderef.obj: programs/nullderef.c
	$(CC) $(CFLAGS) -Iprograms -c programs/nullderef.c -o programs/nullderef.obj

programs/badop.obj: programs/badop.s
	$(AS) programs/badop.s -o programs/badop.obj

programs/stress.obj: programs/stress.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/stress.c -o programs/stress.obj

programs/execprobe.obj: programs/execprobe.c
	$(CC) $(CFLAGS) -c programs/execprobe.c -o programs/execprobe.obj

programs/import_stubs.obj: programs/import_stubs.s
	$(AS) programs/import_stubs.s -o programs/import_stubs.obj

programs/dynhello.obj: programs/dynhello.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c programs/dynhello.c -o programs/dynhello.obj

programs/objects: programs/crt0.obj programs/crtbegin.obj programs/crtend.obj programs/hello_c.obj programs/ecc_main.obj programs/ecc_xfpack.obj programs/fd_demo.obj programs/gui_demo.obj programs/appmanager.obj programs/wizard.obj programs/installer_demo.obj programs/fileman.obj programs/notepad.obj programs/processes.obj programs/imageview.obj programs/calculator.obj programs/network.obj programs/sysinfo.obj programs/settings.obj programs/trash.obj programs/trash_api.obj programs/lodepng.obj programs/hello_dl.obj programs/hello_auto.obj programs/import_stubs.obj programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/dynhello.obj programs/spin.obj programs/counter.obj programs/nullderef.obj programs/badop.obj programs/stress.obj programs/execprobe.obj

programs/fileman.elf: programs/crt0.obj programs/crtbegin.obj programs/fileman.obj programs/trash_api.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/fileman.obj programs/trash_api.obj programs/libmerlin.lib programs/crtend.obj -o programs/fileman.elf

programs/fileman.xf: programs/fileman.elf tools/mkxf.py
	python3 tools/mkxf.py programs/fileman.elf programs/fileman.xf

programs/notepad.elf: programs/crt0.obj programs/crtbegin.obj programs/notepad.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/notepad.obj programs/libmerlin.lib programs/crtend.obj -o programs/notepad.elf

programs/notepad.xf: programs/notepad.elf tools/mkxf.py
	python3 tools/mkxf.py programs/notepad.elf programs/notepad.xf

programs/processes.elf: programs/crt0.obj programs/crtbegin.obj programs/processes.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/processes.obj programs/libmerlin.lib programs/crtend.obj -o programs/processes.elf

programs/processes.xf: programs/processes.elf tools/mkxf.py
	python3 tools/mkxf.py programs/processes.elf programs/processes.xf

programs/imageview.elf: programs/crt0.obj programs/crtbegin.obj programs/imageview.obj programs/lodepng.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/imageview.obj programs/lodepng.obj programs/libmerlin.lib programs/crtend.obj -o programs/imageview.elf

programs/imageview.xf: programs/imageview.elf tools/mkxf.py
	python3 tools/mkxf.py programs/imageview.elf programs/imageview.xf

programs/calculator.elf: programs/crt0.obj programs/crtbegin.obj programs/calculator.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/calculator.obj programs/libmerlin.lib programs/crtend.obj -o programs/calculator.elf

programs/calculator.xf: programs/calculator.elf tools/mkxf.py
	python3 tools/mkxf.py programs/calculator.elf programs/calculator.xf

programs/network.elf: programs/crt0.obj programs/crtbegin.obj programs/network.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/network.obj programs/libmerlin.lib programs/crtend.obj -o programs/network.elf

programs/network.xf: programs/network.elf tools/mkxf.py
	python3 tools/mkxf.py programs/network.elf programs/network.xf

programs/sysinfo.elf: programs/crt0.obj programs/crtbegin.obj programs/sysinfo.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/sysinfo.obj programs/libmerlin.lib programs/crtend.obj -o programs/sysinfo.elf

programs/sysinfo.xf: programs/sysinfo.elf tools/mkxf.py
	python3 tools/mkxf.py programs/sysinfo.elf programs/sysinfo.xf

programs/settings.elf: programs/crt0.obj programs/crtbegin.obj programs/settings.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/settings.obj programs/libmerlin.lib programs/crtend.obj -o programs/settings.elf

programs/settings.xf: programs/settings.elf tools/mkxf.py
	python3 tools/mkxf.py programs/settings.elf programs/settings.xf

programs/trash.elf: programs/crt0.obj programs/crtbegin.obj programs/trash.obj programs/trash_api.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/trash.obj programs/trash_api.obj programs/libmerlin.lib programs/crtend.obj -o programs/trash.elf

programs/trash.xf: programs/trash.elf tools/mkxf.py
	python3 tools/mkxf.py programs/trash.elf programs/trash.xf

programs/appmanager.elf: programs/crt0.obj programs/crtbegin.obj programs/appmanager.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/appmanager.obj programs/libmerlin.lib programs/crtend.obj -o programs/appmanager.elf

programs/appmanager.xf: programs/appmanager.elf tools/mkxf.py
	python3 tools/mkxf.py programs/appmanager.elf programs/appmanager.xf

programs/wizard.lib: programs/wizard.obj
	$(AR) rcs programs/wizard.lib programs/wizard.obj

programs/installer_demo.elf: programs/crt0.obj programs/crtbegin.obj programs/installer_demo.obj programs/wizard.lib programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/installer_demo.obj programs/wizard.lib programs/libmerlin.lib programs/crtend.obj -o programs/installer_demo.elf

programs/installer_demo.xins: programs/installer_demo.elf tools/mkxf.py
	python3 tools/mkxf.py programs/installer_demo.elf programs/installer_demo.xins --xins

programs/libmerlin.lib: programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/http.obj
	$(AR) rcs programs/libmerlin.lib programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/http.obj

programs/runtime.ar: programs/crt0.obj programs/argv_crt0.obj programs/crtbegin.obj programs/crtend.obj programs/hello_c.obj programs/ecc_main.obj programs/ecc_xfpack.obj programs/fd_demo.obj programs/gui_demo.obj programs/appmanager.obj programs/wizard.obj programs/installer_demo.obj programs/fileman.obj programs/notepad.obj programs/processes.obj programs/imageview.obj programs/calculator.obj programs/network.obj programs/sysinfo.obj programs/settings.obj programs/trash.obj programs/trash_api.obj programs/lodepng.obj programs/hello_dl.obj programs/hello_auto.obj programs/import_stubs.obj programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/http.obj programs/pget_app.obj programs/pget_sha256.obj programs/curl_app.obj programs/sysupdate.obj programs/ota_recovery.obj programs/xz_crc32.obj programs/xz_dec_lzma2.obj programs/xz_dec_stream.obj programs/dynhello.obj programs/spin.obj programs/counter.obj programs/nullderef.obj programs/badop.obj programs/stress.obj programs/execprobe.obj
	$(AR) rcs programs/runtime.ar $^

programs/libraries: programs/libmerlin.lib programs/runtime.ar programs/wizard.lib

programs/hello_c.elf: programs/crt0.obj programs/crtbegin.obj programs/hello_c.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/hello_c.obj programs/libmerlin.lib programs/crtend.obj -o programs/hello_c.elf

programs/hello_c.xf: programs/hello_c.elf tools/mkxf.py
	python3 tools/mkxf.py programs/hello_c.elf programs/hello_c.xf

programs/ecc.elf: programs/crt0.obj programs/crtbegin.obj programs/ecc_main.obj programs/ecc_xfpack.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/ecc_main.obj programs/ecc_xfpack.obj programs/libmerlin.lib programs/crtend.obj -o programs/ecc.elf

programs/ecc.xf: programs/ecc.elf tools/mkxf.py
	python3 tools/mkxf.py programs/ecc.elf programs/ecc.xf

programs/fd_demo.elf: programs/crt0.obj programs/crtbegin.obj programs/fd_demo.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/fd_demo.obj programs/libmerlin.lib programs/crtend.obj -o programs/fd_demo.elf

programs/fd_demo.xf: programs/fd_demo.elf tools/mkxf.py
	python3 tools/mkxf.py programs/fd_demo.elf programs/fd_demo.xf

programs/gui_demo.elf: programs/crt0.obj programs/crtbegin.obj programs/gui_demo.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/gui_demo.obj programs/libmerlin.lib programs/crtend.obj -o programs/gui_demo.elf

programs/gui_demo.xf: programs/gui_demo.elf tools/mkxf.py
	python3 tools/mkxf.py programs/gui_demo.elf programs/gui_demo.xf

programs/hello_dl.elf: programs/crt0.obj programs/crtbegin.obj programs/hello_dl.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/hello_dl.obj programs/libmerlin.lib programs/crtend.obj -o programs/hello_dl.elf

programs/hello_dl.xf: programs/hello_dl.elf tools/mkxf.py
	python3 tools/mkxf.py programs/hello_dl.elf programs/hello_dl.xf

programs/libhello.elf: programs/dynhello.obj programs/dynhello.ld
	$(LD) -T programs/dynhello.ld programs/dynhello.obj -o programs/libhello.elf

programs/libhello.dl: programs/libhello.elf tools/mkdl.py
	python3 tools/mkdl.py programs/libhello.elf programs/libhello.dl --export merlin_dynamic_hello

programs/libc.elf: programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/http.obj programs/https.obj $(MBEDTLS_BUILD_DIR)/merlin-built.stamp programs/libc.ld Makefile
	$(LD) -T programs/libc.ld programs/libc.obj programs/cstd.obj programs/stdio.obj programs/scanf.obj programs/dialogs.obj programs/controls.obj programs/http.obj programs/https.obj --start-group $$(find "$(MBEDTLS_BUILD_DIR)" -type f -name "*.a" -print) --end-group $(LIBGCC32) -o programs/libc.elf

programs/http.obj: programs/http.c programs/http_internal.h programs/merlin.h
	$(CC) $(CFLAGS) -I programs -c $< -o $@

$(MBEDTLS_BUILD_DIR)/merlin-built.stamp: third_party/mbedtls/CMakeLists.txt programs/src/mbedtls/merlin_config.h programs/src/mbedtls/merlin_crypto_config.h programs/src/mbedtls/merlin-i386.cmake
	mkdir -p $(MBEDTLS_BUILD_DIR)
	ln -sfn "$(CURDIR)" "$(MBEDTLS_LINK_ROOT)"
	cmake -G "Unix Makefiles" -S "$(MBEDTLS_LINK_ROOT)/third_party/mbedtls" -B "$(MBEDTLS_LINK_ROOT)/$(MBEDTLS_BUILD_DIR)" -DCMAKE_MAKE_PROGRAM=/usr/bin/make -DCMAKE_TOOLCHAIN_FILE="$(MBEDTLS_LINK_ROOT)/programs/src/mbedtls/merlin-i386.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel -DMBEDTLS_FATAL_WARNINGS=OFF -DTF_PSA_CRYPTO_FATAL_WARNINGS=OFF -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DMBEDTLS_CONFIG_FILE="$(MBEDTLS_LINK_ROOT)/programs/src/mbedtls/merlin_config.h" -DTF_PSA_CRYPTO_CONFIG_FILE="$(MBEDTLS_LINK_ROOT)/programs/src/mbedtls/merlin_crypto_config.h"
	cmake --build "$(MBEDTLS_LINK_ROOT)/$(MBEDTLS_BUILD_DIR)" --target mbedtls --parallel 2
	touch $@

programs/https.obj: programs/src/mbedtls/https.c programs/http_internal.h programs/merlin.h programs/src/mbedtls/merlin_config.h programs/src/mbedtls/merlin_crypto_config.h $(MBEDTLS_BUILD_DIR)/merlin-built.stamp
	$(CC) $(CFLAGS) -Os -ffunction-sections -fdata-sections $(TLS_CPPFLAGS) -c $< -o $@

programs/argv_crt0.obj: programs/argv_crt0.s
	$(AS) $< -o $@

programs/pget_app.obj: programs/src/pget/pget.c programs/merlin.h programs/src/pget/sha256.h
	$(CC) $(CFLAGS) -I programs -I programs/src/pget -c $< -o $@

programs/pget_sha256.obj: programs/src/pget/sha256.c programs/src/pget/sha256.h
	$(CC) $(CFLAGS) -I programs/src/pget -c $< -o $@

programs/pget.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/pget_app.obj programs/pget_sha256.obj programs/https.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/pget_app.obj programs/pget_sha256.obj programs/https.obj programs/libmerlin.lib --start-group $$(find "$(MBEDTLS_BUILD_DIR)" -type f -name "*.a" -print) --end-group $(LIBGCC32) programs/crtend.obj -o $@

programs/pget.xf: programs/pget.elf tools/mkxf.py
	python3 tools/mkxf.py programs/pget.elf programs/pget.xf

programs/sysupdate.obj: programs/src/ota/sysupdate.c programs/merlin.h programs/src/pget/sha256.h
	$(CC) $(CFLAGS) -Iprograms -Iprograms/src/pget -c $< -o $@

programs/sysupdate.elf: programs/crt0.obj programs/crtbegin.obj programs/sysupdate.obj programs/pget_sha256.obj programs/https.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld $(MBEDTLS_BUILD_DIR)/merlin-built.stamp
	$(LD) --gc-sections -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/sysupdate.obj programs/pget_sha256.obj programs/https.obj programs/libmerlin.lib --start-group $$(find "$(MBEDTLS_BUILD_DIR)" -type f -name "*.a" -print) --end-group $(LIBGCC32) programs/crtend.obj -o $@

programs/sysupdate.xf: programs/sysupdate.elf tools/mkxf.py
	python3 tools/mkxf.py programs/sysupdate.elf programs/sysupdate.xf

programs/xz_crc32.obj: programs/src/xz/xz_crc32.c programs/src/xz/xz.h programs/src/xz/xz_config.h programs/src/xz/xz_private.h
	$(CC) $(CFLAGS) -Os -ffunction-sections -fdata-sections -Iprograms/src/xz -Iprograms -c $< -o $@

programs/xz_dec_lzma2.obj: programs/src/xz/xz_dec_lzma2.c programs/src/xz/xz.h programs/src/xz/xz_config.h programs/src/xz/xz_private.h programs/src/xz/xz_lzma2.h
	$(CC) $(CFLAGS) -Os -ffunction-sections -fdata-sections -Iprograms/src/xz -Iprograms -c $< -o $@

programs/xz_dec_stream.obj: programs/src/xz/xz_dec_stream.c programs/src/xz/xz.h programs/src/xz/xz_config.h programs/src/xz/xz_private.h programs/src/xz/xz_stream.h
	$(CC) $(CFLAGS) -Os -ffunction-sections -fdata-sections -Iprograms/src/xz -Iprograms -c $< -o $@

programs/ota_recovery.obj: programs/src/ota/ota_recovery.c programs/merlin.h programs/src/pget/sha256.h programs/src/xz/xz.h
	$(CC) $(CFLAGS) -Os -ffunction-sections -fdata-sections -Iprograms -Iprograms/src/pget -Iprograms/src/xz -c $< -o $@

programs/ota-recovery.elf: programs/crt0.obj programs/crtbegin.obj programs/ota_recovery.obj programs/xz_crc32.obj programs/xz_dec_lzma2.obj programs/xz_dec_stream.obj programs/pget_sha256.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/ota_recovery.obj programs/xz_crc32.obj programs/xz_dec_lzma2.obj programs/xz_dec_stream.obj programs/pget_sha256.obj programs/libmerlin.lib programs/crtend.obj -o $@

programs/ota-recovery.xf: programs/ota-recovery.elf tools/mkxf.py
	python3 tools/mkxf.py programs/ota-recovery.elf programs/ota-recovery.xf

programs/curl_app.obj: programs/curl.c programs/merlin.h
	$(CC) $(CFLAGS) -I programs -c $< -o $@

programs/curl.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/curl_app.obj programs/https.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/curl_app.obj programs/https.obj programs/libmerlin.lib --start-group $$(find "$(MBEDTLS_BUILD_DIR)" -type f -name "*.a" -print) --end-group $(LIBGCC32) programs/crtend.obj -o $@

programs/curl.xf: programs/curl.elf tools/mkxf.py
	python3 tools/mkxf.py programs/curl.elf programs/curl.xf

programs/mzygote_app.obj: programs/src/mzygote/mzygote.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c $< -o $@

programs/mzygote.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/mzygote_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/mzygote_app.obj programs/libmerlin.lib programs/crtend.obj -o $@

programs/mzygote.xf: programs/mzygote.elf tools/mkxf.py
	python3 tools/mkxf.py programs/mzygote.elf programs/mzygote.xf

programs/bg_heartbeat_app.obj: programs/src/mzygote/bg_heartbeat.c programs/merlin.h
	$(CC) $(CFLAGS) -Iprograms -c $< -o $@

programs/bg_heartbeat.elf: programs/argv_crt0.obj programs/crtbegin.obj programs/bg_heartbeat_app.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) --gc-sections -T programs/hello.ld programs/argv_crt0.obj programs/crtbegin.obj programs/bg_heartbeat_app.obj programs/libmerlin.lib programs/crtend.obj -o $@

programs/bg_heartbeat.xf: programs/bg_heartbeat.elf tools/mkxf.py
	python3 tools/mkxf.py programs/bg_heartbeat.elf programs/bg_heartbeat.xf

programs/libc.dl: programs/libc.elf tools/mkdl.py Makefile
	python3 tools/mkdl.py programs/libc.elf programs/libc.dl --export printf --export puts --export putchar --export getchar --export vprintf --export vscanf --export scanf --export fscanf --export vfscanf --export sscanf --export vsscanf --export fprintf --export vfprintf --export sprintf --export snprintf --export vsprintf --export vsnprintf --export fopen --export freopen --export fclose --export fflush --export fread --export fwrite --export fseek --export ftell --export rewind --export fgetpos --export fsetpos --export fgetc --export fputc --export fgets --export fputs --export ungetc --export feof --export ferror --export clearerr --export fileno --export setvbuf --export setbuf --export perror --export remove --export rename --export malloc --export calloc --export free --export realloc --export atoi --export atol --export atoll --export strtol --export strtoul --export strtoll --export strtoull --export atof --export strtod --export abs --export labs --export llabs --export div --export ldiv --export lldiv --export rand --export srand --export qsort --export bsearch --export exit --export _Exit --export abort --export __errno_location --export stdin --export stdout --export stderr --export isalnum --export isalpha --export isblank --export iscntrl --export isdigit --export isgraph --export islower --export isprint --export ispunct --export isspace --export isupper --export isxdigit --export tolower --export toupper --export strncmp --export strnlen --export strcat --export strncat --export strchr --export strrchr --export strstr --export strspn --export strcspn --export strpbrk --export strtok --export strtok_r --export strerror --export memchr --export memcpy --export memmove --export memset --export memcmp --export strlen --export strcmp --export strcpy --export strncpy --export merlin_console_set_color --export merlin_console_set_cursor --export merlin_console_clear --export merlin_gui_get_info --export merlin_gui_fill_rect --export merlin_gui_draw_line --export merlin_gui_draw_text --export merlin_gui_button_init --export merlin_gui_button_set_type --export merlin_gui_button_set_enabled --export merlin_gui_button_set_clickable --export merlin_gui_button_set_held --export merlin_gui_button_set_checked --export merlin_gui_button_is_checked --export merlin_gui_button_set_state --export merlin_gui_button_get_state --export merlin_gui_button_group_select --export merlin_gui_new_button --export merlin_gui_button_event --export merlin_gui_draw_pixels --export merlin_gui_present --export merlin_gui_reset_desktop --export merlin_window_open --export merlin_window_poll_event --export merlin_window_wait_event --export merlin_window_close --export merlin_yield --export merlin_sleep_ms --export merlin_fs_list --export merlin_fs_read --export merlin_fs_write --export merlin_fs_mkdir --export merlin_fs_remove --export merlin_fs_copy --export merlin_fs_move --export merlin_fs_type --export merlin_fd_open --export merlin_fd_close --export merlin_fd_read --export merlin_fd_write --export merlin_fd_seek --export merlin_fd_stat --export merlin_process_info --export merlin_process_kill --export merlin_spawn --export merlin_desktop_add_icon --export merlin_desktop_set_wallpaper --export merlin_desktop_set_theme --export merlin_uptime_seconds --export merlin_network_info_get --export merlin_network_dhcp --export merlin_network_ping --export merlin_clock_get --export NewDialog --export MakeDialog --export DialogSetTitle --export DialogSetContent --export DialogSetPosition --export DialogSetSize --export DialogAddButton --export DialogSetButtonLabel --export DialogSetButtonEnabled --export DialogSetDefaultButton --export DialogSetCancelButton --export DialogDraw --export DialogRun --export DialogDestroy --export NewPopup --export MakePopup --export PopupSetPosition --export PopupSetWidth --export PopupAddItem --export PopupAddSeparator --export PopupSetItemEnabled --export PopupDraw --export PopupRun --export PopupDestroy --export NewTextField --export TextFieldSetValue --export TextFieldGetValue --export TextFieldSetReadOnly --export TextFieldSetEnabled --export TextFieldSetBounds --export TextFieldDraw --export TextFieldDestroy --export NewListBox --export ListBoxAddItem --export ListBoxSetItemEnabled --export ListBoxSetSelected --export ListBoxGetSelectedIndex --export ListBoxGetSelectedValue --export ListBoxSetEnabled --export ListBoxSetBounds --export ListBoxScroll --export ListBoxDraw --export ListBoxDestroy --export NewComboBox --export ComboBoxAddItem --export ComboBoxSetItemEnabled --export ComboBoxSetSelected --export ComboBoxGetSelectedIndex --export ComboBoxGetSelectedValue --export ComboBoxSetEnabled --export ComboBoxSetBounds --export ComboBoxDraw --export ComboBoxDestroy --export NewUIContext --export UIAddButton --export UIAddTextField --export UIAddListBox --export UIAddComboBox --export UISetFocus --export UIGetFocus --export UIHandleEvent --export UIDraw --export UIDestroy --export merlin_spawn_waitable --export merlin_waitpid --export merlin_network_tcp_exchange --export merlin_network_tcp_connect --export merlin_network_tcp_send --export merlin_network_tcp_receive --export merlin_network_tcp_close --export merlin_http_get --export merlin_https_get --export merlin_http_error_string --export merlin_tls_last_error_code --export merlin_tls_last_error_message --export merlin_spawn_service

programs/hello_auto.elf: programs/crt0.obj programs/crtbegin.obj programs/crtend.obj programs/hello_auto.obj programs/import_stubs.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/hello_auto.obj programs/import_stubs.obj programs/crtend.obj -o programs/hello_auto.elf

programs/hello_auto.xf: programs/hello_auto.elf tools/mkxf.py Makefile
	python3 tools/mkxf.py programs/hello_auto.elf programs/hello_auto.xf --import printf=libc.dl --import puts=libc.dl --import putchar=libc.dl --import memcpy=libc.dl --import strlen=libc.dl --import strcmp=libc.dl

programs/hello_falcon.s: programs/hello_falcon.fl programs/merlin_std.fl $(FALCONC)
	$(FALCONC) programs/hello_falcon.fl --freestanding -Iprograms -o programs/hello_falcon.s

programs/hello_falcon.obj: programs/hello_falcon.s
	$(AS) programs/hello_falcon.s -o programs/hello_falcon.obj

programs/hello_falcon.elf: programs/crt0.obj programs/crtbegin.obj programs/hello_falcon.obj programs/import_stubs.obj programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/hello_falcon.obj programs/import_stubs.obj programs/crtend.obj -o programs/hello_falcon.elf

programs/hello_falcon.xf: programs/hello_falcon.elf tools/mkxf.py Makefile
	python3 tools/mkxf.py programs/hello_falcon.elf programs/hello_falcon.xf --import printf=libc.dl --import puts=libc.dl

programs/spin.elf: programs/crt0.obj programs/crtbegin.obj programs/spin.obj programs/import_stubs.obj programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/spin.obj programs/import_stubs.obj programs/crtend.obj -o programs/spin.elf

programs/spin.xf: programs/spin.elf tools/mkxf.py
	python3 tools/mkxf.py programs/spin.elf programs/spin.xf --import printf=libc.dl

programs/counter.elf: programs/crt0.obj programs/crtbegin.obj programs/counter.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/counter.obj programs/libmerlin.lib programs/crtend.obj -o programs/counter.elf

programs/counter.xf: programs/counter.elf tools/mkxf.py
	python3 tools/mkxf.py programs/counter.elf programs/counter.xf

programs/nullderef.elf: programs/crt0.obj programs/crtbegin.obj programs/nullderef.obj programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/nullderef.obj programs/crtend.obj -o programs/nullderef.elf

programs/nullderef.xf: programs/nullderef.elf tools/mkxf.py
	python3 tools/mkxf.py programs/nullderef.elf programs/nullderef.xf

programs/badop.elf: programs/crt0.obj programs/crtbegin.obj programs/badop.obj programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/badop.obj programs/crtend.obj -o programs/badop.elf

programs/badop.xf: programs/badop.elf tools/mkxf.py
	python3 tools/mkxf.py programs/badop.elf programs/badop.xf

programs/stress.elf: programs/crt0.obj programs/crtbegin.obj programs/stress.obj programs/libmerlin.lib programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/stress.obj programs/libmerlin.lib programs/crtend.obj -o programs/stress.elf

programs/stress.xf: programs/stress.elf tools/mkxf.py
	python3 tools/mkxf.py programs/stress.elf programs/stress.xf

programs/execprobe.elf: programs/crt0.obj programs/crtbegin.obj programs/execprobe.obj user/syscalls.o programs/crtend.obj programs/hello.ld
	$(LD) -T programs/hello.ld programs/crt0.obj programs/crtbegin.obj programs/execprobe.obj user/syscalls.o programs/crtend.obj -o programs/execprobe.elf

programs/execprobe.xf: programs/execprobe.elf tools/mkxf.py
	python3 tools/mkxf.py programs/execprobe.elf programs/execprobe.xf

programs/test-programs: programs/spin.xf programs/counter.xf programs/nullderef.xf programs/badop.xf programs/stress.xf programs/execprobe.xf

install-test-programs: programs/hello.xf programs/hello_dl.xf programs/test-programs programs/hello_c.xf programs/hello_auto.xf programs/hello_falcon.xf programs/libc.dl programs/libhello.dl
	python3 tools/mfsput.py --replace --name /bin/hello.xf "$(DISK_IMAGE)" programs/hello.xf
	python3 tools/mfsput.py --replace --name /bin/hello_dl.xf "$(DISK_IMAGE)" programs/hello_dl.xf
	python3 tools/mfsput.py --replace --name /bin/spin.xf "$(DISK_IMAGE)" programs/spin.xf
	python3 tools/mfsput.py --replace --name /bin/counter.xf "$(DISK_IMAGE)" programs/counter.xf
	python3 tools/mfsput.py --replace --name /bin/nullderef.xf "$(DISK_IMAGE)" programs/nullderef.xf
	python3 tools/mfsput.py --replace --name /bin/badop.xf "$(DISK_IMAGE)" programs/badop.xf
	python3 tools/mfsput.py --replace --name /bin/stress.xf "$(DISK_IMAGE)" programs/stress.xf
	python3 tools/mfsput.py --replace --name /bin/execprobe.xf "$(DISK_IMAGE)" programs/execprobe.xf
	python3 tools/mfsput.py --replace --name /bin/hello_c.xf "$(DISK_IMAGE)" programs/hello_c.xf
	python3 tools/mfsput.py --replace --name /bin/hello_auto.xf "$(DISK_IMAGE)" programs/hello_auto.xf
	python3 tools/mfsput.py --replace --name /bin/hello_falcon.xf "$(DISK_IMAGE)" programs/hello_falcon.xf
	python3 tools/mfsput.py --replace --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl
	python3 tools/mfsput.py --replace --name /lib/libhello.dl "$(DISK_IMAGE)" programs/libhello.dl

INSTALL_XF = hello hello_c ecc ecc_gui fd_demo hello_dl hello_auto hello_falcon spin counter nullderef badop stress execprobe gui_demo fileman notepad processes imageview calculator network sysinfo settings trash appmanager
INSTALL_XF += xml2code_demo pget curl sysupdate ota-recovery
INSTALL_XF += mzygote bg_heartbeat flvm
INSTALL_XF += fbc2abf abfrt acabfp
INSTALL_XINS = installer_demo
INSTALL_RUNTIME_LIBS = libc libhello
INSTALL_PUBLIC_HEADERS = merlin.h stdio.h stdlib.h string.h ctype.h errno.h wizard.h trash_api.h lodepng.h
INSTALL_LINK_SUPPORT = crt0.obj crtbegin.obj crtend.obj import_stubs.obj
INSTALL_LINK_SCRIPTS = hello.ld dynhello.ld libc.ld

install-all-apps-mfs: build
	python3 tools/mfsformat.py --sectors "$(DISK_SECTORS)" --table-sectors 32 "$(DISK_IMAGE)"
	python3 tools/mfsrename.py /bin/pakman.xf /bin/pget.xf "$(DISK_IMAGE)"
	python3 tools/mfsrename.py /etc/pakman.conf /etc/pget.conf "$(DISK_IMAGE)"
	python3 tools/mfsrename.py /home/pakman.db /home/pget.db "$(DISK_IMAGE)"
	python3 tools/mfsrename.py /home/pakman.xins /home/pget.xins "$(DISK_IMAGE)"
	@set -eu; \
	for app in $(INSTALL_XF); do \
		python3 tools/mfsput.py --replace --name "/bin/$$app.xf" "$(DISK_IMAGE)" "programs/$$app.xf"; \
	done; \
	for app in $(INSTALL_XINS); do \
		python3 tools/mfsput.py --replace --name "/bin/$$app.xins" "$(DISK_IMAGE)" "programs/$$app.xins"; \
	done; \
	for lib in $(INSTALL_RUNTIME_LIBS); do \
		python3 tools/mfsput.py --replace --name "/lib/$$lib.dl" "$(DISK_IMAGE)" "programs/$$lib.dl"; \
	done; \
	for header in $(INSTALL_PUBLIC_HEADERS); do \
		python3 tools/mfsput.py --replace --name "/include/$$header" "$(DISK_IMAGE)" "programs/$$header"; \
	done; \
	python3 tools/mfsput.py --replace --name /lib/libmerlin.lib "$(DISK_IMAGE)" programs/libmerlin.lib; \
	python3 tools/mfsput.py --replace --name /lib/wizard.lib "$(DISK_IMAGE)" programs/wizard.lib; \
	python3 tools/mfsput.py --replace --name /lib/runtime.ar "$(DISK_IMAGE)" programs/runtime.ar; \
	python3 tools/mfsput.py --replace --name /etc/cacert.pem "$(DISK_IMAGE)" programs/src/mbedtls/cacert.pem; \
	python3 tools/mfsput-if-missing.py --name /etc/pget.conf "$(DISK_IMAGE)" programs/src/pget/pget.conf; \
	python3 tools/mfsput-if-missing.py --name /etc/installed.cfg "$(DISK_IMAGE)" programs/src/pget/installed.cfg; \
	python3 tools/mfsput-if-missing.py --name /etc/version.cfg "$(DISK_IMAGE)" programs/src/ota/version.cfg; \
	python3 tools/mfsput-if-missing.py --name /etc/ota-pending.conf "$(DISK_IMAGE)" programs/src/ota/ota-pending.conf; \
	python3 tools/mfsmerge_text.py --name /etc/startup_programs.conf "$(DISK_IMAGE)" programs/src/mzygote/startup_programs.conf; \
	python3 tools/mfsput.py --replace --name /home/hello.c "$(DISK_IMAGE)" programs/src/ecc/hello.c; \
	python3 tools/mfsput.py --replace --name /home/hello.fbc "$(DISK_IMAGE)" build/fbc/hello.fbc; \
	python3 tools/mfsput.py --replace --name /bin/hello.fbc "$(DISK_IMAGE)" build/fbc/hello.fbc; \
	python3 tools/mfsput.py --replace --name /home/hello.abf "$(DISK_IMAGE)" build/abf/hello.abf; \
	python3 tools/mfsput.py --replace --name /bin/hello.abf "$(DISK_IMAGE)" build/abf/hello.abf; \
	python3 tools/mfsput.py --replace --name /home/hello "$(DISK_IMAGE)" programs/hello.xf; \
	python3 tools/mfsput.py --replace --name /home/hello.xf "$(DISK_IMAGE)" programs/hello.xf; \
	python3 tools/mfsput.py --replace --name /home/hello-fbc "$(DISK_IMAGE)" build/fbc/hello.fbc; \
	python3 tools/mfsput.py --replace --name /home/hello-abf "$(DISK_IMAGE)" build/abf/hello.abf; \
	python3 tools/mfsput.py --replace --name /home/hello-xins "$(DISK_IMAGE)" programs/installer_demo.xins; \
	python3 tools/mfsput.py --replace --name /home/ecc_gui.c "$(DISK_IMAGE)" programs/src/ecc/gui.c; \
	for support in $(INSTALL_LINK_SUPPORT); do \
		python3 tools/mfsput.py --replace --name "/ld/$$support" "$(DISK_IMAGE)" "programs/$$support"; \
	done; \
	for script in $(INSTALL_LINK_SCRIPTS); do \
		python3 tools/mfsput.py --replace --name "/ld/$$script" "$(DISK_IMAGE)" "programs/$$script"; \
	done

# Public install command rebuilds the bootable OTA image from its MFS staging copy.
install-all-apps: build-ota-image

# Create the compressed update and manifest at the exact path expected by
# sysupdate. Upload build/pget-publish/ota/update as the repo's ota/update/.
ota-package: build
	python3 tools/ota_release.py --kernel kestrel.elf --output "$(OTA_RELEASE_DIR)" --version "$(OTA_VERSION)" --kernel-version "$(OTA_VERSION)" --build "$(OTA_BUILD)" --apps $(INSTALL_XF) --xins $(INSTALL_XINS) --dynamic-libraries $(INSTALL_RUNTIME_LIBS) --libraries libmerlin.lib wizard.lib runtime.ar --headers $(INSTALL_PUBLIC_HEADERS) --link-support $(INSTALL_LINK_SUPPORT) --link-scripts $(INSTALL_LINK_SCRIPTS) --certificate programs/src/mbedtls/cacert.pem

install-hello: programs/hello.xf
	python3 tools/mfsput.py --name /bin/hello.xf "$(DISK_IMAGE)" programs/hello.xf

install-hello-c: programs/hello_c.xf
	python3 tools/mfsput.py --name /bin/hello_c.xf "$(DISK_IMAGE)" programs/hello_c.xf

install-fd-demo: programs/fd_demo.xf
	python3 tools/mfsput.py --replace --name /bin/fd_demo.xf "$(DISK_IMAGE)" programs/fd_demo.xf

install-hello-dl: programs/hello_dl.xf
	python3 tools/mfsput.py --name /bin/hello_dl.xf "$(DISK_IMAGE)" programs/hello_dl.xf

install-libhello: programs/libhello.dl
	python3 tools/mfsput.py --name /lib/libhello.dl "$(DISK_IMAGE)" programs/libhello.dl

install-libc: programs/libc.dl
	python3 tools/mfsput.py --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl

install-hello-auto: programs/hello_auto.xf
	python3 tools/mfsput.py --name /bin/hello_auto.xf "$(DISK_IMAGE)" programs/hello_auto.xf

replace-hello-auto: programs/hello_auto.xf
	python3 tools/mfsput.py --replace --name /bin/hello_auto.xf "$(DISK_IMAGE)" programs/hello_auto.xf

replace-libc: programs/libc.dl
	python3 tools/mfsput.py --replace --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl

install-hello-falcon: programs/hello_falcon.xf
	python3 tools/mfsput.py --name /bin/hello_falcon.xf "$(DISK_IMAGE)" programs/hello_falcon.xf

install-gui-demo: programs/gui_demo.xf programs/libc.dl
	python3 tools/mfsput.py --replace --name /bin/gui_demo.xf "$(DISK_IMAGE)" programs/gui_demo.xf
	python3 tools/mfsput.py --replace --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl

install-appmanager: programs/appmanager.xf
	python3 tools/mfsput.py --replace --name /bin/appmanager.xf "$(DISK_IMAGE)" programs/appmanager.xf

install-wizard-demo: programs/installer_demo.xins
	python3 tools/mfsput.py --replace --name /bin/installer_demo.xins "$(DISK_IMAGE)" programs/installer_demo.xins

install-system-apps: programs/calculator.xf programs/network.xf programs/sysinfo.xf programs/settings.xf programs/libc.dl
	python3 tools/mfsput.py --replace --name /bin/calculator.xf "$(DISK_IMAGE)" programs/calculator.xf
	python3 tools/mfsput.py --replace --name /bin/network.xf "$(DISK_IMAGE)" programs/network.xf
	python3 tools/mfsput.py --replace --name /bin/sysinfo.xf "$(DISK_IMAGE)" programs/sysinfo.xf
	python3 tools/mfsput.py --replace --name /bin/settings.xf "$(DISK_IMAGE)" programs/settings.xf
	python3 tools/mfsput.py --replace --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl

install-desktop-apps: programs/fileman.xf programs/notepad.xf programs/processes.xf programs/imageview.xf programs/trash.xf programs/libc.dl install-system-apps
	python3 tools/mfsput.py --replace --name /bin/fileman.xf "$(DISK_IMAGE)" programs/fileman.xf
	python3 tools/mfsput.py --replace --name /bin/notepad.xf "$(DISK_IMAGE)" programs/notepad.xf
	python3 tools/mfsput.py --replace --name /bin/processes.xf "$(DISK_IMAGE)" programs/processes.xf
	python3 tools/mfsput.py --replace --name /bin/imageview.xf "$(DISK_IMAGE)" programs/imageview.xf
	python3 tools/mfsput.py --replace --name /bin/trash.xf "$(DISK_IMAGE)" programs/trash.xf
	python3 tools/mfsput.py --replace --name /lib/libc.dl "$(DISK_IMAGE)" programs/libc.dl

replace-hello-falcon: programs/hello_falcon.xf
	python3 tools/mfsput.py --replace --name /bin/hello_falcon.xf "$(DISK_IMAGE)" programs/hello_falcon.xf

KFL_SRCS = kernel/kernel.fl kernel/kstd.fl kernel/kmalloc.fl kernel/vga.fl kernel/graphics.fl kernel/gfx/core.fl kernel/gfx/theme.fl kernel/gfx/desktop.fl kernel/gfx/taskbar.fl kernel/gfx/window.fl kernel/gfx/terminal.fl kernel/gfx/menus.fl kernel/gfx/icons.fl kernel/gfx/wallpaper.fl kernel/interrupts.fl kernel/pic.fl kernel/keyboard.fl kernel/mouse.fl kernel/pmm.fl kernel/vmm.fl kernel/fs.fl kernel/ota_boot.fl kernel/pci.fl kernel/net.fl kernel/rtc.fl kernel/shell.fl kernel/syscall.fl kernel/syscall_fd.fl kernel/tasking.fl

kernel/kernel.s: $(KFL_SRCS) $(FALCONC)
	$(FALCONC) kernel/kernel.fl --freestanding -Ikernel -o kernel/kernel.s

kernel/kernel.o: kernel/kernel.s
	$(AS) kernel/kernel.s -o kernel/kernel.o

boot/boot.o: boot/boot.s
	$(AS) boot/boot.s -o boot/boot.o

boot/recovery.o: boot/recovery.s
	$(AS) boot/recovery.s -o boot/recovery.o

boot/glue.o: boot/glue.s boot/idt_stubs.s
	$(AS) boot/glue.s -o boot/glue.o

boot/paging.o: boot/paging.s
	$(AS) boot/paging.s -o boot/paging.o

boot/tasking.o: boot/tasking.s
	$(AS) boot/tasking.s -o boot/tasking.o

boot/ata.o: boot/ata.s
	$(AS) boot/ata.s -o boot/ata.o

boot/usermode.o: boot/usermode.s user/shell.bin
	$(AS) boot/usermode.s -o boot/usermode.o

boot/netio.o: boot/netio.s
	$(AS) boot/netio.s -o boot/netio.o

assets/fonts/ms-sans-serif-ui-16x16-4bpp.bin: assets/fonts/ms-sans-serif-1.woff tools/make_merlin_font.py
	python3 tools/make_merlin_font.py

kernel/gui_font.o: kernel/gui_font.s assets/fonts/merlin-mono-10x18-4bpp.bin assets/fonts/ms-sans-serif-ui-16x16-4bpp.bin
	$(AS) kernel/gui_font.s -o kernel/gui_font.o

BOOT_OBJS = boot/boot.o boot/glue.o boot/paging.o boot/tasking.o boot/ata.o boot/netio.o boot/usermode.o kernel/gui_font.o
BOOT_OBJS += kernel/graphics_blit.o

kernel/graphics_blit.o: kernel/graphics_blit.s
	$(AS) kernel/graphics_blit.s -o kernel/graphics_blit.o

kernel/png_kernel.o: kernel/png_kernel.c programs/lodepng.h
	$(CC) $(CFLAGS) -Iprograms -c kernel/png_kernel.c -o kernel/png_kernel.o

kernel/lodepng_kernel.o: programs/lodepng.c programs/lodepng.h
	$(CC) $(CFLAGS) -w -DLODEPNG_NO_COMPILE_ENCODER -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_ERROR_TEXT -DLODEPNG_NO_COMPILE_ALLOCATORS -Iprograms -c programs/lodepng.c -o kernel/lodepng_kernel.o

GNOME_ICON_ASSETS = \
	assets/icons/gnome/user-home.png \
	assets/icons/gnome/folder.png \
	assets/icons/gnome/utilities-terminal.png \
	assets/icons/gnome/network-workgroup.png \
	assets/icons/gnome/system-file-manager.png \
	assets/icons/gnome/accessories-text-editor.png \
	assets/icons/gnome/utilities-system-monitor.png \
	assets/icons/gnome/image-x-generic.png \
	assets/icons/gnome/accessories-calculator.png \
	assets/icons/gnome/preferences-system-windows.png \
	assets/icons/gnome/user-trash.png \
	assets/icons/gnome/drive-removable-media.png \
	assets/icons/gnome/text-x-generic.png \
	assets/icons/gnome/_16/user-desktop.png \
	assets/icons/gnome/_16/system-file-manager.png \
	assets/icons/gnome/_16/utilities-terminal.png \
	assets/icons/gnome/_16/network-workgroup.png \
	assets/icons/gnome/_16/audio-volume-high.png \
	assets/icons/gnome/_16/network-transmit-receive.png \
	assets/icons/gnome/_16/drive-harddisk.png \
	assets/icons/power/power-off-red.png \
	assets/icons/power/restart-green.png \
	assets/icons/power/cancel-red.png

kernel/gfx_icons.o: kernel/gfx_icons.s $(GNOME_ICON_ASSETS)
	$(AS) kernel/gfx_icons.s -o kernel/gfx_icons.o

kernel/power_io.o: kernel/power_io.s
	$(AS) kernel/power_io.s -o kernel/power_io.o

KERNEL_OBJS = kernel/kernel.o kernel/png_kernel.o kernel/lodepng_kernel.o kernel/gfx_icons.o kernel/power_io.o
RECOVERY_BOOT_OBJS = $(filter-out boot/boot.o,$(BOOT_OBJS))

kestrel.elf: $(BOOT_OBJS) $(KERNEL_OBJS) boot/link.ld
	$(LD) -T boot/link.ld $(BOOT_OBJS) $(KERNEL_OBJS) -o kestrel.elf

kestrel-recovery.elf: boot/recovery.o $(RECOVERY_BOOT_OBJS) $(KERNEL_OBJS) boot/link.ld
	$(LD) -e _recovery_start -T boot/link.ld boot/recovery.o $(RECOVERY_BOOT_OBJS) $(KERNEL_OBJS) -o kestrel-recovery.elf

iso: build-ota-image
	cp kestrel.elf build/ota-iso/boot/kestrel.elf
	cp boot/grub-ota.cfg build/ota-iso/boot/grub/grub.cfg
	grub-mkrescue -o merlinos.iso build/ota-iso

disk:
	@if [ -f "$(DISK_IMAGE)" ]; then \
		bytes=$$(wc -c < "$(DISK_IMAGE)"); \
		mfs_bytes=$$(( $(DISK_SECTORS) * 512 )); \
		ota_bytes=$$(( $(OTA_DISK_SECTORS) * 512 )); \
		if [ "$$bytes" -ne "$$mfs_bytes" ] && [ "$$bytes" -ne "$$ota_bytes" ]; then \
			echo "Disk image $(DISK_IMAGE) is $$bytes bytes; expected $$mfs_bytes or $$ota_bytes. Keeping it untouched."; \
			exit 1; \
		fi; \
		echo "Using existing MerlinOS image $(DISK_IMAGE) (preserving its contents)."; \
	else \
		dd if=/dev/zero of="$(DISK_IMAGE)" bs=512 count=$(DISK_SECTORS) status=none || exit $$?; \
		echo "Created blank $(DISK_SECTORS)-sector disk image $(DISK_IMAGE)."; \
	fi

# One-time, data-preserving upgrade for older MerlinFS images.
resize-disk:
	python3 tools/mfsresize.py "$(DISK_IMAGE)" --sectors "$(DISK_SECTORS)" --in-place

run: all
	qemu-system-i386 -cpu max -display sdl $(QEMU_NET) -cdrom merlinos.iso -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0 -boot order=d

run-direct: kestrel.elf disk
	qemu-system-i386 -cpu max -display sdl $(QEMU_NET) -kernel kestrel.elf -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0

run-headless: all
	qemu-system-i386 -cpu max -display none -serial stdio -monitor none -no-reboot $(QEMU_NET) -cdrom merlinos.iso -drive file=$(DISK_IMAGE),format=raw,if=ide,index=0 -boot order=d

smoke:
	bash tools/smoke.sh

clean:
	rm -f boot/*.o kernel/*.o kernel/kernel.s user/*.o user/shell.s user/shell.elf user/shell.bin programs/*.o programs/*.obj programs/*.ar programs/*.lib programs/ecc-host programs/hello.elf programs/hello.xf programs/hello_c.elf programs/hello_c.xf programs/ecc.elf programs/ecc.xf programs/ecc_gui.xf programs/gui_demo.elf programs/gui_demo.xf programs/fileman.elf programs/fileman.xf programs/notepad.elf programs/notepad.xf programs/processes.elf programs/processes.xf programs/imageview.elf programs/imageview.xf programs/calculator.elf programs/calculator.xf programs/network.elf programs/network.xf programs/sysinfo.elf programs/sysinfo.xf programs/settings.elf programs/settings.xf programs/trash.elf programs/trash.xf programs/lodepng.obj programs/hello_dl.elf programs/hello_dl.xf programs/hello_auto.elf programs/hello_auto.xf programs/hello_falcon.s programs/hello_falcon.elf programs/hello_falcon.xf programs/libhello.elf programs/libhello.dl programs/libc.elf programs/libc.dl programs/spin.elf programs/spin.xf programs/counter.elf programs/counter.xf programs/nullderef.elf programs/nullderef.xf programs/badop.elf programs/badop.xf programs/stress.elf programs/stress.xf programs/execprobe.elf programs/execprobe.xf kestrel.elf merlinos.iso
	rm -f programs/appmanager.elf programs/appmanager.xf programs/installer_demo.elf programs/installer_demo.xins
	rm -f programs/mzygote.elf programs/mzygote.xf programs/bg_heartbeat.elf programs/bg_heartbeat.xf
	rm -rf iso
