#!/usr/bin/env bash
# End-to-end FBC compiler/VM checks. Hardware-only privileged operations are
# rejected by code generation; the existing examples use only safe VM calls.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
FALCONC=${FALCONC:-$root/falconc}
FLVM=${FLVM:-$root/flvm}
AS=${AS:-as}
LD=${LD:-ld}
TIMEOUT=${TIMEOUT:-timeout}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$root"
"$AS" --32 flr.s -o "$tmp/flr.o"

passed=0
for src in examples/[0-9][0-9]_*.fl; do
    name=${src##*/}
    name=${name%.fl}
    if ! "$FALCONC" --emit fbc "$src" -o "$tmp/$name.fbc" >"$tmp/$name.compile.out" 2>"$tmp/$name.compile.err"; then
        printf 'FAIL compile %s\n' "$src" >&2
        cat "$tmp/$name.compile.err" >&2
        exit 1
    fi
    if ! "$FLVM" --check "$tmp/$name.fbc" >"$tmp/$name.check.out" 2>"$tmp/$name.check.err"; then
        printf 'FAIL verify %s\n' "$src" >&2
        cat "$tmp/$name.check.err" >&2
        exit 1
    fi
    if ! "$FLVM" "$tmp/$name.fbc" >"$tmp/$name.run.out" 2>"$tmp/$name.run.err"; then
        printf 'FAIL execute %s\n' "$src" >&2
        cat "$tmp/$name.run.err" >&2
        exit 1
    fi
    if [ "$name" != 24_rdtsc ]; then
        if ! "$FALCONC" --emit asm "$src" -o "$tmp/$name.s" >"$tmp/$name.native.compile.out" 2>"$tmp/$name.native.compile.err" ||
           ! "$AS" --32 "$tmp/$name.s" -o "$tmp/$name.native.o" 2>"$tmp/$name.native.as.err" ||
           ! "$LD" -m elf_i386 "$tmp/flr.o" "$tmp/$name.native.o" -o "$tmp/$name.native" 2>"$tmp/$name.native.ld.err"; then
            printf 'FAIL native reference build %s\n' "$src" >&2
            cat "$tmp/$name.native.compile.err" "$tmp/$name.native.as.err" "$tmp/$name.native.ld.err" >&2
            exit 1
        fi
        if ! "$TIMEOUT" 5 "$tmp/$name.native" >"$tmp/$name.native.out" 2>"$tmp/$name.native.run.err"; then
            printf 'FAIL native reference execution %s\n' "$src" >&2
            cat "$tmp/$name.native.run.err" >&2
            exit 1
        fi
        if ! cmp -s "$tmp/$name.run.out" "$tmp/$name.native.out"; then
            printf 'FAIL output mismatch %s (FBC vs native)\n' "$src" >&2
            diff -u "$tmp/$name.native.out" "$tmp/$name.run.out" >&2 || true
            exit 1
        fi
    fi
    passed=$((passed + 1))
done

# Cover the language additions carried by this compiler: optional/default
# parameters, module/namespace qualification, and colon-form UFCS.
"$FALCONC" --emit fbc tests/lang/optional_ufcs_namespace.fl -o "$tmp/optional-ufcs.fbc" >/dev/null 2>"$tmp/optional-ufcs.compile.err"
"$FLVM" "$tmp/optional-ufcs.fbc" >"$tmp/optional-ufcs.fbc.out"
"$FALCONC" --emit asm tests/lang/optional_ufcs_namespace.fl -o "$tmp/optional-ufcs.s" >/dev/null 2>"$tmp/optional-ufcs.native.compile.err"
"$AS" --32 "$tmp/optional-ufcs.s" -o "$tmp/optional-ufcs.native.o"
"$LD" -m elf_i386 "$tmp/flr.o" "$tmp/optional-ufcs.native.o" -o "$tmp/optional-ufcs.native"
"$TIMEOUT" 5 "$tmp/optional-ufcs.native" >"$tmp/optional-ufcs.native.out"
if ! cmp -s "$tmp/optional-ufcs.fbc.out" "$tmp/optional-ufcs.native.out"; then
    echo 'FAIL output mismatch for optional/default parameters, namespaces, or UFCS' >&2
    diff -u "$tmp/optional-ufcs.native.out" "$tmp/optional-ufcs.fbc.out" >&2 || true
    exit 1
fi

# Null and the empty string have distinct identities for optional strings.
cat >"$tmp/optional-null-empty.fl" <<'FL'
import "std"
func check(value: str?) -> void {
    if (value == null) { print("null") } else { print("value") }
}
func main() -> void {
    check()
    check("")
}
FL
"$FALCONC" --emit fbc "$tmp/optional-null-empty.fl" -o "$tmp/optional-null-empty.fbc" >/dev/null 2>"$tmp/optional-null-empty.compile.err"
"$FLVM" "$tmp/optional-null-empty.fbc" >"$tmp/optional-null-empty.fbc.out"
"$FALCONC" --emit asm "$tmp/optional-null-empty.fl" -o "$tmp/optional-null-empty.s" >/dev/null 2>"$tmp/optional-null-empty.native.compile.err"
"$AS" --32 "$tmp/optional-null-empty.s" -o "$tmp/optional-null-empty.native.o"
"$LD" -m elf_i386 "$tmp/flr.o" "$tmp/optional-null-empty.native.o" -o "$tmp/optional-null-empty.native"
"$TIMEOUT" 5 "$tmp/optional-null-empty.native" >"$tmp/optional-null-empty.native.out"
if ! cmp -s "$tmp/optional-null-empty.fbc.out" "$tmp/optional-null-empty.native.out"; then
    echo 'FAIL output mismatch for null versus empty optional string' >&2
    diff -u "$tmp/optional-null-empty.native.out" "$tmp/optional-null-empty.fbc.out" >&2 || true
    exit 1
fi

# Verify the native output remains available, including old `.s` workflows.
"$FALCONC" examples/01_hello.fl -o "$tmp/hello.s" >/dev/null 2>"$tmp/asm.err"
grep -q 'section .text' "$tmp/hello.s"
"$FLVM" --disassemble "$tmp/01_hello.fbc" >"$tmp/hello.dis"
grep -q '#C0 = STR "Hello, World!"' "$tmp/hello.dis"
grep -q '@I0 = HOST std.print/1' "$tmp/hello.dis"
grep -q 'CALL_IMPORT' "$tmp/hello.dis"

# Malformed input must be rejected by the verifier instead of crashing.
printf 'FBC' >"$tmp/truncated.fbc"
if "$FLVM" --check "$tmp/truncated.fbc" >/dev/null 2>&1; then
    echo 'FAIL VM accepted truncated FBC header' >&2
    exit 1
fi
python3 - "$tmp/01_hello.fbc" "$tmp/bad-opcode.fbc" <<'PY'
import struct, sys
data = bytearray(open(sys.argv[1], "rb").read())
count = struct.unpack_from("<H", data, 12)[0]
for i in range(count):
    at = 16 + 12 * i
    if data[at:at + 4] == b"CODE":
        off = struct.unpack_from("<I", data, at + 4)[0]
        data[off] = 0xff
        break
else:
    raise SystemExit("test fixture has no CODE section")
open(sys.argv[2], "wb").write(data)
PY
if "$FLVM" --check "$tmp/bad-opcode.fbc" >/dev/null 2>&1; then
    echo 'FAIL VM accepted unknown FBC opcode' >&2
    exit 1
fi

cat >"$tmp/heap-bounds.fl" <<'FL'
import "std"
func main() -> void {
    p: int = _flr_alloc(8)
    print(__peek(p + 8))
}
FL
"$FALCONC" --emit fbc "$tmp/heap-bounds.fl" -o "$tmp/heap-bounds.fbc" >/dev/null 2>"$tmp/heap-bounds.compile.err"
if "$FLVM" "$tmp/heap-bounds.fbc" >"$tmp/heap-bounds.out" 2>"$tmp/heap-bounds.err"; then
    echo 'FAIL VM accepted a read past the allocated guest heap' >&2
    exit 1
fi
grep -q 'outside the VM guest heap' "$tmp/heap-bounds.err"

cat >"$tmp/heap-limit.fl" <<'FL'
import "std"
func main() -> void {
    p: int = _flr_alloc(67108865)
    print(p)
}
FL
"$FALCONC" --emit fbc "$tmp/heap-limit.fl" -o "$tmp/heap-limit.fbc" >/dev/null 2>"$tmp/heap-limit.compile.err"
if "$FLVM" "$tmp/heap-limit.fbc" >"$tmp/heap-limit.out" 2>"$tmp/heap-limit.err"; then
    echo 'FAIL VM accepted an allocation larger than the guest heap' >&2
    exit 1
fi
grep -q 'guest heap exhausted' "$tmp/heap-limit.err"

# String formatting follows the native runtime for supported and unknown
# directives, escaped percent signs, missing arguments, and a trailing percent.
cat >"$tmp/str-format.fl" <<'FL'
import "std"
func main() -> void {
    print(str_format("%d-%s %% %q %", 7, "x"))
    print(str_format("%d/%s", 9))
    print(str_concat("", ""))
    print("" + "")
}
FL
"$FALCONC" --emit fbc "$tmp/str-format.fl" -o "$tmp/str-format.fbc" >/dev/null 2>"$tmp/str-format.compile.err"
"$FLVM" "$tmp/str-format.fbc" >"$tmp/str-format.fbc.out"
"$FALCONC" --emit asm "$tmp/str-format.fl" -o "$tmp/str-format.s" >/dev/null 2>"$tmp/str-format.native.compile.err"
"$AS" --32 "$tmp/str-format.s" -o "$tmp/str-format.native.o"
"$LD" -m elf_i386 "$tmp/flr.o" "$tmp/str-format.native.o" -o "$tmp/str-format.native"
"$TIMEOUT" 5 "$tmp/str-format.native" >"$tmp/str-format.native.out"
if ! cmp -s "$tmp/str-format.fbc.out" "$tmp/str-format.native.out"; then
    echo 'FAIL output mismatch for str_format edge cases' >&2
    diff -u "$tmp/str-format.native.out" "$tmp/str-format.fbc.out" >&2 || true
    exit 1
fi

# Exercise prompt output, line input, and the standard input wrappers.
cat >"$tmp/stdin.fl" <<'FL'
import "std"
func main() -> void {
    print(input("age? "))
    print(input_str("name? "))
    print(read_line())
}
FL
printf '41\nAlice Bob\nlast line\n' >"$tmp/stdin.txt"
"$FALCONC" --emit fbc "$tmp/stdin.fl" -o "$tmp/stdin.fbc" >/dev/null 2>"$tmp/stdin.compile.err"
"$FLVM" "$tmp/stdin.fbc" <"$tmp/stdin.txt" >"$tmp/stdin.fbc.out"
"$FALCONC" --emit asm "$tmp/stdin.fl" -o "$tmp/stdin.s" >/dev/null 2>"$tmp/stdin.native.compile.err"
"$AS" --32 "$tmp/stdin.s" -o "$tmp/stdin.native.o"
"$LD" -m elf_i386 "$tmp/flr.o" "$tmp/stdin.native.o" -o "$tmp/stdin.native"
"$TIMEOUT" 5 "$tmp/stdin.native" <"$tmp/stdin.txt" >"$tmp/stdin.native.out"
if ! cmp -s "$tmp/stdin.fbc.out" "$tmp/stdin.native.out"; then
    echo 'FAIL output mismatch for FBC standard input' >&2
    diff -u "$tmp/stdin.native.out" "$tmp/stdin.fbc.out" >&2 || true
    exit 1
fi

# Cover floating-point opcodes, wide integer promotion, and conversions.
cat >"$tmp/numeric.fl" <<'FL'
import "std"
func main() -> void {
    print(1.25 + 2.5)
    print(2.5d + 0.25d)
    print(5000000000 + 4)
    print(to_int(2.75d))
    print(to_long(2.75d))
}
FL
"$FALCONC" --emit fbc "$tmp/numeric.fl" -o "$tmp/numeric.fbc" >/dev/null 2>"$tmp/numeric.compile.err"
"$FLVM" "$tmp/numeric.fbc" >"$tmp/numeric.fbc.out"
"$FALCONC" --emit asm "$tmp/numeric.fl" -o "$tmp/numeric.s" >/dev/null 2>"$tmp/numeric.native.compile.err"
"$AS" --32 "$tmp/numeric.s" -o "$tmp/numeric.native.o"
"$LD" -m elf_i386 "$tmp/flr.o" "$tmp/numeric.native.o" -o "$tmp/numeric.native"
"$TIMEOUT" 5 "$tmp/numeric.native" >"$tmp/numeric.native.out"
if ! cmp -s "$tmp/numeric.fbc.out" "$tmp/numeric.native.out"; then
    echo 'FAIL output mismatch for floating-point and conversion operations' >&2
    diff -u "$tmp/numeric.native.out" "$tmp/numeric.fbc.out" >&2 || true
    exit 1
fi

printf 'FBC checks passed (%d examples executed; native parity, optional/UFCS, verifier, I/O, numeric, and heap-boundary checks passed).\n' "$passed"
