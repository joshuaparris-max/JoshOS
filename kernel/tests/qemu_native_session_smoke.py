#!/usr/bin/env python3
"""Drive the real native userspace shell over QEMU PS/2, not seeded events."""
import os
import socket
import subprocess
import sys
import time
from qemu_keyboard_smoke import connect_monitor, read_log

def wait_new(log, marker, offset, process, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = read_log(log)
        pos = content.find(marker, offset)
        if pos >= 0:
            return pos + len(marker)
        if process.poll() is not None:
            break
        time.sleep(0.03)
    raise RuntimeError(f"missing {marker!r} after {offset}\n{read_log(log)}")

def type_command(monitor, command):
    for char in command + "\n":
        key = {" ": "spc", "\n": "ret"}.get(char, char)
        monitor.sendall(f"sendkey {key} 30\n".encode("ascii"))
        time.sleep(0.075)

def main():
    if len(sys.argv) != 2:
        return 2
    iso = os.path.abspath(sys.argv[1])
    log = os.path.abspath("native-session-smoke.log")
    sock = os.path.abspath("native-session-smoke.monitor")
    for path in (log, sock):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    command = ["qemu-system-x86_64", "-M", "q35", "-smp", "2", "-m", "256M",
               "-cdrom", iso, "-nic", "user,model=e1000", "-display", "none",
               "-serial", f"file:{log}", "-monitor", f"unix:{sock},server=on,wait=off",
               "-no-reboot"]
    process = subprocess.Popen(command)
    monitor = None
    try:
        offset = wait_new(log, "JOSHOS_NATIVE_INPUT_TIMEOUT_OK", 0, process, 20)
        offset = wait_new(log, "josh> ", offset, process)
        monitor = connect_monitor(sock, process, 3)
        try:
            monitor.recv(4096)
        except socket.timeout:
            pass
        for command, marker in [
            ("write note hello world", "saved\n"),
            ("read note", "file: hello world\n"),
            ("run hello", "exit 0\n"),
            ("run fail", "exit 7\n"),
            ("probe", "JOSHOS_NATIVE_AUTHORITY_NEGATIVE_OK\n"),
            ("restart", "JoshOS init restarting shell\n"),
            ("read note", "file: hello world\n"),
        ]:
            type_command(monitor, command)
            offset = wait_new(log, marker, offset, process)
            offset = wait_new(log, "josh> ", offset, process)
        type_command(monitor, "exit")
        wait_new(log, "JOSHOS_NATIVE_SESSION_EXIT_OK", offset, process)
        content = read_log(log)
        for marker in ("Hello from a separate native process", "Native child returning failure",
                       "JoshOS native init complete"):
            if marker not in content:
                raise RuntimeError(f"missing independent process proof: {marker}")
        if "JOSHOS_PANIC_EXCEPTION" in content or "JOSHOS_ERROR_NATIVE_SESSION" in content:
            raise RuntimeError("kernel/session fault")
        print(content)
        print("Native session interactive QEMU acceptance passed.")
        return 0
    except Exception as exc:
        print(exc, file=sys.stderr)
        print(read_log(log), file=sys.stderr)
        return 1
    finally:
        if monitor is not None:
            try:
                monitor.sendall(b"quit\n")
            except OSError:
                pass
            monitor.close()
        try:
            process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        try:
            os.unlink(sock)
        except FileNotFoundError:
            pass

if __name__ == "__main__":
    raise SystemExit(main())
