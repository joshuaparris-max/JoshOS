"""Prove a guarded UEFI bootloader install boots the native kernel from disk."""
import hashlib
import importlib.util
import json
import os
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
    "mcopy", "mtype", "mmd", "mdir", "debugfs", "e2fsck", "dd",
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

            command, serial_text, stderr_log = run_qemu_until_marker(image_path, work)
            lines = [line.strip() for line in serial_text.replace("\r", "").splitlines()]
            for required in (
                "JOSHOS_KERNEL_ENTERED",
                "JOSHOS_BOOT_ADAPTER_OK",
                "JOSHOS_BOOT_LOADER=Limine",
                "JOSHOS_BOOT_OK",
            ):
                if required not in lines:
                    self.fail(
                        f"missing serial marker {required!r}; log tail:\n"
                        + serial_text[-6000:]
                        + "\nqemu stderr:\n"
                        + stderr_log.read_text(encoding="utf-8", errors="replace")[-2000:]
                    )
            if EXPECTED_SOURCE:
                self.assertIn(f"JOSHOS_KERNEL_SOURCE={EXPECTED_SOURCE}", lines)
            errors = [line for line in lines if line.startswith("JOSHOS_ERROR")]
            self.assertEqual(errors, [], f"guest reported errors: {errors}")

            self._save_evidence(
                plan, apply_report, bootloader_report, serial_text, command)
            print("JOSHOS_INSTALLER_UEFI_BOOT_VERIFIED")
            print("JOSHOS_BOOT_MARKER=JOSHOS_BOOT_OK")
            print("JOSHOS_BOOT_LOADER=Limine")


if __name__ == "__main__":
    unittest.main()
