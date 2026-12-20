#!/usr/bin/env python3
import os
import subprocess
import sys
import time

SERIAL_LOG = "persistence-boot.log"
FIRST_MARKERS = (
    "JOSHOS_AHCI_OK",
    "JOSHOS_PERSIST_MOUNT_OK",
    "JOSHOS_PERSIST_FORMAT_OK",
    "JOSHOS_PERSIST_FILE_CREATE_OK",
    "JOSHOS_PERSIST_FILE_WRITE_OK",
    "JOSHOS_PERSIST_FILE_FLUSH_OK",
    "JOSHOS_PERSIST_PRE_REBOOT_READ_OK",
    "JOSHOS_PERSIST_REBOOT",
)
SECOND_MARKERS = (
    "JOSHOS_AHCI_OK",
    "JOSHOS_PERSIST_MOUNT_OK",
    "JOSHOS_PERSIST_FILE_READBACK_OK",
    "JOSHOS_PERSIST_CORRUPTION_DETECTED",
    "JOSHOS_PERSIST_TEST_OK",
    "JOSHOS_BOOT_OK",
)


def read_log(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except FileNotFoundError:
        return ""


def qemu_command(iso, disk, serial_log):
    return [
        "qemu-system-x86_64",
        "-M", "q35",
        "-smp", "2",
        "-m", "256M",
        "-cdrom", iso,
        "-boot", "order=d",
        "-nic", "user,model=e1000",
        "-device", "ich9-ahci,id=storage_ahci",
        "-drive", f"file={disk},if=none,id=storage_disk,format=raw",
        "-device", "ide-hd,drive=storage_disk,bus=storage_ahci.0",
        "-display", "none",
        "-monitor", "none",
        "-serial", f"file:{serial_log}",
    ]


def wait_for(marker, process, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = read_log(SERIAL_LOG)
        if marker in content:
            return content
        if process.poll() is not None:
            raise RuntimeError(
                f"QEMU exited with {process.returncode} before {marker}\n{content}"
            )
        time.sleep(0.05)
    raise RuntimeError(f"timed out waiting for {marker}\n{read_log(SERIAL_LOG)}")


def stop(process):
    if process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def run_two_boot_proof(iso, disk):
    process = subprocess.Popen(qemu_command(iso, disk, SERIAL_LOG))
    try:
        wait_for("JOSHOS_PERSIST_REBOOT", process, 25.0)
        wait_for("JOSHOS_PERSIST_TEST_OK", process, 25.0)
        content = wait_for("JOSHOS_BOOT_OK", process, 25.0)
    finally:
        stop(process)

    if content.count("JOSHOS_KERNEL_ENTERED") != 2:
        raise RuntimeError(f"expected exactly two kernel boots\n{content}")
    if content.count("JOSHOS_PERSIST_FORMAT_OK") != 1:
        raise RuntimeError(f"expected exactly one filesystem format\n{content}")
    if content.count("JOSHOS_PERSIST_FILE_CREATE_OK") != 1:
        raise RuntimeError(f"expected exactly one file creation\n{content}")
    if content.count("JOSHOS_PERSIST_FILE_WRITE_OK") != 1:
        raise RuntimeError(f"expected exactly one file write\n{content}")
    if content.count("JOSHOS_PERSIST_FILE_FLUSH_OK") != 1:
        raise RuntimeError(f"expected exactly one file flush\n{content}")
    if content.count("JOSHOS_PERSIST_PRE_REBOOT_READ_OK") != 1:
        raise RuntimeError(f"expected exactly one pre-reboot readback\n{content}")
    if content.count("JOSHOS_PERSIST_REBOOT") != 1:
        raise RuntimeError(f"expected exactly one reboot marker\n{content}")
    if content.count("JOSHOS_PERSIST_FILE_READBACK_OK") != 1:
        raise RuntimeError(f"expected exactly one readback\n{content}")
    if content.count("JOSHOS_PERSIST_CORRUPTION_DETECTED") != 1:
        raise RuntimeError(f"expected exactly one corruption detection\n{content}")

    reboot_at = content.find("JOSHOS_PERSIST_REBOOT")
    readback_at = content.find("JOSHOS_PERSIST_FILE_READBACK_OK")
    if reboot_at < 0 or readback_at <= reboot_at:
        raise RuntimeError("readback did not occur after the reboot marker")
    for marker in FIRST_MARKERS:
        if marker not in content:
            raise RuntimeError(f"missing first-boot marker {marker}\n{content}")
    for marker in SECOND_MARKERS:
        if marker not in content:
            raise RuntimeError(f"missing second-boot marker {marker}\n{content}")
    return content


def main():
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <JoshOS.iso> <disposable-disk.img>", file=sys.stderr)
        return 2

    iso = os.path.abspath(sys.argv[1])
    disk = os.path.abspath(sys.argv[2])
    for path in (iso, disk):
        if not os.path.isfile(path):
            print(f"missing file: {path}", file=sys.stderr)
            return 2

    try:
        os.unlink(SERIAL_LOG)
    except FileNotFoundError:
        pass

    try:
        content = run_two_boot_proof(iso, disk)
    except Exception as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        print("--- serial ---", file=sys.stderr)
        print(read_log(SERIAL_LOG), file=sys.stderr)
        return 1

    print("--- two-boot serial ---")
    print(content)
    print("Josh OS two-boot persistent storage smoke test passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
