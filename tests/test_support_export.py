import ast
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import stat
import tarfile
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    "support_export",
    Path(__file__).resolve().parents[1]
    / "iso/wayland/usr/local/lib/josh-os/support_export.py",
)
SUPPORT = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SUPPORT)

BUILD_SHA = "0123456789abcdef0123456789abcdef01234567"
SERIAL_DMI = "DMI-SERIAL-SENTINEL-9f3"
SERIAL_USB = "USB-SERIAL-SENTINEL-9f3"
SERIAL_INPUT = "INPUT-UNIQ-SENTINEL-9f3"
UUID = "123e4567-e89b-12d3-a456-426614174000"
MAC = "aa:bb:cc:dd:ee:ff"
EMAIL = "owner@example.test"
PASSWORD = "SENTINEL_PASSWORD_9f3"
EDID = "EDID-SENTINEL-9f3"
PERSONAL_FILE = "PERSONAL-FILE-SENTINEL-9f3"
URL = "https://example.test/private?q=notes"


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


class SupportExportTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name) / "root"
        self.output = Path(self.directory.name) / "support.tar.gz"
        root = self.root
        write(
            root / "etc/josh-os-release",
            (
                'NAME="Josh OS"\nSTAGE="0-wayland-live"\n'
                f'BUILD="{BUILD_SHA}"\nPARRISSCAN="parrisscan-sha"\n'
                'SOURCE_DATE_EPOCH="1700000000"\n'
                f'EXTRA_PRIVATE="{PASSWORD}"\n'
            ),
        )
        write(
            root / "proc/meminfo",
            "MemTotal:        8000000 kB\nMemAvailable:    4000000 kB\n"
            "SwapTotal:       1000000 kB\nSwapFree:         900000 kB\n",
        )
        write(
            root / "proc/cpuinfo",
            "processor\t: 0\nvendor_id\t: GenuineIntel\n"
            "model name\t: Intel(R) Core(TM)2 Duo CPU T7300\n\n"
            "processor\t: 1\nvendor_id\t: GenuineIntel\n"
            "model name\t: Intel(R) Core(TM)2 Duo CPU T7300\n",
        )
        write(
            root / "proc/cmdline",
            f"quiet root=UUID={UUID} josh.safegraphics=1",
        )
        write(
            root / "proc/version",
            f"Linux version 6.8.0 (builder {EMAIL}) #1\n",
        )
        write(
            root / "proc/pressure/memory",
            "some avg10=0.10 avg60=0.20 avg300=0.30 total=1234\n"
            "full avg10=0.05 avg60=0.06 avg300=0.07 total=456\n",
        )
        write(
            root / "proc/swaps",
            "Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"
            "/dev/zram0                              partition\t1000000\t100000\t100\n",
        )
        dmi = root / "sys/class/dmi/id"
        write(dmi / "sys_vendor", "LENOVO\n")
        write(dmi / "product_name", "ThinkPad T61\n")
        write(dmi / "bios_vendor", "Lenovo\n")
        write(dmi / "product_serial", SERIAL_DMI)
        write(dmi / "board_serial", SERIAL_DMI)
        write(dmi / "product_uuid", UUID)
        write(dmi / "chassis_serial", SERIAL_DMI)

        pci = root / "sys/bus/pci/devices/0000:00:02.0"
        write(pci / "vendor", "0x8086\n")
        write(pci / "device", "0x2a42\n")
        write(pci / "class", "0x030000\n")
        write(pci / "subsystem_vendor", "0x17aa\n")
        write(pci / "subsystem_device", "0x20b6\n")
        write(pci / "uevent", "DRIVER=i915\nPCI_ID=8086:2A42\n")
        write(pci / "serial", SERIAL_DMI)

        usb = root / "sys/bus/usb/devices"
        write(usb / "usb1/idVendor", "1d6b\n")
        write(usb / "usb1/idProduct", "0002\n")
        write(usb / "usb1/bDeviceClass", "09\n")
        write(usb / "usb1/busnum", "1\n")
        write(usb / "usb1/devnum", "1\n")
        write(usb / "usb1/product", "Root Hub\n")
        write(usb / "usb1/serial", SERIAL_USB)
        write(usb / "1-1/idVendor", "046d\n")
        write(usb / "1-1/idProduct", "c52b\n")
        write(usb / "1-1/bDeviceClass", "00\n")
        write(usb / "1-1/busnum", "1\n")
        write(usb / "1-1/devnum", "2\n")
        write(usb / "1-1/product", f"Widget {MAC}\n")
        write(usb / "1-1/manufacturer", "Example Corp\n")
        write(usb / "1-1/uevent", "DRIVER=usbhid\n")
        write(usb / "1-1/serial", SERIAL_USB)

        drm = root / "sys/class/drm"
        write(drm / "card0/device/uevent", "DRIVER=i915\n")
        write(drm / "card0-VGA-1/status", "connected\n")
        write(drm / "card0-VGA-1/enabled", "enabled\n")
        write(drm / "card0-VGA-1/dpms", "On\n")
        write(drm / "card0-VGA-1/modes", "1024x768\n")
        write(drm / "card0-VGA-1/edid", EDID)
        write(root / "sys/module/i915/parameters/modeset", "Y\n")

        input_device = root / "sys/class/input/input5"
        write(input_device / "name", "Test Keyboard\n")
        write(input_device / "id/bustype", "0011\n")
        write(input_device / "id/vendor", "0001\n")
        write(input_device / "id/product", "0001\n")
        write(input_device / "id/version", "ab41\n")
        write(input_device / "device/uniq", SERIAL_INPUT)

        write(root / "home/josh/private-notes.txt", PERSONAL_FILE)
        self.journal = {
            "kernel": "\n".join(
                [
                    "[    1.0] i915 0000:00:02.0: [drm] GPU HANG: ecode 9:0:0x85dffffb",
                    f"[    1.1] usb 1-1: SerialNumber: {SERIAL_USB}",
                    "[    1.2] input: Test Keyboard as /devices/platform/i8042/serio0/input/input5",
                    f"[    1.3] snd_hda_intel 0000:00:1b.0: codec address {MAC}",
                    f"[    1.4] noisy password={PASSWORD}",
                ]
            ),
            "session": "\n".join(
                [
                    "JOSHOS_GRAPHICS mode=software reason=safe-graphics",
                    "JOSHOS_GRAPHICS_LAUNCH mode=software attempt=1",
                    f"labwc: error opening /home/josh/{PERSONAL_FILE}",
                    f"JOSHOS_GRAPHICS_WARNING token={PASSWORD}",
                ]
            ),
            "firefox": "\n".join(
                [
                    "firefox[123]: GPU renderer error",
                    f"firefox[123]: error loading {URL}",
                    f"firefox[124]: error contact {EMAIL}",
                    f"firefox[123]: error credential {PASSWORD}",
                ]
            ),
        }
        self.report = SUPPORT.build_report(self.root, self.journal)
        SUPPORT.create_archive(self.output, self.report, self.journal)
        self.files = {}
        with tarfile.open(self.output, "r:gz") as archive:
            for member in archive.getmembers():
                extracted = archive.extractfile(member)
                self.assertIsNotNone(extracted)
                self.files[member.name] = extracted.read().decode("utf-8")

    def test_archive_contains_only_expected_files(self):
        self.assertEqual(
            set(self.files), {"README.txt", "summary.txt", "report.json", "journal.txt"}
        )
        self.assertEqual(stat.S_IMODE(self.output.stat().st_mode), 0o600)
        self.assertIn("no network access", self.files["README.txt"].lower())
        self.assertIn("review", self.files["README.txt"].lower())

    def test_only_allowlisted_build_fields_are_exported(self):
        report = json.loads(self.files["report.json"])
        self.assertEqual(report["build"]["BUILD"], BUILD_SHA)
        self.assertNotIn("EXTRA_PRIVATE", report["build"])
        self.assertEqual(set(report["build"]), set(SUPPORT.BUILD_KEYS))

    def test_serials_credentials_and_personal_files_never_reach_archive(self):
        sentinels = {
            "dmi serial": SERIAL_DMI,
            "usb serial": SERIAL_USB,
            "input uniq": SERIAL_INPUT,
            "password": PASSWORD,
            "edid": EDID,
            "personal file": PERSONAL_FILE,
            "email": EMAIL,
            "url": URL,
        }
        for name, contents in self.files.items():
            for label, sentinel in sentinels.items():
                self.assertNotIn(sentinel, contents, f"{label} leaked into {name}")
        combined = "\n".join(self.files.values())
        self.assertNotIn(UUID, combined)
        self.assertNotIn(MAC, combined)
        self.assertNotIn("/home/josh", combined)

    def test_expected_redacted_diagnostics_remain(self):
        journal = self.files["journal.txt"]
        self.assertIn("GPU HANG", journal)
        self.assertIn("JOSHOS_GRAPHICS mode=software reason=safe-graphics", journal)
        self.assertIn("GPU renderer error", journal)
        self.assertIn("[mac]", journal)
        self.assertIn("[url]", journal)
        self.assertIn("[email]", journal)
        self.assertIn("snd_hda_intel", journal)
        report = json.loads(self.files["report.json"])
        self.assertIn("josh.safegraphics=1", report["kernel_cmdline"])
        self.assertNotIn(UUID, report["kernel_cmdline"])
        self.assertEqual(report["dmi"]["product_name"], "ThinkPad T61")
        usb_widget = next(item for item in report["usb"] if item["path"] == "1-1")
        self.assertNotIn("serial", usb_widget)
        self.assertIn("[mac]", usb_widget["product"])
        self.assertIn("i915", [card["driver"] for card in report["display"]["cards"]])
        self.assertEqual(report["display"]["module_modeset"], {"i915": "Y"})

    def test_optional_stability_section_uses_shared_collector(self):
        report = json.loads(self.files["report.json"])
        stability = report["stability"]
        self.assertEqual(stability["collector"], "josh-os-stability-checks")
        self.assertEqual(stability["provenance"]["licence"], "MIT")
        self.assertEqual(stability["provenance"]["project"], "FedoraCrashDoctor")
        self.assertTrue(stability["host"]["graphics_flags"]["josh_safegraphics"])
        self.assertEqual(stability["checks"]["graphics"]["drm_drivers"], ["i915"])
        self.assertEqual(stability["checks"]["memory"]["swap_entries"], 1)
        self.assertTrue(stability["checks"]["memory"]["zram_swap"])
        self.assertEqual(stability["checks"]["memory"]["status"], "observed")
        self.assertIn("[email]", stability["host"]["kernel"])
        self.assertTrue(
            any(finding["category"] == "memory" for finding in stability["findings"])
        )
        self.assertEqual(stability["checks"]["storage"]["status"], "unavailable")

    def test_journal_filters_drop_sensitive_and_unrelated_lines(self):
        journal = self.files["journal.txt"]
        self.assertNotIn("SerialNumber", journal)
        self.assertNotIn("password", journal.lower())
        self.assertNotIn("credential", journal.lower())
        self.assertNotIn("private", journal.lower())
        self.assertNotIn("labwc: error opening", journal)

    def test_redaction_handles_common_identifiers(self):
        value = SUPPORT.redact_text(
            f"{URL} {EMAIL} {MAC} {UUID} /home/josh/private-notes.txt "
            f"password={PASSWORD} serial={SERIAL_DMI} 10.20.30.40",
            hostname="private-host",
        )
        for sentinel in (
            URL,
            EMAIL,
            MAC,
            UUID,
            PASSWORD,
            SERIAL_DMI,
            "10.20.30.40",
            "private-host",
        ):
            self.assertNotIn(sentinel, value)
        self.assertIn("[url]", value)
        self.assertIn("[local-path]", value)

    def test_support_export_has_no_network_imports(self):
        source = Path(SUPPORT.__file__).read_text()
        tree = ast.parse(source)
        modules = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                modules.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom) and node.module:
                modules.add(node.module.split(".")[0])
        self.assertTrue(
            modules.isdisjoint(
                {
                    "socket",
                    "urllib",
                    "http",
                    "requests",
                    "ftplib",
                    "smtplib",
                    "telnetlib",
                    "ssl",
                }
            )
        )

    def test_non_root_journal_read_is_empty(self):
        self.assertEqual(
            SUPPORT.read_system_journal(self.root),
            {"kernel": "", "session": "", "firefox": ""},
        )

    def test_cli_supports_no_journal(self):
        output = Path(self.directory.name) / "cli.tar.gz"
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            status = SUPPORT.main(
                [
                    "--root",
                    str(self.root),
                    "--output",
                    str(output),
                    "--no-journal",
                ]
            )
        self.assertEqual(status, 0)
        self.assertTrue(output.is_file())
        self.assertIn("Local only", stdout.getvalue())
        with tarfile.open(output, "r:gz") as archive:
            journal = archive.extractfile("journal.txt").read().decode("utf-8")
            report = json.loads(
                archive.extractfile("report.json").read().decode("utf-8")
            )
        self.assertIn("(unavailable)", journal)
        self.assertIn("stability", report)

    def test_cli_can_omit_stability_section(self):
        output = Path(self.directory.name) / "no-stability.tar.gz"
        with contextlib.redirect_stdout(io.StringIO()):
            status = SUPPORT.main(
                [
                    "--root",
                    str(self.root),
                    "--output",
                    str(output),
                    "--no-journal",
                    "--no-stability",
                ]
            )
        self.assertEqual(status, 0)
        with tarfile.open(output, "r:gz") as archive:
            report = json.loads(
                archive.extractfile("report.json").read().decode("utf-8")
            )
        self.assertNotIn("stability", report)


if __name__ == "__main__":
    unittest.main()
