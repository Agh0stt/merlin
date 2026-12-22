# Makefile — Falcon toolchain
#
# Targets
#   make            build falconc + the FBC VM + native runtimes (default)
#   make falconc    compile the compiler
#   make flvm       compile the verified FBC virtual machine
#   ./flvm --disassemble file.fbc   inspect the bytecode
#   make flr.o      assemble the 32-bit runtime
#   make flrt64.o   assemble the 64-bit runtime
#   make run64 F=x.fl   like `run`, but for x86-64-linux (use `import "std64"`)
#   make run F=x.fl run a .fl program end-to-end through FBC (compile → VM)
#   make runasm F=x.fl use the native x86 assembly backend
#   make clean      remove build artefacts
#
# Variables you can override on the command line:
#   CC      C compiler for falconc          (default: gcc)
#   CFLAGS  extra flags for falconc build   (default: -O2 -Wall)
#   F       source file for `make run`      (default: main.fl)
#   I       extra import search path        (default: .)

CC     ?= gcc
CFLAGS ?= -O2 -Wall
F      ?= main.fl
I      ?= .

# Derive output names from F: main.fl → main.s / main.o / main
_BASE  := $(basename $(F))
_ASM   := $(_BASE).s
_OBJ   := $(_BASE).o
_BIN   := $(_BASE)
_FBC   := $(_BASE).fbc

# ─────────────────────────────────────────────────────────────────────
.PHONY: all run runasm run64 clean test

all: falconc flvm flr.o flrt64.o

# ── compiler ─────────────────────────────────────────────────────────
falconc: falconc.c fbc_emit.inc fbc.h
	$(CC) $(CFLAGS) -o $@ falconc.c

# ── FBC bytecode VM ──────────────────────────────────────────────────
flvm: flvm.c fbc.h
	$(CC) $(CFLAGS) -o $@ flvm.c -lm

# ── runtime ──────────────────────────────────────────────────────────
flr.o: flr.s
	as --32 $< -o $@

flrt64.o: flrt64.s
	as $< -o $@

# ── end-to-end bytecode build and run ─────────────────────────────────
# Usage:  make run F=hello.fl
#         make run F=hello.fl I=/path/to/libs
run: falconc flvm $(F)
	./falconc --emit fbc $(F) -I$(I) -o $(_FBC)
	./flvm $(_FBC)

# ── native assembly backend remains available ─────────────────────────
runasm: falconc flr.o $(F)
	./falconc --emit asm $(F) -I$(I) -o $(_ASM)
	as --32 $(_ASM) -o $(_OBJ)
	ld -m elf_i386 flr.o $(_OBJ) -o $(_BIN)
	./$(_BIN)

# 64-bit: Usage:  make run64 F=hello64.fl
run64: falconc flrt64.o $(F)
	./falconc --emit asm $(F) -arch x86-64-linux -I$(I) -o $(_ASM)
	as $(_ASM) -o $(_OBJ)
	ld flrt64.o $(_OBJ) -o $(_BIN)
	./$(_BIN)

# ── freestanding / bare-metal variant ────────────────────────────────
# Usage:  make freestanding F=kernel.fl LDSCRIPT=link.ld
LDSCRIPT ?= link.ld
freestanding: falconc $(F)
	./falconc --emit asm $(F) --freestanding -I$(I) -o $(_ASM)
	as --32 $(_ASM) -o $(_OBJ)
	ld -m elf_i386 -T $(LDSCRIPT) $(_OBJ) -o $(_BASE).elf

# ── tests: examples (exit status checked), tests/fp, tests/lang, tests/errors ──
test: falconc flvm flr.o flrt64.o
	bash test.sh
	bash test_fbc.sh

# ── clean ─────────────────────────────────────────────────────────────
clean:
	rm -f falconc flvm flr.o flrt64.o *.o *.elf *.fbc
