#!/usr/bin/env python3
"""Read-only Josh OS installer planner.

This tool consumes an lsblk-style block-device inventory and emits a JSON
installation plan.  It is deliberately a planner, not an installer: nothing in
this module partitions, formats, mounts or writes target media.  The only
external command it may run is the read-only ``lsblk`` inventory query.
"""

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

SCHEMA_VERSION = 1
TOOL_NAME = "josh-os-installer-planner"

EXIT_OK = 0
EXIT_ERROR = 1
EXIT_REFUSED = 2
EXIT_INVALID_INVENTORY = 3

MIB = 1024 ** 2
GIB = 1024 ** 3

# Explicit installation envelope for this planner increment.  These are
# conservative defaults, not a claim that a real installer would use every
# free byte.
MIN_ROOT_BYTES = 20 * GIB
DEFAULT_ROOT_BYTES = 64 * GIB
ESP_BYTES = 512 * MIB
MIN_ESP_BYTES = 256 * MIB
BIOS_GRUB_BYTES = 1 * MIB
ALIGN_BYTES = 1 * MIB

SUPPORTED_ROOT_FILESYSTEMS = ("ext4", "btrfs", "xfs")
LINUX_FILESYSTEMS = ("ext4", "ext3", "ext2", "btrfs", "xfs", "f2fs")
SWAP_FILESYSTEMS = ("swap",)
ESP_GUID = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
BIOS_GRUB_GUID = "21686148-6449-6e6f-744e-656564454649"

LSBLK_COLUMNS = (
    "NAME,PATH,TYPE,SIZE,START,PTTYPE,FSTYPE,MOUNTPOINTS,LABEL,UUID,"
    "PARTTYPENAME,PARTTYPE,PKNAME,RM,RO,TRAN,HOTPLUG"
)
LSBLK_COMMAND = ["lsblk", "--json", "--bytes", "--output", LSBLK_COLUMNS]
ARCHISO_BOOT_MOUNT = "/run/archiso/bootmnt"

_SIZE_RE = re.compile(r"^\s*(\d+(?:\.\d+)?)\s*([KMGTPE]?i?B?)?\s*$", re.IGNORECASE)
_SIZE_SUFFIXES = {
    "": 1,
    "b": 1,
    "k": 1024,
    "kb": 1024,
    "kib": 1024,
    "m": 1024 ** 2,
    "mb": 1024 ** 2,
    "mib": 1024 ** 2,
    "g": 1024 ** 3,
    "gb": 1024 ** 3,
    "gib": 1024 ** 3,
    "t": 1024 ** 4,
    "tb": 1024 ** 4,
    "tib": 1024 ** 4,
    "p": 1024 ** 5,
    "pb": 1024 ** 5,
    "pib": 1024 ** 5,
    "e": 1024 ** 6,
    "eb": 1024 ** 6,
    "eib": 1024 ** 6,
}


class InventoryError(ValueError):
    """The block-device inventory is malformed or ambiguous."""


def _align_up(value, alignment=ALIGN_BYTES):
    return ((value + alignment - 1) // alignment) * alignment


def _align_down(value, alignment=ALIGN_BYTES):
    return (value // alignment) * alignment


def parse_size(value, field="size"):
    """Return a non-negative byte count from a JSON number or lsblk string."""
    if isinstance(value, bool):
        raise InventoryError(f"{field} must not be a boolean")
    if isinstance(value, int):
        size = value
    elif isinstance(value, float):
        if not value.is_integer():
            raise InventoryError(f"{field} must be a whole number of bytes")
        size = int(value)
    elif isinstance(value, str):
        match = _SIZE_RE.fullmatch(value)
        if not match:
            raise InventoryError(f"{field} is not a valid size: {value!r}")
        suffix = (match.group(2) or "").lower()
        size = int(float(match.group(1)) * _SIZE_SUFFIXES[suffix])
    else:
        raise InventoryError(f"{field} must be a number or size string")
    if size < 0:
        raise InventoryError(f"{field} must not be negative")
    return size


def _parse_bool(value, field):
    if isinstance(value, bool):
        return value
    if value in (0, 1):
        return bool(value)
    if isinstance(value, str) and value.strip().lower() in ("true", "false", "0", "1"):
        return value.strip().lower() in ("true", "1")
    if value is None:
        return False
    raise InventoryError(f"{field} must be a boolean")


def _optional_string(value, field):
    if value is None:
        return None
    if not isinstance(value, str):
        raise InventoryError(f"{field} must be a string or null")
    value = value.strip()
    return value or None


def _parse_sector(value, field):
    if value is None:
        return None
    if isinstance(value, bool):
        raise InventoryError(f"{field} must not be a boolean")
    if isinstance(value, (int, float)):
        if isinstance(value, float) and not value.is_integer():
            raise InventoryError(f"{field} must be a whole number of sectors")
        sectors = int(value)
    elif isinstance(value, str) and value.strip().isdigit():
        sectors = int(value.strip())
    else:
        raise InventoryError(f"{field} must be a whole number of sectors")
    if sectors < 0:
        raise InventoryError(f"{field} must not be negative")
    return sectors * 512


def _parse_mountpoints(raw, path):
    if "mountpoints" in raw:
        value = raw.get("mountpoints")
        if value is None:
            return []
        if not isinstance(value, list):
            raise InventoryError(f"{path} mountpoints must be a list")
        mountpoints = []
        for item in value:
            if item is None or item == "":
                continue
            if not isinstance(item, str):
                raise InventoryError(f"{path} mountpoints must contain strings")
            mountpoints.append(item)
        return mountpoints
    value = raw.get("mountpoint")
    if value is None or value == "":
        return []
    if not isinstance(value, str):
        raise InventoryError(f"{path} mountpoint must be a string or null")
    return [value]


def _normalise_boolean_fields(raw, path):
    return {
        "rm": _parse_bool(raw.get("rm", False), f"{path} rm"),
        "ro": _parse_bool(raw.get("ro", False), f"{path} ro"),
        "hotplug": _parse_bool(raw.get("hotplug", False), f"{path} hotplug"),
    }


def _normalise_partition_table(value, path):
    value = _optional_string(value, f"{path} pttype")
    if value is None:
        return None
    value = value.lower()
    if value in ("none", "null"):
        return None
    if value in ("dos", "msdos", "mbr"):
        return "dos"
    return value


def _normalise_device(raw, seen_paths):
    if not isinstance(raw, dict):
        raise InventoryError("each block device must be a JSON object")

    name = raw.get("name")
    path = raw.get("path")
    if not isinstance(name, str) or not name.strip():
        name = None
    else:
        name = name.strip()
    if not isinstance(path, str) or not path.strip():
        path = None
    else:
        path = path.strip()
    if name is None and path is None:
        raise InventoryError("block device is missing both name and path")
    if path is None:
        path = f"/dev/{name}"
    if name is None:
        name = path.rsplit("/", 1)[-1]
    if not path.startswith("/dev/"):
        raise InventoryError(f"device path must start with /dev/: {path!r}")
    if path in seen_paths:
        raise InventoryError(f"duplicate device path in inventory: {path}")
    seen_paths.add(path)

    device_type = raw.get("type")
    if not isinstance(device_type, str) or not device_type.strip():
        raise InventoryError(f"{path} is missing a type")
    device_type = device_type.strip().lower()

    booleans = _normalise_boolean_fields(raw, path)
    children_raw = raw.get("children", [])
    if children_raw is None:
        children_raw = []
    if not isinstance(children_raw, list):
        raise InventoryError(f"{path} children must be a list")

    filesystem = _optional_string(raw.get("fstype"), f"{path} fstype")
    if filesystem is not None:
        filesystem = filesystem.lower()

    return {
        "name": name,
        "path": path,
        "type": device_type,
        "size_bytes": parse_size(raw.get("size"), f"{path} size"),
        "start_bytes": _parse_sector(raw.get("start"), f"{path} start"),
        "rm": booleans["rm"],
        "ro": booleans["ro"],
        "hotplug": booleans["hotplug"],
        "tran": (_optional_string(raw.get("tran"), f"{path} tran") or "").lower() or None,
        "pttype": _normalise_partition_table(raw.get("pttype"), path),
        "fstype": filesystem,
        "mountpoints": _parse_mountpoints(raw, path),
        "label": _optional_string(raw.get("label"), f"{path} label"),
        "uuid": _optional_string(raw.get("uuid"), f"{path} uuid"),
        "parttypename": _optional_string(raw.get("parttypename"), f"{path} parttypename"),
        "parttype": _optional_string(raw.get("parttype"), f"{path} parttype"),
        "pkname": _optional_string(raw.get("pkname"), f"{path} pkname"),
        "children": [
            _normalise_device(child, seen_paths)
            for child in children_raw
        ],
    }


def parse_inventory(data):
    """Validate and normalise an lsblk --json object.

    The returned list contains top-level devices; children remain nested.
    """
    if not isinstance(data, dict):
        raise InventoryError("inventory must be a JSON object")
    blockdevices = data.get("blockdevices")
    if not isinstance(blockdevices, list) or not blockdevices:
        raise InventoryError("inventory must contain a non-empty 'blockdevices' list")
    seen_paths = set()
    return [_normalise_device(raw, seen_paths) for raw in blockdevices]


def load_inventory_text(text):
    try:
        data = json.loads(text)
    except json.JSONDecodeError as exc:
        raise InventoryError(f"invalid JSON: {exc}") from exc
    return parse_inventory(data)


def load_inventory_file(path):
    return load_inventory_text(Path(path).read_text(encoding="utf-8"))


def _descendants(device):
    for child in device["children"]:
        yield child
        yield from _descendants(child)


def _partitions(device):
    return [item for item in _descendants(device) if item["type"] == "part"]


def _device_ref_matches(device, ref):
    if not ref:
        return False
    ref = str(ref).strip()
    return ref in (device["path"], device["name"], f"/dev/{device['name']}")


def _canonical_ref(ref, devices):
    for top in devices:
        for device in [top, *_descendants(top)]:
            if _device_ref_matches(device, ref):
                return device["path"]
    return str(ref)


def _find_target(devices, target):
    for top in devices:
        if _device_ref_matches(top, target):
            return top, top
        for child in _descendants(top):
            if _device_ref_matches(child, target):
                return top, child
    return None, None


def _is_removable(disk):
    return bool(disk["rm"] or disk["hotplug"] or disk["tran"] == "usb")


def _is_esp(part):
    if part["parttypename"] and "efi system" in part["parttypename"].lower():
        return True
    if part["parttype"] and part["parttype"].lower() == ESP_GUID:
        return True
    if part["fstype"] and part["fstype"].startswith("vfat"):
        return any(mount in ("/boot/efi", "/efi") for mount in part["mountpoints"])
    return False


def _is_bios_grub(part):
    if part["parttypename"] and "bios boot" in part["parttypename"].lower():
        return True
    if part["parttype"] and part["parttype"].lower() == BIOS_GRUB_GUID:
        return True
    return part["fstype"] == "bios_grub"


def _is_vfat(part):
    fstype = part["fstype"] or ""
    return fstype in ("vfat", "fat", "fat32")


def _detect_os(disk):
    detected = []
    for part in _partitions(disk):
        filesystem = part["fstype"] or ""
        label = part["label"] or ""
        lower_label = label.lower()
        name = None
        kind = None
        evidence = ""

        if filesystem in LINUX_FILESYSTEMS:
            name = "Linux"
            kind = "linux"
            if "mint" in lower_label:
                name = "Linux Mint"
            elif "ubuntu" in lower_label:
                name = "Ubuntu"
            elif "arch" in lower_label:
                name = "Arch Linux"
            evidence = f"{filesystem} filesystem"
            if label:
                evidence += f" label {label!r}"
        elif filesystem in ("ntfs", "ntfs3") or "windows" in lower_label:
            name = "Windows"
            kind = "windows"
            evidence = f"{filesystem or 'Windows'} partition"
            if label:
                evidence += f" label {label!r}"
        else:
            continue

        if part["mountpoints"]:
            evidence += f" mounted at {', '.join(part['mountpoints'])}"
        detected.append({
            "partition": part["path"],
            "name": name,
            "kind": kind,
            "evidence": evidence,
        })
    return detected


def _partition_summary(part):
    return {
        "path": part["path"],
        "size_bytes": part["size_bytes"],
        "filesystem": part["fstype"],
        "label": part["label"],
        "partition_type": part["parttypename"] or part["parttype"],
        "mountpoints": list(part["mountpoints"]),
        "is_efi_system_partition": _is_esp(part),
        "is_bios_boot_partition": _is_bios_grub(part),
    }


def _target_summary(disk):
    return {
        "path": disk["path"],
        "size_bytes": disk["size_bytes"],
        "partition_table": disk["pttype"],
        "removable": _is_removable(disk),
        "transport": disk["tran"],
        "read_only": disk["ro"],
    }


def _layout_problems(disk):
    problems = []
    if disk["fstype"]:
        problems.append((
            "target_has_filesystem",
            f"{disk['path']} has a filesystem directly on the whole disk; this increment only plans partition-based targets",
        ))
    if disk["mountpoints"]:
        problems.append((
            "target_mounted",
            f"{disk['path']} is mounted at {', '.join(disk['mountpoints'])}; unmount it before planning",
        ))
    for child in _descendants(disk):
        if child["mountpoints"]:
            problems.append((
                "target_mounted",
                f"{child['path']} is mounted at {', '.join(child['mountpoints'])}; unmount target partitions before planning",
            ))
        if child["type"] != "part":
            problems.append((
                "unsupported_existing_layout",
                f"{child['path']} is a {child['type']} device, not a plain partition; LVM, encryption, RAID and similar layouts are out of scope",
            ))
        elif child["children"]:
            problems.append((
                "unsupported_existing_layout",
                f"{child['path']} contains nested block devices; extended/logical or stacked layouts are out of scope",
            ))
    return problems


def _live_device_match(disk, live_devices):
    for live in live_devices:
        if _device_ref_matches(disk, live):
            return live
        for child in _descendants(disk):
            if _device_ref_matches(child, live):
                return live
    return None


def _preflight_refusals(disk, live_devices, allow_removable_target):
    refusals = []
    live_match = _live_device_match(disk, live_devices)
    if live_match:
        refusals.append((
            "live_boot_device",
            f"{disk['path']} is attached to the live boot device ({live_match}); refusing to plan against the running live media",
        ))
    if _is_removable(disk) and not allow_removable_target:
        refusals.append((
            "removable_target",
            f"{disk['path']} is removable or USB-attached media; pass --allow-removable-target to select it explicitly (the live boot device is always refused)",
        ))
    if disk["ro"]:
        refusals.append(("read_only_target", f"{disk['path']} is read-only"))
    refusals.extend(_layout_problems(disk))
    return refusals


def _compute_free_extents(disk, table):
    """Return aligned free extents and non-fatal geometry problems.

    ``None`` extents means the inventory did not carry enough geometry to
    prove that a contiguous extent is free.
    """
    usable_start = ALIGN_BYTES
    usable_end = disk["size_bytes"] - ALIGN_BYTES
    if usable_end <= usable_start:
        return None, ["invalid_partition_geometry"]

    intervals = []
    for part in disk["children"]:
        if part["type"] != "part":
            continue
        if part["start_bytes"] is None:
            return None, ["missing_partition_extents"]
        start = part["start_bytes"]
        end = start + part["size_bytes"]
        if start < 0 or end > disk["size_bytes"] or start >= end:
            return None, ["invalid_partition_geometry"]
        intervals.append((start, end))

    intervals.sort()
    for previous, following in zip(intervals, intervals[1:]):
        if following[0] < previous[1]:
            return None, ["overlapping_partitions"]

    free = []
    cursor = usable_start
    for start, end in intervals:
        if start > cursor:
            free.append((cursor, min(start, usable_end)))
        cursor = max(cursor, end)
    if cursor < usable_end:
        free.append((cursor, usable_end))

    aligned = []
    for start, end in free:
        start = _align_up(start)
        end = _align_down(end)
        if end > start:
            aligned.append((start, end))
    return aligned, []


def _detect_live_boot_devices():
    """Read mount metadata only; used for the real ``--from-lsblk`` path."""
    detected = []
    try:
        lines = Path("/proc/self/mountinfo").read_text(encoding="utf-8").splitlines()
    except OSError:
        return detected
    for line in lines:
        left, separator, right = line.partition(" - ")
        if not separator:
            continue
        left_fields = left.split()
        right_fields = right.split()
        if len(left_fields) < 5 or len(right_fields) < 2:
            continue
        mountpoint = left_fields[4]
        source = right_fields[1]
        if not source.startswith("/dev/"):
            continue
        if mountpoint == ARCHISO_BOOT_MOUNT or mountpoint.startswith(ARCHISO_BOOT_MOUNT + "/"):
            detected.append(source)
        elif mountpoint == "/":
            detected.append(source)
    return sorted(set(detected))


def _base_result(boot_mode, live_devices, overrides, requested_target):
    return {
        "schema_version": SCHEMA_VERSION,
        "tool": TOOL_NAME,
        "dry_run": True,
        "status": "refused",
        "validated": False,
        "boot_mode": boot_mode,
        "requested_target": requested_target,
        "target": None,
        "live_boot_devices": list(live_devices),
        "strategy": None,
        "modifies_existing_partition": False,
        "override": {
            "required": False,
            "provided": bool(overrides),
            "flag": "--allow-modify-existing-partition",
            "acknowledged_partitions": sorted(overrides),
        },
        "detected_os": [],
        "existing_partitions": [],
        "boot_requirements": {},
        "capacity": {},
        "planned_operations": [],
        "checks": [],
        "refusals": [],
        "warnings": [],
        "execution": {
            "implemented": False,
            "disk_writes_performed": False,
            "note": "This tool is read-only and dry-run only. It never partitions, formats, mounts or writes target media.",
        },
        "deferred": [
            "creating or deleting partitions",
            "creating or formatting filesystems",
            "mounting target filesystems",
            "running archinstall or any package installation",
            "installing a bootloader or creating boot entries",
            "first-boot account setup and physical installation verification",
        ],
    }


def _ok(result, check, detail):
    result["checks"].append({"id": check, "ok": True, "detail": detail})


def _fail(result, code, message):
    if any(item["code"] == code and item["message"] == message for item in result["refusals"]):
        return
    result["refusals"].append({"code": code, "message": message})
    result["checks"].append({"id": code, "ok": False, "detail": message})


def _finalise(result):
    if result["refusals"]:
        result["status"] = "refused"
        result["validated"] = False
        result["planned_operations"] = []
    elif result["target"] is None:
        result["status"] = "inventory"
        result["validated"] = False
    else:
        result["status"] = "plan"
        result["validated"] = True
    return result


def _inventory_report(result, devices, allow_removable_target):
    candidates = []
    for device in devices:
        if device["type"] != "disk":
            continue
        problems = _preflight_refusals(device, result["live_boot_devices"], allow_removable_target)
        codes = sorted({code for code, _ in problems})
        candidates.append({
            "path": device["path"],
            "size_bytes": device["size_bytes"],
            "partition_table": device["pttype"],
            "removable": _is_removable(device),
            "transport": device["tran"],
            "partition_count": len(_partitions(device)),
            "detected_os": _detect_os(device),
            "eligible": not problems,
            "refusal_codes": codes,
            "refusals": [{"code": code, "message": message} for code, message in problems],
        })
    result["candidates"] = candidates
    result["status"] = "inventory"
    result["validated"] = False
    return result


def _build_boot_requirements(result, boot_mode, effective_table, reuse_parts):
    if boot_mode == "uefi":
        esp_source = "existing" if "esp" in reuse_parts else "new"
        esp = {
            "required": True,
            "source": esp_source,
            "filesystem": "vfat",
            "size_bytes": reuse_parts["esp"]["size_bytes"] if esp_source == "existing" else ESP_BYTES,
        }
        if esp_source == "existing":
            esp["partition"] = reuse_parts["esp"]["path"]
        result["boot_requirements"] = {
            "mode": "uefi",
            "partition_table": "gpt",
            "efi_system_partition": esp,
            "bios_boot_partition": {"required": False},
        }
    elif effective_table == "gpt":
        bios_source = "existing" if "bios_grub" in reuse_parts else "new"
        bios = {
            "required": True,
            "source": bios_source,
            "size_bytes": reuse_parts["bios_grub"]["size_bytes"] if bios_source == "existing" else BIOS_GRUB_BYTES,
        }
        if bios_source == "existing":
            bios["partition"] = reuse_parts["bios_grub"]["path"]
        result["boot_requirements"] = {
            "mode": "legacy",
            "partition_table": "gpt",
            "efi_system_partition": {"required": False},
            "bios_boot_partition": bios,
        }
    else:
        result["boot_requirements"] = {
            "mode": "legacy",
            "partition_table": "dos",
            "efi_system_partition": {"required": False},
            "bios_boot_partition": {
                "required": False,
                "note": "MBR boot uses the post-MBR gap; no bios_grub partition is planned.",
            },
        }


def _new_partition_operation(disk_path, role, size_bytes, filesystem, mountpoint=None):
    return {
        "operation": "create_partition",
        "device": disk_path,
        "role": role,
        "size_bytes": size_bytes,
        "filesystem": filesystem,
        "mountpoint": mountpoint,
        "executed": False,
    }


def _reuse_operation(part, role, planned_filesystem, format_required):
    return {
        "operation": "reuse_existing_partition",
        "device": part["path"],
        "role": role,
        "existing_filesystem": part["fstype"],
        "planned_filesystem": planned_filesystem,
        "format_required": format_required,
        "modifies_existing_partition": True,
        "executed": False,
    }


def _planned_operations(result, disk, boot_mode, effective_table, plan_table, reuse_parts,
                        root_filesystem, planned_root_bytes):
    operations = []
    if plan_table:
        operations.append({
            "operation": "create_partition_table",
            "device": disk["path"],
            "partition_table": plan_table,
            "executed": False,
        })

    if boot_mode == "uefi":
        if "esp" in reuse_parts:
            operations.append(_reuse_operation(reuse_parts["esp"], "efi-system", "vfat", False))
        else:
            operations.append(_new_partition_operation(
                disk["path"], "efi-system", ESP_BYTES, "vfat", "/boot/efi"))
    elif effective_table == "gpt":
        if "bios_grub" in reuse_parts:
            operations.append(_reuse_operation(reuse_parts["bios_grub"], "bios-boot", None, False))
        else:
            operations.append(_new_partition_operation(
                disk["path"], "bios-boot", BIOS_GRUB_BYTES, None))

    if "root" in reuse_parts:
        operations.append(_reuse_operation(reuse_parts["root"], "root", root_filesystem, True))
    else:
        operations.append(_new_partition_operation(
            disk["path"], "root", planned_root_bytes, root_filesystem, "/"))

    for order, operation in enumerate(operations, start=1):
        operation["order"] = order
    return operations


def build_plan(inventory, *, target=None, boot_mode, live_devices=(), root_filesystem="ext4",
               allow_removable_target=False, allow_modify_existing_partitions=(),
               reuse_esp=None, reuse_bios_grub=None, reuse_root=None):
    """Build a validated, read-only installation plan.

    ``inventory`` may be a parsed device list or an lsblk JSON object.  The
    function only reads its inputs and returns a JSON-serialisable result.
    """
    if boot_mode not in ("uefi", "legacy"):
        raise ValueError("boot_mode must be 'uefi' or 'legacy'")
    if isinstance(inventory, dict):
        devices = parse_inventory(inventory)
    elif isinstance(inventory, list):
        devices = inventory
    else:
        raise TypeError("inventory must be a parsed list or an lsblk JSON object")

    live_devices = [str(item) for item in (live_devices or ())]
    overrides = sorted({_canonical_ref(item, devices) for item in (allow_modify_existing_partitions or ())})
    result = _base_result(boot_mode, live_devices, overrides, target)
    result["root_filesystem"] = root_filesystem

    if target is None:
        return _inventory_report(result, devices, allow_removable_target)

    top, matched = _find_target(devices, target)
    if matched is None:
        _fail(result, "target_not_found", f"target {target!r} is not present in the inventory")
        return _finalise(result)
    if matched["type"] != "disk":
        _fail(result, "target_not_whole_disk",
              f"target {matched['path']} is a {matched['type']} device; select the whole disk instead")
        return _finalise(result)

    disk = matched
    result["target"] = _target_summary(disk)
    result["existing_partitions"] = [_partition_summary(part) for part in _partitions(disk)]
    result["detected_os"] = _detect_os(disk)

    reuse_requested = [item for item in (reuse_esp, reuse_bios_grub, reuse_root) if item]
    result["override"]["required"] = bool(reuse_requested)

    preflight = _preflight_refusals(disk, live_devices, allow_removable_target)
    for code, message in preflight:
        _fail(result, code, message)
    if preflight:
        return _finalise(result)
    _ok(result, "target_is_whole_disk", f"{disk['path']} is a whole disk")
    _ok(result, "target_not_live_boot_device", "target is not the running live boot device")
    _ok(result, "target_not_removable_media",
        "removable target explicitly allowed" if _is_removable(disk) else "target is internal media")

    if disk["size_bytes"] <= 0:
        _fail(result, "invalid_target_size", f"{disk['path']} reports no usable size")
        return _finalise(result)

    # Partition table and boot mode.
    existing_table = None
    plan_table = None
    if disk["pttype"] is None:
        if disk["children"]:
            _fail(result, "partition_table_unknown",
                  f"{disk['path']} has partitions but no detected partition table")
            return _finalise(result)
        plan_table = "gpt"
    elif disk["pttype"] == "gpt":
        existing_table = "gpt"
    elif disk["pttype"] == "dos":
        existing_table = "dos"
    else:
        _fail(result, "partition_table_unsupported",
              f"{disk['path']} uses unsupported partition table {disk['pttype']!r}")
        return _finalise(result)

    if boot_mode == "uefi" and existing_table == "dos":
        _fail(result, "uefi_requires_gpt",
              f"UEFI boot requires GPT, but {disk['path']} has an MBR/dos partition table")
        return _finalise(result)

    if root_filesystem not in SUPPORTED_ROOT_FILESYSTEMS:
        _fail(result, "unsupported_root_filesystem",
              f"root filesystem {root_filesystem!r} is not one of: {', '.join(SUPPORTED_ROOT_FILESYSTEMS)}")
        return _finalise(result)
    _ok(result, "root_filesystem_supported",
        f"planned root filesystem {root_filesystem} is supported")

    effective_table = existing_table or plan_table

    # Existing-partition reuse is the only supported way to modify an existing
    # partition, and every reuse needs an exact, explicit acknowledgement.
    reuse_parts = {}
    reuse_fatal = False
    reuse_any = False
    reuse_specs = [
        ("esp", reuse_esp, "uefi", "EFI System Partition"),
        ("bios_grub", reuse_bios_grub, "legacy", "BIOS boot partition"),
        ("root", reuse_root, "any", "root partition"),
    ]
    for role, reference, required_mode, description in reuse_specs:
        if not reference:
            continue
        reuse_any = True
        part = None
        for candidate in _partitions(disk):
            if _device_ref_matches(candidate, reference):
                part = candidate
                break
        if part is None:
            _fail(result, "reuse_partition_not_found",
                  f"cannot reuse {reference!r}: it is not a partition on {disk['path']}")
            reuse_fatal = True
            continue
        if required_mode != "any" and boot_mode != required_mode:
            _fail(result, "reuse_partition_not_applicable",
                  f"{description} {part['path']} cannot be reused in {boot_mode} boot mode")
            reuse_fatal = True
            continue
        if role == "bios_grub" and effective_table != "gpt":
            _fail(result, "reuse_partition_not_applicable",
                  f"{part['path']} is a BIOS boot partition, but the target uses MBR/dos")
            reuse_fatal = True
            continue
        if role == "esp":
            if not _is_esp(part) or not _is_vfat(part):
                _fail(result, "reuse_partition_invalid_type",
                      f"{part['path']} is not a vfat EFI System Partition")
                reuse_fatal = True
            elif part["size_bytes"] < MIN_ESP_BYTES:
                _fail(result, "reuse_partition_too_small",
                      f"{part['path']} is smaller than the {MIN_ESP_BYTES // MIB} MiB ESP minimum")
                reuse_fatal = True
        elif role == "bios_grub":
            if not _is_bios_grub(part):
                _fail(result, "reuse_partition_invalid_type",
                      f"{part['path']} is not a BIOS boot partition")
                reuse_fatal = True
            elif part["size_bytes"] < BIOS_GRUB_BYTES:
                _fail(result, "reuse_partition_too_small",
                      f"{part['path']} is smaller than the {BIOS_GRUB_BYTES // MIB} MiB BIOS boot minimum")
                reuse_fatal = True
        else:
            if part["fstype"] not in LINUX_FILESYSTEMS:
                _fail(result, "reuse_partition_invalid_type",
                      f"{part['path']} is not a supported existing Linux filesystem; refusing to overwrite it")
                reuse_fatal = True
            elif part["size_bytes"] < MIN_ROOT_BYTES:
                _fail(result, "reuse_partition_too_small",
                      f"{part['path']} is smaller than the {MIN_ROOT_BYTES // GIB} GiB root minimum")
                reuse_fatal = True
        if part["mountpoints"]:
            _fail(result, "reuse_partition_mounted",
                  f"{part['path']} is mounted at {', '.join(part['mountpoints'])}; unmount it before reusing it")
            reuse_fatal = True
        if part["ro"]:
            _fail(result, "reuse_partition_read_only", f"{part['path']} is read-only")
            reuse_fatal = True
        if part["path"] not in overrides:
            _fail(result, "modification_override_required",
                  f"plan would modify existing partition {part['path']}; pass "
                  f"--allow-modify-existing-partition {part['path']} to acknowledge this explicitly")
        if not reuse_fatal:
            reuse_parts[role] = part

    if reuse_fatal:
        return _finalise(result)

    result["modifies_existing_partition"] = bool(reuse_parts)
    result["override"]["required"] = bool(reuse_parts)

    if overrides and not reuse_any:
        result["warnings"].append(
            "--allow-modify-existing-partition was supplied, but no existing partition is reused; "
            "this plan does not modify existing partitions"
        )

    # Boot requirements and capacity.
    bootstrap_new_bytes = 0
    if boot_mode == "uefi":
        if "esp" not in reuse_parts:
            bootstrap_new_bytes += ESP_BYTES
    elif effective_table == "gpt":
        if "bios_grub" not in reuse_parts:
            bootstrap_new_bytes += BIOS_GRUB_BYTES

    root_reused = "root" in reuse_parts
    if not root_reused and effective_table == "dos":
        primary_count = sum(1 for child in disk["children"] if child["type"] == "part")
        if primary_count >= 4:
            _fail(result, "mbr_no_primary_slot",
                  "MBR already has four primary slots; no new root partition can be planned")

    _build_boot_requirements(result, boot_mode, effective_table, reuse_parts)

    required_free_bytes = bootstrap_new_bytes + (0 if root_reused else MIN_ROOT_BYTES)
    capacity = {
        "minimum_root_bytes": MIN_ROOT_BYTES,
        "required_free_bytes": required_free_bytes,
        "free_bytes_total": None,
        "largest_free_extent_bytes": None,
        "free_extents": [],
        "planned_root_bytes": reuse_parts["root"]["size_bytes"] if root_reused else None,
        "remaining_unallocated_bytes": None,
    }

    needs_new_partition = bool(bootstrap_new_bytes) or not root_reused
    extents, geometry_errors = _compute_free_extents(disk, effective_table)
    for code in geometry_errors:
        if code == "missing_partition_extents" and not needs_new_partition:
            result["warnings"].append(
                "inventory has no partition start offsets, so free space could not be verified; "
                "no new partition is planned, so this does not block the reuse-only plan"
            )
            continue
        messages = {
            "missing_partition_extents": "inventory has partitions without start offsets; cannot prove contiguous free space",
            "invalid_partition_geometry": "partition geometry is outside the disk or has a zero/negative length",
            "overlapping_partitions": "inventory contains overlapping partitions",
        }
        _fail(result, code, messages[code])

    planned_root_bytes = capacity["planned_root_bytes"]
    if extents is not None:
        total_free = sum(end - start for start, end in extents)
        largest = max((end - start for start, end in extents), default=0)
        capacity["free_bytes_total"] = total_free
        capacity["largest_free_extent_bytes"] = largest
        capacity["free_extents"] = [
            {"start_bytes": start, "size_bytes": end - start}
            for start, end in extents
        ]
        if needs_new_partition and largest < required_free_bytes:
            _fail(result, "insufficient_free_space",
                  f"largest contiguous free extent is {largest} bytes, but at least "
                  f"{required_free_bytes} bytes are required")
        elif not root_reused:
            planned_root_bytes = min(DEFAULT_ROOT_BYTES, _align_down(largest - bootstrap_new_bytes))
            if planned_root_bytes < MIN_ROOT_BYTES:
                _fail(result, "insufficient_free_space",
                      f"only {planned_root_bytes} bytes remain for the root filesystem; "
                      f"{MIN_ROOT_BYTES} bytes are required")
            capacity["planned_root_bytes"] = planned_root_bytes
        if capacity["planned_root_bytes"] is not None and largest is not None:
            capacity["remaining_unallocated_bytes"] = max(
                0, largest - bootstrap_new_bytes - (0 if root_reused else planned_root_bytes))
    elif needs_new_partition and not geometry_errors:
        _fail(result, "insufficient_free_space",
              "no usable contiguous free extent could be determined")

    result["capacity"] = capacity

    if result["refusals"]:
        # A rejected plan never carries operations, even if its layout was
        # otherwise computable.
        return _finalise(result)

    if reuse_parts:
        result["strategy"] = "reuse-existing"
    elif plan_table:
        result["strategy"] = "new-partition-table"
    else:
        result["strategy"] = "free-space"

    result["planned_operations"] = _planned_operations(
        result, disk, boot_mode, effective_table, plan_table, reuse_parts,
        root_filesystem, planned_root_bytes)
    return _finalise(result)


def _format_bytes(value):
    if value is None:
        return "unknown"
    for unit, size in (("TiB", 1024 ** 4), ("GiB", 1024 ** 3), ("MiB", 1024 ** 2), ("KiB", 1024)):
        if value >= size:
            return f"{value / size:.1f} {unit}"
    return f"{value} B"


def summarize(result):
    """Return a concise human summary; JSON remains the machine interface."""
    lines = ["JoshOS installer planner - DRY RUN, no disk changes"]
    if result["status"] == "inventory":
        lines.append(f"Boot mode: {result['boot_mode']}")
        if result["live_boot_devices"]:
            lines.append("Live boot devices: " + ", ".join(result["live_boot_devices"]))
        lines.append("Target: not selected (pass --target /dev/<disk> to build a plan)")
        candidates = result.get("candidates", [])
        if not candidates:
            lines.append("No whole-disk candidates found.")
        for candidate in candidates:
            if candidate["eligible"]:
                status = "eligible"
            else:
                status = "refused: " + ", ".join(candidate["refusal_codes"])
            names = ", ".join(item["name"] for item in candidate["detected_os"]) or "no OS detected"
            lines.append(
                f"  {candidate['path']} ({_format_bytes(candidate['size_bytes'])}, "
                f"{candidate['partition_table'] or 'no table'}): {status}; {names}")
        return "\n".join(lines)

    target = result.get("target")
    if target:
        kind = "removable" if target["removable"] else "internal"
        lines.append(
            f"Target: {target['path']} ({_format_bytes(target['size_bytes'])}, "
            f"{target['partition_table'] or 'no partition table yet'}, {kind})")
    lines.append(f"Boot mode: {result['boot_mode']}")
    if result.get("strategy"):
        lines.append(f"Strategy: {result['strategy']}")
    if result["detected_os"]:
        lines.append("Detected OS: " + ", ".join(
            f"{item['name']} ({item['partition']})" for item in result["detected_os"]))
    else:
        lines.append("Detected OS: none")
    if result["existing_partitions"]:
        lines.append(
            f"Existing partitions: {len(result['existing_partitions'])} "
            "(left untouched unless explicitly reused)")
    else:
        lines.append("Existing partitions: none")

    capacity = result.get("capacity") or {}
    if capacity.get("largest_free_extent_bytes") is not None:
        lines.append(
            f"Space: {_format_bytes(capacity.get('free_bytes_total'))} free total, "
            f"{_format_bytes(capacity.get('largest_free_extent_bytes'))} largest contiguous extent, "
            f"{_format_bytes(capacity.get('required_free_bytes'))} required")
    elif capacity.get("required_free_bytes") is not None:
        lines.append(f"Space required: {_format_bytes(capacity['required_free_bytes'])}")

    if result["planned_operations"]:
        lines.append("Planned operations (not executed):")
        for operation in result["planned_operations"]:
            if operation["operation"] == "create_partition_table":
                lines.append(
                    f"  {operation['order']}. create {operation['partition_table'].upper()} partition table on "
                    f"{operation['device']}")
            elif operation["operation"] == "create_partition":
                filesystem = operation.get("filesystem") or "unformatted"
                lines.append(
                    f"  {operation['order']}. create {operation['role']} partition on "
                    f"{operation['device']} ({_format_bytes(operation['size_bytes'])}, {filesystem})")
            elif operation["operation"] == "reuse_existing_partition":
                lines.append(
                    f"  {operation['order']}. reuse existing {operation['role']} partition "
                    f"{operation['device']} (MODIFIES EXISTING PARTITION)")

    if result["refusals"]:
        lines.append("Plan: REFUSED")
        for refusal in result["refusals"]:
            lines.append(f"  - {refusal['code']}: {refusal['message']}")
    else:
        lines.append("Plan: VALID (dry run; no writes performed)")
    for warning in result["warnings"]:
        lines.append(f"Warning: {warning}")
    return "\n".join(lines)


def _build_parser():
    parser = argparse.ArgumentParser(
        description=(
            "Read-only Josh OS installer planner. Consumes an lsblk-style JSON inventory and "
            "prints a validated dry-run JSON plan plus a human summary. It never partitions, "
            "formats, mounts or writes target media."
        ),
        epilog=(
            "The live boot device is always refused. Removable targets need "
            "--allow-removable-target. Reusing an existing partition needs both --reuse-* and "
            "a matching --allow-modify-existing-partition PATH."
        ),
    )
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--inventory", metavar="FILE",
                        help="lsblk-style JSON file to plan from; use '-' for stdin")
    source.add_argument("--from-lsblk", action="store_true",
                        help="run the read-only lsblk query on this host")
    parser.add_argument("--boot-mode", choices=("uefi", "legacy"), required=True,
                        help="firmware boot mode the plan must satisfy")
    parser.add_argument("--target", metavar="PATH",
                        help="explicit whole-disk target; omit to emit an inventory report only")
    parser.add_argument("--root-filesystem", choices=SUPPORTED_ROOT_FILESYSTEMS,
                        default="ext4", help="planned root filesystem (default: ext4)")
    parser.add_argument("--live-device", action="append", default=[], metavar="PATH",
                        help="device or partition to treat as live boot media; repeatable. "
                             "With --inventory, pass this explicitly so fixtures stay deterministic; "
                             "with --from-lsblk it defaults to archiso/root mount sources")
    parser.add_argument("--allow-removable-target", action="store_true",
                        help="allow a non-live removable/USB target (never the live media)")
    parser.add_argument("--reuse-esp", metavar="PARTITION",
                        help="reuse an existing EFI System Partition (requires explicit override)")
    parser.add_argument("--reuse-bios-grub", metavar="PARTITION",
                        help="reuse an existing BIOS boot partition (requires explicit override)")
    parser.add_argument("--reuse-root", metavar="PARTITION",
                        help="reuse an existing Linux partition as root (requires explicit override; destructive)")
    parser.add_argument("--allow-modify-existing-partition", action="append", default=[],
                        metavar="PARTITION",
                        help="explicit acknowledgement that the named existing partition may be modified; "
                             "required for each --reuse-* partition, never implied")
    parser.add_argument("--json-out", metavar="FILE",
                        help="write JSON to FILE (use '-' for stdout; default: stdout)")
    return parser


def _read_lsblk():
    try:
        completed = subprocess.run(
            LSBLK_COMMAND, check=False, capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise RuntimeError(f"could not run lsblk: {exc}") from exc
    if completed.returncode != 0:
        detail = completed.stderr.strip() or f"exit status {completed.returncode}"
        raise RuntimeError(f"lsblk failed: {detail}")
    return completed.stdout


def main(argv=None):
    args = _build_parser().parse_args(argv)
    try:
        if args.inventory:
            if args.inventory == "-":
                inventory = load_inventory_text(sys.stdin.read())
            else:
                inventory = load_inventory_file(args.inventory)
        else:
            inventory = load_inventory_text(_read_lsblk())
    except InventoryError as exc:
        print(f"installer-planner: invalid inventory: {exc}", file=sys.stderr)
        return EXIT_INVALID_INVENTORY
    except (OSError, RuntimeError) as exc:
        print(f"installer-planner: {exc}", file=sys.stderr)
        return EXIT_ERROR

    if args.live_device:
        live_devices = list(args.live_device)
    elif args.from_lsblk:
        live_devices = _detect_live_boot_devices()
    else:
        # Fixtures are self-contained.  Do not contaminate them with the host's
        # current mounts; tests and callers simulate live media explicitly.
        live_devices = []

    result = build_plan(
        inventory,
        target=args.target,
        boot_mode=args.boot_mode,
        live_devices=live_devices,
        root_filesystem=args.root_filesystem,
        allow_removable_target=args.allow_removable_target,
        allow_modify_existing_partitions=args.allow_modify_existing_partition,
        reuse_esp=args.reuse_esp,
        reuse_bios_grub=args.reuse_bios_grub,
        reuse_root=args.reuse_root,
    )

    output = json.dumps(result, indent=2) + "\n"
    if args.json_out and args.json_out != "-":
        try:
            Path(args.json_out).write_text(output, encoding="utf-8")
        except OSError as exc:
            print(f"installer-planner: could not write {args.json_out}: {exc}", file=sys.stderr)
            return EXIT_ERROR
    else:
        sys.stdout.write(output)
    sys.stderr.write(summarize(result) + "\n")

    return EXIT_REFUSED if result["refusals"] else EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
