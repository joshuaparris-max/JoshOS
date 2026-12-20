"""Host tests for the read-only installer planner; no real disks are touched."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MODULE_PATH = ROOT / "iso/overlay/usr/local/lib/josh-os/installer-planner.py"
SPEC = importlib.util.spec_from_file_location("josh_installer_planner", MODULE_PATH)
planner = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(planner)

FIXTURES = ROOT / "tests/fixtures/installer"


def inventory(name):
    return planner.load_inventory_file(FIXTURES / name)


class PlannerTests(unittest.TestCase):
    def test_blank_disk_uefi_plan_creates_gpt_esp_and_root(self):
        result = planner.build_plan(inventory("blank-disk.json"), target="/dev/vda", boot_mode="uefi")

        self.assertEqual(result["status"], "plan")
        self.assertTrue(result["dry_run"])
        self.assertTrue(result["validated"])
        self.assertEqual(result["strategy"], "new-partition-table")
        self.assertFalse(result["modifies_existing_partition"])
        self.assertEqual(result["boot_requirements"]["mode"], "uefi")
        self.assertEqual(result["boot_requirements"]["partition_table"], "gpt")
        self.assertEqual(result["boot_requirements"]["efi_system_partition"]["source"], "new")

        operations = result["planned_operations"]
        self.assertEqual(
            [operation["operation"] for operation in operations],
            ["create_partition_table", "create_partition", "create_partition"],
        )
        self.assertEqual(operations[0]["partition_table"], "gpt")
        self.assertEqual([operation.get("role") for operation in operations], [None, "efi-system", "root"])
        self.assertEqual(operations[1]["filesystem"], "vfat")
        self.assertEqual(operations[1]["size_bytes"], planner.ESP_BYTES)
        self.assertEqual(operations[2]["filesystem"], "ext4")
        self.assertGreaterEqual(operations[2]["size_bytes"], planner.MIN_ROOT_BYTES)
        self.assertTrue(all(operation["executed"] is False for operation in operations))
        self.assertEqual(result["capacity"]["required_free_bytes"], planner.ESP_BYTES + planner.MIN_ROOT_BYTES)

    def test_blank_disk_legacy_uses_bios_grub_instead_of_esp(self):
        result = planner.build_plan(inventory("blank-disk.json"), target="/dev/vda", boot_mode="legacy")

        self.assertEqual(result["status"], "plan")
        self.assertEqual(result["boot_requirements"]["mode"], "legacy")
        self.assertEqual(result["boot_requirements"]["partition_table"], "gpt")
        self.assertTrue(result["boot_requirements"]["bios_boot_partition"]["required"])
        self.assertEqual(result["boot_requirements"]["bios_boot_partition"]["source"], "new")

        roles = [operation.get("role") for operation in result["planned_operations"]]
        self.assertIn("bios-boot", roles)
        self.assertNotIn("efi-system", roles)
        boot_partition = next(
            operation for operation in result["planned_operations"]
            if operation.get("role") == "bios-boot"
        )
        self.assertEqual(boot_partition["size_bytes"], planner.BIOS_GRUB_BYTES)
        self.assertIsNone(boot_partition["filesystem"])

    def test_mint_style_dual_boot_defaults_to_non_destructive_free_space(self):
        result = planner.build_plan(
            inventory("mint-dual-boot.json"), target="/dev/vda", boot_mode="uefi")

        self.assertEqual(result["status"], "plan")
        self.assertEqual(result["strategy"], "free-space")
        self.assertFalse(result["modifies_existing_partition"])
        self.assertEqual(result["override"]["required"], False)
        self.assertEqual(
            [item["name"] for item in result["detected_os"]],
            ["Windows", "Linux Mint"],
        )
        self.assertEqual(
            [item["path"] for item in result["existing_partitions"]],
            ["/dev/vda1", "/dev/vda2", "/dev/vda3", "/dev/vda4"],
        )

        operations = result["planned_operations"]
        self.assertEqual([operation["operation"] for operation in operations],
                         ["create_partition", "create_partition"])
        self.assertEqual([operation["role"] for operation in operations], ["efi-system", "root"])
        self.assertNotIn("Windows", json.dumps(operations))
        self.assertEqual(result["capacity"]["required_free_bytes"],
                         planner.ESP_BYTES + planner.MIN_ROOT_BYTES)
        self.assertGreaterEqual(
            result["capacity"]["largest_free_extent_bytes"],
            result["capacity"]["required_free_bytes"],
        )

    def test_reusing_existing_esp_requires_explicit_override(self):
        without_override = planner.build_plan(
            inventory("mint-dual-boot.json"), target="/dev/vda", boot_mode="uefi",
            reuse_esp="/dev/vda1",
        )
        self.assertEqual(without_override["status"], "refused")
        self.assertIn("modification_override_required",
                      [refusal["code"] for refusal in without_override["refusals"]])
        self.assertEqual(without_override["planned_operations"], [])
        self.assertTrue(without_override["modifies_existing_partition"])

        with_override = planner.build_plan(
            inventory("mint-dual-boot.json"), target="/dev/vda", boot_mode="uefi",
            reuse_esp="/dev/vda1",
            allow_modify_existing_partitions=("/dev/vda1",),
        )
        self.assertEqual(with_override["status"], "plan")
        self.assertTrue(with_override["modifies_existing_partition"])
        self.assertTrue(with_override["override"]["provided"])
        self.assertTrue(with_override["override"]["required"])
        self.assertEqual(with_override["strategy"], "reuse-existing")
        reuse = with_override["planned_operations"][0]
        self.assertEqual(reuse["operation"], "reuse_existing_partition")
        self.assertEqual(reuse["device"], "/dev/vda1")
        self.assertTrue(reuse["modifies_existing_partition"])
        self.assertEqual(with_override["planned_operations"][1]["role"], "root")

    def test_reusing_existing_root_is_destructive_and_gated(self):
        without_override = planner.build_plan(
            inventory("insufficient-space.json"), target="/dev/vda", boot_mode="uefi",
            reuse_root="/dev/vda2",
        )
        self.assertEqual(without_override["status"], "refused")
        self.assertIn("modification_override_required",
                      [refusal["code"] for refusal in without_override["refusals"]])
        self.assertEqual(without_override["planned_operations"], [])

        with_override = planner.build_plan(
            inventory("insufficient-space.json"), target="/dev/vda", boot_mode="uefi",
            reuse_root="/dev/vda2",
            allow_modify_existing_partitions=("/dev/vda2",),
        )
        self.assertEqual(with_override["status"], "plan")
        self.assertEqual(with_override["strategy"], "reuse-existing")
        self.assertTrue(with_override["modifies_existing_partition"])
        self.assertEqual(with_override["planned_operations"][0]["role"], "efi-system")
        reuse_root = with_override["planned_operations"][1]
        self.assertEqual(reuse_root["operation"], "reuse_existing_partition")
        self.assertEqual(reuse_root["device"], "/dev/vda2")
        self.assertTrue(reuse_root["format_required"])

    def test_live_boot_device_is_refused_even_when_removable_is_allowed(self):
        result = planner.build_plan(
            inventory("live-usb.json"), target="/dev/sdb", boot_mode="uefi",
            live_devices=("/dev/sdb1",), allow_removable_target=True,
        )
        self.assertEqual(result["status"], "refused")
        self.assertIn("live_boot_device", [refusal["code"] for refusal in result["refusals"]])
        self.assertEqual(result["planned_operations"], [])

    def test_removable_media_is_refused_by_default(self):
        result = planner.build_plan(
            inventory("live-usb.json"), target="/dev/sdb", boot_mode="uefi",
        )
        self.assertEqual(result["status"], "refused")
        self.assertIn("removable_target", [refusal["code"] for refusal in result["refusals"]])
        self.assertEqual(result["planned_operations"], [])

    def test_insufficient_space_is_refused_and_suggests_no_destructive_default(self):
        result = planner.build_plan(
            inventory("insufficient-space.json"), target="/dev/vda", boot_mode="uefi")

        self.assertEqual(result["status"], "refused")
        refusal_codes = [refusal["code"] for refusal in result["refusals"]]
        self.assertEqual(refusal_codes, ["insufficient_free_space"])
        self.assertEqual(result["planned_operations"], [])
        self.assertEqual(result["strategy"], None)
        self.assertFalse(result["modifies_existing_partition"])
        self.assertGreater(
            result["capacity"]["required_free_bytes"],
            result["capacity"]["largest_free_extent_bytes"],
        )

    def test_malformed_inventory_is_rejected(self):
        with self.assertRaises(planner.InventoryError):
            inventory("malformed.json")
        with self.assertRaises(planner.InventoryError):
            planner.load_inventory_text("{not valid json")
        with self.assertRaises(planner.InventoryError):
            planner.parse_inventory({"blockdevices": []})
        with self.assertRaises(planner.InventoryError):
            planner.parse_inventory({"blockdevices": [{"name": "sda", "type": "disk"}]})

    def test_uefi_refuses_mbr_but_legacy_accepts_it(self):
        uefi = planner.build_plan(
            inventory("mbr-disk.json"), target="/dev/sda", boot_mode="uefi")
        self.assertEqual(uefi["status"], "refused")
        self.assertIn("uefi_requires_gpt", [refusal["code"] for refusal in uefi["refusals"]])

        legacy = planner.build_plan(
            inventory("mbr-disk.json"), target="/dev/sda", boot_mode="legacy")
        self.assertEqual(legacy["status"], "plan")
        self.assertEqual(legacy["boot_requirements"]["partition_table"], "dos")
        self.assertFalse(legacy["boot_requirements"]["bios_boot_partition"]["required"])
        self.assertEqual([operation.get("role") for operation in legacy["planned_operations"]], ["root"])

    def test_unsupported_root_filesystem_is_rejected(self):
        result = planner.build_plan(
            inventory("blank-disk.json"), target="/dev/vda", boot_mode="uefi",
            root_filesystem="ntfs",
        )
        self.assertEqual(result["status"], "refused")
        self.assertIn("unsupported_root_filesystem",
                      [refusal["code"] for refusal in result["refusals"]])
        self.assertEqual(result["planned_operations"], [])

    def test_targetless_inventory_report_marks_live_and_removable_candidates(self):
        result = planner.build_plan(
            inventory("live-usb.json"), target=None, boot_mode="uefi",
            live_devices=("/dev/sdb1",),
        )
        self.assertEqual(result["status"], "inventory")
        self.assertEqual(result["planned_operations"], [])
        candidates = {candidate["path"]: candidate for candidate in result["candidates"]}
        self.assertFalse(candidates["/dev/sdb"]["eligible"])
        self.assertIn("live_boot_device", candidates["/dev/sdb"]["refusal_codes"])
        self.assertIn("removable_target", candidates["/dev/sdb"]["refusal_codes"])
        self.assertTrue(candidates["/dev/vda"]["eligible"])

    def test_default_lsblk_size_strings_are_accepted(self):
        data = {
            "blockdevices": [{
                "name": "sdb", "path": "/dev/sdb", "type": "disk", "size": "32G",
                "pttype": None, "fstype": None, "mountpoints": [], "rm": False,
                "ro": False, "children": [],
            }]
        }
        result = planner.build_plan(data, target="/dev/sdb", boot_mode="uefi")
        self.assertEqual(result["status"], "plan")
        self.assertEqual(result["target"]["size_bytes"], 32 * 1024 ** 3)

    def test_missing_partition_geometry_is_refused_for_new_partitions(self):
        devices = inventory("mint-dual-boot.json")
        for part in devices[0]["children"]:
            part["start_bytes"] = None
        result = planner.build_plan(devices, target="/dev/vda", boot_mode="uefi")
        self.assertEqual(result["status"], "refused")
        self.assertIn("missing_partition_extents",
                      [refusal["code"] for refusal in result["refusals"]])
        self.assertEqual(result["planned_operations"], [])

    def test_cli_emits_json_plan_and_human_summary(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "plan.json"
            stdout, stderr = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = planner.main([
                    "--inventory", str(FIXTURES / "blank-disk.json"),
                    "--target", "/dev/vda", "--boot-mode", "uefi",
                    "--json-out", str(output),
                ])
            self.assertEqual(code, 0)
            self.assertEqual(stdout.getvalue(), "")
            plan = json.loads(output.read_text())
            self.assertEqual(plan["status"], "plan")
            self.assertTrue(plan["dry_run"])
            summary = stderr.getvalue()
            self.assertIn("DRY RUN", summary)
            self.assertIn("Plan: VALID", summary)
            self.assertIn("create GPT partition table", summary)

    def test_cli_refusal_exit_code_and_json(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "plan.json"
            stdout, stderr = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = planner.main([
                    "--inventory", str(FIXTURES / "live-usb.json"),
                    "--target", "/dev/sdb", "--boot-mode", "uefi",
                    "--live-device", "/dev/sdb1", "--json-out", str(output),
                ])
            self.assertEqual(code, planner.EXIT_REFUSED)
            plan = json.loads(output.read_text())
            self.assertEqual(plan["status"], "refused")
            self.assertIn("Plan: REFUSED", stderr.getvalue())

    def test_cli_malformed_inventory_exit_code(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = planner.main([
                "--inventory", str(FIXTURES / "malformed.json"), "--boot-mode", "uefi",
            ])
        self.assertEqual(code, planner.EXIT_INVALID_INVENTORY)
        self.assertEqual(stdout.getvalue(), "")
        self.assertIn("invalid inventory", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
