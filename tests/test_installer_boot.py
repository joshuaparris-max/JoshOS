"""Prove a guarded UEFI bootloader install boots the native kernel from disk."""
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXECUTOR_PATH = ROOT / "scripts/installer-executor.py"
PLANNER_PATH = ROOT / "iso/overlay/usr/local/lib/josh-os/installer-planner.py"
FIXTURES = ROOT / "tests/fixtures/installer"

OVMF_CODE = Path("/usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = Path("/usr/share/OVMF/OVMF_VARS_4M.fd")

BOOT_EFI = os.environ.get("JOSH_BOOT_ARTIFACT_EFI")
BOOT_CONFIG = os.environ.get("JOSH_BOOT_ARTIFACT_CONFIG")
BOOT_KERNEL = os.environ.get("JOSH_BOOT_ARTIFACT_KERNEL")
BOOT_EVIDENCE_DIR = os.environ.get("JOSH_BOOT_EVIDENCE_DIR")
EXPECTED_SOURCE = os.environ.get("JOSH_BOOT_EXPECTED_SOURCE")
REQUIRE_BOOT = os.environ.get("JOSH_INSTALLER_REQUIRE_BOOT") == "1"

BOOT_TOOLS = (
    "qemu-img", "qemu-system-x86_64", "sfdisk", "mke2fs", "mkfs.fat",
    "mcopy", "mtype", "mmd", "mdir", "debugfs", "e2fsck", "dd", "fsck.fat",
)


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


executor = load_module("josh_installer_executor_boot", EXECUTOR_PATH)
planner = load_module("josh_installer_planner_boot", PLANNER_PATH)

MISSING_TOOLS = [tool for tool in BOOT_TOOLS if shutil.which(tool) is None]
MISSING_ARTIFACTS = [
    name for name, value in (
        ("JOSH_BOOT_ARTIFACT_EFI", BOOT_EFI),
        ("JOSH_BOOT_ARTIFACT_CONFIG", BOOT_CONFIG),
        ("JOSH_BOOT_ARTIFACT_KERNEL", BOOT_KERNEL),
    )
    if not value or not Path(value).is_file()
]
MISSING_FIRMWARE = [str(path) for path in (OVMF_CODE, OVMF_VARS) if not path.is_file()]
BOOT_READY = not MISSING_TOOLS and not MISSING_ARTIFACTS and not MISSING_FIRMWARE


def build_plan():
    inventory = planner.load_inventory_file(FIXTURES / "vm-disk-21g.json")
    plan = planner.build_plan(inventory, target="/dev/vda", boot_mode="uefi")
    assert plan["status"] == "plan", plan["refusals"]
    return plan


ANSI_ESCAPE_RE = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]")


def normalise_serial(text):
    text = ANSI_ESCAPE_RE.sub("", text.replace("\r", ""))
    return "".join(
        character for character in text
        if character in "\n\t" or ord(character) >= 32
    )


def file_sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run_qemu_until_marker(image_path, workdir, timeout=180):
    """Boot the disk only (no ISO, no USB) under OVMF and wait for the marker."""
    vars_path = Path(workdir) / "OVMF_VARS.fd"
    shutil.copyfile(OVMF_VARS, vars_path)
    serial_log = Path(workdir) / "boot-serial.log"
    stderr_log = Path(workdir) / "boot-qemu.stderr"
    serial_log.unlink(missing_ok=True)
    command = [
        "qemu-system-x86_64",
        "-machine", "q35",
        "-accel", "tcg",
        "-cpu", "max",
        "-smp", "2",
        "-m", "512M",
        "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-drive", f"file={image_path},format=raw,if=none,id=josho_disk",
        "-device", "ich9-ahci,id=josho_ahci",
        "-device", "ide-hd,drive=josho_disk,bus=josho_ahci.0",
        "-boot", "order=c",
        "-nic", "user,model=e1000",
        "-debugcon", f"file:{Path(workdir) / 'ovmf-debug.log'}",
        "-global", "isa-debugcon.iobase=0x402",
        "-display", "none",
        "-serial", f"file:{serial_log}",
        "-monitor", "none",
        "-no-reboot",
    ]
    with open(stderr_log, "wb") as stderr:
        process = subprocess.Popen(
            command,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=stderr,
        )
        deadline = time.monotonic() + timeout
        try:
            while time.monotonic() < deadline:
                try:
                    text = serial_log.read_text(encoding="utf-8", errors="replace")
                except OSError:
                    text = ""
                if "JOSHOS_BOOT_OK" in text:
                    break
                if any(line.startswith("JOSHOS_ERROR") for line in text.splitlines()):
                    break
                if process.poll() is not None:
                    break
                time.sleep(0.25)
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
    serial_text = serial_log.read_text(encoding="utf-8", errors="replace")
    return command, serial_text, stderr_log


@unittest.skipUnless(
    BOOT_READY or REQUIRE_BOOT,
    "requires native boot artifacts, image tools and OVMF: "
    + ", ".join(MISSING_TOOLS + MISSING_ARTIFACTS + MISSING_FIRMWARE),
)
class UefiBootProofTests(unittest.TestCase):
    def setUp(self):
        if REQUIRE_BOOT:
            self.assertFalse(MISSING_TOOLS,
                             "missing required tools: " + ", ".join(MISSING_TOOLS))
            self.assertFalse(MISSING_ARTIFACTS,
                             "missing boot artifacts: " + ", ".join(MISSING_ARTIFACTS))
            self.assertFalse(MISSING_FIRMWARE,
                             "missing OVMF firmware: " + ", ".join(MISSING_FIRMWARE))

    def _save_evidence(self, plan, apply_report, bootloader_report, serial_text, command):
        if not BOOT_EVIDENCE_DIR:
            return
        evidence = Path(BOOT_EVIDENCE_DIR)
        evidence.mkdir(parents=True, exist_ok=True)
        (evidence / "plan.json").write_text(
            json.dumps(plan, indent=2) + "\n", encoding="utf-8")
        (evidence / "apply-report.json").write_text(
            json.dumps(apply_report, indent=2) + "\n", encoding="utf-8")
        (evidence / "bootloader-report.json").write_text(
            json.dumps(bootloader_report, indent=2) + "\n", encoding="utf-8")
        (evidence / "boot-serial.log").write_text(serial_text, encoding="utf-8")
        (evidence / "qemu-command.json").write_text(
            json.dumps(command, indent=2) + "\n", encoding="utf-8")
        lines = [
            "JOSHOS installer UEFI first-boot evidence",
            f"image_size_bytes={apply_report['image']['size_bytes']}",
            f"partition_table={apply_report['partition_table']['label']}",
            f"bootloader={bootloader_report['bootloader']['name']}",
            "bootloader_efi_path=" + bootloader_report["bootloader"]["efi"]["path"],
            "bootloader_efi_sha256=" + bootloader_report["bootloader"]["efi"]["sha256"],
            "bootloader_config_path=" + bootloader_report["bootloader"]["config"]["path"],
            "bootloader_config_sha256=" + bootloader_report["bootloader"]["config"]["sha256"],
            "kernel_path=" + bootloader_report["bootloader"]["kernel"]["path"],
            "kernel_sha256=" + bootloader_report["bootloader"]["kernel"]["sha256"],
            "ovmf_code_sha256=" + file_sha256(OVMF_CODE),
            "qemu_disk_interface=ahci",
            "qemu_iso_attached=false",
            "qemu_removable_media_attached=false",
            "marker=JOSHOS_KERNEL_ENTERED",
            "marker=JOSHOS_BOOT_ADAPTER_OK",
            "marker=JOSHOS_BOOT_LOADER=Limine",
            "marker=JOSHOS_BOOT_OK",
        ]
        if EXPECTED_SOURCE:
            lines.append("kernel_source=" + EXPECTED_SOURCE)
        (evidence / "evidence.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")

    def _write_evidence_file(self, name, data):
        if not BOOT_EVIDENCE_DIR:
            return
        evidence = Path(BOOT_EVIDENCE_DIR)
        evidence.mkdir(parents=True, exist_ok=True)
        path = evidence / name
        if isinstance(data, bytes):
            path.write_bytes(data)
        else:
            path.write_text(data, encoding="utf-8")

    def _capture_diagnostics(self, plan, apply_report, bootloader_report, image_path, work):
        if not BOOT_EVIDENCE_DIR:
            return
        self._write_evidence_file("plan.json", json.dumps(plan, indent=2) + "\n")
        self._write_evidence_file("apply-report.json", json.dumps(apply_report, indent=2) + "\n")
        self._write_evidence_file(
            "bootloader-report.json", json.dumps(bootloader_report, indent=2) + "\n")
        layout = executor.validate_plan(plan)
        esp = next(partition for partition in layout.partitions
                   if partition.role == "efi-system")
        partition_table = subprocess.run(
            ["sfdisk", "--json", str(image_path)],
            capture_output=True, text=True, check=False)
        self._write_evidence_file(
            "partition-table.json",
            f"rc={partition_table.returncode}\n{partition_table.stdout}{partition_table.stderr}")
        listing = []
        environment = dict(os.environ, MTOOLS_SKIP_CHECK="1")
        for path in ("/", "/EFI", "/EFI/BOOT", "/boot", "/boot/limine"):
            result = subprocess.run(
                ["mdir", "-i", f"{image_path}@@{esp.start_bytes}", "::" + path],
                capture_output=True, text=True, check=False, env=environment)
            listing.append(
                f"== mdir {path} rc={result.returncode} ==\n{result.stdout}{result.stderr}")
        self._write_evidence_file("esp-mtree.txt", "\n".join(listing))

        esp_slice = work / "esp.raw"
        subprocess.run([
            "dd", f"if={image_path}", f"of={esp_slice}", "bs=4M",
            "iflag=skip_bytes,count_bytes", f"skip={esp.start_bytes}",
            f"count={esp.size_bytes}", "conv=sparse", "status=none",
        ], check=False)
        if esp_slice.exists():
            fsck = subprocess.run(
                ["fsck.fat", "-n", str(esp_slice)],
                capture_output=True, text=True, check=False)
            self._write_evidence_file(
                "esp-fsck.txt", f"rc={fsck.returncode}\n{fsck.stdout}{fsck.stderr}")
            esp_slice.unlink()
        disk_head = work / "disk-head.bin"
        subprocess.run([
            "dd", f"if={image_path}", f"of={disk_head}", "bs=1M", "count=4",
            "status=none",
        ], check=False)
        if disk_head.exists():
            self._write_evidence_file("disk-head.bin", disk_head.read_bytes())
        version = subprocess.run(
            ["qemu-system-x86_64", "--version"], capture_output=True, text=True, check=False)
        self._write_evidence_file("qemu-version.txt", version.stdout + version.stderr)

    def test_uefi_limine_boot_from_confirmed_disposable_disk(self):
        with tempfile.TemporaryDirectory(prefix="josh-installer-boot-") as directory:
            work = Path(directory)
            plan = build_plan()
            plan_path = work / "plan.json"
            plan_path.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
            image_path = work / "vm.raw"
            created = subprocess.run(
                ["qemu-img", "create", "-f", "raw", str(image_path), "21G"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(created.returncode, 0, created.stdout + created.stderr)

            apply_report_path = work / "apply-report.json"
            applied = subprocess.run([
                sys.executable, str(EXECUTOR_PATH), "apply",
                "--plan", str(plan_path),
                "--disposable-image", str(image_path),
                "--confirm-disposable-image", str(image_path),
                "--json-out", str(apply_report_path),
            ], capture_output=True, text=True, check=False)
            self.assertEqual(applied.returncode, 0, applied.stdout + applied.stderr)
            apply_report = json.loads(apply_report_path.read_text(encoding="utf-8"))

            bootloader_report_path = work / "bootloader-report.json"
            installed = subprocess.run([
                sys.executable, str(EXECUTOR_PATH), "install-bootloader",
                "--plan", str(plan_path),
                "--disposable-image", str(image_path),
                "--confirm-disposable-image", str(image_path),
                "--bootloader", "limine-uefi",
                "--limine-efi", str(BOOT_EFI),
                "--limine-config", str(BOOT_CONFIG),
                "--kernel", str(BOOT_KERNEL),
                "--json-out", str(bootloader_report_path),
            ], capture_output=True, text=True, check=False)
            self.assertEqual(installed.returncode, 0, installed.stdout + installed.stderr)
            bootloader_report = json.loads(
                bootloader_report_path.read_text(encoding="utf-8"))
            self.assertEqual(bootloader_report["status"], "verified")
            self.assertEqual(bootloader_report["verification"]["bootloader_files"], "ok")
            self.assertEqual(bootloader_report["bootloader"]["name"], "limine-uefi")
            self.assertEqual(bootloader_report["bootloader"]["efi"]["path"],
                             "/EFI/BOOT/BOOTX64.EFI")
            self.assertEqual(bootloader_report["bootloader"]["config"]["path"],
                             "/boot/limine/limine.conf")
            self.assertEqual(bootloader_report["bootloader"]["kernel"]["path"],
                             "/boot/kernel")
            self.assertEqual(bootloader_report["bootloader"]["efi"]["sha256"],
                             file_sha256(BOOT_EFI))
            self.assertEqual(bootloader_report["bootloader"]["config"]["sha256"],
                             file_sha256(BOOT_CONFIG))
            self.assertEqual(bootloader_report["bootloader"]["kernel"]["sha256"],
                             file_sha256(BOOT_KERNEL))

            self._capture_diagnostics(
                plan, apply_report, bootloader_report, image_path, work)
            command, serial_text, stderr_log = run_qemu_until_marker(image_path, work)
            serial_text = normalise_serial(serial_text)
            self._write_evidence_file("boot-serial.log", serial_text)
            self._write_evidence_file("qemu-command.json", json.dumps(command, indent=2) + "\n")
            self._write_evidence_file(
                "boot-qemu.stderr",
                stderr_log.read_text(encoding="utf-8", errors="replace"))
            debug_log = work / "ovmf-debug.log"
            if debug_log.exists():
                self._write_evidence_file(
                    "ovmf-debug.log",
                    debug_log.read_text(encoding="utf-8", errors="replace"))
            for required in (
                "JOSHOS_KERNEL_ENTERED",
                "JOSHOS_BOOT_ADAPTER_OK",
                "JOSHOS_BOOT_LOADER=Limine",
                "JOSHOS_BOOT_OK",
            ):
                if required not in serial_text:
                    self.fail(
                        f"missing serial marker {required!r}; log tail:\n"
                        + serial_text[-6000:]
                        + "\nqemu stderr:\n"
                        + stderr_log.read_text(encoding="utf-8", errors="replace")[-2000:]
                    )
            if EXPECTED_SOURCE:
                self.assertIn(f"JOSHOS_KERNEL_SOURCE={EXPECTED_SOURCE}", serial_text)
            self.assertNotIn("JOSHOS_ERROR", serial_text)

            self._save_evidence(
                plan, apply_report, bootloader_report, serial_text, command)
            print("JOSHOS_INSTALLER_UEFI_BOOT_VERIFIED")
            print("JOSHOS_BOOT_MARKER=JOSHOS_BOOT_OK")
            print("JOSHOS_BOOT_LOADER=Limine")


if __name__ == "__main__":
    unittest.main()
