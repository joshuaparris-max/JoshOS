import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

SPEC = importlib.util.spec_from_file_location(
    "stability_checks",
    Path(__file__).resolve().parents[1]
    / "iso/wayland/usr/local/lib/josh-os/stability_checks.py",
)
CHECKS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CHECKS)

SERIAL = "USB-SERIAL-SENTINEL-9f3"
MAC = "aa:bb:cc:dd:ee:ff"
EMAIL = "owner-sentinel@example.test"
URL = "https://example.test/private?q=SENTINEL"
UUID = "123e4567-e89b-12d3-a456-426614174000"
PERSONAL_PATH = "/home/sentinel-owner/private.txt"

JOURNAL = "\n".join(
    [
        "i915 0000:00:02.0: [drm] *ERROR* Atomic update failure on pipe B",
        "i915 failed with contact " + EMAIL,
        "i915 error on device with MAC " + MAC,
        "EXT4-fs error (device sda1): ext4_lookup: deleted inode referenced",
        "usb 1-1: device descriptor read/64, error -71",
        "pcieport 0000:00:1c.0: AER: Multiple Correctable error message received",
        "Out of memory: Killed process 123 (python3)",
        "usb 1-1: SerialNumber: " + SERIAL,
        "i915 error with " + URL + " and " + UUID,
        "EXT4-fs error reading " + PERSONAL_PATH,
        "i915 error token=SENTINEL_TOKEN_VALUE",
    ]
)


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


class FakeRunner:
    def __init__(self, journal=JOURNAL, status="ok"):
        self.journal = journal
        self.status = status
        self.calls = []

    def __call__(self, argv, timeout=15):
        self.calls.append(list(argv))
        if argv[0] == "journalctl":
            return {"status": self.status, "returncode": 0, "output": self.journal}
        if argv[0] == "systemctl":
            state = {
                "is-active": "active\n",
                "is-enabled": "enabled\n",
            }.get(argv[1], "unknown\n")
            return {"status": "ok", "returncode": 0, "output": state}
        raise AssertionError(f"unexpected command: {argv}")


class StabilityChecksTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        root = Path(self.directory.name) / "root"
        self.root = root
        write(root / "proc/version", "Linux version 6.8.0 (builder@example.test) #1\n")
        write(
            root / "proc/cmdline",
            f"quiet root=UUID={UUID} josh.safegraphics=1",
        )
        write(
            root / "proc/meminfo",
            "MemTotal:        8000000 kB\nMemAvailable:    3000000 kB\n"
            "SwapTotal:       1000000 kB\nSwapFree:         900000 kB\n",
        )
        write(
            root / "proc/pressure/memory",
            "some avg10=0.10 avg60=0.20 avg300=0.30 total=1234\n"
            "full avg10=0.05 avg60=0.06 avg300=0.07 total=456\n",
        )
        write(
            root / "proc/pressure/io",
            "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\n",
        )
        write(
            root / "proc/swaps",
            "Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"
            "/dev/zram0                              partition\t1000000\t100000\t100\n",
        )
        write(
            root / "sys/class/drm/card0/device/uevent",
            "DRIVER=i915\nPCI_ID=8086:2A42\n",
        )
        write(root / "sys/class/drm/card0-VGA-1/status", "connected\n")
        (root / "var/log/journal").mkdir(parents=True, exist_ok=True)
        self.runner = FakeRunner()

    def collect(self, **kwargs):
        kwargs.setdefault("runner", self.runner)
        return CHECKS.collect(self.root, **kwargs)

    def test_reports_bounded_findings_and_is_json_serialisable(self):
        result = self.collect()
        json.dumps(result)
        self.assertEqual(result["schemaVersion"], 1)
        self.assertEqual(result["collector"], "josh-os-stability-checks")
        self.assertEqual(result["provenance"]["licence"], "MIT")
        self.assertEqual(result["provenance"]["commit"], "d6a3f64011c4ee3733fd16efc06dd4b54c0e889d")
        self.assertEqual(result["host"]["graphics_flags"]["josh_safegraphics"], True)
        categories = {finding["category"] for finding in result["findings"]}
        self.assertTrue({"graphics", "storage", "usb", "pcie", "oom", "memory"}.issubset(categories))
        self.assertEqual(result["checks"]["graphics"]["drm_drivers"], ["i915"])
        self.assertEqual(result["checks"]["graphics"]["connected_connectors"], 1)
        self.assertEqual(result["checks"]["memory"]["zram_swap"], True)
        self.assertEqual(result["checks"]["memory"]["status"], "observed")
        self.assertEqual(result["checks"]["capture"]["journal_persistent"], True)

    def test_drops_sensitive_lines_and_redacts_identifiers(self):
        result = self.collect()
        serialised = json.dumps(result)
        for sentinel in (SERIAL, URL, UUID, PERSONAL_PATH, "SENTINEL_TOKEN_VALUE"):
            self.assertNotIn(sentinel, serialised)
        self.assertNotIn(MAC, serialised)
        self.assertNotIn(EMAIL, serialised)
        self.assertIn("[mac]", serialised)
        self.assertIn("[email]", serialised)
        self.assertIn("[url]", serialised)

    def test_uses_injected_redactor(self):
        result = self.collect(redact=lambda text: text.replace("i915", "graphics"))
        self.assertNotIn("i915", json.dumps(result["findings"]))
        self.assertIn("graphics", json.dumps(result["findings"]))

    def test_runs_only_allowlisted_commands(self):
        self.collect()
        self.assertTrue(self.runner.calls)
        self.assertEqual({call[0] for call in self.runner.calls}, {"journalctl", "systemctl"})
        journal = next(call for call in self.runner.calls if call[0] == "journalctl")
        self.assertIn("-o", journal)
        self.assertIn("cat", journal)
        self.assertIn("-n", journal)
        self.assertIn("2000", journal)
        for call in self.runner.calls:
            joined = " ".join(call).lower()
            for forbidden in ("rpm", "dnf", "kscreen", "kwin", "dnf", "pacman"):
                self.assertNotIn(forbidden, joined)

    def test_unavailable_commands_degrade_without_findings(self):
        result = self.collect(runner=FakeRunner(status="not_available"))
        self.assertEqual(result["checks"]["graphics"]["status"], "unavailable")
        self.assertEqual(result["checks"]["storage"]["status"], "unavailable")
        self.assertFalse(any(f["category"] in {"graphics", "storage", "usb", "pcie", "oom"} for f in result["findings"]))

    def test_synthetic_root_never_runs_host_commands(self):
        with mock.patch.object(CHECKS.subprocess, "run", side_effect=AssertionError("host command")):
            result = CHECKS.collect(self.root)
        self.assertEqual(result["checks"]["storage"]["status"], "unavailable")

    def test_missing_files_are_reported_not_guessed(self):
        empty = Path(self.directory.name) / "empty"
        empty.mkdir()
        result = CHECKS.collect(empty, runner=FakeRunner(status="not_available"))
        self.assertEqual(result["checks"]["memory"]["status"], "unavailable")
        self.assertIsNone(result["host"]["kernel"])
        self.assertEqual(result["checks"]["graphics"]["drm_present"], False)

    def test_large_journal_is_counted_but_evidence_is_bounded(self):
        many = "\n".join(f"i915 error line {index}" for index in range(40))
        result = self.collect(runner=FakeRunner(journal=many))
        graphics = next(f for f in result["findings"] if f["category"] == "graphics")
        self.assertEqual(result["checks"]["graphics"]["error_lines"], 40)
        self.assertEqual(len(graphics["evidence"]), CHECKS.MAX_EVIDENCE_LINES)

    def test_source_declares_licence_and_no_network_or_employer_history(self):
        source = (
            Path(__file__).resolve().parents[1]
            / "iso/wayland/usr/local/lib/josh-os/stability_checks.py"
        ).read_text()
        self.assertIn("MIT licence", source)
        self.assertIn("d6a3f64011c4ee3733fd16efc06dd4b54c0e889d", source)
        for forbidden in ("urllib", "requests", "socket", "AVANCE-WS7", "HISTORY.md", "dadlan"):
            self.assertNotIn(forbidden, source)


if __name__ == "__main__":
    unittest.main()
