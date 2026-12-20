#!/usr/bin/env python3
"""Read-only Arch stability checks for the Josh OS support export.

Adapted from FedoraCrashDoctor's host_stability_audit.py (MIT licence):

    https://github.com/Parris-Tech-Services/FedoraCrashDoctor
    commit d6a3f64011c4ee3733fd16efc06dd4b54c0e889d
    path   host_stability_audit.py

The adaptation keeps the small finding/evidence shape and bounded, read-only
subprocess approach. RPM, DNF, KDE/Plasma/kscreen, Fedora service names and the
author's host history are intentionally not reused. See
docs/third-party/FedoraCrashDoctor-MIT.txt for the licence notice.

Public API:

    collect(root="/", runner=None, redact=None) -> dict

``root`` is a path-like filesystem root. ``runner`` is an optional callable
``(argv, timeout) -> {"status", "returncode", "output"}``; by default a
subprocess runner is used only when ``root`` is the live root. ``redact`` is an
optional callable ``(text) -> str``; the support export passes its own redactor,
otherwise a conservative built-in fallback is used.

The module only reads allowlisted /proc, /sys and /var/log paths. It never
writes, imports network clients, changes services, runs package managers or
imports personal/employer history.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
from typing import Any, Callable, Optional, Sequence

SCHEMA_VERSION = 1
COLLECTOR = "josh-os-stability-checks"
SAFE_PATH = "/usr/sbin:/usr/bin:/sbin:/bin"
MAX_EVIDENCE_LINES = 12
MAX_LINE_CHARS = 600

PROVENANCE = {
    "project": "FedoraCrashDoctor",
    "repo": "Parris-Tech-Services/FedoraCrashDoctor",
    "commit": "d6a3f64011c4ee3733fd16efc06dd4b54c0e889d",
    "path": "host_stability_audit.py",
    "licence": "MIT",
    "notice": "docs/third-party/FedoraCrashDoctor-MIT.txt",
    "adaptation": "Generic read-only checks for an Arch-based live system; RPM/KDE/Fedora assumptions and host history removed.",
}

LIMITATIONS = [
    "One current-boot snapshot; previous boots, dumps and coredumps are not interpreted.",
    "Filtered journal excerpts are redacted, but absence of messages is not proof of health.",
    "No package manager or desktop-environment assumptions; no RPM/KDE checks.",
    "Read-only and offline: no files are modified, no services are changed and no network is used.",
    "Hardware identifiers are not read directly; sensitive-looking journal lines are dropped.",
]

URL_RE = re.compile(r"https?://[^\s<>\"']+", re.IGNORECASE)
EMAIL_RE = re.compile(r"\b[A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}\b")
UUID_RE = re.compile(
    r"\b[0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}\b"
)
MAC_RE = re.compile(r"(?i)\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b")
IPV4_RE = re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b")
LOCAL_PATH_RE = re.compile(
    r"(?:(?:/home|/Users)/[^\s'\"<>]+|/root/[^\s'\"<>]+|[A-Za-z]:\\Users\\[^\s'\"<>]+)"
)
SENSITIVE_ASSIGN_RE = re.compile(
    r"(?i)\b([A-Z0-9_]*(?:password|passwd|passphrase|token|secret|api[_-]?key|credential)[A-Z0-9_]*)\s*=\s*[^\s'\"]+"
)
LONG_TOKEN_RE = re.compile(r"\b(?:[0-9a-fA-F]{32,}|[A-Za-z0-9_\-]{48,})\b")

# Lines that should never enter evidence even when they match a diagnostic
# pattern. This is deliberately narrower than a general secret scanner.
SENSITIVE_LINE_RE = re.compile(
    r"(?i)(?:"
    r"serial(?:\s*number)?\s*[:=]|serialnumber\s*[:=]|product_uuid|uuid\s*[=:]|"
    r"mac(?:\s*address)?\s*[:=]|ssid\b|passphrase|password|passwd|"
    r"secret|token|api[_-]?key|private key|email\s*[:=]|"
    r"/home/|/Users/|[A-Za-z]:\\Users\\|\\\\[^\\\s]+\\[A-Za-z0-9_$]+|"
    r"ssh-rsa|ssh-ed25519|BEGIN [A-Z ]*PRIVATE KEY"
    r")"
)

DIAGNOSTIC_PATTERNS: dict[str, re.Pattern[str]] = {
    "graphics": re.compile(
        r"(?i)(?:\b(?:i915|amdgpu|nouveau|radeon|drm)\b.{0,120}\b(?:error|fail(?:ed|ure)?|hang|reset)\b|"
        r"GPU HANG|atomic update failure|gpu reset|drm.*\*ERROR\*)"
    ),
    "storage": re.compile(
        r"(?i)(?:\bI/O error\b|\bEXT4-fs(?: error| \([^)]*\): error)|"
        r"\bXFS\b.{0,80}\b(?:error|corrupt)|"
        r"\bBTRFS\b.{0,80}\b(?:error|corrupt)|"
        r"\bnvme\w*:.*\b(?:timeout|reset|error|failed)\b|"
        r"\bata\d*\.\d+:.*\b(?:error|failed)\b|"
        r"\bsd \w+:.*\b(?:error|failed)\b|"
        r"blk_update_request:.*\b(?:I/O )?error\b)"
    ),
    "usb": re.compile(
        r"(?i)(?:\busb \S+:.*\b(?:disconnect|error|failed|reset|not accepting address|descriptor read)\b|"
        r"\busb:.*\b(?:error|failed)\b|\buas_eh\b.*\b(?:error|failed)\b|"
        r"\bxhci_hcd\b.*\b(?:error|failed)\b)"
    ),
    "pcie": re.compile(r"(?i)(?:\bAER:\b.*\berror\b|PCIe Bus Error|PCIe.*\b(?:error|fatal)\b)"),
    "oom": re.compile(
        r"(?i)(?:\bOut of memory\b|\boom-kill\b|\bKilled process\b|"
        r"Memory cgroup out of memory|systemd-oomd.*(?:kill|pressure))"
    ),
}

JOURNAL_CATEGORIES = ("graphics", "storage", "usb", "pcie", "oom")
SERVICE_CHECKS = ("systemd-coredump", "kdump", "systemd-oomd")


def _default_redact(text: str) -> str:
    """Conservative fallback; the support export supplies its richer redactor."""
    text = SENSITIVE_ASSIGN_RE.sub(lambda match: f"{match.group(1)}=[redacted]", text)
    text = URL_RE.sub("[url]", text)
    text = EMAIL_RE.sub("[email]", text)
    text = UUID_RE.sub("[uuid]", text)
    text = MAC_RE.sub("[mac]", text)
    text = IPV4_RE.sub("[ip]", text)
    text = LOCAL_PATH_RE.sub("[path]", text)
    text = LONG_TOKEN_RE.sub("[redacted]", text)
    return text


def _redact(redact: Optional[Callable[[str], str]], text: str) -> str:
    return redact(text) if redact is not None else _default_redact(text)


def _fake_runner(argv: Sequence[str], timeout: int = 15) -> dict[str, Any]:
    return {"status": "not_available", "returncode": 127, "output": ""}


def _subprocess_runner(argv: Sequence[str], timeout: int = 15) -> dict[str, Any]:
    if not argv or shutil.which(argv[0], path=SAFE_PATH) is None:
        return {
            "status": "not_available",
            "returncode": 127,
            "output": f"Not installed: {argv[0] if argv else ''}",
        }
    try:
        completed = subprocess.run(
            list(argv),
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=timeout,
            env={"PATH": SAFE_PATH, "LC_ALL": "C.UTF-8", "LANG": "C.UTF-8"},
            check=False,
        )
    except subprocess.TimeoutExpired:
        return {"status": "timeout", "returncode": 124, "output": ""}
    except OSError:
        return {"status": "error", "returncode": 1, "output": ""}
    return {
        "status": "ok" if completed.returncode == 0 else "error",
        "returncode": completed.returncode,
        "output": completed.stdout or "",
    }


def _runner_for(root: Path, runner: Optional[Callable[..., dict[str, Any]]]) -> Callable[..., dict[str, Any]]:
    if runner is not None:
        return runner
    if root != Path("/"):
        return _fake_runner
    return _subprocess_runner


def _read_text(root: Path, relative: str, limit: int = 128 * 1024) -> str:
    try:
        data = (root / relative).read_bytes()[:limit]
    except OSError:
        return ""
    return data.decode("utf-8", errors="replace")


def _parse_psi(text: str) -> dict[str, dict[str, float]]:
    result: dict[str, dict[str, float]] = {}
    for line in text.splitlines():
        match = re.match(
            r"^(some|full)\s+avg10=([0-9.]+)\s+avg60=([0-9.]+)\s+avg300=([0-9.]+)\s+total=([0-9]+)$",
            line.strip(),
        )
        if not match:
            continue
        result[match.group(1)] = {
            "avg10": float(match.group(2)),
            "avg60": float(match.group(3)),
            "avg300": float(match.group(4)),
            "total": int(match.group(5)),
        }
    return result


def _parse_meminfo(text: str) -> dict[str, int]:
    result: dict[str, int] = {}
    for line in text.splitlines():
        bits = line.split()
        if len(bits) >= 2 and bits[0].endswith(":") and bits[1].isdigit():
            result[bits[0][:-1]] = int(bits[1])
    return result


def _swap_facts(root: Path) -> tuple[int, bool]:
    lines = _read_text(root, "proc/swaps").splitlines()
    entries = [line.split() for line in lines[1:] if line.strip()]
    return len(entries), any(len(row) >= 2 and "zram" in row[0] for row in entries)


def _kernel_flags(root: Path) -> dict[str, bool]:
    cmdline = _read_text(root, "proc/cmdline").split()
    return {
        "josh_safegraphics": "josh.safegraphics=1" in cmdline,
        "nomodeset": "nomodeset" in cmdline,
    }


def _drm_facts(root: Path) -> tuple[list[str], int, int, bool]:
    base = root / "sys/class/drm"
    if not base.is_dir():
        return [], 0, 0, False
    drivers: set[str] = set()
    cards = 0
    connected = 0
    for entry in sorted(base.iterdir()):
        if not entry.is_dir() or not entry.name.startswith("card"):
            continue
        if entry.name.startswith("card") and entry.name[4:].isdigit():
            cards += 1
            uevent = _read_text(root, f"sys/class/drm/{entry.name}/device/uevent")
            for line in uevent.splitlines():
                if line.startswith("DRIVER=") and line[7:].strip():
                    drivers.add(line[7:].strip())
        status = _read_text(root, f"sys/class/drm/{entry.name}/status").strip().lower()
        if status == "connected":
            connected += 1
    return sorted(drivers), cards, connected, True


def _service_state(run: Callable[..., dict[str, Any]], name: str) -> dict[str, str]:
    active = run(["systemctl", "is-active", name], 10)
    enabled = run(["systemctl", "is-enabled", name], 10)
    return {
        "active": (active.get("output") or "").strip() or "unknown",
        "enabled": (enabled.get("output") or "").strip() or "unknown",
    }


def _journal_facts(
    run: Callable[..., dict[str, Any]],
) -> tuple[str, dict[str, dict[str, Any]]]:
    # -o cat removes timestamps and hostnames; -n bounds input on long boots.
    result = run(["journalctl", "-b", "-k", "-n", "2000", "--no-pager", "-o", "cat"], 20)
    categories: dict[str, dict[str, Any]] = {
        name: {"count": 0, "lines": []} for name in JOURNAL_CATEGORIES
    }
    status = result.get("status", "error")
    if status != "ok":
        return status, categories
    for line in (result.get("output") or "").splitlines():
        if SENSITIVE_LINE_RE.search(line):
            continue
        for name in JOURNAL_CATEGORIES:
            if DIAGNOSTIC_PATTERNS[name].search(line):
                entry = categories[name]
                entry["count"] += 1
                if len(entry["lines"]) < MAX_EVIDENCE_LINES:
                    entry["lines"].append(line.strip())
                break
    return status, categories


def _evidence(lines: Sequence[str], redact: Optional[Callable[[str], str]]) -> list[str]:
    result: list[str] = []
    for line in lines:
        if not line or SENSITIVE_LINE_RE.search(line):
            continue
        result.append(_redact(redact, line)[:MAX_LINE_CHARS])
        if len(result) >= MAX_EVIDENCE_LINES:
            break
    return result


def _finding(
    finding_id: str,
    category: str,
    title: str,
    status: str,
    evidence: list[str],
    recommended_action: str,
) -> dict[str, Any]:
    return {
        "id": finding_id,
        "category": category,
        "title": title,
        "status": status,
        "evidence": evidence,
        "recommended_action": recommended_action,
    }


def collect(
    root: os.PathLike[str] | str = "/",
    *,
    runner: Optional[Callable[..., dict[str, Any]]] = None,
    redact: Optional[Callable[[str], str]] = None,
) -> dict[str, Any]:
    """Collect a read-only, JSON-serialisable stability evidence snapshot."""
    root_path = Path(root)
    run = _runner_for(root_path, runner)
    findings: list[dict[str, Any]] = []

    kernel = _read_text(root_path, "proc/version").strip()
    flags = _kernel_flags(root_path)
    host = {
        "kernel": _redact(redact, kernel[:240]) if kernel else None,
        "graphics_flags": flags,
    }

    meminfo = _parse_meminfo(_read_text(root_path, "proc/meminfo"))
    psi_memory = _parse_psi(_read_text(root_path, "proc/pressure/memory"))
    psi_io = _parse_psi(_read_text(root_path, "proc/pressure/io"))
    swap_entries, zram_swap = _swap_facts(root_path)
    memory = {
        "status": "observed" if meminfo else "unavailable",
        "mem_total_kb": meminfo.get("MemTotal"),
        "mem_available_kb": meminfo.get("MemAvailable"),
        "swap_entries": swap_entries,
        "zram_swap": zram_swap,
        "psi_memory": psi_memory,
        "psi_io": psi_io,
    }
    if psi_memory:
        full = psi_memory.get("full", {}).get("avg10", 0.0)
        some = psi_memory.get("some", {}).get("avg10", 0.0)
        if full > 0.0 or some > 0.0:
            findings.append(
                _finding(
                    "memory-pressure",
                    "memory",
                    "Memory pressure reported by PSI",
                    "review-needed" if full > 0.0 else "monitoring only",
                    [
                        "memory some avg10=%.2f full avg10=%.2f" % (some, full),
                        "memory some total=%d full total=%d"
                        % (
                            psi_memory.get("some", {}).get("total", 0),
                            psi_memory.get("full", {}).get("total", 0),
                        ),
                    ],
                    "Correlate pressure timestamps with the incident and review swap, application memory limits and runaway processes. Do not change kernel parameters speculatively.",
                )
            )
    if memory["status"] == "observed" and swap_entries == 0:
        findings.append(
            _finding(
                "memory-no-swap",
                "memory",
                "No swap configured",
                "monitoring only",
                ["swap entries: 0"],
                "This is not a fault by itself. If freezes coincide with memory exhaustion, review swap/zram and per-application limits with the owner.",
            )
        )

    drivers, cards, connected, drm_present = _drm_facts(root_path)
    journal_status, journal = _journal_facts(run)

    def journal_check(name: str) -> dict[str, Any]:
        if journal_status != "ok":
            return {"status": "unavailable", "error_lines": 0}
        return {"status": "observed", "error_lines": journal[name]["count"]}

    graphics = {
        **journal_check("graphics"),
        "drm_present": drm_present,
        "drm_drivers": drivers,
        "cards": cards,
        "connected_connectors": connected,
    }
    storage = journal_check("storage")
    usb = journal_check("usb")
    pcie = journal_check("pcie")
    oom = journal_check("oom")

    if journal["graphics"]["lines"]:
        findings.append(
            _finding(
                "graphics-journal",
                "graphics",
                "Graphics/driver error messages in the current-boot kernel log",
                "review-needed",
                _evidence(journal["graphics"]["lines"], redact),
                "Correlate timestamps with the incident and capture display details. Try the existing Safe Graphics boot entry before changing kernel parameters.",
            )
        )
    if journal["storage"]["lines"]:
        findings.append(
            _finding(
                "storage-journal",
                "storage",
                "Storage error messages in the current-boot kernel log",
                "review-needed",
                _evidence(journal["storage"]["lines"], redact),
                "Attribute errors by device path and type. Check SMART and filesystem health separately; do not add global kernel options speculatively.",
            )
        )
    if journal["usb"]["lines"]:
        findings.append(
            _finding(
                "usb-journal",
                "usb",
                "USB error messages in the current-boot kernel log",
                "review-needed",
                _evidence(journal["usb"]["lines"], redact),
                "Test cables, ports and the affected device, and compare with previous boots before blaming the internal controller.",
            )
        )
    if journal["pcie"]["lines"]:
        findings.append(
            _finding(
                "pcie-journal",
                "pcie",
                "PCIe/AER messages in the current-boot kernel log",
                "monitoring only",
                _evidence(journal["pcie"]["lines"], redact),
                "Correlate correctable errors with freeze timestamps. Do not disable AER or ASPM without evidence.",
            )
        )
    if journal["oom"]["lines"]:
        findings.append(
            _finding(
                "oom-journal",
                "oom",
                "Out-of-memory events in the current-boot kernel log",
                "review-needed",
                _evidence(journal["oom"]["lines"], redact),
                "Review memory pressure, swap and application memory limits; preserve the current logs before changing configuration.",
            )
        )

    services = {name: _service_state(run, name) for name in SERVICE_CHECKS}
    capture = {
        "status": "observed",
        "journal_persistent": (root_path / "var/log/journal").is_dir(),
        "services": services,
    }

    return {
        "schemaVersion": SCHEMA_VERSION,
        "collector": COLLECTOR,
        "provenance": dict(PROVENANCE),
        "host": host,
        "checks": {
            "memory": memory,
            "graphics": graphics,
            "storage": storage,
            "usb": usb,
            "pcie": pcie,
            "oom": oom,
            "capture": capture,
        },
        "findings": findings,
        "limitations": list(LIMITATIONS),
    }


__all__ = ["SCHEMA_VERSION", "collect"]
