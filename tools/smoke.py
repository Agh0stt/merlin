#!/usr/bin/env python3
"""Run the MerlinOS process and filesystem acceptance checks in headless QEMU."""

from __future__ import annotations

import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
SECTOR_SIZE = 512
DISK_SECTORS = 131072
FS_MAGIC = 0x4D4C4653


class SmokeFailure(RuntimeError):
    pass


class Qemu:
    def __init__(self, image: Path, tempdir: Path, snapshot: bool = False) -> None:
        executable = shutil.which("qemu-system-i386")
        if not executable:
            raise SmokeFailure("qemu-system-i386 was not found")
        self.serial_path = tempdir / "serial.log"
        self.monitor_path = tempdir / "monitor.sock"
        self.stderr_path = tempdir / "qemu.err"
        self.stderr = self.stderr_path.open("wb")
        args = [
            executable,
            "-display",
            "none",
            "-serial",
            f"file:{self.serial_path}",
            "-monitor",
            f"unix:{self.monitor_path},server,nowait",
            "-no-reboot",
            "-cdrom",
            str(ROOT / "merlinos.iso"),
            "-boot",
            "order=d",
            "-drive",
            f"file={image},format=raw,if=ide,index=0",
        ]
        if snapshot:
            args.append("-snapshot")
        self.process = subprocess.Popen(
            args, cwd=ROOT, stdout=subprocess.DEVNULL, stderr=self.stderr
        )
        self.monitor: socket.socket | None = None
        self.monitor_buffer = b""
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise SmokeFailure(f"QEMU exited early with code {self.process.returncode}")
            try:
                monitor = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                monitor.settimeout(2)
                monitor.connect(str(self.monitor_path))
                self.monitor = monitor
                self._read_monitor_prompt()
                return
            except (FileNotFoundError, ConnectionRefusedError, socket.timeout):
                try:
                    monitor.close()
                except UnboundLocalError:
                    pass
                time.sleep(0.1)
        self.stop()
        raise SmokeFailure("timed out connecting to the QEMU monitor")

    def _read_monitor_prompt(self) -> None:
        assert self.monitor is not None
        deadline = time.monotonic() + 4
        while b"(qemu)" not in self.monitor_buffer and time.monotonic() < deadline:
            try:
                part = self.monitor.recv(4096)
            except socket.timeout:
                continue
            if not part:
                break
            self.monitor_buffer += part
        if b"(qemu)" not in self.monitor_buffer:
            raise SmokeFailure("QEMU monitor did not provide its prompt")
        self.monitor_buffer = self.monitor_buffer.split(b"(qemu)", 1)[1]

    def command(self, command: str) -> None:
        if self.monitor is None:
            raise SmokeFailure("QEMU monitor is closed")
        self.monitor.sendall(command.encode("ascii") + b"\n")
        self._read_monitor_prompt()

    def type_line(self, line: str) -> None:
        for char in line:
            if "a" <= char <= "z" or "0" <= char <= "9":
                key = char
            elif "A" <= char <= "Z":
                key = "shift-" + char.lower()
            else:
                key = {
                    " ": "spc",
                    ".": "dot",
                    "/": "slash",
                    "_": "shift-minus",
                    "-": "minus",
                    "&": "shift-7",
                    ":": "shift-semicolon",
                    ">": "shift-dot",
                }.get(char)
            if not key:
                raise SmokeFailure(f"smoke input has no keyboard mapping for {char!r}")
            self.command(f"sendkey {key}")
            time.sleep(0.025)
        self.command("sendkey ret")

    def serial(self) -> str:
        try:
            return self.serial_path.read_text(encoding="utf-8", errors="replace")
        except FileNotFoundError:
            return ""

    def wait_for(self, needle: str, timeout: float = 10, offset: int = 0) -> str:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            data = self.serial()
            if needle in data[offset:]:
                return data
            if self.process.poll() is not None:
                break
            time.sleep(0.05)
        tail = self.serial()[-5000:]
        raise SmokeFailure(f"timed out waiting for {needle!r}; serial tail:\n{tail}")

    def wait_for_shell(self, timeout: float = 10, offset: int = 0) -> None:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            data = self.serial()[offset:]
            if "/> " in data or "ring3> " in data:
                return
            if self.process.poll() is not None:
                break
            time.sleep(0.05)
        raise SmokeFailure("shell prompt did not appear; serial tail:\n" + self.serial()[-5000:])

    def run_command(self, line: str, expected: str | None = None, timeout: float = 12) -> str:
        start = len(self.serial())
        self.type_line(line)
        if expected is not None:
            self.wait_for(expected, timeout, start)
        self.wait_for_shell(timeout, start)
        return self.serial()[start:]

    def stop(self) -> None:
        if self.process.poll() is None:
            try:
                self.command("quit")
            except (OSError, SmokeFailure, AssertionError):
                self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=5)
        if self.monitor is not None:
            self.monitor.close()
            self.monitor = None
        self.stderr.close()


def new_test_image(tempdir: Path) -> Path:
    image = tempdir / "test.img"
    base = Path(os.environ.get("MERLINOS_BASE_IMAGE", ROOT / "merlinos.img"))
    if base.is_file():
        shutil.copyfile(base, image)
    else:
        image.write_bytes(bytes(SECTOR_SIZE * DISK_SECTORS))
    if image.stat().st_size != SECTOR_SIZE * DISK_SECTORS:
        raise SmokeFailure("base MerlinOS disk image is not 64 MiB")
    return image


def is_formatted(image: Path) -> bool:
    with image.open("rb") as disk:
        magic = struct.unpack("<I", disk.read(4))[0]
    return magic == FS_MAGIC


def format_test_image(image: Path, tempdir: Path) -> None:
    print("[smoke] formatting only the disposable test disk")
    format_dir = tempdir / "format"
    format_dir.mkdir()
    qemu = Qemu(image, format_dir)
    try:
        qemu.wait_for("Type help for commands.", timeout=12)
        qemu.wait_for_shell(timeout=12)
        output = qemu.run_command("format CONFIRM", "MerlinFS formatted.")
        if "format failed" in output:
            raise SmokeFailure("could not format the disposable test image")
    finally:
        qemu.stop()


def install_programs(image: Path) -> None:
    print("[smoke] installing test programs on the disposable disk")
    subprocess.run(
        ["make", f"DISK_IMAGE={image}", "install-test-programs"],
        cwd=ROOT,
        check=True,
    )


def require(text: str, pattern: str, message: str) -> None:
    if re.search(pattern, text, re.MULTILINE | re.DOTALL) is None:
        raise SmokeFailure(message + "\nserial excerpt:\n" + text[-5000:])


def process_id(text: str, prefix: str) -> int:
    match = re.search(re.escape(prefix) + r"(\d+)", text)
    if not match:
        raise SmokeFailure(f"could not read PID after {prefix!r}:\n{text[-2000:]}")
    return int(match.group(1))


def memory_values(text: str) -> tuple[int, int]:
    pages = re.findall(r"PMM: \d+ pages total, (\d+) free", text)
    heap = re.findall(r"heap free: (-?\d+) bytes", text)
    if not pages or not heap:
        raise SmokeFailure("could not parse PMM and kernel heap free counts:\n" + text[-3000:])
    return int(pages[-1]), int(heap[-1])


def check() -> None:
    with tempfile.TemporaryDirectory(prefix="merlin-smoke-") as temp_name:
        tempdir = Path(temp_name)
        image = new_test_image(tempdir)
        if not is_formatted(image):
            format_test_image(image, tempdir)
        install_programs(image)

        qemu = Qemu(image, tempdir)
        try:
            qemu.wait_for("Shell process running in ring 3.", timeout=15)
            qemu.wait_for_shell(timeout=15)
            print("[pass] boot reaches the ring-3 shell")

            output = qemu.run_command("counter 3 7", "counter 3/3", timeout=12)
            require(output, r"counter 1/3.*counter 2/3.*counter 3/3", "foreground counter did not complete")
            output = qemu.run_command("retcode", "7")
            require(output, r"\n7\r?\n", "retcode did not report the foreground program's status 7")
            print("[pass] foreground execution and return code")

            first = qemu.run_command("spin &", "started pid ")
            spin_a = process_id(first, "started pid ")
            concurrent_start = len(qemu.serial())
            second = qemu.run_command("spin &", "started pid ")
            spin_b = process_id(second, "started pid ")
            if spin_a == spin_b:
                raise SmokeFailure("two background processes received the same PID")
            qemu.wait_for(f"spin {spin_a} ", timeout=8, offset=concurrent_start)
            qemu.wait_for(f"spin {spin_b} ", timeout=8, offset=concurrent_start)
            progress = qemu.serial()[concurrent_start:]
            require(progress, rf"spin {spin_a} \d+", f"background PID {spin_a} did not make progress")
            require(progress, rf"spin {spin_b} \d+", f"background PID {spin_b} did not make progress")
            for pid in (spin_a, spin_b):
                output = qemu.run_command(f"kill {pid}", "process killed")
                if "process killed" not in output:
                    raise SmokeFailure(f"kill did not stop background PID {pid}")
                qemu.run_command(f"wait {pid}", "process exited with return code")

            counter_start = len(qemu.serial())
            counter_out = qemu.run_command("counter 30 0 &", "started pid ")
            counter_pid = process_id(counter_out, "started pid ")
            qemu.wait_for("counter 30/30", timeout=15, offset=counter_start)
            counter_progress = qemu.serial()[counter_start:]
            require(counter_progress, r"counter 1/30.*counter 30/30", "background counter did not complete")
            qemu.run_command(f"wait {counter_pid}", "process exited with return code 0")
            print("[pass] multiple ring-3 processes make progress; kill and wait reclaim them")

            for command, marker in (
                ("hello_c", "Hello from the MerlinOS C library!"),
                ("hello_auto", "Automatically linked Merlin C library"),
                ("hello_falcon", "Hello from a Falcon program on MerlinOS!"),
                ("hello_dl", "Hello from a dynamically loaded .dl library!"),
            ):
                output = qemu.run_command(command, marker, timeout=12)
                if "unknown command" in output:
                    raise SmokeFailure(f"{command} was not resolved from /bin")
            qemu.run_command("retcode", "0")
            exec_output = qemu.run_command("execprobe", "Hello from a MerlinOS .xf program!")
            if "unknown command" in exec_output:
                raise SmokeFailure("execprobe was not resolved from /bin")
            qemu.run_command("retcode", "0")
            print("[pass] hello_c, hello_auto with libc.dl, hello_falcon, and in-place exec")

            for command, vector, code in (("nullderef", 14, 142), ("badop", 6, 134)):
                start = len(qemu.serial())
                qemu.type_line(command)
                diagnostic = qemu.wait_for(f"USER FAULT vector={vector}", timeout=12, offset=start)
                fault_text = diagnostic[start:]
                pid_match = re.search(rf"USER FAULT vector={vector} .*?pid=(\d+)", fault_text)
                if not pid_match:
                    raise SmokeFailure(f"fault diagnostic for {command} did not include its PID")
                qemu.wait_for_shell(timeout=12, offset=start)
                result = qemu.run_command("retcode", str(code))
                require(result, rf"\n{code}\r?\n", f"{command} had the wrong fault exit code")
            print("[pass] null dereference and invalid opcode kill only the user process")

            running = qemu.run_command("spin &", "started pid ")
            spin_pid = process_id(running, "started pid ")
            for command, expected in (
                ("write smk.txt hello", "file saved"),
                ("cat smk.txt", "hello"),
                ("cp smk.txt copied.txt", None),
                ("mv copied.txt moved.txt", None),
                ("mkdir smoke-dir", None),
                ("rm moved.txt", None),
                ("rmdir smoke-dir", None),
                ("rm smk.txt", None),
            ):
                output = qemu.run_command(command, expected)
                if any(error in output for error in (" failed", "not found", "could not")):
                    raise SmokeFailure(f"filesystem command failed while a task was running: {command}\n{output[-1000:]}")
            qemu.run_command(f"kill {spin_pid}", "process killed")
            qemu.run_command(f"wait {spin_pid}", "process exited with return code")
            print("[pass] write/cat/cp/mv/mkdir/rm/rmdir while a background task runs")

            qemu.run_command("mem", "heap free:")
            before = memory_values(qemu.serial())
            stress = qemu.run_command("stress", "100 spawn/exit cycles passed", timeout=90)
            require(stress, r"process table full after \d+ children \(spawn result -\d+\)", "stress test did not exhaust the process table cleanly")
            qemu.run_command("mem", "heap free:")
            after = memory_values(qemu.serial())
            if before != after:
                raise SmokeFailure(f"spawn/exit leaked memory: before {before}, after {after}")
            print("[pass] process-table exhaustion recovers; 100 cycles return PMM and heap to baseline")

            restart_start = len(qemu.serial())
            qemu.type_line("exit")
            qemu.wait_for("Shell process running in ring 3.", timeout=15, offset=restart_start)
            qemu.wait_for_shell(timeout=15, offset=restart_start)
            print("[pass] init shell exit respawns PID 1 instead of halting the machine")
        finally:
            qemu.stop()


def main() -> int:
    try:
        check()
    except (OSError, subprocess.CalledProcessError, SmokeFailure) as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 1
    print("[pass] all MerlinOS smoke checks")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
