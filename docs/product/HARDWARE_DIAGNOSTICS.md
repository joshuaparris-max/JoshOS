# Hardware diagnostics: safe graphics and support export

2026-12-20. Status of the HW-01/HW-02 software slices. This is not a claim of
physical ThinkPad T61 verification; the device is offline per owner instruction.

## Safe graphics (HW-02)

The default Josh OS Live boot entry is unchanged: it keeps kernel modesetting
(KMS) and normal hardware rendering. The generated BIOS and UEFI menus also
offer **Safe Graphics**, which adds only `josh.safegraphics=1` to the kernel
command line.

Safe Graphics keeps KMS enabled and changes the rendering path:

- `WLR_RENDERER=pixman`
- `WLR_NO_HARDWARE_CURSORS=1`
- `LIBGL_ALWAYS_SOFTWARE=1`

It is opt-in. Modern GPUs and the default acceptance boot do not lose
hardware rendering. QEMU/Bochs acceptance remains software-rendered as before.
The session also retries a failed compositor launch with the software renderer
instead of repeatedly trying the same hardware path.

No Josh OS boot entry adds `nomodeset` or a per-driver `modeset=0` parameter.
KMS is not promised to survive a GPU/driver fault, but it is not disabled
globally. If someone edits a menu entry to add `nomodeset`, the session logs
`JOSHOS_GRAPHICS_WARNING nomodeset=1 wayland_supported=unknown` and makes only
a best-effort software attempt. Wayland under `nomodeset` is not promised.

Evidence:

- `tests/test_prepare_live_boot_menu.py` checks the BIOS and UEFI entries,
  ordering, idempotence, preserved default KMS path and absence of `nomodeset`.
- `tests/test_graphics_policy.py` checks policy selection, token matching,
  QEMU/Bochs behaviour and the bounded compositor software fallback.
- `scripts/smoke-safe-graphics.sh` boots the built ISO in QEMU with
  `josh.safegraphics=1` and requires a software-rendered Wayland session.
- The product ISO workflow runs those host tests and the QEMU boot. The QEMU
  test injects the same kernel parameter directly; the menu entries themselves
  are covered by the host test.

Physical T61 reproduction, VT-switch corruption, Intel/NVIDIA variants and any
root-cause claim remain **blocked** until the T61 is online and authorised.

## Local support export (HW-01)

Run in the live desktop terminal:

```sh
josh-support-export
```

It writes `josh-os-support-<time>.tar.gz` in the current directory (mode 0600)
containing:

- `README.txt` — review-before-sharing guidance
- `summary.txt` — build, kernel, memory, CPU, DMI, display, session, PCI, USB
  and input summary
- `report.json` — the same structured data plus an optional `stability` section
- `journal.txt` — filtered, redacted current-boot kernel and session excerpts

Options: `--output PATH`, `--no-journal`, `--no-stability`, and `--root PATH`
for an offline root filesystem. The tool does not require network access and has
no network client imports.

The optional `stability` section comes from the read-only, stdlib-only
FedoraCrashDoctor-derived checks module owned through PORT-04
(`stability_checks.py`, MIT notice in
[`docs/third-party/FedoraCrashDoctor-MIT.txt`](../third-party/FedoraCrashDoctor-MIT.txt)).
It adds bounded memory/PSI, DRM/graphics, storage/USB/PCIe/OOM journal and
allowlisted service evidence, using this collector's redactor. See
[STABILITY_CHECKS.md](STABILITY_CHECKS.md) for its scope and limitations. There
is one support-export collector/archive wrapper; the stability module only
returns evidence.

Privacy boundary:

- It reads only an allowlist of `/etc/josh-os-release`, `/proc` fields, selected
  `/sys` hardware fields and filtered `journalctl` output.
- It never reads DMI/PCI/USB/input `serial`, `uniq`, `product_uuid` or
  `system_uuid` files, EDID bytes, credential stores, browser profiles or home
  directories.
- Journal lines containing serials, credentials, SSID/passphrase, personal home
  paths or file URLs are dropped. Remaining URLs, emails, IP requests, MACs,
  UUIDs, local paths and long tokens are redacted.
- Automatic filtering reduces identifiers but cannot prove a line is safe;
  `README.txt` and the journal header require review before sharing.

Evidence: `tests/test_support_export.py` builds a synthetic root with serial,
UUID, MAC, EDID, credential and personal-file sentinels, synthetic journal
lines, and asserts none reach the archive while expected redacted diagnostics
remain.

## HW-04

Physical USB hub diagnosis has not been started. Direct USB success is not a
software-defect proof, and the T61 is offline.
