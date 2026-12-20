# Read-only stability checks (PORT-04 adaptation)

2026-12-20. Software slice only; no physical ThinkPad T61 verification.

`iso/wayland/usr/local/lib/josh-os/stability_checks.py` is a read-only,
stdlib-only Arch-oriented adaptation of FedoraCrashDoctor's
`host_stability_audit.py` at commit
`d6a3f64011c4ee3733fd16efc06dd4b54c0e889d` (MIT; notice in
`docs/third-party/FedoraCrashDoctor-MIT.txt`).

## Integration boundary

`hardware-t61` owns the single support-export collector
(`support_export.py`) and its archive/redaction/no-network wrapper. This module
only returns evidence; it does not create archives, write files, change
services or open sockets. The collector can include the returned dictionary as
an optional `stability` section of `report.json`.

API:

```python
from stability_checks import collect

evidence = collect(
    root="/",          # path-like root; synthetic roots never run host commands
    runner=None,       # optional (argv, timeout) -> {"status", "returncode", "output"}
    redact=None,       # optional (text) -> str; support_export.redact_text can be passed
)
```

`collect` returns a JSON-serialisable dictionary with `schemaVersion`,
`collector`, `provenance`, `host`, `checks`, `findings` and `limitations`.
Findings use the same `category`, `title`, `status`, `evidence` and
`recommended_action` shape as the Fedora Crash Doctor host audit.

## Checks and boundaries

- Current-boot kernel journal, read with `-o cat` (no timestamp/hostname metadata)
  and bounded to the last 2000 entries, filtered to graphics/driver, storage,
  USB, PCIe/AER and OOM patterns. Each finding keeps at most 12 redacted lines;
  the reported count is not truncated.
- Optional allowlisted service state (`systemctl is-active`/`is-enabled`) and
  persistent-journal presence.
- `/proc/version`, allowlisted graphics kernel flags, `/proc/meminfo`, PSI
  memory/IO pressure, swap/zram presence and DRM card/connector counts.
- No RPM/DNF/pacman queries, no KDE/Plasma/kscreen assumptions, no Fedora
  service names and no author host history.
- Serial/UUID/MAC/EDID files are not read. Sensitive-looking journal lines are
  dropped, and evidence is passed through the collector's redactor (with a
  conservative fallback when called standalone).
- No network, writes, arbitrary executables, scheduler or new register.

## Evidence

`tests/test_stability_checks.py` builds a synthetic root and asserts format,
bounded findings, redaction/dropping of sentinels, allowlisted commands only,
graceful degradation, no host commands for synthetic roots and licence
provenance. Local result: 8 tests pass.

Physical T61 reproduction remains blocked (`hardware-t61`, issue #61). This
adaptation has not been run on the live Arch T61 image.
