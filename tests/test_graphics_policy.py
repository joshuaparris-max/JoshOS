import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
POLICY = ROOT / "iso/wayland/usr/local/lib/josh-os/graphics-policy"
FALLBACK = ROOT / "iso/wayland/usr/local/lib/josh-os/graphics-fallback"


class GraphicsPolicyTests(unittest.TestCase):
    def run_policy(self, cmdline, vendor):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            cmdline_path = root / "cmdline"
            vendor_path = root / "vendor"
            cmdline_path.write_text(cmdline)
            vendor_path.write_text(vendor)
            completed = subprocess.run(
                ["bash", str(POLICY), str(cmdline_path), str(vendor_path)],
                capture_output=True,
                text=True,
                timeout=10,
            )
        self.assertEqual(completed.returncode, 0, completed.stderr)
        return completed.stdout.strip()

    def test_default_keeps_hardware_path(self):
        self.assertEqual(self.run_policy("quiet splash", "Dell Inc."), "hardware default 0")

    def test_explicit_safe_graphics_selects_software_without_nomodeset(self):
        self.assertEqual(
            self.run_policy("quiet josh.safegraphics=1", "Dell Inc."),
            "software safe-graphics 0",
        )

    def test_safe_graphics_token_must_match_exactly(self):
        self.assertEqual(self.run_policy("quiet josh.safegraphics=0", "LENOVO"), "hardware default 0")
        self.assertEqual(self.run_policy("quiet notjosh.safegraphics=1", "LENOVO"), "hardware default 0")
        self.assertEqual(self.run_policy("quiet xjosh.safegraphics=1x", "LENOVO"), "hardware default 0")

    def test_nomodeset_selects_software_and_is_reported(self):
        self.assertEqual(
            self.run_policy("quiet nomodeset josh.safegraphics=1", "LENOVO"),
            "software safe-graphics 1",
        )
        self.assertEqual(
            self.run_policy("quiet nomodeset", "LENOVO"), "software nomodeset 1"
        )

    def test_vm_vendor_selects_software_for_acceptance(self):
        self.assertEqual(self.run_policy("quiet", "QEMU"), "software vm 0")
        self.assertEqual(self.run_policy("quiet", "Bochs"), "software vm 0")

    def test_missing_inputs_default_to_hardware(self):
        with tempfile.TemporaryDirectory() as folder:
            completed = subprocess.run(
                ["bash", str(POLICY), f"{folder}/missing", f"{folder}/missing"],
                capture_output=True,
                text=True,
                timeout=10,
            )
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertEqual(completed.stdout.strip(), "hardware default 0")


class GraphicsFallbackTests(unittest.TestCase):
    def run_fallback(self, mode, attempts, launch_count=2):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            script = root / "harness.sh"
            script.write_text(
                f"""#!/bin/bash
set -eu
. {FALLBACK}
logger() {{ printf '%s\\n' "$*" >>"{root}/logger"; }}
joshos_export_graphics_mode "{mode}"
launch() {{
  printf 'renderer=%s safe=%s\\n' "${{WLR_RENDERER:-none}}" "${{JOSH_SAFE_GRAPHICS:-0}}" >>"{root}/launches"
  [[ "$(wc -l <"{root}/launches")" -ge {launch_count} ]]
}}
JOSHOS_GRAPHICS_RETRY_DELAY=0 joshos_run_compositor "{mode}" {attempts} launch
"""
            )
            completed = subprocess.run(
                ["bash", str(script)], capture_output=True, text=True, timeout=10
            )
            launches = (root / "launches").read_text().splitlines()
            log = (root / "logger").read_text() if (root / "logger").exists() else ""
        return completed, launches, log

    def test_compositor_failure_retries_with_software_renderer(self):
        completed, launches, log = self.run_fallback("hardware", 3, 2)
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertEqual(
            launches,
            ["renderer=none safe=0", "renderer=pixman safe=1"],
        )
        self.assertEqual(log.count("JOSHOS_GRAPHICS_LAUNCH"), 2)
        self.assertIn("JOSHOS_GRAPHICS_LAUNCH mode=hardware attempt=1", log)
        self.assertIn(
            "JOSHOS_GRAPHICS_FALLBACK mode=software reason=compositor-exit attempt=2", log
        )
        self.assertIn("JOSHOS_GRAPHICS_LAUNCH mode=software attempt=2", log)
        self.assertNotIn("FALLBACK", launches[0])

    def test_explicit_safe_mode_never_uses_hardware_first(self):
        completed, launches, log = self.run_fallback("software", 3, 1)
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertEqual(launches, ["renderer=pixman safe=1"])
        self.assertNotIn("FALLBACK", log)
        self.assertIn("JOSHOS_GRAPHICS_LAUNCH mode=software attempt=1", log)

    def test_failed_retries_are_bounded(self):
        completed, launches, log = self.run_fallback("software", 2, 99)
        self.assertEqual(completed.returncode, 1)
        self.assertEqual(launches, ["renderer=pixman safe=1", "renderer=pixman safe=1"])
        self.assertEqual(log.count("exited unsuccessfully"), 2)


if __name__ == "__main__":
    unittest.main()
