#!/usr/bin/env python3
"""Real QEMU exception + framebuffer acceptance, with retained raw evidence."""
import argparse
import hashlib
import json
import re
from pathlib import Path
import socket
import subprocess
import tempfile
import time


def wait_for(path, marker, proc, timeout=25):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        lines = path.read_text(errors="replace").splitlines() if path.exists() else []
        if marker in lines:
            return lines
        if proc.poll() is not None:
            raise AssertionError(f"QEMU exited {proc.returncode}: {lines}")
        time.sleep(0.05)
    raise AssertionError(f"Timed out waiting for {marker}: {lines}")


def screenshot(sock_path, out):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(5)
        sock.connect(str(sock_path))
        with sock.makefile("rwb") as channel:
            hello = json.loads(channel.readline())
            assert "QMP" in hello, hello
            def execute(name, arguments=None):
                request = {"execute": name}
                if arguments is not None:
                    request["arguments"] = arguments
                channel.write(json.dumps(request).encode() + b"\n")
                channel.flush()
                while True:
                    response = json.loads(channel.readline())
                    if "event" in response:
                        continue
                    if "error" in response:
                        raise AssertionError(response)
                    return response["return"]
            execute("qmp_capabilities")
            execute("screendump", {"filename": str(out)})


def verify_ppm(path):
    # QEMU screendump is binary RGB PPM, not a serial self-report.
    data = path.read_bytes()
    match = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    if not match:
        raise AssertionError("Invalid PPM header")
    w, h = map(int, match.groups())
    rgb = data[match.end():]
    assert w >= 320 and h >= 200 and len(rgb) == w*h*3, (w,h,len(rgb))
    def pixel(x,y):
        i = (y*w+x)*3
        return rgb[i:i+3]
    bg, fg = bytes((72,16,28)), bytes((255,255,255))
    assert pixel(0,0) == bg and pixel(100,30) == bg, "panic background missing"
    # Match the actual first glyph J at (12,12) at scale 2:
    # 00111 / 00010 / 00010 / 00010 / 10010 / 10010 / 01100.
    # Verify nonblank title and diagnostic text independently of the marker.
    for row, bits in enumerate((7,2,2,2,18,18,12)):
        for col in range(5):
            expected = fg if bits & (1 << (4-col)) else bg
            assert pixel(12+2*col,12+2*row) == expected, "panic title glyph mismatch"
    assert sum(pixel(x,y) == fg for y in range(52,68) for x in range(12, min(w,320))) > 100
    return {"width":w,"height":h,"sha256":hashlib.sha256(data).hexdigest()}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("iso", type=Path)
    p.add_argument("kind", choices=["ud2","divide","page","gp","double_fault","early"])
    p.add_argument("--evidence", type=Path, default=Path("panic-evidence"))
    args = p.parse_args()
    evidence = args.evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    log = evidence / (args.kind + ".log")
    ppm = evidence / (args.kind + ".ppm")
    for path in (log, ppm):
        path.unlink(missing_ok=True)
    vector = {"ud2":6,"divide":0,"page":14,"gp":13,"double_fault":8,"early":6}[args.kind]
    with tempfile.TemporaryDirectory(prefix="josh-panic-") as tmp:
        sock = Path(tmp) / "qmp"
        with (evidence / (args.kind+".qemu.log")).open("wb") as err:
            proc = subprocess.Popen([
                "qemu-system-x86_64","-accel","tcg","-M","q35","-m","256M",
                "-cdrom",str(args.iso.resolve()),"-display","none","-vga","std",
                "-serial",f"file:{log}","-qmp",f"unix:{sock},server=on,wait=off",
                "-monitor","none","-no-reboot",
            ],stdout=err,stderr=err)
            try:
                lines = wait_for(log,"JOSHOS_PANIC_HALT",proc)
                assert "JOSHOS_GDT_TSS_OK" in lines and "JOSHOS_IDT_OK" in lines
                assert f"JOSHOS_FAULT_TEST_{args.kind.upper()}" in lines
                assert f"VECTOR=0x{vector:016X}" in lines
                assert "JOSHOS_REGISTER_DUMP" in lines
                assert "JOSHOS_PANIC_REENTERED" not in lines and "JOSHOS_BOOT_OK" not in lines
                assert lines.count("JOSHOS_PANIC_EXCEPTION") == 1
                returns = [int(s.split("=")[1],16) for s in lines if s.startswith("TRACE_RETURN=")]
                count = next(int(s.split("=")[1],16) for s in lines if s.startswith("TRACE_COUNT="))
                stop = next(s.split("=")[1] for s in lines if s.startswith("TRACE_STOP="))
                assert count == len(returns) <= 12
                assert stop in {"END","UNAVAILABLE","BAD_FRAME","BAD_RETURN","LIMIT"}
                if args.kind in ("early","double_fault"):
                    assert count == 0 and stop == "UNAVAILABLE", (count,stop)
                else:
                    assert count >= 2, (count,stop,lines)
                    assert all(x >= 0xffffffff80000000 for x in returns)
                if args.kind == "ud2":
                    assert "RAX=0x1122334455667788" in lines
                    assert "R15=0x8877665544332211" in lines
                    rsp = next(s.split("=")[1] for s in lines if s.startswith("RSP="))
                    r14 = next(s.split("=")[1] for s in lines if s.startswith("R14="))
                    assert rsp == r14, (rsp,r14)
                if args.kind == "page":
                    assert "CR2=0x00007FFFFFFFF000" in lines
                if args.kind == "double_fault":
                    assert "ERROR=0x0000000000000000" in lines
                if args.kind == "early":
                    assert "JOSHOS_PANIC_GRAPHICAL_SKIPPED" in lines
                    assert "JOSHOS_PANIC_GRAPHICAL_OK" not in lines
                    screen = None
                else:
                    assert "JOSHOS_PAGING_OWNED_OK" in lines
                    assert "JOSHOS_PANIC_SCREEN_READY" in lines
                    assert "JOSHOS_PANIC_GRAPHICAL_OK" in lines
                    screenshot(sock,ppm)
                    screen = verify_ppm(ppm)
                result = {"kind":args.kind,"vector":vector,"frames":returns,"stop":stop,
                          "screen":screen,"serial_sha256":hashlib.sha256(log.read_bytes()).hexdigest()}
                (evidence/(args.kind+".json")).write_text(json.dumps(result,indent=2)+"\n")
                print(f"PANIC ACCEPTANCE PASS {args.kind}: {count} frame(s), {stop}, screen={screen is not None}",flush=True)
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


if __name__ == "__main__":
    main()
