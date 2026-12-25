# Falcon Bytecode Format (FBC) v1

This document defines the portable, stack-based Falcon bytecode container. Multi-byte integers are little-endian. The compiler emits this format; a VM verifies the complete container before execution.

## Container

The 16-byte header is:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | Magic: `FBC\0` |
| 4 | 2 | Major version: `1` |
| 6 | 2 | Minor version: `0` |
| 8 | 4 | Total file size |
| 12 | 2 | Section count |
| 14 | 2 | Flags; v1 requires zero |

It is followed by `section_count` 12-byte directory entries: four ASCII tag bytes, `u32` file offset, and `u32` section length. Sections are four-byte aligned, must not overlap, and must fit inside the declared file size. Unknown sections may be skipped. The v1 reference implementation requires all eight sections (`STRS`, `CONS`, `TYPE`, `IMPT`, `GLOB`, `FUNC`, `CODE`, and `LINE`); empty tables still contain a zero entry count.

Every section begins with a `u32` entry count. Variable-sized records are length-prefixed so a reader can validate bounds before decoding them.

| Section | Entry encoding |
|---|---|
| `STRS` | Repeated `u32 byte_length`, then that many UTF-8 bytes; strings are not NUL-terminated. |
| `CONS` | Repeated `u8 kind`, `u8 flags`, `u16 payload_size`, payload, zero padding to four-byte alignment. |
| `TYPE` | Repeated `u32 record_size`, then type record. |
| `IMPT` | Repeated `u32 record_size`, then import record. |
| `GLOB` | Repeated `u32 record_size`, then global record. |
| `FUNC` | Repeated `u32 record_size`, then function record. |
| `CODE` | Raw instruction bytes; function records identify each function's byte range. |
| `LINE` | Repeated `u32 code_offset`, `u32 source_string_id`, `u32 line`, `u32 column`. |

String IDs and table IDs are zero-based. Constant kinds are `1=i32`, `2=i64`, `3=f32 bits`, `4=f64 bits`, `5=bool`, `6=string ID (u32)`, and `7=null` (empty payload).

Built-in type IDs are `0=void`, `1=bool`, `2=i32`, `3=i64`, `4=f32`, `5=f64`, `6=str`, `7=ptr`, and `8=null`. User types start at `0x100`. A type record contains `u8 kind`, `u8 flags`, `u16 field_count`, `u32 name_string_id`, `u32 element_type_id`, followed by `field_count` pairs of `u32 field_name_string_id` and `u32 field_type_id`. Record kinds are `7=pointer`, `9=array`, `10=struct`, and `11=enum`; flag bit 0 means optional.

An import record contains `u32 name_string_id`, `u32 result_type_id`, `u8 kind`, `u8 argument_count`, `u16 flags`, then one `u32 type_id` per argument. Kind 1 is a VM host function. A host function is resolved by its explicit import name and signature; bytecode cannot directly call an arbitrary native address.

A function record contains `u32 name_string_id`, `u32 code_offset`, `u32 code_length`, `u32 result_type_id`, `u16 argument_count`, `u16 local_count`, `u16 max_stack`, `u16 flags`, then `u32 type_id` entries for arguments followed by locals. Argument values occupy local slots `0..argument_count-1`. `max_stack` is a verifier-enforced upper bound and a VM allocation hint; it must be at least the reachable stack peak.

A global record contains `u32 name_string_id`, `u32 type_id`, `u32 initializer_constant_id` (`0xffffffff` means zero/null initialization), and `u32 flags`.

## Values and calls

The VM operand stack and locals use 64-bit slots. Integer, float, boolean, and reference instructions define how the bits in a slot are interpreted. Strings, arrays, and structs are VM-managed references; reference zero is null. Falcon's current scalar optional representation uses its documented zero sentinel. A non-void return consumes one value; a void return consumes none. Calls consume arguments in source order, create a frame, and push one result for non-void functions.

## Opcode assignments

Each instruction starts with a `u8` opcode. Operands have fixed size. Branch offsets are signed `s32`, relative to the byte immediately after the branch instruction. Constant, function, import, and global IDs are `u32`; local slots are `u16`.

| Opcode | Name | Operands / effect |
|---:|---|---|
| `00` | `NOP` | no effect |
| `01` | `PUSH_CONST` | `u32 const_id`; push typed constant |
| `02` | `PUSH_NULL` | push null |
| `10` | `LOAD_LOCAL` | `u16 slot`; push local |
| `11` | `STORE_LOCAL` | `u16 slot`; pop into local |
| `12` | `LOAD_GLOBAL` | `u32 slot`; push global |
| `13` | `STORE_GLOBAL` | `u32 slot`; pop into global |
| `14` | `DUP` | duplicate top slot |
| `15` | `POP` | discard top slot |
| `20–2B` | `I32_*` | add, sub, mul, signed div/mod, neg, eq/ne, signed lt/le/gt/ge |
| `30–3B` | `I64_*` | same operation order as `I32_*` |
| `40–4A` | `F32_*` | add, sub, mul, div, neg, eq/ne, lt/le/gt/ge; `4B` reserved |
| `50–5A` | `F64_*` | same operation order as `F32_*`; `5B` reserved |
| `60` | `JMP` | `s32 relative_offset` |
| `61` | `JMP_IF_FALSE` | `s32 relative_offset`; pop condition |
| `62` | `JMP_IF_TRUE` | `s32 relative_offset`; pop condition |
| `70` | `CALL` | `u32 function_id`, `u8 argc` |
| `71` | `CALL_IMPORT` | `u32 import_id`, `u8 argc` |
| `72` | `RET` | pop function result and return |
| `73` | `RET_VOID` | return without a value |
| `80–87` | `CONVERT_*` | i32↔i64, f32↔f64, i32↔f32/f64, f32/f64→i32 |
| `90` | `STR_CONCAT` | pop two string refs; push result |
| `91` | `STR_EQ` | pop two string refs; push bool |
| `92` | `STR_LEN` | pop string ref; push i32 length |
| `A0` | `NEW_ARRAY` | `u32 type_id`, `u16 count`; pop elements and push ref |
| `A1` | `ARRAY_GET` | pop index and array ref; push element |
| `A2` | `ARRAY_SET` | pop value, index, and array ref |
| `A3` | `ARRAY_LEN` | pop array ref; push i32 length |
| `A4` | `NEW_STRUCT` | `u32 type_id`; push zero-initialized ref |
| `A5` | `FIELD_GET` | `u32 type_id`, `u16 field_id`; replace ref with field value |
| `A6` | `FIELD_SET` | `u32 type_id`, `u16 field_id`; pop value and ref |
| `B0–B4` | `I32_BIT_*` | and, or, xor, shift-left, arithmetic shift-right |
| `B8–BC` | `I64_BIT_*` | and, or, xor, shift-left, arithmetic shift-right |
| `C0–C3` | `CONVERT_*` | i64→f32/f64 and f32/f64→i64 |
| `C4` | `BIT_NOT` | pop integer; push bitwise complement |
| `C5` | `TRAP` | terminate with a runtime diagnostic (used by `assert`) |
| `C6` | `BOOL_NOT` | pop value; push logical negation |
| `C7` | `BOOLIFY` | pop value; push normalized boolean |

Unassigned opcodes are invalid in v1. Signed integer division by zero and invalid memory/object access trap with a VM diagnostic. `switch`, loops, and short-circuit booleans lower to branches. `defer` lowers to ordinary calls along each exit path. Generic functions are specialized by the compiler before emission. The reference VM provides a bounded 64 MiB guest heap for `_flr_alloc`, checked peek/poke and memory copy operations. Its `__syscall` host import is intentionally restricted to i386 `exit` and bounded stdout/stderr `write`; it never forwards arbitrary guest syscalls to the host. Port I/O and interrupt-control intrinsics are rejected by FBC code generation because they require a privileged native environment.

## Hello World disassembly

```text
#C0 = STR "Hello, World!"
@I0 = HOST std.print(str) -> void
@F0 = FUNC main() -> void, locals=0, maxstack=1
&L0:
    PUSH_CONST #C0
    CALL_IMPORT @I0, argc=1
    RET_VOID
```

The prefixes are disassembler notation only: `#C` constant, `@I` import, `@F` function, `$L` local slot, and `&` code label. The file stores numeric IDs and instruction bytes. Run `flvm --disassemble program.fbc` to inspect compiler output; the disassembler verifies the file before printing it.
