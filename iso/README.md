# Bootable Josh OS product image

Josh OS has a Stage 0 live-image pipeline. It deliberately uses ArchISO's current
`releng` profile for the low-level BIOS/UEFI boot plumbing, then layers the
Josh OS shell on top.

This is **not** the future Josh compositor and it is distinct from the
independent native-kernel ISO already built by this repository. The product ISO
boots Linux, autologs into a small X11/Openbox compatibility session, and
launches the browser shell in Chromium kiosk mode. That makes the interaction
model testable in VirtualBox now, while ADR-0002 still governs the real product
compositor: Wayland, not X11.

## What boots

1. ArchISO handles BIOS/UEFI boot and the live root filesystem.
2. LightDM autologs in as the disposable `josh` live user.
3. A minimal Openbox host session starts.
4. Chromium opens `file:///opt/josh-os/shell/index.html` full-screen.
5. VirtualBox guest utilities are included for better VM integration.

The live user has passwordless sudo because this image is a development image,
not a security boundary or production installer.

## Build on Arch Linux

```sh
sudo pacman -S archiso
sudo bash ./scripts/build-iso.sh
# Optional: smaller distribution image, slower to compress
sudo JOSH_ISO_COMPRESSION=compact bash ./scripts/build-iso.sh
```

The result is written to `out/josh-os-*.iso`. The Wayland product build defaults to fast Zstandard compression for the root filesystem and initramfs; compact mode preserves ArchISO compression defaults. The earlier Chromium prototype remains in `scripts/build-prototype-iso.sh`. Both compression modes require the same BIOS/UEFI smoke tests. CI records build time, boot test time and image size in `build-performance.env`; signed package archives are cached, capped at 3 GiB, with normal package signature checks retained.

## Build in GitHub Actions

The **Build Josh OS Product ISO** workflow builds inside a privileged Arch Linux
container and uploads a checksum-checked `JoshOS-UNVERIFIED-Live-x86_64`
candidate before boot testing. A separate `boot-acceptance` job downloads the
same bytes and runs BIOS then UEFI using the same persistent disk. A successful
job publishes `JoshOS-VERIFIED-boot-evidence` containing the exact ISO checksum
and download link. Only use the candidate as a verified image when that record
matches its checksum and the acceptance job succeeded. The ISO is uploaded once.
If acceptance fails, use **Re-run failed jobs** on the same run within the
seven-day artifact retention period; no successful build job needs repeating.
Changing guest software requires a new ISO. Boot-stage timeouts are configurable
for slow hosts; guest failures, stalled stages and missing markers remain fatal.
BIOS and UEFI are sequential because the second boot must restore browser state
from the first. No paid runner or dropped hardware packages are required.

## Developer Mode

The opt-in `josh-dev` command supports isolated worktrees and candidate builds. Open the Wayland terminal with **Ctrl+Alt+T** or **Super+Enter**. Installation of the optional toolchain requires authorised administrative access; this integration does not restore passwordless sudo. See [Developer Mode](../docs/developer-mode.md).

## VirtualBox

Create a VM with:

- Type: Linux / Arch Linux (64-bit), or Other Linux (64-bit)
- RAM: 4096 MB
- CPUs: 2
- Graphics controller: VMSVGA
- Video memory: 128 MB
- 3D acceleration: off for the first boot
- Optical drive: attach `josh-os-*.iso`
- Secure Boot: off

BIOS and UEFI are both inherited from ArchISO's releng profile. Start with BIOS
for the simplest first test; UEFI can be enabled afterwards.

Expected result: after the normal boot sequence, Josh OS fills the display and
the browser chrome is hidden. Chromium is automatically relaunched if it exits.

## Safe graphics and support export

Both the BIOS and UEFI boot menus include an explicit **Safe Graphics** entry.
It keeps KMS enabled and selects software compositor and client rendering with
the software cursor; the default entry keeps hardware rendering. The session
also retries a failed compositor with the software renderer instead of
repeating the same hardware path. No menu entry adds `nomodeset`, and Wayland
under `nomodeset` is not promised.

Inside the live session, `josh-support-export` creates a local redacted
`josh-os-support-<time>.tar.gz` with build and hardware information, filtered
journal excerpts and an optional FedoraCrashDoctor-derived stability section.
It needs no network, does not read serial, credential or personal-file sources,
and is intended for review before sharing.

See [Hardware diagnostics](../docs/product/HARDWARE_DIAGNOSTICS.md) for the
exact policy, privacy boundary, tests and QEMU evidence. Physical T61 graphics
reproduction remains blocked while the device is offline.

## Honest boundary

A successful ISO build proves the image is structurally buildable. It does not
prove every VirtualBox host/graphics combination boots correctly. The roadmap
keeps a separate manual VirtualBox boot check for that reason.
