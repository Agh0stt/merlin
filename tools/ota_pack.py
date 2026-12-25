#!/usr/bin/env python3
"""Build a SHA-256 described Merlin OTA package and PGet-hostable manifest."""

from __future__ import annotations

import argparse
import hashlib
import lzma
import re
import struct
from pathlib import Path

MAGIC = b"MEROTA1\0"
MAX_PACKAGE_BYTES = 1024 * 1024
MAX_KERNEL_BYTES = 4 * 1024 * 1024
MAX_FILES = 64


def fail(message: str) -> None:
    raise ValueError(message)


def valid_version(value: str) -> bool:
    return re.fullmatch(r"[0-9]+(?:\.[0-9]+){1,3}", value) is not None


def valid_target(path: str) -> bool:
    if not path.startswith("/") or len(path.encode("ascii", "strict")) > 31:
        return False
    if ".." in path or "\\" in path or path.endswith("/"):
        return False
    parent = path.rsplit("/", 1)[0]
    return parent in {"/bin", "/ld", "/lib", "/etc", "/include"}


def collect_files(root: Path) -> list[tuple[str, bytes]]:
    if not root.is_dir():
        fail(f"update root does not exist: {root}")
    files: list[tuple[str, bytes]] = []
    for source in sorted(root.rglob("*")):
        if source.is_dir():
            continue
        relative = source.relative_to(root).as_posix()
        target = "/" + relative
        if not valid_target(target):
            fail(f"update file is outside the supported system directories: {target}")
        data = source.read_bytes()
        if not data:
            fail(f"refusing to package an empty system file: {target}")
        files.append((target, data))
    if len(files) > MAX_FILES:
        fail(f"package has {len(files)} files; the recovery installer limit is {MAX_FILES}")
    if not any(path == "/etc/version.cfg" for path, _ in files):
        fail("update root must contain etc/version.cfg")
    return files


def build(args: argparse.Namespace) -> None:
    if not valid_version(args.version) or not valid_version(args.kernel_version):
        fail("versions must be numeric dotted versions, for example 0.9.1")
    if not re.fullmatch(r"[A-Za-z0-9._-]{1,24}", args.build):
        fail("build identifier may contain only letters, digits, dot, underscore, and dash")
    kernel = args.kernel.read_bytes()
    if not kernel or len(kernel) > MAX_KERNEL_BYTES:
        fail(f"kernel must be 1..{MAX_KERNEL_BYTES} bytes")
    files = collect_files(args.root)

    package = bytearray(MAGIC)
    package += struct.pack("<I", len(kernel))
    package += hashlib.sha256(kernel).digest()
    package += struct.pack("<I", len(files))
    package += kernel
    for target, data in files:
        encoded_path = target.encode("ascii")
        package += struct.pack("<B", len(encoded_path))
        package += encoded_path
        package += struct.pack("<I", len(data))
        package += hashlib.sha256(data).digest()
        package += data

    # XZ Embedded in Merlin supports the standard CRC32 integrity check. The
    # default preset emits a compact 8 MiB LZMA2 dictionary and no BCJ filters.
    compressed = lzma.compress(bytes(package), format=lzma.FORMAT_XZ,
        check=lzma.CHECK_CRC32, preset=6)
    if len(compressed) > MAX_PACKAGE_BYTES:
        fail(f"compressed package is {len(compressed)} bytes; sysupdate accepts at most {MAX_PACKAGE_BYTES}")

    name = f"merlin_ota_v{args.version}_build_{args.build}.xz"
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / name).write_bytes(compressed)
    manifest = (
        "MERLIN-OTA/1\n"
        f"version={args.version}\n"
        f"kernel-version={args.kernel_version}\n"
        f"build={args.build}\n"
        f"package={name}\n"
        f"size={len(compressed)}\n"
        f"sha256={hashlib.sha256(compressed).hexdigest()}\n"
    )
    (args.output / "manifest.ota").write_text(manifest, encoding="ascii", newline="\n")
    print(f"Created {args.output / name} ({len(compressed)} bytes, SHA-256 verified by sysupdate)")
    print(f"Created {args.output / 'manifest.ota'}; host this directory at <repo>/ota/update/")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", required=True, type=Path)
    parser.add_argument("--root", required=True, type=Path,
        help="tree containing bin/, lib/, etc/, and include/ update files")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--kernel-version", required=True)
    parser.add_argument("--build", required=True)
    build(parser.parse_args())


if __name__ == "__main__":
    main()
