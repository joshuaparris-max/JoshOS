#!/usr/bin/env python3
"""Guarded execution of a validated Josh OS installer plan on a disposable VM image.

This is host/CI tooling.  It only ever mutates an explicitly confirmed **raw
regular file** generated as a disposable QEMU disk.  Physical block devices,
character devices, symlinks, directories, live media and mounted/loop-backed
images are refused before any destructive tool runs.

The executor consumes the JSON plan produced by
``iso/overlay/usr/local/lib/josh-os/installer-planner.py``.  It can create a
partition table, the requested filesystems and payload markers, and can install
the Limine UEFI bootloader, config and native kernel payload onto the ESP of a
prepared image.  Package installation and first boot remain later increments.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

SCHEMA_VERSION = 1
TOOL_NAME = "josh-os-installer-executor"

EXIT_OK = 0
EXIT_ERROR = 1
EXIT_REFUSED = 2

SECTOR_BYTES = 512
ALIGN_BYTES = 1024 ** 2
MIB = 1024 ** 2
GIB = 1024 ** 3

SUPPORTED_BOOT_MODES = ("uefi", "legacy")
SUPPORTED_TABLES = ("gpt", "dos")
SUPPORTED_ROOT_FILESYSTEMS = ("ext4",)

MIN_ESP_BYTES = 256 * MIB

ESP_GUID = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
LINUX_GUID = "0FC63DAF-8483-4772-8E79-3D69D8477DE4"
BIOS_BOOT_GUID = "21686148-6449-6E6F-744E-656564454649"

ROOT_MARKER_PATH = "/etc/josh-os-install-marker"
ESP_MARKER_PATH = "/JOSHOS.TXT"
LIMINE_EFI_INSTALL_PATH = "/EFI/BOOT/BOOTX64.EFI"
LIMINE_CONFIG_INSTALL_PATH = "/boot/limine/limine.conf"

APPLY_TOOLS = (
    "qemu-img", "sfdisk", "mke2fs", "mkfs.fat", "mcopy", "mtype",
    "fsck.fat", "debugfs", "e2fsck", "dd",
)
VERIFY_TOOLS = ("qemu-img", "sfdisk", "mtype", "fsck.fat", "debugfs", "e2fsck", "dd")
BOOTLOADER_TOOLS = (
    "qemu-img", "sfdisk", "mtype", "fsck.fat", "debugfs", "e2fsck", "dd",
    "mmd", "mdir", "mcopy",
)


class ExecutionError(RuntimeError):
    """An execution or verification step failed."""


class GuardError(ExecutionError):
    """The request is not a confirmed disposable raw VM image."""


class ToolError(ExecutionError):
    """An external read-only or destructive tool failed."""


class VerificationError(ExecutionError):
    """The resulting image did not verify against the plan."""


@dataclass(frozen=True)
class PlannedPartition:
    number: int
    role: str
    start_bytes: int
    size_bytes: int
    filesystem: str | None

    @property
    def start_sector(self):
        return self.start_bytes // SECTOR_BYTES

    @property
    def size_sectors(self):
        return self.size_bytes // SECTOR_BYTES


@dataclass(frozen=True)
class ValidatedPlan:
    target_ref: str
    target_size_bytes: int
    boot_mode: str
    partition_table: str
    root_filesystem: str
    partitions: tuple
    plan: dict


def _align_up(value):
    return ((value + ALIGN_BYTES - 1) // ALIGN_BYTES) * ALIGN_BYTES


def _require(condition, message):
    if not condition:
        raise GuardError(message)


def load_plan(path):
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError as exc:
        raise ExecutionError(f"could not read plan {path}: {exc}") from exc
    try:
        plan = json.loads(text)
    except json.JSONDecodeError as exc:
        raise GuardError(f"plan is not valid JSON: {exc}") from exc
    return plan


def validate_plan(plan):
    """Check that a planner result is a fresh-disk plan this slice can execute."""
    if not isinstance(plan, dict):
        raise GuardError("plan must be a JSON object")
    _require(plan.get("schema_version") == SCHEMA_VERSION,
             f"unsupported plan schema version {plan.get('schema_version')!r}")
    _require(plan.get("tool") == "josh-os-installer-planner",
             "plan was not produced by the Josh OS installer planner")
    _require(plan.get("dry_run") is True, "plan is not a dry-run planner result")
    _require(plan.get("status") == "plan", "plan status is not 'plan'")
    _require(plan.get("validated") is True, "plan is not validated")
    _require(plan.get("modifies_existing_partition") is False,
             "executor refuses plans that modify existing partitions")
    _require(plan.get("strategy") == "new-partition-table",
             "this increment only executes fresh-disk plans with a new partition table")

    target = plan.get("target")
    _require(isinstance(target, dict), "plan has no target metadata")
    _require(target.get("partition_table") is None,
             "target already has a partition table; a fresh disposable image is required")
    _require(target.get("removable") is False,
             "plan target is flagged removable; refusing to execute it")
    _require(target.get("read_only") is False, "plan target is read-only")
    target_ref = target.get("path")
    _require(isinstance(target_ref, str) and target_ref.startswith("/dev/"),
             "plan target path is missing or not a /dev disk reference")
    target_size = target.get("size_bytes")
    _require(isinstance(target_size, int) and not isinstance(target_size, bool) and target_size > 0,
             "plan target size is missing or invalid")
    _require(plan.get("existing_partitions") == [],
             "plan target has existing partitions; refusing to execute it")
    _require(plan.get("detected_os") == [],
             "plan target has a detected operating system; refusing to execute it")
    override = plan.get("override")
    if isinstance(override, dict):
        _require(override.get("required") is False,
                 "plan requests an existing-partition modification override")

    boot_mode = plan.get("boot_mode")
    _require(boot_mode in SUPPORTED_BOOT_MODES,
             f"unsupported boot mode {boot_mode!r}")
    root_filesystem = plan.get("root_filesystem")
    _require(root_filesystem in SUPPORTED_ROOT_FILESYSTEMS,
             f"executor supports root filesystems {', '.join(SUPPORTED_ROOT_FILESYSTEMS)}; "
             f"plan requested {root_filesystem!r}")

    operations = plan.get("planned_operations")
    _require(isinstance(operations, list) and operations,
             "plan has no planned operations")
    _require(all(isinstance(operation, dict) for operation in operations),
             "planned operations must be objects")
    _require(all(operation.get("executed") is False for operation in operations),
             "planned operations must be unexecuted dry-run operations")

    table_operations = [
        operation for operation in operations
        if operation.get("operation") == "create_partition_table"
    ]
    _require(len(table_operations) == 1,
             "plan must contain exactly one create_partition_table operation")
    _require(operations[0] is table_operations[0],
             "create_partition_table must be the first planned operation")
    table_operation = table_operations[0]
    _require(table_operation.get("device") == target_ref,
             "partition-table operation targets a different device than the plan target")
    table = table_operation.get("partition_table")
    _require(table in SUPPORTED_TABLES,
             f"unsupported partition table {table!r}")
    if boot_mode == "uefi":
        _require(table == "gpt", "UEFI execution requires a GPT plan")
    elif table == "dos":
        _require(boot_mode == "legacy", "MBR execution requires legacy boot mode")

    create_operations = operations[1:]
    _require(all(operation.get("operation") == "create_partition" for operation in create_operations),
             "only fresh create_partition operations are supported")
    _require(create_operations, "plan has no create_partition operations")

    partitions = []
    cursor = ALIGN_BYTES
    for number, operation in enumerate(create_operations, start=1):
        _require(operation.get("device") == target_ref,
                 "partition operation targets a different device than the plan target")
        role = operation.get("role")
        _require(role in ("efi-system", "bios-boot", "root"),
                 f"unsupported partition role {role!r}")
        size = operation.get("size_bytes")
        _require(isinstance(size, int) and not isinstance(size, bool) and size > 0,
                 f"{role} partition size is invalid")
        _require(size % ALIGN_BYTES == 0,
                 f"{role} partition size must be aligned to {ALIGN_BYTES} bytes")
        filesystem = operation.get("filesystem")
        if role == "efi-system":
            _require(filesystem == "vfat", "efi-system partition must be vfat")
            _require(size >= MIN_ESP_BYTES,
                     f"efi-system partition is smaller than {MIN_ESP_BYTES // MIB} MiB")
        elif role == "bios-boot":
            _require(filesystem is None, "bios-boot partition must not claim a filesystem")
        else:
            _require(filesystem == root_filesystem,
                     "root partition filesystem does not match the plan root filesystem")

        start = _align_up(cursor)
        end = start + size
        _require(end <= target_size - ALIGN_BYTES,
                 f"{role} partition extends beyond the disposable image")
        partitions.append(PlannedPartition(
            number=number,
            role=role,
            start_bytes=start,
            size_bytes=size,
            filesystem=filesystem,
        ))
        cursor = end

    if boot_mode == "uefi":
        expected_roles = ["efi-system", "root"]
    elif table == "gpt":
        expected_roles = ["bios-boot", "root"]
    else:
        expected_roles = ["root"]
    actual_roles = [partition.role for partition in partitions]
    _require(actual_roles == expected_roles,
             f"plan partition roles {actual_roles!r} do not match {expected_roles!r}")

    capacity = plan.get("capacity")
    if isinstance(capacity, dict):
        planned_root = capacity.get("planned_root_bytes")
        minimum_root = capacity.get("minimum_root_bytes")
        root = next(partition for partition in partitions if partition.role == "root")
        if isinstance(planned_root, int):
            _require(root.size_bytes == planned_root,
                     "root partition size does not match the validated plan capacity")
        if isinstance(minimum_root, int):
            _require(root.size_bytes >= minimum_root,
                     "root partition is smaller than the plan minimum")

    boot_requirements = plan.get("boot_requirements")
    if isinstance(boot_requirements, dict):
        if boot_mode == "uefi":
            efi = boot_requirements.get("efi_system_partition") or {}
            esp = next(partition for partition in partitions if partition.role == "efi-system")
            _require(efi.get("source") == "new", "plan does not plan a new EFI System Partition")
            _require(efi.get("size_bytes") == esp.size_bytes,
                     "EFI System Partition size does not match the plan")
        elif table == "gpt":
            bios = boot_requirements.get("bios_boot_partition") or {}
            bios_partition = next(
                partition for partition in partitions if partition.role == "bios-boot")
            _require(bios.get("source") == "new",
                     "plan does not plan a new BIOS boot partition")
            _require(bios.get("size_bytes") == bios_partition.size_bytes,
                     "BIOS boot partition size does not match the plan")

    return ValidatedPlan(
        target_ref=target_ref,
        target_size_bytes=target_size,
        boot_mode=boot_mode,
        partition_table=table,
        root_filesystem=root_filesystem,
        partitions=tuple(partitions),
        plan=plan,
    )


def _forbidden_root(path):
    for root in ("/dev", "/sys", "/proc"):
        if path == root or path.startswith(root + "/"):
            return root
    return None


def _check_image_stat(st, path, expected_size):
    if stat.S_ISLNK(st.st_mode):
        raise GuardError(f"refusing symlink as disposable image: {path}")
    if stat.S_ISBLK(st.st_mode):
        raise GuardError(f"refusing block device as disposable image: {path}")
    if stat.S_ISCHR(st.st_mode):
        raise GuardError(f"refusing character device as disposable image: {path}")
    if not stat.S_ISREG(st.st_mode):
        raise GuardError(f"disposable image must be a regular file, not this file type: {path}")
    if st.st_nlink != 1:
        raise GuardError(f"refusing hard-linked image file (nlink={st.st_nlink}): {path}")
    if st.st_size != expected_size:
        raise GuardError(
            f"image size {st.st_size} bytes does not match plan target size {expected_size} bytes"
        )


def _mount_sources():
    sources = set()
    try:
        lines = Path("/proc/self/mountinfo").read_text(encoding="utf-8").splitlines()
    except OSError:
        return sources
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
        sources.add(mountpoint)
        if source.startswith("/"):
            sources.add(source)
    return sources


def _loop_backing_files():
    backings = set()
    try:
        paths = list(Path("/sys/block").glob("loop*/loop/backing_file"))
    except OSError:
        return backings
    for backing in paths:
        try:
            value = backing.read_text(encoding="utf-8").strip()
        except OSError:
            continue
        if value:
            backings.add("/" + value.lstrip("/"))
    return backings


def _busy_image(path):
    resolved = os.path.realpath(path)
    if os.path.realpath(path) in {os.path.realpath(item) for item in _mount_sources() if item.startswith("/")}:
        return "image is currently a mount source"
    if os.path.realpath(path) in {os.path.realpath(item) for item in _loop_backing_files()}:
        return "image is currently attached to a loop device"
    return None


def validate_image_target(path, expected_size, *, writable):
    """Refuse anything except a plain, singly-linked raw image regular file."""
    try:
        raw = os.fspath(path)
    except TypeError as exc:
        raise GuardError("disposable image path is invalid") from exc
    if not isinstance(raw, str) or not raw or "\x00" in raw:
        raise GuardError("disposable image path is empty or invalid")
    absolute = os.path.abspath(raw)
    forbidden = _forbidden_root(absolute)
    if forbidden:
        raise GuardError(f"refusing path under {forbidden}: {raw}")
    try:
        st = os.lstat(raw)
    except FileNotFoundError as exc:
        raise GuardError(f"disposable image does not exist: {raw}") from exc
    except OSError as exc:
        raise GuardError(f"cannot inspect disposable image {raw}: {exc}") from exc
    _check_image_stat(st, raw, expected_size)

    resolved = os.path.realpath(raw)
    forbidden = _forbidden_root(resolved)
    if forbidden:
        raise GuardError(f"resolved image path is under {forbidden}: {resolved}")
    busy = _busy_image(raw)
    if busy:
        raise GuardError(f"{busy}: {resolved}")

    flags = (os.O_RDWR if writable else os.O_RDONLY)
    flags |= getattr(os, "O_NOFOLLOW", 0)
    flags |= getattr(os, "O_CLOEXEC", 0)
    try:
        fd = os.open(raw, flags)
    except OSError as exc:
        raise GuardError(f"cannot open disposable image {raw}: {exc}") from exc
    try:
        current = os.fstat(fd)
        _check_image_stat(current, raw, expected_size)
        if (current.st_dev, current.st_ino) != (st.st_dev, st.st_ino):
            raise GuardError("disposable image changed while it was being validated")
    finally:
        os.close(fd)
    return {"original": raw, "absolute": absolute, "resolved": resolved}


def _validate_report_output(path, protected_paths=()):
    """Refuse report destinations that are devices, symlinks or protected inputs."""
    try:
        raw = os.fspath(path)
    except TypeError as exc:
        raise GuardError("report output path is invalid") from exc
    if not isinstance(raw, str) or not raw or "\x00" in raw:
        raise GuardError("report output path is empty or invalid")
    absolute = os.path.abspath(raw)
    parent = os.path.dirname(absolute) or "."
    if not os.path.isdir(parent):
        raise GuardError(f"report output directory does not exist: {parent}")
    forbidden = _forbidden_root(absolute)
    if forbidden:
        raise GuardError(f"refusing report output path under {forbidden}: {raw}")
    try:
        st = os.lstat(raw)
    except FileNotFoundError:
        st = None
    except OSError as exc:
        raise GuardError(f"cannot inspect report output path {raw}: {exc}") from exc
    if st is not None:
        if stat.S_ISLNK(st.st_mode):
            raise GuardError(f"refusing symlink as report output: {raw}")
        if stat.S_ISBLK(st.st_mode) or stat.S_ISCHR(st.st_mode):
            raise GuardError(f"refusing device as report output: {raw}")
        if stat.S_ISDIR(st.st_mode):
            raise GuardError(f"refusing directory as report output: {raw}")
        if not stat.S_ISREG(st.st_mode):
            raise GuardError(f"report output must be a regular file: {raw}")
        if st.st_nlink != 1:
            raise GuardError(f"refusing hard-linked report output (nlink={st.st_nlink}): {raw}")
    resolved = os.path.realpath(raw)
    forbidden = _forbidden_root(resolved)
    if forbidden:
        raise GuardError(f"resolved report output path is under {forbidden}: {resolved}")
    for protected in protected_paths:
        if not protected:
            continue
        if os.path.realpath(protected) == resolved:
            raise GuardError("report output must not overwrite an input or the disposable image")
    return raw


def _require_tools(tools):
    missing = [tool for tool in tools if shutil.which(tool) is None]
    if missing:
        raise ExecutionError(
            "missing required tool(s): " + ", ".join(missing)
        )


def run_tool(args, *, input_text=None, timeout=900, extra_env=None, check=True):
    environment = os.environ.copy()
    environment["LC_ALL"] = "C"
    if extra_env:
        environment.update(extra_env)
    try:
        completed = subprocess.run(
            args,
            input=input_text,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
            check=False,
            env=environment,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise ToolError(f"could not run {args[0]}: {exc}") from exc
    if check and completed.returncode != 0:
        detail = completed.stderr.strip() or completed.stdout.strip() or f"exit status {completed.returncode}"
        raise ToolError(f"{args[0]} failed: {detail}")
    return completed


def _qemu_image_info(image_path, expected_size):
    completed = run_tool(["qemu-img", "info", "--output=json", image_path])
    try:
        info = json.loads(completed.stdout)
    except json.JSONDecodeError as exc:
        raise VerificationError(f"qemu-img info did not return JSON: {exc}") from exc
    _require(info.get("format") == "raw",
             f"disposable image is not raw format (qemu-img reports {info.get('format')!r})")
    _require(info.get("virtual-size") == expected_size,
             "qemu-img virtual size does not match the plan target size")
    return info


def _partition_script(layout):
    lines = [f"label: {layout.partition_table}", "unit: sectors"]
    for partition in layout.partitions:
        if layout.partition_table == "gpt":
            if partition.role == "efi-system":
                type_code = ESP_GUID
                name = "JOSHOS_ESP"
            elif partition.role == "bios-boot":
                type_code = BIOS_BOOT_GUID
                name = "JOSHOS_BIOS"
            else:
                type_code = LINUX_GUID
                name = "JOSHOS_ROOT"
            lines.append(
                f"start={partition.start_sector}, size={partition.size_sectors}, "
                f"type={type_code}, name=\"{name}\""
            )
        else:
            _require(partition.role == "root",
                     "MBR execution only supports a root partition")
            lines.append(
                f"start={partition.start_sector}, size={partition.size_sectors}, type=83"
            )
    return "\n".join(lines) + "\n"


def _expected_type(layout, partition):
    if layout.partition_table == "gpt":
        if partition.role == "efi-system":
            return ESP_GUID.lower()
        if partition.role == "bios-boot":
            return BIOS_BOOT_GUID.lower()
        return LINUX_GUID.lower()
    return "83"


def _normalise_type(value):
    value = str(value or "").lower()
    if value.startswith("0x"):
        value = value[2:]
    return value


def _read_partition_table(image_path):
    completed = run_tool(["sfdisk", "--json", image_path])
    try:
        return json.loads(completed.stdout)
    except json.JSONDecodeError as exc:
        raise VerificationError(f"sfdisk --json did not return JSON: {exc}") from exc


def _verify_partition_table(layout, table_json):
    table = table_json.get("partitiontable") if isinstance(table_json, dict) else None
    if not isinstance(table, dict):
        raise VerificationError("sfdisk output has no partitiontable object")
    if table.get("label") != layout.partition_table:
        raise VerificationError(
            f"partition table is {table.get('label')!r}, expected {layout.partition_table!r}"
        )
    entries = table.get("partitions")
    if not isinstance(entries, list):
        raise VerificationError("sfdisk output has no partition list")
    entries = sorted(entries, key=lambda entry: int(entry.get("start", 0)))
    expected = sorted(layout.partitions, key=lambda partition: partition.start_bytes)
    if len(entries) != len(expected):
        raise VerificationError(
            f"partition count is {len(entries)}, expected {len(expected)}"
        )
    for entry, partition in zip(entries, expected):
        if int(entry.get("start", -1)) != partition.start_sector:
            raise VerificationError(
                f"partition {partition.role} starts at {entry.get('start')}, "
                f"expected {partition.start_sector}"
            )
        if int(entry.get("size", -1)) != partition.size_sectors:
            raise VerificationError(
                f"partition {partition.role} size is {entry.get('size')}, "
                f"expected {partition.size_sectors}"
            )
        if _normalise_type(entry.get("type")) != _expected_type(layout, partition):
            raise VerificationError(
                f"partition {partition.role} type is {entry.get('type')!r}, "
                f"expected {_expected_type(layout, partition)}"
            )
    return {
        "label": table.get("label"),
        "partitions": [
            {
                "start_sector": int(entry.get("start")),
                "size_sectors": int(entry.get("size")),
                "type": entry.get("type"),
            }
            for entry in entries
        ],
    }


def _marker_content(plan, role):
    return (
        "JOSHOS_INSTALL_MARKER=1\n"
        f"JOSHOS_MARKER_ROLE={role}\n"
        f"JOSHOS_PLAN_SCHEMA={plan.get('schema_version')}\n"
        f"JOSHOS_BOOT_MODE={plan.get('boot_mode')}\n"
        f"JOSHOS_ROOT_FILESYSTEM={plan.get('root_filesystem')}\n"
        f"JOSHOS_TARGET_REF={(plan.get('target') or {}).get('path')}\n"
    )


def _prepare_markers(layout, workdir):
    prepared = {}
    for partition in layout.partitions:
        if partition.role == "root":
            destination = Path(workdir) / "root-marker"
            (destination / "etc").mkdir(parents=True, exist_ok=True)
            marker = destination / "etc" / "josh-os-install-marker"
            marker.write_text(_marker_content(layout.plan, "root"), encoding="utf-8")
            prepared["root"] = {
                "path": ROOT_MARKER_PATH,
                "source": marker,
                "content": marker.read_text(encoding="utf-8"),
            }
        elif partition.role == "efi-system":
            marker = Path(workdir) / "esp-marker.txt"
            marker.write_text(_marker_content(layout.plan, "efi-system"), encoding="utf-8")
            prepared["efi-system"] = {
                "path": ESP_MARKER_PATH,
                "source": marker,
                "content": marker.read_text(encoding="utf-8"),
            }
    return prepared


def _write_partition_table(layout, image_path):
    script = _partition_script(layout)
    run_tool(
        ["sfdisk", "--quiet", "--no-act", "--no-reread", image_path],
        input_text=script,
    )
    run_tool(
        ["sfdisk", "--quiet", "--no-reread", image_path],
        input_text=script,
    )


def _create_filesystems(layout, image_path, markers):
    for partition in layout.partitions:
        if partition.role == "efi-system":
            block_count_kib = partition.size_bytes // 1024
            run_tool([
                "mkfs.fat", "-F", "32", "-s", "8", "-I", "-n", "JOSHOS_ESP",
                "-h", str(partition.start_sector),
                "--offset", str(partition.start_sector),
                image_path,
                str(block_count_kib),
            ])
            run_tool(
                ["mcopy", "-o", "-i", f"{image_path}@@{partition.start_bytes}",
                 str(markers["efi-system"]["source"]), "::" + ESP_MARKER_PATH],
                extra_env={"MTOOLS_SKIP_CHECK": "1"},
            )
        elif partition.role == "root":
            block_count = partition.size_bytes // 4096
            staging = markers["root"]["source"].parents[1]
            run_tool([
                "mke2fs", "-t", "ext4", "-F", "-q", "-b", "4096",
                "-L", "JOSHOS_ROOT",
                "-E", f"offset={partition.start_bytes},root_owner=0:0",
                "-d", str(staging),
                image_path,
                str(block_count),
            ])
        elif partition.role == "bios-boot":
            # No filesystem is placed in the BIOS boot partition in this slice.
            continue


def _extract_partition(image_path, partition, destination):
    run_tool([
        "dd", f"if={image_path}", f"of={destination}",
        "bs=4M", "iflag=skip_bytes,count_bytes",
        f"skip={partition.start_bytes}", f"count={partition.size_bytes}",
        "conv=sparse", "status=none",
    ])


def _verify_filesystems(layout, image_path, markers, workdir):
    checks = {"filesystems": {}, "payload_markers": {}, "fsck": {}}
    for partition in layout.partitions:
        if partition.role == "efi-system":
            completed = run_tool(
                ["mtype", "-i", f"{image_path}@@{partition.start_bytes}",
                 "::" + ESP_MARKER_PATH],
                extra_env={"MTOOLS_SKIP_CHECK": "1"},
            )
            if completed.stdout != markers["efi-system"]["content"]:
                raise VerificationError("EFI System Partition marker content did not verify")
            esp_slice = Path(workdir) / "efi-partition.raw"
            _extract_partition(image_path, partition, esp_slice)
            fsck = run_tool(["fsck.fat", "-n", str(esp_slice)])
            if "Warning" in fsck.stdout or "Warning" in fsck.stderr:
                raise VerificationError("EFI System Partition fsck reported warnings")
            checks["fsck"]["efi-system"] = "ok"
            esp_slice.unlink()
            checks["filesystems"]["efi-system"] = "ok"
            checks["payload_markers"]["efi-system"] = "ok"
        elif partition.role == "root":
            slice_path = Path(workdir) / "root-partition.raw"
            _extract_partition(image_path, partition, slice_path)
            run_tool(["e2fsck", "-fn", str(slice_path)])
            completed = run_tool([
                "debugfs", "-R", "cat " + ROOT_MARKER_PATH, str(slice_path),
            ])
            if completed.stdout != markers["root"]["content"]:
                raise VerificationError("root filesystem marker content did not verify")
            checks["filesystems"]["root"] = "ok"
            checks["payload_markers"]["root"] = "ok"
            checks["fsck"]["root"] = "ok"
            slice_path.unlink()
    return checks


def _base_report(layout, image_info, mode):
    if mode == "install-bootloader":
        deferred = [
            "full OS or package installation",
            "first boot, account setup and persistence verification",
            "physical installation",
        ]
    else:
        deferred = [
            "bootloader installation and boot-entry creation",
            "package installation or archinstall execution",
            "first boot, account setup and persistence verification",
            "physical installation",
        ]
    return {
        "schema_version": SCHEMA_VERSION,
        "tool": TOOL_NAME,
        "status": "verified",
        "dry_run": False,
        "mode": mode,
        "operations_performed": mode in ("apply", "install-bootloader"),
        "image": {
            "path": image_info["resolved"],
            "size_bytes": layout.target_size_bytes,
            "format": "raw",
        },
        "plan": {
            "target_ref": layout.target_ref,
            "boot_mode": layout.boot_mode,
            "partition_table": layout.partition_table,
            "root_filesystem": layout.root_filesystem,
        },
        "layout": [
            {
                "number": partition.number,
                "role": partition.role,
                "start_bytes": partition.start_bytes,
                "size_bytes": partition.size_bytes,
                "start_sector": partition.start_sector,
                "size_sectors": partition.size_sectors,
                "filesystem": partition.filesystem,
            }
            for partition in layout.partitions
        ],
        "partition_table": None,
        "markers": {},
        "verification": {},
        "steps": [],
        "deferred": deferred,
    }


def _marker_report(markers):
    result = {}
    for role, marker in markers.items():
        result[role] = {
            "path": marker["path"],
            "content": marker["content"],
            "sha256": hashlib.sha256(
                marker["content"].encode("utf-8")).hexdigest(),
        }
    return result


def _verify_existing(plan, layout, image_info, mode):
    table_json = _read_partition_table(image_info["resolved"])
    partition_summary = _verify_partition_table(layout, table_json)
    markers = {}
    for partition in layout.partitions:
        if partition.role == "root":
            markers["root"] = {
                "path": ROOT_MARKER_PATH,
                "content": _marker_content(plan, "root"),
            }
        elif partition.role == "efi-system":
            markers["efi-system"] = {
                "path": ESP_MARKER_PATH,
                "content": _marker_content(plan, "efi-system"),
            }
    with tempfile.TemporaryDirectory(prefix="josh-installer-verify-") as workdir:
        checks = _verify_filesystems(layout, image_info["resolved"], markers, workdir)
    report = _base_report(layout, image_info, mode)
    report["partition_table"] = partition_summary
    report["markers"] = _marker_report(markers)
    report["verification"] = {
        "partition_table": "ok",
        "filesystems": checks["filesystems"],
        "payload_markers": checks["payload_markers"],
        "fsck": checks["fsck"],
    }
    return report


def _validate_boot_file(path, description):
    try:
        raw = os.fspath(path)
    except TypeError as exc:
        raise GuardError(f"{description} path is invalid") from exc
    if not isinstance(raw, str) or not raw or "\x00" in raw:
        raise GuardError(f"{description} path is empty or invalid")
    try:
        st = os.stat(raw)
    except OSError as exc:
        raise GuardError(f"{description} is missing or unreadable: {raw}") from exc
    if not stat.S_ISREG(st.st_mode):
        raise GuardError(f"{description} must be a regular file: {raw}")
    if st.st_size <= 0:
        raise GuardError(f"{description} is empty: {raw}")
    return raw, st.st_size


def _read_prefix(path, count):
    with open(path, "rb") as handle:
        return handle.read(count)


def _sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _limine_kernel_install_path(text):
    if not re.search(r"^\s*protocol:\s*limine\s*$", text, re.MULTILINE):
        raise GuardError("Limine config has no 'protocol: limine' boot entry")
    matches = re.findall(r"^\s*path:\s*boot\(\):(/\S+)\s*$", text, re.MULTILINE)
    if not matches:
        raise GuardError("Limine config has no boot(): kernel path")
    unique = set(matches)
    if len(unique) != 1:
        raise GuardError("Limine config must select exactly one kernel path")
    install_path = unique.pop()
    parts = install_path.split("/")
    if any(part in ("", ".", "..") for part in parts[1:]):
        raise GuardError(f"unsafe kernel install path in Limine config: {install_path}")
    if not install_path.startswith("/boot/"):
        raise GuardError("kernel install path must be under /boot/")
    if install_path == LIMINE_CONFIG_INSTALL_PATH or install_path == "/boot/limine":
        raise GuardError("kernel install path collides with the Limine config path")
    return install_path


def _validate_boot_artifacts(limine_efi, limine_config, kernel):
    efi_path, efi_size = _validate_boot_file(limine_efi, "Limine EFI binary")
    if _read_prefix(efi_path, 2) != b"MZ":
        raise GuardError("Limine EFI binary does not start with the MZ executable header")
    config_path, config_size = _validate_boot_file(limine_config, "Limine config")
    try:
        config_text = Path(config_path).read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as exc:
        raise GuardError(f"could not read Limine config: {exc}") from exc
    kernel_install_path = _limine_kernel_install_path(config_text)
    kernel_path, kernel_size = _validate_boot_file(kernel, "kernel payload")
    header = _read_prefix(kernel_path, 64)
    if len(header) < 64 or header[:4] != b"\x7fELF":
        raise GuardError("kernel payload is not an ELF file")
    if header[4] != 2 or header[5] != 1:
        raise GuardError("kernel payload must be 64-bit little-endian ELF")
    if int.from_bytes(header[16:18], "little") not in (2, 3):
        raise GuardError("kernel payload must be an executable ELF image")
    if int.from_bytes(header[18:20], "little") != 0x3E:
        raise GuardError("kernel payload must be x86-64")
    return {
        "efi": {"path": efi_path, "size_bytes": efi_size, "sha256": _sha256_file(efi_path)},
        "config": {
            "path": config_path,
            "size_bytes": config_size,
            "sha256": _sha256_file(config_path),
            "text": config_text,
        },
        "kernel": {
            "path": kernel_path,
            "size_bytes": kernel_size,
            "sha256": _sha256_file(kernel_path),
        },
        "kernel_install_path": kernel_install_path,
    }


def _esp_directory_exists(image_path, offset, fat_path):
    completed = run_tool(
        ["mdir", "-i", f"{image_path}@@{offset}", "::" + fat_path],
        extra_env={"MTOOLS_SKIP_CHECK": "1"}, check=False,
    )
    return completed.returncode == 0


def _ensure_esp_directory(image_path, offset, fat_path):
    if not fat_path or fat_path == "/":
        return
    parent = fat_path.rsplit("/", 1)[0]
    if parent:
        _ensure_esp_directory(image_path, offset, parent)
    if not _esp_directory_exists(image_path, offset, fat_path):
        run_tool(
            ["mmd", "-i", f"{image_path}@@{offset}", "::" + fat_path],
            extra_env={"MTOOLS_SKIP_CHECK": "1"},
        )


def _copy_to_esp(image_path, offset, source, fat_path):
    parent = fat_path.rsplit("/", 1)[0]
    if parent:
        _ensure_esp_directory(image_path, offset, parent)
    run_tool(
        ["mcopy", "-o", "-i", f"{image_path}@@{offset}", str(source), "::" + fat_path],
        extra_env={"MTOOLS_SKIP_CHECK": "1"},
    )


def _copy_from_esp(image_path, offset, fat_path, destination):
    run_tool(
        ["mcopy", "-o", "-i", f"{image_path}@@{offset}", "::" + fat_path, str(destination)],
        extra_env={"MTOOLS_SKIP_CHECK": "1"},
    )


def install_bootloader(plan, image_path, confirm_image_path, *, limine_efi, limine_config,
                       kernel, bootloader="limine-uefi"):
    """Install the Limine UEFI bootloader, config and kernel on a prepared image."""
    _require(bootloader == "limine-uefi",
             f"unsupported bootloader {bootloader!r}; only limine-uefi is implemented")
    layout = validate_plan(plan)
    _require(layout.boot_mode == "uefi",
             "this bootloader slice supports UEFI/GPT plans only; legacy BIOS remains deferred")
    _require(layout.partition_table == "gpt",
             "UEFI bootloader installation requires a GPT plan")
    try:
        image_text = os.fspath(image_path)
        confirm_text = os.fspath(confirm_image_path)
    except TypeError as exc:
        raise GuardError("disposable image and confirmation paths must be strings") from exc
    _require(confirm_text == image_text,
             "pass --confirm-disposable-image with the exact --disposable-image path")
    image_info = validate_image_target(image_path, layout.target_size_bytes, writable=True)
    _require_tools(BOOTLOADER_TOOLS)
    _qemu_image_info(image_info["resolved"], layout.target_size_bytes)
    artifacts = _validate_boot_artifacts(limine_efi, limine_config, kernel)
    esp = next((partition for partition in layout.partitions
                if partition.role == "efi-system"), None)
    _require(esp is not None, "validated plan has no EFI System Partition")
    total_size = sum(artifacts[key]["size_bytes"] for key in ("efi", "config", "kernel"))
    _require(total_size <= esp.size_bytes - 8 * MIB,
             "bootloader artifacts do not fit in the EFI System Partition")
    precheck = _verify_existing(plan, layout, image_info, "bootloader-precheck")
    validate_image_target(image_info["resolved"], layout.target_size_bytes, writable=True)

    install_paths = {
        "efi": LIMINE_EFI_INSTALL_PATH,
        "config": LIMINE_CONFIG_INSTALL_PATH,
        "kernel": artifacts["kernel_install_path"],
    }
    with tempfile.TemporaryDirectory(prefix="josh-installer-bootload-") as workdir:
        for key in ("efi", "config", "kernel"):
            _copy_to_esp(
                image_info["resolved"], esp.start_bytes,
                artifacts[key]["path"], install_paths[key],
            )
        for key in ("efi", "config", "kernel"):
            destination = Path(workdir) / (key + ".installed")
            _copy_from_esp(
                image_info["resolved"], esp.start_bytes,
                install_paths[key], destination,
            )
            if destination.stat().st_size != artifacts[key]["size_bytes"]:
                raise VerificationError(f"installed {key} size did not verify")
            if _sha256_file(destination) != artifacts[key]["sha256"]:
                raise VerificationError(f"installed {key} content did not verify")

    table_json = _read_partition_table(image_info["resolved"])
    partition_summary = _verify_partition_table(layout, table_json)
    completed = run_tool(
        ["mtype", "-i", f"{image_info['resolved']}@@{esp.start_bytes}",
         "::" + ESP_MARKER_PATH],
        extra_env={"MTOOLS_SKIP_CHECK": "1"},
    )
    if completed.stdout != _marker_content(plan, "efi-system"):
        raise VerificationError("ESP payload marker did not verify after bootloader install")

    report = _base_report(layout, image_info, "install-bootloader")
    report["partition_table"] = partition_summary
    report["markers"] = precheck["markers"]
    report["verification"] = {
        "partition_table": "ok",
        "filesystems": precheck["verification"]["filesystems"],
        "payload_markers": precheck["verification"]["payload_markers"],
        "fsck": precheck["verification"]["fsck"],
        "bootloader_files": "ok",
    }
    report["bootloader"] = {
        "name": bootloader,
        "boot_entry": "UEFI fallback \\EFI\\BOOT\\BOOTX64.EFI",
        "efi": {"path": LIMINE_EFI_INSTALL_PATH,
                "sha256": artifacts["efi"]["sha256"],
                "size_bytes": artifacts["efi"]["size_bytes"]},
        "config": {"path": LIMINE_CONFIG_INSTALL_PATH,
                   "sha256": artifacts["config"]["sha256"],
                   "size_bytes": artifacts["config"]["size_bytes"]},
        "kernel": {"path": artifacts["kernel_install_path"],
                   "sha256": artifacts["kernel"]["sha256"],
                   "size_bytes": artifacts["kernel"]["size_bytes"]},
    }
    report["steps"] = [
        {"step": "verify_prepared_image", "tool": "sfdisk/mtype/debugfs/e2fsck", "ok": True},
        {"step": "install_limine_uefi", "tool": "mmd/mcopy", "ok": True},
        {"step": "verify_bootloader_files", "tool": "mcopy", "ok": True},
    ]
    return report


def execute_plan(plan, image_path, confirm_image_path, *, workdir=None):
    """Partition, format, mark and verify one explicitly confirmed disposable image."""
    layout = validate_plan(plan)
    try:
        image_text = os.fspath(image_path)
        confirm_text = os.fspath(confirm_image_path)
    except TypeError as exc:
        raise GuardError("disposable image and confirmation paths must be strings") from exc
    _require(confirm_text == image_text,
             "pass --confirm-disposable-image with the exact --disposable-image path")
    image_info = validate_image_target(image_path, layout.target_size_bytes, writable=True)
    _require_tools(APPLY_TOOLS)
    _qemu_image_info(image_info["resolved"], layout.target_size_bytes)

    temporary = None
    if workdir is None:
        temporary = tempfile.TemporaryDirectory(prefix="josh-installer-execute-")
        workdir = temporary.name
    try:
        markers = _prepare_markers(layout, workdir)
        steps = []
        validate_image_target(image_info["resolved"], layout.target_size_bytes, writable=True)
        _write_partition_table(layout, image_info["resolved"])
        steps.append({"step": "create_partition_table", "tool": "sfdisk", "ok": True})
        table_json = _read_partition_table(image_info["resolved"])
        partition_summary = _verify_partition_table(layout, table_json)
        steps.append({"step": "verify_partition_table", "tool": "sfdisk", "ok": True})
        validate_image_target(image_info["resolved"], layout.target_size_bytes, writable=True)
        _create_filesystems(layout, image_info["resolved"], markers)
        steps.append({"step": "create_filesystems", "tool": "mke2fs/mkfs.fat/mcopy", "ok": True})
        with tempfile.TemporaryDirectory(prefix="josh-installer-verify-") as verify_dir:
            checks = _verify_filesystems(layout, image_info["resolved"], markers, verify_dir)
        steps.append({"step": "verify_filesystems_and_markers", "tool": "mtype/debugfs/e2fsck", "ok": True})

        report = _base_report(layout, image_info, "apply")
        report["partition_table"] = partition_summary
        report["markers"] = _marker_report(markers)
        report["verification"] = {
            "partition_table": "ok",
            "filesystems": checks["filesystems"],
            "payload_markers": checks["payload_markers"],
            "fsck": checks["fsck"],
        }
        report["steps"] = steps
        return report
    finally:
        if temporary is not None:
            temporary.cleanup()


def verify_plan(plan, image_path):
    """Read-only verification of an image against a validated plan."""
    layout = validate_plan(plan)
    image_info = validate_image_target(image_path, layout.target_size_bytes, writable=False)
    _require_tools(VERIFY_TOOLS)
    _qemu_image_info(image_info["resolved"], layout.target_size_bytes)
    return _verify_existing(plan, layout, image_info, "verify")


def _format_bytes(value):
    for unit, size in (("TiB", 1024 ** 4), ("GiB", 1024 ** 3), ("MiB", 1024 ** 2), ("KiB", 1024)):
        if value >= size:
            return f"{value / size:.1f} {unit}"
    return f"{value} B"


def summarize(report):
    lines = ["JoshOS installer executor - DISPOSABLE RAW IMAGE ONLY"]
    lines.append(
        f"Image: {report['image']['path']} ({_format_bytes(report['image']['size_bytes'])}, raw)"
    )
    lines.append(
        f"Plan: {report['plan']['target_ref']} {report['plan']['boot_mode']} "
        f"{report['plan']['partition_table']} {report['plan']['root_filesystem']}"
    )
    if report["mode"] == "apply":
        lines.append("Executed: partition table, filesystems, payload markers (disposable image only)")
    elif report["mode"] == "install-bootloader":
        lines.append("Executed: Limine UEFI bootloader, config and kernel payload (disposable image only)")
    else:
        lines.append("Verified read-only; no image changes performed")
    for partition in report["layout"]:
        filesystem = partition["filesystem"] or "no filesystem"
        lines.append(
            f"  partition {partition['number']}: {partition['role']} "
            f"{_format_bytes(partition['size_bytes'])} {filesystem}"
        )
    if report.get("bootloader"):
        bootloader = report["bootloader"]
        lines.append(f"Bootloader: {bootloader['name']} at {bootloader['boot_entry']}")
        for role in ("efi", "config", "kernel"):
            item = bootloader[role]
            lines.append(f"  {role}: {item['path']} sha256={item['sha256']}")
    if report.get("markers"):
        for role, marker in report["markers"].items():
            lines.append(
                f"Marker verified: {role} {marker['path']} sha256={marker['sha256']}"
            )
    if report["mode"] == "install-bootloader":
        lines.append("Deferred: OS packages, first boot/account/persistence, physical installation")
    else:
        lines.append("Deferred: bootloader, OS packages, first boot, physical installation")
    return "\n".join(lines)


def _build_parser():
    parser = argparse.ArgumentParser(
        description=(
            "Guarded Josh OS installer plan executor. Only operates on an explicitly "
            "confirmed disposable raw regular-file VM image; never on a block device."
        ),
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    apply_parser = subparsers.add_parser(
        "apply", help="partition, format and mark a confirmed disposable raw image")
    apply_parser.add_argument("--plan", required=True, help="validated planner JSON plan")
    apply_parser.add_argument("--disposable-image", required=True, metavar="PATH",
                              help="generated raw VM disk image file (never a block device)")
    apply_parser.add_argument("--confirm-disposable-image", required=True, metavar="PATH",
                              help="repeat the exact --disposable-image path")
    apply_parser.add_argument("--json-out", metavar="FILE",
                              help="write the execution report to FILE ('-' for stdout; default: stdout)")

    bootloader_parser = subparsers.add_parser(
        "install-bootloader",
        help="install a UEFI Limine bootloader, config and kernel on a prepared disposable image")
    bootloader_parser.add_argument("--plan", required=True, help="validated planner JSON plan")
    bootloader_parser.add_argument("--disposable-image", required=True, metavar="PATH",
                                   help="prepared raw VM disk image file (never a block device)")
    bootloader_parser.add_argument("--confirm-disposable-image", required=True, metavar="PATH",
                                   help="repeat the exact --disposable-image path")
    bootloader_parser.add_argument("--bootloader", choices=("limine-uefi",), default="limine-uefi",
                                   help="bootloader implementation to install (default: limine-uefi)")
    bootloader_parser.add_argument("--limine-efi", required=True, metavar="FILE",
                                   help="Limine BOOTX64.EFI binary")
    bootloader_parser.add_argument("--limine-config", required=True, metavar="FILE",
                                   help="Limine limine.conf with a protocol: limine boot entry")
    bootloader_parser.add_argument("--kernel", required=True, metavar="FILE",
                                   help="ELF64 x86-64 kernel payload referenced by the Limine config")
    bootloader_parser.add_argument("--json-out", metavar="FILE",
                                   help="write the execution report to FILE ('-' for stdout; default: stdout)")

    verify_parser = subparsers.add_parser(
        "verify", help="read-only verification of a disposable raw image against a plan")
    verify_parser.add_argument("--plan", required=True, help="validated planner JSON plan")
    verify_parser.add_argument("--disposable-image", required=True, metavar="PATH",
                               help="generated raw VM disk image file (never a block device)")
    verify_parser.add_argument("--json-out", metavar="FILE",
                               help="write the verification report to FILE ('-' for stdout; default: stdout)")
    return parser


def _write_report(report, json_out):
    output = json.dumps(report, indent=2) + "\n"
    if json_out and json_out != "-":
        try:
            Path(json_out).write_text(output, encoding="utf-8")
        except OSError as exc:
            raise ExecutionError(f"could not write report {json_out}: {exc}") from exc
    else:
        sys.stdout.write(output)
    sys.stderr.write(summarize(report) + "\n")


def main(argv=None):
    args = _build_parser().parse_args(argv)
    try:
        protected_paths = [args.plan, args.disposable_image]
        for attribute in ("limine_efi", "limine_config", "kernel"):
            value = getattr(args, attribute, None)
            if value:
                protected_paths.append(value)
        if args.json_out and args.json_out != "-":
            _validate_report_output(
                args.json_out,
                protected_paths=tuple(protected_paths),
            )
        plan = load_plan(args.plan)
        if args.command == "apply":
            report = execute_plan(
                plan,
                args.disposable_image,
                args.confirm_disposable_image,
            )
        elif args.command == "install-bootloader":
            report = install_bootloader(
                plan,
                args.disposable_image,
                args.confirm_disposable_image,
                limine_efi=args.limine_efi,
                limine_config=args.limine_config,
                kernel=args.kernel,
                bootloader=args.bootloader,
            )
        else:
            report = verify_plan(plan, args.disposable_image)
        _write_report(report, args.json_out)
    except GuardError as exc:
        print(f"installer-executor: REFUSED: {exc}", file=sys.stderr)
        return EXIT_REFUSED
    except (ExecutionError, OSError) as exc:
        print(f"installer-executor: FAILED: {exc}", file=sys.stderr)
        return EXIT_ERROR
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
