#!/usr/bin/env python3
"""Create a local, offline, redacted Josh OS support export.

The export reads a fixed allowlist of system sources. It never calls the
network, never walks home directories and never reads kernel/device serial
files. Journal excerpts are filtered to graphics/input diagnostics; sensitive
lines are dropped and remaining identifiers are redacted before packaging.
Review the README and excerpts before sharing the archive.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path
from typing import Dict, Iterable, List, Mapping, Optional

_MODULE_DIR = Path(__file__).resolve().parent
if str(_MODULE_DIR) not in sys.path:
    sys.path.insert(0, str(_MODULE_DIR))

from stability_checks import collect as collect_stability_checks

EXPORT_VERSION = 1
BUILD_KEYS = ("NAME", "STAGE", "BUILD", "PARRISSCAN", "SOURCE_DATE_EPOCH")
MEMORY_KEYS = (
    "MemTotal",
    "MemFree",
    "MemAvailable",
    "SwapTotal",
    "SwapFree",
    "SwapCached",
)
DMI_FILES = (
    "sys_vendor",
    "product_name",
    "product_version",
    "board_vendor",
    "board_name",
    "bios_vendor",
    "bios_version",
)
SESSION_ENV_KEYS = (
    "XDG_SESSION_TYPE",
    "XDG_CURRENT_DESKTOP",
    "WAYLAND_DISPLAY",
    "DISPLAY",
    "WLR_RENDERER",
    "WLR_NO_HARDWARE_CURSORS",
    "LIBGL_ALWAYS_SOFTWARE",
    "JOSH_SAFE_GRAPHICS",
    "MOZ_ENABLE_WAYLAND",
)
KERNEL_PARAM_SCALARS = (
    "i915",
    "nouveau",
    "amdgpu",
    "radeon",
)

URL_RE = re.compile(r"https?://[^\s<>\"']+", re.IGNORECASE)
EMAIL_RE = re.compile(r"\b[A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}\b")
UUID_RE = re.compile(r"\b[0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}\b")
MAC_RE = re.compile(r"(?i)\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b")
IPV4_RE = re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b")
IPV6_RE = re.compile(
    r"(?i)(?:\b(?:[0-9a-f]{1,4}:){3,}[0-9a-f]{1,4}\b|\b(?:[0-9a-f]{1,4}:){1,7}:|::(?:[0-9a-f]{1,4}:){0,6}[0-9a-f]{1,4}\b)"
)
LOCAL_PATH_RE = re.compile(
    r"(?<!\S)/(?:home|root|media|mnt|run/user|Users)/[^\s,;:)\]]+"
)
SENSITIVE_ASSIGN_RE = re.compile(
    r"(?i)\b(serial(?:_number| number| no\.|#)?|uniq|machine-id|uuid|product_uuid|"
    r"system_uuid|password|passwd|secret|token|api[_-]?key|access[_-]?key|"
    r"private[_-]?key|authorization|cookie|credential)\b\s*[:=]\s*"
    r"(\"[^\"]*\"|'[^']*'|\S+)"
)
LONG_TOKEN_RE = re.compile(
    r"(?<![A-Za-z0-9])(?:[A-Za-z0-9+/]{24,}={0,2}|[A-Fa-f0-9]{20,})(?![A-Za-z0-9])"
)

JOURNAL_SENSITIVE_RE = re.compile(
    r"(?i)(\bpassword\b|\bpasswd\b|\bsecret\b|\btoken\b|\bauthorization\b|"
    r"\bcookie\b|\bcredential\b|private key|\bserial\b|\buniq\s*[:=]|"
    r"\bmachine-id\b|\bproduct_uuid\b|\bsystem_uuid\b|\bssid\b|\bpassphrase\b|"
    r"BEGIN [A-Z ]*PRIVATE KEY|/home/|/root/|/media/|/mnt/|/run/user/|"
    r"/Users/|file://)"
)
KERNEL_JOURNAL_RE = re.compile(
    r"(?i)(\bdrm\b|i915|i965|amdgpu|nouveau|nvidia|radeon|modeset|\bkms\b|"
    r"wayland|\bwlr\b|pixman|renderer|\bgpu\b|\bhid\b|\binput\b|\busb\b|"
    r"libinput|evdev|\bsnd_|audio|\bhda\b|\bsof\b|\boom\b|out of memory|"
    r"killed process|segfault|crash|panic|firmware|microcode|JOSHOS_)"
)
SESSION_JOURNAL_RE = re.compile(
    r"(?i)(JOSHOS_|labwc|waybar|greetd|josh-theme|compositor|\bdrm\b|renderer|"
    r"pixman|modeset|wayland|\bwlr\b|error|fail|exit|starting)"
)
FIREFOX_JOURNAL_RE = re.compile(
    r"(?i)(error|fail|crash|gpu|render|wayland|\bdrm\b|compositor|oom|out of memory)"
)


def _read_text(path: Path, limit: int = 256 * 1024) -> str:
    try:
        with path.open("r", encoding="utf-8", errors="replace") as handle:
            return handle.read(limit)
    except OSError:
        return ""


def _read_trimmed(path: Path, limit: int = 4096) -> Optional[str]:
    text = _read_text(path, limit).strip()
    return text or None


def _parse_uevent(path: Path) -> Dict[str, str]:
    values: Dict[str, str] = {}
    for line in _read_text(path).splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    return values


def redact_text(value: str, hostname: Optional[str] = None) -> str:
    """Remove common identifiers and personal paths from a single field."""
    text = value
    text = URL_RE.sub("[url]", text)
    text = EMAIL_RE.sub("[email]", text)
    text = UUID_RE.sub("[uuid]", text)
    text = MAC_RE.sub("[mac]", text)
    text = IPV4_RE.sub("[ip]", text)
    text = IPV6_RE.sub("[ip]", text)
    text = LOCAL_PATH_RE.sub("[local-path]", text)
    text = SENSITIVE_ASSIGN_RE.sub(lambda match: f"{match.group(1)}=[redacted]", text)
    text = LONG_TOKEN_RE.sub("[token]", text)
    if hostname and len(hostname) >= 4 and hostname.lower() not in {
        "localhost",
        "archiso",
        "josh-os",
        "joshuos",
    }:
        text = re.sub(
            r"(?i)(?<![A-Za-z0-9])" + re.escape(hostname) + r"(?![A-Za-z0-9])",
            "[hostname]",
            text,
        )
    return text


def _hostname() -> str:
    try:
        return os.uname().nodename
    except (AttributeError, OSError):
        return ""


def _collect_build(root: Path) -> Dict[str, str]:
    values: Dict[str, str] = {}
    for line in _read_text(root / "etc/josh-os-release").splitlines():
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip()
        if key in BUILD_KEYS:
            values[key] = value.strip().strip('"')
    return values


def _collect_memory(root: Path) -> Dict[str, str]:
    values: Dict[str, str] = {}
    for line in _read_text(root / "proc/meminfo").splitlines():
        if ":" not in line:
            continue
        key, value = line.split(":", 1)
        if key.strip() in MEMORY_KEYS:
            values[key.strip()] = value.strip()
    return values


def _collect_cpu(root: Path) -> Dict[str, object]:
    model = None
    vendor = None
    processors = 0
    for line in _read_text(root / "proc/cpuinfo").splitlines():
        if ":" not in line:
            continue
        key, value = line.split(":", 1)
        key = key.strip()
        value = value.strip()
        if key == "processor":
            processors += 1
        elif key == "model name" and model is None:
            model = value
        elif key == "vendor_id" and vendor is None:
            vendor = value
    return {
        "model": redact_text(model or "unknown"),
        "vendor": redact_text(vendor or "unknown"),
        "processors": processors,
    }


def _collect_dmi(root: Path) -> Dict[str, str]:
    result: Dict[str, str] = {}
    for name in DMI_FILES:
        value = _read_trimmed(root / "sys/class/dmi/id" / name)
        if value is not None:
            result[name] = redact_text(value)
    return result


def _collect_pci(root: Path) -> List[Dict[str, Optional[str]]]:
    devices: List[Dict[str, Optional[str]]] = []
    base = root / "sys/bus/pci/devices"
    try:
        entries = sorted(base.iterdir())
    except OSError:
        return devices
    for entry in entries:
        if not entry.is_dir():
            continue
        uevent = _parse_uevent(entry / "uevent")
        device = {
            "address": entry.name,
            "class": _read_trimmed(entry / "class"),
            "vendor": _read_trimmed(entry / "vendor"),
            "device": _read_trimmed(entry / "device"),
            "subsystem_vendor": _read_trimmed(entry / "subsystem_vendor"),
            "subsystem_device": _read_trimmed(entry / "subsystem_device"),
            "driver": uevent.get("DRIVER"),
        }
        devices.append(
            {
                key: redact_text(value) if isinstance(value, str) else value
                for key, value in device.items()
            }
        )
    return devices


def _collect_usb(root: Path) -> List[Dict[str, Optional[str]]]:
    devices: List[Dict[str, Optional[str]]] = []
    base = root / "sys/bus/usb/devices"
    try:
        entries = sorted(base.iterdir())
    except OSError:
        return devices
    fields = (
        "busnum",
        "devnum",
        "idVendor",
        "idProduct",
        "bDeviceClass",
        "bDeviceSubClass",
        "bDeviceProtocol",
        "bConfigurationValue",
        "bNumInterfaces",
        "bInterfaceClass",
        "bInterfaceSubClass",
        "bInterfaceProtocol",
        "bInterfaceNumber",
        "speed",
        "bMaxPower",
        "product",
        "manufacturer",
    )
    for entry in entries:
        if not entry.is_dir():
            continue
        uevent = _parse_uevent(entry / "uevent")
        item: Dict[str, Optional[str]] = {"path": entry.name}
        for name in fields:
            value = _read_trimmed(entry / name)
            if value is not None:
                item[name] = redact_text(value)
        item["driver"] = uevent.get("DRIVER")
        devices.append(item)
    return devices


def _collect_display(root: Path) -> Dict[str, object]:
    cards: List[Dict[str, Optional[str]]] = []
    connectors: List[Dict[str, Optional[str]]] = []
    base = root / "sys/class/drm"
    try:
        entries = sorted(base.iterdir())
    except OSError:
        entries = []
    for entry in entries:
        if not entry.is_dir():
            continue
        if entry.name.startswith("card") and "-" not in entry.name:
            uevent = _parse_uevent(entry / "device/uevent")
            cards.append({"card": entry.name, "driver": uevent.get("DRIVER")})
        elif entry.name.startswith("card") and "-" in entry.name:
            modes = _read_text(entry / "modes").splitlines()
            connectors.append(
                {
                    "connector": entry.name,
                    "status": _read_trimmed(entry / "status"),
                    "enabled": _read_trimmed(entry / "enabled"),
                    "dpms": _read_trimmed(entry / "dpms"),
                    "first_mode": redact_text(modes[0]) if modes else None,
                }
            )
    module_modeset: Dict[str, str] = {}
    for module in KERNEL_PARAM_SCALARS:
        value = _read_trimmed(root / f"sys/module/{module}/parameters/modeset")
        if value is not None:
            module_modeset[module] = redact_text(value)
    return {"cards": cards, "connectors": connectors, "module_modeset": module_modeset}


def _collect_input(root: Path) -> List[Dict[str, Optional[str]]]:
    devices: List[Dict[str, Optional[str]]] = []
    base = root / "sys/class/input"
    try:
        entries = sorted(base.glob("input*"))
    except OSError:
        return devices
    for entry in entries:
        if not entry.is_dir():
            continue
        devices.append(
            {
                "device": entry.name,
                "name": redact_text(_read_trimmed(entry / "name") or "unknown"),
                "bustype": _read_trimmed(entry / "id/bustype"),
                "vendor": _read_trimmed(entry / "id/vendor"),
                "product": _read_trimmed(entry / "id/product"),
                "version": _read_trimmed(entry / "id/version"),
            }
        )
    return devices


def _collect_session() -> Dict[str, str]:
    result: Dict[str, str] = {}
    for key in SESSION_ENV_KEYS:
        if key in os.environ:
            result[key] = redact_text(os.environ[key])
    return result


def _run_journal(args: List[str]) -> str:
    if not shutil.which("journalctl"):
        return ""
    try:
        completed = subprocess.run(
            ["journalctl", *args],
            capture_output=True,
            text=True,
            errors="replace",
            timeout=20,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return completed.stdout


def read_system_journal(root: Path) -> Dict[str, str]:
    """Read only this boot's kernel and relevant session unit logs."""
    if root != Path("/"):
        return {"kernel": "", "session": "", "firefox": ""}
    return {
        "kernel": _run_journal(
            ["-b", "-k", "-n", "2000", "--no-pager", "-o", "cat"]
        ),
        "session": _run_journal(
            [
                "-b",
                "-n",
                "2000",
                "--no-pager",
                "-o",
                "cat",
                "-t",
                "josh-os-session",
                "-t",
                "labwc",
                "-t",
                "greetd",
                "-t",
                "josh-theme",
                "-t",
                "waybar",
            ]
        ),
        "firefox": _run_journal(
            ["-b", "-n", "1000", "--no-pager", "-o", "cat", "-t", "firefox"]
        ),
    }


def _journal_excerpt(
    text: str, pattern: re.Pattern, hostname: str, limit: int = 120
) -> List[str]:
    lines: List[str] = []
    for line in text.splitlines():
        line = line.strip()
        if not line or JOURNAL_SENSITIVE_RE.search(line):
            continue
        if not pattern.search(line):
            continue
        lines.append(redact_text(line[:600], hostname=hostname))
    return lines[-limit:]


def build_report(
    root: Path,
    journal: Optional[Mapping[str, str]] = None,
    stability: bool = True,
) -> Dict[str, object]:
    hostname = _hostname()
    journal = journal or {}
    report: Dict[str, object] = {
        "export_version": EXPORT_VERSION,
        "generated_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "build": _collect_build(root),
        "uname": {
            "system": platform.system(),
            "release": platform.release(),
            "machine": platform.machine(),
        },
        "memory": _collect_memory(root),
        "cpu": _collect_cpu(root),
        "dmi": _collect_dmi(root),
        "kernel_cmdline": redact_text(
            _read_trimmed(root / "proc/cmdline") or "", hostname=hostname
        ),
        "session": _collect_session(),
        "display": _collect_display(root),
        "pci": _collect_pci(root),
        "usb": _collect_usb(root),
        "input": _collect_input(root),
    }
    if stability:
        report["stability"] = collect_stability_checks(root, redact=redact_text)
    return report


def _render_summary(report: Mapping[str, object]) -> str:
    lines = ["Josh OS support summary", "=======================", ""]
    build = report.get("build", {})
    lines.append("Build")
    if build:
        for key in BUILD_KEYS:
            if key in build:
                lines.append(f"  {key}={build[key]}")
    else:
        lines.append("  /etc/josh-os-release unavailable")
    lines.append("")
    uname = report.get("uname", {})
    lines.append("Kernel")
    lines.append(
        f"  {uname.get('system')} {uname.get('release')} {uname.get('machine')}"
    )
    lines.append(f"  cmdline: {report.get('kernel_cmdline') or '(unavailable)'}")
    lines.append("")
    lines.append("Memory")
    memory = report.get("memory", {})
    for key, value in memory.items():
        lines.append(f"  {key}: {value}")
    if not memory:
        lines.append("  unavailable")
    lines.append("")
    cpu = report.get("cpu", {})
    lines.append(f"CPU: {cpu.get('model')} ({cpu.get('processors')} processors)")
    lines.append("")
    dmi = report.get("dmi", {})
    lines.append("Hardware")
    for key, value in dmi.items():
        lines.append(f"  {key}: {value}")
    display = report.get("display", {})
    cards = display.get("cards", [])
    connectors = display.get("connectors", [])
    lines.append("Display")
    for card in cards:
        lines.append(f"  card: {card.get('card')} driver={card.get('driver')}")
    for connector in connectors:
        lines.append(
            "  connector: {connector} status={status} enabled={enabled} dpms={dpms}".format(
                connector=connector.get("connector"),
                status=connector.get("status"),
                enabled=connector.get("enabled"),
                dpms=connector.get("dpms"),
            )
        )
    if not cards and not connectors:
        lines.append("  unavailable")
    lines.append("")
    session = report.get("session", {})
    lines.append("Session environment (whitelisted)")
    for key, value in session.items():
        lines.append(f"  {key}: {value}")
    lines.append("")
    pci = report.get("pci", [])
    lines.append(f"PCI devices: {len(pci)}")
    for device in pci:
        lines.append(
            "  {address} class={class} vendor={vendor} device={device} driver={driver}".format(
                **device
            )
        )
    lines.append("")
    usb = report.get("usb", [])
    lines.append(f"USB entries: {len(usb)}")
    for device in usb:
        lines.append(
            "  {path} id={idVendor}:{idProduct} class={bDeviceClass} driver={driver}".format(
                path=device.get("path"),
                idVendor=device.get("idVendor"),
                idProduct=device.get("idProduct"),
                bDeviceClass=device.get("bDeviceClass"),
                driver=device.get("driver"),
            )
        )
    lines.append("")
    inputs = report.get("input", [])
    lines.append(f"Input devices: {len(inputs)}")
    for device in inputs:
        lines.append(
            "  {device} name={name} id={vendor}:{product}".format(**device)
        )
    lines.append("")
    stability = report.get("stability")
    if stability:
        lines.append(
            f"Stability checks: {stability.get('collector')} schema={stability.get('schemaVersion')}"
        )
        findings = stability.get("findings", [])
        if findings:
            for finding in findings:
                lines.append(
                    f"  [{finding.get('status')}] {finding.get('category')}: {finding.get('title')}"
                )
        else:
            lines.append("  no matching stability findings")
        lines.append(
            "  provenance: {project} @ {commit}".format(
                project=stability.get("provenance", {}).get("project", "unknown"),
                commit=stability.get("provenance", {}).get("commit", "unknown"),
            )
        )
        lines.append("")
    return "\n".join(lines)


def _render_journal(journal: Mapping[str, str]) -> str:
    hostname = _hostname()
    sections = (
        ("kernel", "kernel (graphics/input keywords)", KERNEL_JOURNAL_RE),
        ("session", "josh-os-session / labwc / greetd", SESSION_JOURNAL_RE),
        ("firefox", "firefox", FIREFOX_JOURNAL_RE),
    )
    lines = [
        "Josh OS filtered journal excerpts (current boot)",
        "================================================",
        "Sensitive lines are dropped. URLs, emails, IPs, MACs, UUIDs, local paths and",
        "long tokens are redacted. Review this file before sharing it.",
        "",
    ]
    for key, title, pattern in sections:
        lines.append(f"## {title}")
        excerpt = _journal_excerpt(journal.get(key, ""), pattern, hostname)
        if excerpt:
            lines.extend(excerpt)
        elif not journal.get(key):
            lines.append("(unavailable)")
        else:
            lines.append("(no matching diagnostic lines)")
        lines.append("")
    return "\n".join(lines)


def _render_readme(report: Mapping[str, object]) -> str:
    build = report.get("build", {})
    return "\n".join(
        [
            "Josh OS local support export",
            "============================",
            "",
            "This archive is generated locally and requires no network access.",
            "It reads a fixed allowlist of build, kernel, hardware and session fields,",
            "plus filtered current-boot journal excerpts. It does not read kernel or",
            "device serial files, credential stores, browser profiles or personal files.",
            "",
            "Review summary.txt and journal.txt before sharing. Automatic redaction",
            "reduces identifiers but cannot prove every line is safe; the journal",
            "script drops sensitive-looking lines and redacts URLs, emails, IP",
            "addresses, MAC addresses, UUIDs, local paths and long tokens.",
            "",
            f"Export version: {EXPORT_VERSION}",
            f"Generated: {report.get('generated_at')}",
            f"Build: {build.get('BUILD', '(unavailable)')}",
            "",
            "Files:",
            "  summary.txt   Human-readable build/hardware/display/input/stability summary",
            "  report.json   Machine-readable structured report, including optional stability checks",
            "  journal.txt   Filtered, redacted current-boot excerpts",
            "",
            "No network commands are run and the archive is written with mode 0600.",
            "",
        ]
    )


def create_archive(
    output: Path, report: Mapping[str, object], journal: Mapping[str, str]
) -> None:
    output = output.expanduser()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="josh-support-") as folder:
        root = Path(folder)
        (root / "README.txt").write_text(_render_readme(report), encoding="utf-8")
        (root / "summary.txt").write_text(_render_summary(report), encoding="utf-8")
        (root / "report.json").write_text(
            json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
        (root / "journal.txt").write_text(_render_journal(journal), encoding="utf-8")
        descriptor = os.open(
            os.fspath(output), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600
        )
        try:
            with os.fdopen(descriptor, "wb") as raw:
                with tarfile.open(fileobj=raw, mode="w:gz") as archive:
                    for name in ("README.txt", "summary.txt", "report.json", "journal.txt"):
                        archive.add(root / name, arcname=name)
        except Exception:
            try:
                output.unlink()
            except OSError:
                pass
            raise


def _default_output() -> Path:
    stamp = time.strftime("%Y%m%d-%H%M%S", time.gmtime())
    candidate = Path.cwd() / f"josh-os-support-{stamp}.tar.gz"
    counter = 2
    while candidate.exists():
        candidate = Path.cwd() / f"josh-os-support-{stamp}-{counter}.tar.gz"
        counter += 1
    return candidate


def main(argv: Optional[Iterable[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Create a local redacted Josh OS support export."
    )
    parser.add_argument(
        "--root",
        type=Path,
        default=Path("/"),
        help="root filesystem to inspect (default: /)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        help="output .tar.gz path (default: ./josh-os-support-<time>.tar.gz)",
    )
    parser.add_argument(
        "--no-journal",
        action="store_true",
        help="omit filtered journal excerpts",
    )
    parser.add_argument(
        "--no-stability",
        action="store_true",
        help="omit the optional stability checks section",
    )
    arguments = parser.parse_args(list(argv) if argv is not None else None)
    root = arguments.root
    if root != Path("/") and not root.is_dir():
        parser.error(f"root is not a directory: {root}")
    output = arguments.output or _default_output()
    journal = (
        {"kernel": "", "session": "", "firefox": ""}
        if arguments.no_journal
        else read_system_journal(root)
    )
    report = build_report(root, journal, stability=not arguments.no_stability)
    try:
        create_archive(output, report, journal)
    except FileExistsError:
        parser.error(f"refusing to overwrite existing export: {output}")
    print(f"Josh OS support export written to: {output}")
    print("Local only; review README.txt and journal.txt before sharing.")
    print("Serials, credential stores, browser profiles and personal files are not read.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
