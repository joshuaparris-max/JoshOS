#!/usr/bin/env python3
import os
import subprocess
import sys
import time

BOOT_OK = "JOSHOS_BOOT_OK"
REQUEST = {
    "poweroff": "JOSHOS_POWEROFF_REQUEST",
    "reboot": "JOSHOS_REBOOT_REQUEST",
}


def read_log(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except FileNotFoundError:
        return ""


def wait_for(path, marker, process, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = read_log(path)
        if marker in content:
            return content
        if process.poll() is not None:
            content = read_log(path)
            if marker in content:
                return content
            raise RuntimeError(
                f"QEMU exited with {process.returncode} before {marker}\n{content}"
            )
        time.sleep(0.05)
    raise RuntimeError(f"timed out waiting for {marker}\n{read_log(path)}")


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in REQUEST:
        print(f"usage: {sys.argv[0]} <poweroff|reboot> <JoshOS.iso>", file=sys.stderr)
        return 2

    mode = sys.argv[1]
    iso = os.path.abspath(sys.argv[2])
    if not os.path.isfile(iso):
        print(f"ISO not found: {iso}", file=sys.stderr)
        return 2

    log_path = os.path.abspath(f"power-smoke-{mode}.log")
    try:
        os.unlink(log_path)
    except FileNotFoundError:
        pass

    command = [
        "qemu-system-x86_64",
        "-M", "q35",
        "-smp", "2",
        "-m", "256M",
        "-cdrom", iso,
        "-nic", "user,model=e1000",
        "-display", "none",
        "-serial", f"file:{log_path}",
        "-monitor", "none",
        "-no-reboot",
    ]

    process = subprocess.Popen(command)
    try:
        wait_for(log_path, BOOT_OK, process, 15.0)
        wait_for(log_path, REQUEST[mode], process, 5.0)

        try:
            returncode = process.wait(timeout=10.0)
        except subprocess.TimeoutExpired as exc:
            raise RuntimeError(
                f"QEMU did not exit after {REQUEST[mode]}\n{read_log(log_path)}"
            ) from exc

        content = read_log(log_path)
        if returncode != 0:
            raise RuntimeError(
                f"QEMU exited with {returncode} after {REQUEST[mode]}\n{content}"
            )
        if mode == "reboot" and not (
            "JOSHOS_REBOOT_ACPI" in content or
            "JOSHOS_REBOOT_FALLBACK" in content
        ):
            raise RuntimeError(
                "reboot request did not select an ACPI or fallback path\n"
                f"{content}"
            )

        print(content)
        print(f"Josh OS ACPI {mode} smoke test passed.")
        return 0
    except Exception as exc:
        print(str(exc), file=sys.stderr)
        print(read_log(log_path), file=sys.stderr)
        return 1
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    raise SystemExit(main())
