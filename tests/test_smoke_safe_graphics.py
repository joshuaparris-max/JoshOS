import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SMOKE = Path(__file__).resolve().parents[1] / "scripts/smoke-safe-graphics.sh"
QEMU = r'''#!/usr/bin/env python3
import os, pathlib, sys, time
args = sys.argv[1:]
logs = [args[i + 1][5:] for i, arg in enumerate(args) if arg == "-serial"]
with open("qemu-args", "a") as handle:
    handle.write(" ".join(args) + "\n")
log = pathlib.Path(logs[1])
scenario = os.environ["MOCK_SCENARIO"]
if scenario == "failure":
    log.write_text("JOSHOS_FAIL stage=wayland-output status=1\n")
elif scenario == "timeout":
    time.sleep(30)
else:
    log.write_text(
        "JOSHOS_GRAPHICS mode=software reason=safe-graphics\n"
        "JOSHOS_WAYLAND_TERMINAL_READY\n"
    )
time.sleep(30)
'''
SEVEN_ZIP = r'''#!/bin/sh
out=
for arg in "$@"; do
  case "$arg" in
    -o*) out="${arg#-o}" ;;
  esac
done
mkdir -p "$out/arch/boot/x86_64" "$out/boot"
printf kernel > "$out/arch/boot/x86_64/vmlinuz-linux"
printf initrd > "$out/arch/boot/x86_64/initramfs-linux.img"
: > "$out/boot/2026-12-20-08-30-00.uuid"
'''


class SafeGraphicsSmokeTests(unittest.TestCase):
    def run_scenario(self, scenario, timeout="5"):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            mock = root / "bin"
            mock.mkdir()
            for name, body in {
                "qemu-system-x86_64": QEMU,
                "7z": SEVEN_ZIP,
                "mkfs.ext4": "#!/bin/sh\nexit 0\n",
            }.items():
                path = mock / name
                path.write_text(body)
                path.chmod(0o755)
            image = bytearray(16 * 2048 + 72)
            image[16 * 2048 + 40 : 16 * 2048 + 51] = b"ARCH_202612"
            (root / "test.iso").write_bytes(image)
            env = dict(
                os.environ,
                PATH=f"{mock}:{os.environ['PATH']}",
                MOCK_SCENARIO=scenario,
                JOSH_BOOT_ACCEL="tcg",
                JOSH_SAFE_GRAPHICS_TIMEOUT=timeout,
            )
            completed = subprocess.run(
                ["bash", str(SMOKE), "test.iso"],
                cwd=root,
                env=env,
                capture_output=True,
                text=True,
                timeout=20,
            )
            args = (root / "qemu-args").read_text() if (root / "qemu-args").exists() else ""
            return completed, args

    def test_complete_safe_graphics_session(self):
        completed, args = self.run_scenario("success")
        self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
        self.assertIn("safe-graphics-boot: complete", completed.stdout)
        self.assertIn("josh.safegraphics=1", args)
        self.assertIn("archisosearchuuid=2026-12-20-08-30-00", args)
        self.assertIn("if=virtio", args)
        self.assertNotIn("nomodeset", args)
        self.assertNotIn("JOSHOS_GRAPHICS_WARNING", args)

    def test_guest_failure_never_passes(self):
        completed, _ = self.run_scenario("failure")
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("guest-failure", completed.stdout)

    def test_timeout_never_passes(self):
        completed, _ = self.run_scenario("timeout", timeout="1")
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("timeout", completed.stdout)


if __name__ == "__main__":
    unittest.main()
