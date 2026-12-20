"""Guardrail and disposable-image tests for the installer execution slice."""
import copy
import hashlib
import importlib.util
import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
EXECUTOR_PATH = ROOT / "scripts/installer-executor.py"
PLANNER_PATH = ROOT / "iso/overlay/usr/local/lib/josh-os/installer-planner.py"
FIXTURES = ROOT / "tests/fixtures/installer"


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


executor = load_module("josh_installer_executor", EXECUTOR_PATH)
planner = load_module("josh_installer_planner_for_executor", PLANNER_PATH)

INTEGRATION_TOOLS = (
    "qemu-img", "sfdisk", "mke2fs", "mkfs.fat", "mcopy", "mtype", "mmd",
    "mdir", "fsck.fat", "debugfs", "e2fsck", "dd",
)
MISSING_INTEGRATION_TOOLS = [tool for tool in INTEGRATION_TOOLS if shutil.which(tool) is None]
REQUIRE_INTEGRATION = os.environ.get("JOSH_INSTALLER_REQUIRE_INTEGRATION") == "1"


def build_plan(boot_mode="uefi"):
    inventory = planner.load_inventory_file(FIXTURES / "vm-disk-21g.json")
    plan = planner.build_plan(inventory, target="/dev/vda", boot_mode=boot_mode)
    assert plan["status"] == "plan", plan["refusals"]
    return plan


def fake_elf64():
    header = (
        b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\0" * 8
        + struct.pack("<HHIQQQIHHHHHH", 2, 0x3E, 1, 0, 0, 0, 0, 64, 0, 0, 64, 0, 0)
    )
    return header + b"\0" * (4096 - len(header))


def write_fake_boot_artifacts(directory):
    root = Path(directory)
    efi = root / "BOOTX64.EFI"
    efi.write_bytes(b"MZ" + b"\0" * 4094)
    config = root / "limine.conf"
    config.write_text("protocol: limine\npath: boot():/boot/kernel\n", encoding="utf-8")
    kernel = root / "kernel"
    kernel.write_bytes(fake_elf64())
    return efi, config, kernel


class GuardrailTests(unittest.TestCase):
    def test_refuses_device_and_forbidden_paths_before_any_tool(self):
        plan = build_plan()
        for target in ("/dev/sda", "/dev/null", "/proc/self/mem", "/sys/class/block"):
            with self.subTest(target=target), mock.patch.object(executor, "run_tool") as run:
                with self.assertRaises(executor.GuardError):
                    executor.execute_plan(plan, target, target)
                run.assert_not_called()

    def test_apply_requires_exact_confirmation_and_never_calls_tools(self):
        plan = build_plan()
        with mock.patch.object(executor, "run_tool") as run:
            with self.assertRaises(executor.GuardError):
                executor.execute_plan(plan, "/tmp/selected.raw", "/tmp/different.raw")
            run.assert_not_called()
        with mock.patch.object(executor, "run_tool") as run:
            with self.assertRaises(executor.GuardError):
                executor.execute_plan(plan, "/tmp/selected.raw", None)
            run.assert_not_called()

    def test_refuses_simulated_block_and_character_devices(self):
        expected_size = 21 * 1024 ** 3
        cases = (
            (stat.S_IFBLK | 0o600, "block"),
            (stat.S_IFCHR | 0o600, "character"),
        )
        for mode, label in cases:
            fake = os.stat_result((mode, 1, 1, 1, 0, 0, expected_size, 0, 0, 0))
            with self.subTest(kind=label), mock.patch.object(
                executor.os, "lstat", return_value=fake
            ):
                with self.assertRaisesRegex(executor.GuardError, label):
                    executor.validate_image_target(
                        "/tmp/fake-device", expected_size, writable=True)

    def test_refuses_symlink_directory_hardlink_and_wrong_size(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / "image.raw"
            image.write_bytes(b"\0" * 4096)
            link = root / "link.raw"
            link.symlink_to(image)
            with self.assertRaisesRegex(executor.GuardError, "symlink"):
                executor.validate_image_target(link, 4096, writable=True)
            with self.assertRaisesRegex(executor.GuardError, "regular file"):
                executor.validate_image_target(root, 4096, writable=True)
            hardlink = root / "hardlink.raw"
            os.link(image, hardlink)
            with self.assertRaisesRegex(executor.GuardError, "hard-linked"):
                executor.validate_image_target(hardlink, 4096, writable=True)
            wrong_size = root / "wrong-size.raw"
            wrong_size.write_bytes(b"\0" * 4096)
            with self.assertRaisesRegex(executor.GuardError, "does not match"):
                executor.validate_image_target(wrong_size, 8192, writable=True)

    def test_refuses_unvalidated_or_destructive_plans(self):
        base = build_plan()

        def set_value(key, value):
            return lambda plan: plan.__setitem__(key, value)

        def mutate_operation(index, key, value):
            def mutate(plan):
                plan["planned_operations"][index][key] = value
            return mutate

        cases = {
            "status": set_value("status", "refused"),
            "validated": set_value("validated", False),
            "dry_run": set_value("dry_run", False),
            "tool": set_value("tool", "something-else"),
            "schema": set_value("schema_version", 2),
            "modifies-existing": set_value("modifies_existing_partition", True),
            "free-space": set_value("strategy", "free-space"),
            "root-fs": set_value("root_filesystem", "btrfs"),
            "removable-target": lambda plan: plan["target"].__setitem__("removable", True),
            "existing-table": lambda plan: plan["target"].__setitem__("partition_table", "gpt"),
            "existing-partitions": set_value("existing_partitions", [{"path": "/dev/vda1"}]),
            "detected-os": set_value("detected_os", [{"name": "Linux"}]),
            "override-required": lambda plan: plan["override"].__setitem__("required", True),
            "operation-executed": mutate_operation(1, "executed", True),
            "operation-device": mutate_operation(1, "device", "/dev/vdb"),
            "operation-size": mutate_operation(1, "size_bytes", 1),
            "operation-role": mutate_operation(1, "role", "bios-boot"),
            "table-type": mutate_operation(0, "partition_table", "dos"),
            "reuse-operation": lambda plan: plan["planned_operations"].append({
                "operation": "reuse_existing_partition",
                "device": "/dev/vda1",
                "executed": False,
            }),
        }
        for name, mutate in cases.items():
            plan = copy.deepcopy(base)
            mutate(plan)
            with self.subTest(case=name), self.assertRaises(executor.GuardError):
                executor.validate_plan(plan)

    def test_accepts_valid_plan_and_legacy_gpt_layout(self):
        uefi = executor.validate_plan(build_plan("uefi"))
        self.assertEqual(uefi.partition_table, "gpt")
        self.assertEqual([partition.role for partition in uefi.partitions],
                         ["efi-system", "root"])
        self.assertEqual(uefi.partitions[0].start_bytes, 1024 ** 2)
        self.assertEqual(uefi.partitions[1].start_bytes,
                         1024 ** 2 + uefi.partitions[0].size_bytes)

        legacy = executor.validate_plan(build_plan("legacy"))
        self.assertEqual(legacy.boot_mode, "legacy")
        self.assertEqual(legacy.partition_table, "gpt")
        self.assertEqual([partition.role for partition in legacy.partitions],
                         ["bios-boot", "root"])

    def test_report_output_cannot_target_devices_symlinks_or_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / "image.raw"
            image.write_bytes(b"\0" * 4096)
            plan = root / "plan.json"
            plan.write_text("{}", encoding="utf-8")
            artifact = root / "kernel"
            artifact.write_bytes(b"kernel")
            with self.assertRaisesRegex(executor.GuardError, "overwrite an input"):
                executor._validate_report_output(image, protected_paths=(image, plan))
            with self.assertRaisesRegex(executor.GuardError, "overwrite an input"):
                executor._validate_report_output(plan, protected_paths=(image, plan))
            with self.assertRaisesRegex(executor.GuardError, "overwrite an input"):
                executor._validate_report_output(artifact, protected_paths=(image, plan, artifact))
            with self.assertRaisesRegex(executor.GuardError, "under /dev"):
                executor._validate_report_output("/dev/sda", protected_paths=(image, plan))
            link = root / "report-link.json"
            link.symlink_to(plan)
            with self.assertRaisesRegex(executor.GuardError, "symlink"):
                executor._validate_report_output(link, protected_paths=(image, plan))
            with self.assertRaisesRegex(executor.GuardError, "directory"):
                executor._validate_report_output(root, protected_paths=(image, plan))
            good = root / "report.json"
            self.assertEqual(
                executor._validate_report_output(good, protected_paths=(image, plan)),
                str(good),
            )

    def test_bootloader_requires_uefi_gpt_and_exact_confirmation(self):
        uefi_plan = build_plan("uefi")
        legacy_plan = build_plan("legacy")
        with mock.patch.object(executor, "run_tool") as run:
            with self.assertRaisesRegex(executor.GuardError, "UEFI/GPT"):
                executor.install_bootloader(
                    legacy_plan, "/tmp/selected.raw", "/tmp/selected.raw",
                    limine_efi="/tmp/efi", limine_config="/tmp/config", kernel="/tmp/kernel",
                )
            run.assert_not_called()
        with mock.patch.object(executor, "run_tool") as run:
            with self.assertRaisesRegex(executor.GuardError, "confirm"):
                executor.install_bootloader(
                    uefi_plan, "/tmp/selected.raw", "/tmp/different.raw",
                    limine_efi="/tmp/efi", limine_config="/tmp/config", kernel="/tmp/kernel",
                )
            run.assert_not_called()

    def test_bootloader_rejects_bad_boot_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            efi, config, kernel = write_fake_boot_artifacts(root)
            valid = executor._validate_boot_artifacts(efi, config, kernel)
            self.assertEqual(valid["kernel_install_path"], "/boot/kernel")

            bad_efi = root / "bad-efi"
            bad_efi.write_bytes(b"not an EFI executable")
            with self.assertRaisesRegex(executor.GuardError, "MZ"):
                executor._validate_boot_artifacts(bad_efi, config, kernel)

            bad_kernel = root / "bad-kernel"
            bad_kernel.write_bytes(b"not an ELF")
            with self.assertRaisesRegex(executor.GuardError, "ELF"):
                executor._validate_boot_artifacts(efi, config, bad_kernel)

            bad_config = root / "bad-config"
            bad_config.write_text("protocol: limine\n", encoding="utf-8")
            with self.assertRaisesRegex(executor.GuardError, "boot\(\)"):
                executor._validate_boot_artifacts(efi, bad_config, kernel)

            traversal = root / "traversal.conf"
            traversal.write_text(
                "protocol: limine\npath: boot():/boot/../EFI/BOOT/BOOTX64.EFI\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(executor.GuardError, "unsafe"):
                executor._validate_boot_artifacts(efi, traversal, kernel)

            wrong_path = root / "wrong-path.conf"
            wrong_path.write_text(
                "protocol: limine\npath: boot():/EFI/BOOT/BOOTX64.EFI\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(executor.GuardError, "under /boot/"):
                executor._validate_boot_artifacts(efi, wrong_path, kernel)

    def test_executor_has_no_shell_or_sudo_invocation(self):
        source = EXECUTOR_PATH.read_text(encoding="utf-8")
        self.assertNotIn("shell=True", source)
        self.assertNotIn("os.system", source)
        self.assertNotIn("sudo", source)


@unittest.skipUnless(
    not MISSING_INTEGRATION_TOOLS or REQUIRE_INTEGRATION,
    "requires disposable-image tools: " + ", ".join(MISSING_INTEGRATION_TOOLS),
)
class DisposableImageIntegrationTests(unittest.TestCase):
    def setUp(self):
        if REQUIRE_INTEGRATION:
            self.assertFalse(
                MISSING_INTEGRATION_TOOLS,
                "missing required integration tools: " + ", ".join(MISSING_INTEGRATION_TOOLS),
            )

    def _save_evidence(self, plan, apply_report, verify_report, bootloader_report):
        directory = os.environ.get("JOSH_INSTALLER_EVIDENCE_DIR")
        if not directory:
            return
        evidence = Path(directory)
        evidence.mkdir(parents=True, exist_ok=True)
        (evidence / "plan.json").write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
        (evidence / "apply-report.json").write_text(
            json.dumps(apply_report, indent=2) + "\n", encoding="utf-8")
        (evidence / "verify-report.json").write_text(
            json.dumps(verify_report, indent=2) + "\n", encoding="utf-8")
        (evidence / "bootloader-report.json").write_text(
            json.dumps(bootloader_report, indent=2) + "\n", encoding="utf-8")
        lines = [
            "JOSHOS installer executor CI evidence",
            f"image_size_bytes={apply_report['image']['size_bytes']}",
            f"partition_table={apply_report['partition_table']['label']}",
            "partition_count=" + str(len(apply_report["partition_table"]["partitions"])),
            "partition_roles=" + ",".join(
                partition["role"] for partition in apply_report["layout"]),
            "filesystems=" + ",".join(
                f"{role}:{status}" for role, status in
                apply_report["verification"]["filesystems"].items()),
            "payload_markers=" + ",".join(
                f"{role}:{status}" for role, status in
                apply_report["verification"]["payload_markers"].items()),
            "root_fsck=" + apply_report["verification"]["fsck"].get("root", "missing"),
            "marker_root_sha256=" + apply_report["markers"]["root"]["sha256"],
            "marker_esp_sha256=" + apply_report["markers"]["efi-system"]["sha256"],
            "apply_mode=" + apply_report["mode"],
            "verify_mode=" + verify_report["mode"],
            "verify_operations_performed=" + str(verify_report["operations_performed"]),
            "bootloader=" + bootloader_report["bootloader"]["name"],
            "bootloader_efi=" + bootloader_report["bootloader"]["efi"]["path"],
            "bootloader_efi_sha256=" + bootloader_report["bootloader"]["efi"]["sha256"],
            "bootloader_config=" + bootloader_report["bootloader"]["config"]["path"],
            "bootloader_config_sha256=" + bootloader_report["bootloader"]["config"]["sha256"],
            "kernel=" + bootloader_report["bootloader"]["kernel"]["path"],
            "kernel_sha256=" + bootloader_report["bootloader"]["kernel"]["sha256"],
            "bootloader_files=" + bootloader_report["verification"]["bootloader_files"],
        ]
        (evidence / "evidence.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")

    def test_cli_applies_verifies_and_installs_bootloader_on_generated_raw_image(self):
        with tempfile.TemporaryDirectory(prefix="josh-installer-e2e-") as directory:
            work = Path(directory)
            plan = build_plan("uefi")
            plan_path = work / "plan.json"
            plan_path.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")

            image_path = work / "vm.raw"
            created = subprocess.run(
                ["qemu-img", "create", "-f", "raw", str(image_path), "21G"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(created.returncode, 0, created.stdout + created.stderr)
            self.assertEqual(image_path.stat().st_size, plan["target"]["size_bytes"])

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

            self.assertEqual(apply_report["status"], "verified")
            self.assertEqual(apply_report["mode"], "apply")
            self.assertTrue(apply_report["operations_performed"])
            self.assertEqual(apply_report["partition_table"]["label"], "gpt")
            self.assertEqual(len(apply_report["partition_table"]["partitions"]), 2)
            self.assertEqual(
                [partition["role"] for partition in apply_report["layout"]],
                ["efi-system", "root"],
            )
            self.assertEqual(apply_report["layout"][0]["filesystem"], "vfat")
            self.assertEqual(apply_report["layout"][1]["filesystem"], "ext4")
            self.assertEqual(apply_report["verification"]["partition_table"], "ok")
            self.assertEqual(apply_report["verification"]["filesystems"],
                             {"efi-system": "ok", "root": "ok"})
            self.assertEqual(apply_report["verification"]["payload_markers"],
                             {"efi-system": "ok", "root": "ok"})
            self.assertEqual(apply_report["verification"]["fsck"],
                             {"efi-system": "ok", "root": "ok"})
            self.assertEqual(
                apply_report["markers"]["root"]["content"],
                executor._marker_content(plan, "root"),
            )
            self.assertEqual(
                apply_report["markers"]["efi-system"]["content"],
                executor._marker_content(plan, "efi-system"),
            )
            self.assertIn("Marker verified: root", applied.stderr)
            self.assertIn("Marker verified: efi-system", applied.stderr)

            verify_report_path = work / "verify-report.json"
            verified = subprocess.run([
                sys.executable, str(EXECUTOR_PATH), "verify",
                "--plan", str(plan_path),
                "--disposable-image", str(image_path),
                "--json-out", str(verify_report_path),
            ], capture_output=True, text=True, check=False)
            self.assertEqual(verified.returncode, 0, verified.stdout + verified.stderr)
            verify_report = json.loads(verify_report_path.read_text(encoding="utf-8"))
            self.assertEqual(verify_report["status"], "verified")
            self.assertEqual(verify_report["mode"], "verify")
            self.assertFalse(verify_report["operations_performed"])
            self.assertEqual(verify_report["verification"], apply_report["verification"])

            efi, config, kernel = write_fake_boot_artifacts(work)
            bootloader_report_path = work / "bootloader-report.json"
            installed = subprocess.run([
                sys.executable, str(EXECUTOR_PATH), "install-bootloader",
                "--plan", str(plan_path),
                "--disposable-image", str(image_path),
                "--confirm-disposable-image", str(image_path),
                "--bootloader", "limine-uefi",
                "--limine-efi", str(efi),
                "--limine-config", str(config),
                "--kernel", str(kernel),
                "--json-out", str(bootloader_report_path),
            ], capture_output=True, text=True, check=False)
            self.assertEqual(installed.returncode, 0, installed.stdout + installed.stderr)
            bootloader_report = json.loads(
                bootloader_report_path.read_text(encoding="utf-8"))
            self.assertEqual(bootloader_report["status"], "verified")
            self.assertEqual(bootloader_report["mode"], "install-bootloader")
            self.assertTrue(bootloader_report["operations_performed"])
            self.assertEqual(bootloader_report["bootloader"]["name"], "limine-uefi")
            self.assertEqual(
                bootloader_report["bootloader"]["boot_entry"],
                "UEFI fallback \\EFI\\BOOT\\BOOTX64.EFI",
            )
            self.assertEqual(bootloader_report["bootloader"]["efi"]["path"],
                             "/EFI/BOOT/BOOTX64.EFI")
            self.assertEqual(bootloader_report["bootloader"]["config"]["path"],
                             "/boot/limine/limine.conf")
            self.assertEqual(bootloader_report["bootloader"]["kernel"]["path"],
                             "/boot/kernel")
            self.assertEqual(bootloader_report["verification"]["bootloader_files"], "ok")
            self.assertEqual(
                bootloader_report["bootloader"]["efi"]["sha256"],
                hashlib.sha256(efi.read_bytes()).hexdigest(),
            )
            self.assertEqual(
                bootloader_report["bootloader"]["config"]["sha256"],
                hashlib.sha256(config.read_bytes()).hexdigest(),
            )
            self.assertEqual(
                bootloader_report["bootloader"]["kernel"]["sha256"],
                hashlib.sha256(kernel.read_bytes()).hexdigest(),
            )
            self.assertIn("Bootloader: limine-uefi", installed.stderr)

            self._save_evidence(plan, apply_report, verify_report, bootloader_report)
            print("JOSHOS_INSTALL_EXECUTION_VERIFIED")
            print("JOSHOS_BOOTLOADER_INSTALL_VERIFIED")
            print("JOSHOS_MARKER_VERIFIED role=root path=/etc/josh-os-install-marker")
            print("JOSHOS_MARKER_VERIFIED role=efi-system path=/JOSHOS.TXT")


if __name__ == "__main__":
    unittest.main()
