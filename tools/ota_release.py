#!/usr/bin/env python3
"""Package the built MerlinOS system as a PGet-hostable OTA update."""

from __future__ import annotations

import argparse
import re
import shutil
import tempfile
from pathlib import Path

from ota_pack import build


def copy_named(source_dir: Path, names: list[str], suffix: str,
    destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    for name in names:
        if not re.fullmatch(r"[A-Za-z0-9_.-]{1,80}", name):
            raise ValueError(f"invalid staged filename: {name}")
        source = source_dir / f"{name}{suffix}"
        if not source.is_file():
            raise ValueError(f"built update file is missing: {source}")
        shutil.copyfile(source, destination / source.name)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--kernel-version", required=True)
    parser.add_argument("--build", required=True)
    parser.add_argument("--apps", nargs="+", required=True)
    parser.add_argument("--xins", nargs="+", required=True)
    parser.add_argument("--dynamic-libraries", nargs="+", required=True)
    parser.add_argument("--libraries", nargs="+", required=True)
    parser.add_argument("--headers", nargs="+", required=True)
    parser.add_argument("--link-support", nargs="+", required=True)
    parser.add_argument("--link-scripts", nargs="+", required=True)
    parser.add_argument("--certificate", required=True, type=Path)
    args = parser.parse_args()

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".merlin-ota-root-",
        dir=args.output.parent) as temporary:
        root = Path(temporary)
        copy_named(Path("programs"), args.apps, ".xf", root / "bin")
        copy_named(Path("programs"), args.xins, ".xins", root / "bin")
        copy_named(Path("programs"), args.dynamic_libraries, ".dl", root / "lib")
        copy_named(Path("programs"), args.libraries, "", root / "lib")
        copy_named(Path("programs"), args.headers, "", root / "include")
        copy_named(Path("programs"), args.link_support, "", root / "ld")
        copy_named(Path("programs"), args.link_scripts, "", root / "ld")
        (root / "etc").mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.certificate, root / "etc" / "cacert.pem")
        (root / "etc" / "version.cfg").write_text(
            f"os-version={args.version}\n"
            f"kernel-version={args.kernel_version}\n"
            f"build-info={args.build}\n",
            encoding="ascii",
            newline="\n",
        )
        args.root = root
        build(args)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(f"ota-release: {error}")
