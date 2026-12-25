# Application Bytecode Format (ABF) v1

ABF is a little-endian, fixed-width register format for Merlin applications.
`fbc2abf` validates FBC v1 input before linking it; the output keeps FBC's
length-checked metadata sections and replaces stack code with 16-byte
register instructions. `abfrt` validates all sections, instruction operands,
register indexes, function/import IDs, branch targets, and aggregate bounds
before execution.

## File container

The 16-byte header is `ABF\0`, `u16 major=1`, `u16 minor=0`, `u32 file_size`,
`u16 section_count=8`, and `u16 flags=0`. It is followed by eight directory
entries, each four ASCII tag bytes, `u32 offset`, `u32 length`. Sections are
four-byte aligned, non-overlapping, and in bounds. Required tags and record
encodings are the FBC v1 `STRS`, `CONS`, `TYPE`, `IMPT`, `GLOB`, `FUNC`,
`CODE`, and `LINE` encodings. `FUNC` stores the function's parameter and local
register types; remaining register slots are `VOID` typed and preserve their
runtime value tags. Function code ranges refer to `CODE` byte offsets.

## Register instructions

All instructions are 16 bytes: `u8 opcode`, `u8 flags` (zero), `u16 dst`,
`u16 a`, `u16 b`, `u16 c`, `u16 aux`, `u32 imm`. A function's register file
contains parameters, locals, and a contiguous stack-to-register lowering area.
`0xffff` means “no destination”. Branch immediates are instruction indexes
within the current function. All non-branch immediate IDs are bounds checked.

| Opcode family | Meaning |
|---|---|
| `00` | `NOP` |
| `01` | `LOAD_CONST dst, imm=constant_id` |
| `02` | `LOAD_NULL dst` |
| `03` | `MOVE dst, a` |
| `12–13` | `LOAD_GLOBAL dst, imm=id`; `STORE_GLOBAL a, imm=id` |
| `20–2b`, `30–3b`, `40–4a`, `50–5a` | FBC i32/i64/f32/f64 arithmetic and comparison; binary results overwrite `a` in `dst` |
| `60–62` | unconditional and boolean conditional branches; `imm` is target instruction index |
| `70–73` | direct/import calls and return; calls use `a` as the first contiguous argument register and `aux` as argc |
| `80–87`, `c0–c3` | numeric conversions |
| `90–92` | string concatenation, equality, and length |
| `a0` | `NEW_ARRAY dst, a=first_element, aux=count, imm=array_type` |
| `a1` | `ARRAY_GET dst, a=array, b=index` |
| `a2` | `ARRAY_SET a=array, b=index, c=value` |
| `a3` | array length, unary result in `dst` |
| `a4` | allocate struct in `dst`, `imm=type_id` |
| `a5–a6` | struct field get/set; `imm=type_id`, `aux=field_id` |
| `b0–b4`, `b8–bc` | 32-bit and 64-bit bitwise operations |
| `c4–c7` | bit-not, trap, logical-not, boolean conversion |

The exact stack-origin semantics, numeric types, object checks, and host-import
rules follow the corresponding FBC v1 opcodes. The linker merges equal strings,
constants, and host imports, remaps module-local IDs, rejects duplicate function
symbols, and resolves a `CALL_IMPORT` to a same-named function when its complete
signature matches a function in the input set.

## Runtime and native cache

`abfrt` lowers verified register operations into the shared, checked Falcon VM
engine, preserving FBC's traps, checked heap objects, and import behavior. On
MerlinOS it first asks `/bin/acabfp.xf` to produce or run a current native cache;
when the native backend cannot compile an instruction, `abfrt` executes the
validated ABF in the VM instead. The cache path is
`/var/cache/aot/<basename>.abf.xf`, with a short `.h` sidecar containing the
FNV-1a content stamp (kept short to fit MerlinFS path limits). The hash also
includes the ACABFP cache ABI version, so compiler fixes invalidate old native
images even when the ABF input is unchanged. A stale stamp is never used to run
a cached image.

`ACABFP` emits an MRLN v1 i386 executable (not a bytecode wrapper). Its native
backend handles branches, direct calls, locals and globals, i32 and i64
arithmetic/comparisons/bitwise operations, checked integer shifts, f32/f64
arithmetic and comparisons, numeric conversions, and one-string `std.print`
imports. Signed 64-bit divide and remainder use an emitted native helper with
the VM's divide-by-zero and `MIN / -1` behavior. Unsupported object operations
and unsupported imports fail closed; `abfrt` then runs the already-verified
ABF through the checked Falcon VM. This allows every accepted ABF program to
run while keeping cached `.xf` files genuinely native for supported code.
