# Josh Full-Stack Programming Plan

> **This repository's role:** this is currently the canonical Josh OS integration/kernel repository. It primarily owns phases 2–23 plus the shared whole-stack contracts and convergence with JoshBIOS and JoshOS-Stage0.

## Goal

The long-term goal is intentionally broader than “write an operating system”.

> **Program every programmable layer we reasonably can, from a physical power-button press to an interactive Josh OS desktop, while explicitly documenting the hardware/silicon layers we do not own.**

The target is not to pretend that software can replace electronics. PSU voltage generation, VRMs, analog reset supervisors, DDR signalling and other physical circuitry are hardware. On commercial machines, some CPU microcode, DRAM-training code and embedded-controller firmware may also remain vendor-controlled.

The project should therefore distinguish:

1. **Josh-owned software** — code we write and test.
2. **Open foundations we deliberately build on** — for example coreboot while board bring-up matures.
3. **Documented silicon/vendor dependencies** — unavoidable code/firmware that is named rather than hidden.
4. **Electronics** — physical behaviour that is not software at all.

The ambition is to push the Josh-owned boundary downward over time without compromising recoverability or pretending unsupported hardware is supported.

---

## Progress checklist — all 38 phases

**Evidence checkpoint: 20 December 2026.** 5/38 phase milestones checked (not a percentage of engineering effort). A checked box means the stated first milestone is verified or recorded complete in its linked detailed roadmap; it does not certify the entire subsystem. Unchecked items include partial, in-progress and unverified work. Physical validation is separate from QEMU. Keep the existing detailed roadmaps and task IDs as authoritative; update this summary when evidence changes, not merely when code is committed.

### Contracts and boot

- [ ] **Phase 0 — Whole-stack contracts:** Freeze names, responsibilities and Josh Boot Protocol v0. Partial — experimental v0 boot contract works; freeze/versioning and complete cross-layer conformance remain.
  - **Subtasks: 6/15 checked.** The IDs below are stable summary IDs, not replacements for existing roadmap task IDs. A phase closes only when every required subtask is verified.
  - [x] **P0.01** — Document the canonical names and ownership of JoshFirmware, JoshBIOS, JoshBootloader, Josh Boot Protocol, Josh kernel and JoshOS — [responsibility map](POWER_ON_TO_DESKTOP_ROADMAP.md#01-naming-and-responsibility).
  - [x] **P0.02** — Define the initial fixed-width v0 boot structure, magic, version, size, memory map and framebuffer layout — [current protocol header](../kernel/src/josh_boot_protocol.h) (currently ABI 0.1).
  - [x] **P0.03** — Convert Josh and Limine handoffs to a common internal boot context — [K0](KERNEL_ROADMAP.md#k0--boot-contract-hardening), [kernel adapter](../kernel/src/boot_josh.c).
  - [x] **P0.04** — Implement initial validation for magic/version, required flags, framebuffer and bounded memory-map entries — [kernel adapter](../kernel/src/boot_josh.c).
  - [x] **P0.05** — Create host validation/malformed-input fixtures and pass the native host test gate — [host fixtures](../kernel/tests/test_boot_josh.c), [native post-merge tests](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535).
  - [x] **P0.06** — Demonstrate legacy JoshBootloader → canonical kernel handoff without Limine in QEMU — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785).
  - [ ] **P0.07** — Freeze and publish the actual v0.x wire contract, replacing illustrative/stale fields in [BOOT_ABI.md](BOOT_ABI.md) with exact structure sizes, offsets, endianness, alignment, physical-address rules and required/optional field semantics. Confirm the owner boundaries in both repositories.
  - [ ] **P0.08** — Specify extension/version compatibility and reject unknown required capabilities; define the minimum accepted minor version and test incompatible major, undersized and forward-compatible optional extensions.
  - [ ] **P0.09** — Reconcile kernel and bootloader ABI definitions with one canonical schema or automated byte-layout comparison, including assembly offsets. Prevent cross-repo drift in CI.
  - [ ] **P0.10** — Define memory ownership, lifetime, reserved ranges, pointer accessibility, map overlap/overflow policy and debug metadata retention; validate malformed inputs without trusting unbounded addresses.
  - [ ] **P0.11** — Document and reconcile BIOS and UEFI producer/consumer fields, including EFI tables, boot device, command line, loader identity/version and optional metadata (entropy, modules, health and security). Distinguish implemented fields from deferred capabilities.
  - [ ] **P0.12** — Version cross-layer interfaces and define immutable firmware, loader, kernel and userspace build identities; propagate/log them at the supported handoffs.
  - [ ] **P0.13** — Define failure codes, diagnostic destinations and recovery responsibility for each boundary (firmware, loader, kernel, init, desktop); preserve serial evidence.
  - [ ] **P0.14** — Run shared ABI conformance fixtures against both producers and consumers, including invalid structures, missing required fields, optional extensions and version mismatches.
  - [ ] **P0.15** — Verify the same pinned kernel through Limine BIOS/UEFI and JoshBootloader BIOS/UEFI, with matching contract evidence; record a reproducible compatibility matrix and formally approve the experimental v0 freeze. Keep physical parity as a separate gate.
- [x] **Phase 1 — JoshBootloader → real Josh kernel:** FAT32 + ELF64 + x86-64 long mode. Verified in QEMU without Limine; [legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785). Physical boot remains a separate gate. **Detailed tasks:** [Bootloader B1–B5, B15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md).

### Native kernel

- [ ] **Phase 2 — Exceptions and fault handling:** GDT, TSS, IDT, page fault, GP fault, double fault. Partial — exception smoke tests pass ([native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535)); graphical panic and stack-trace work remain. **Detailed tasks:** [Kernel K1](KERNEL_ROADMAP.md).
- [x] **Phase 3 — Physical memory:** Page-frame allocator based on firmware memory map. Allocator and deterministic tests recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); physical memory compatibility remains separate. **Detailed tasks:** [Kernel K2](KERNEL_ROADMAP.md).
- [ ] **Phase 4 — Virtual memory:** Josh-owned page tables. Partial — kernel-owned paging exists; guard pages and broader process address-space work remain ([kernel roadmap](KERNEL_ROADMAP.md)). **Detailed tasks:** [Kernel K3](KERNEL_ROADMAP.md).
- [x] **Phase 5 — Kernel heap:** Small-object allocator. Heap milestone recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); broader SMP hardening remains separate. **Detailed tasks:** [Kernel K4](KERNEL_ROADMAP.md).
- [x] **Phase 6 — Interrupts and time:** APIC/timer + interrupt-driven keyboard. Timer and IRQ milestone recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); keyboard IRQ smoke passed in [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535). **Detailed tasks:** [Kernel K5](KERNEL_ROADMAP.md).
- [ ] **Phase 7 — CPU/SMP:** CPUID + multiple-core startup. Partial — CPUID and per-CPU groundwork; application processor startup and SMP-safe scheduling remain. **Detailed tasks:** [Kernel K6](KERNEL_ROADMAP.md).
- [ ] **Phase 8 — Device model:** PCI/PCIe enumeration + driver matching. Partial — device discovery/driver framework needs complete native acceptance. **Detailed tasks:** [Kernel K7](KERNEL_ROADMAP.md).
- [ ] **Phase 9 — Input:** PS/2 mouse → unified input events. Partial — interrupt-driven keyboard verified in [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535); unified pointer and mouse input remain. **Detailed tasks:** [Kernel K8](KERNEL_ROADMAP.md).
- [ ] **Phase 10 — Processes:** Context switching + scheduler. Partial — process/scheduler foundations; two independent isolated tasks require end-to-end proof. **Detailed tasks:** [Kernel K9](KERNEL_ROADMAP.md).
- [x] **Phase 11 — User/kernel boundary:** Ring 3 + syscall ABI. First native ELF64 Ring 3 program, syscall and successful exit verified: [merged ELF bootstrap PR #33](https://github.com/joshuaparris-max/JoshOS/pull/33), [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535). General ELF loader and full ABI are not complete. **Detailed tasks:** [Kernel K10](KERNEL_ROADMAP.md), [Kernel K11](KERNEL_ROADMAP.md).

### Native userspace and desktop

- [ ] **Phase 12 — Init/services:** Josh init + logging/service supervisor. General executable loading, native init, service supervisor and logging remain. **Detailed tasks:** [Kernel K11](KERNEL_ROADMAP.md).
- [ ] **Phase 13 — Storage:** QEMU block driver + partitions + filesystem. Block/VFS groundwork exists; persistent native file create/edit/reboot test still required. **Detailed tasks:** [Kernel K12](KERNEL_ROADMAP.md).
- [ ] **Phase 14 — Files/security model:** Handles + capabilities/permissions. Native file handles, permissions, capability isolation and negative tests remain. **Detailed tasks:** [Kernel K13](KERNEL_ROADMAP.md), [Kernel K19](KERNEL_ROADMAP.md).
- [ ] **Phase 15 — Native graphics architecture:** Surface/buffer abstraction. Framebuffer foundation exists; independent process surfaces and buffer protocol remain. **Detailed tasks:** [Kernel K16](KERNEL_ROADMAP.md).
- [ ] **Phase 16 — Native compositor:** Move Josh Window System out of the browser prototype. Native multi-process compositor still requires end-to-end evidence. **Detailed tasks:** [Kernel K16](KERNEL_ROADMAP.md), [Product roadmap](product/ROADMAP.md).
- [ ] **Phase 17 — Native desktop:** Dock, launcher, settings, notifications. Native desktop remains distinct from the working Linux-backed desktop. **Detailed tasks:** [Product roadmap](product/ROADMAP.md), [Power-on-to-desktop roadmap](POWER_ON_TO_DESKTOP_ROADMAP.md).

### Devices, installation and security

- [ ] **Phase 18 — Networking:** NIC → Ethernet → ARP → IPv4 → DHCP → DNS → TCP. Protocol codecs and loopback groundwork exist; native NIC, DHCP, DNS and TCP end-to-end tests remain. **Detailed tasks:** [Kernel K14](KERNEL_ROADMAP.md).
- [ ] **Phase 19 — USB:** xHCI + enumeration + HID. Native xHCI, device enumeration and HID acceptance remain. **Detailed tasks:** [Kernel K15](KERNEL_ROADMAP.md).
- [ ] **Phase 20 — Audio:** Virtual audio device first. Native PCM device and audio service remain; Linux PipeWire is a separate track. **Detailed tasks:** [Kernel K17](KERNEL_ROADMAP.md).
- [ ] **Phase 21 — Power management:** ACPI parsing + shutdown/reboot. Native ACPI shutdown/reboot and power-state tests remain. **Detailed tasks:** [Kernel K18](KERNEL_ROADMAP.md).
- [ ] **Phase 22 — Installer:** Disk installation. Permanent installation and boot without USB remain. **Detailed tasks:** [Product roadmap](product/ROADMAP.md), [Power-on-to-desktop roadmap](POWER_ON_TO_DESKTOP_ROADMAP.md).
- [ ] **Phase 23 — Updates/recovery:** Previous-known-good boot. Partial — bootloader previous-good and recovery fallback passed ([legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785)); full OS update/rollback not complete. **Detailed tasks:** [Bootloader B8–B9](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [Product roadmap](product/ROADMAP.md).
- [ ] **Phase 24 — UEFI JoshBootloader:** `.efi` loader + GOP + memory map + `ExitBootServices()`. UEFI OVMF boot and recovery tests passed in [legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785); retain open until current firmware integration lands and canonical-kernel handoff evidence is reconciled. **Detailed tasks:** [Bootloader B5, B15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [ABI](BOOT_ABI.md).
- [ ] **Phase 25 — Secure/measured boot:** Image signatures + TPM measurements. Signed-image tamper rejection and TPM measurements require verification. **Detailed tasks:** [Bootloader B10–B11](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [Firmware F12](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).

### Firmware and physical target

- [ ] **Phase 26 — JoshFirmware in emulation:** coreboot/QEMU payload. In progress — [firmware PR #7](https://github.com/Parris-Tech-Services/JoshBIOS/pull/7); coreboot compilation/whole-chain acceptance not yet confirmed. **Detailed tasks:** [Firmware F1, F15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 27 — CPU reset / early firmware:** Earliest serial marker possible. Ordered timing tooling exists; reset-to-loader trace still requires successful firmware integration. **Detailed tasks:** [Firmware F1, F3](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 28 — Firmware hardware discovery:** PCI/storage/USB/display inventory. Native firmware platform device discovery acceptance remains. **Detailed tasks:** [Firmware F5](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 29 — ACPI/SMBIOS generation:** Josh-created platform tables. Josh-generated ACPI/SMBIOS tables consumed by the kernel remain. **Detailed tasks:** [Firmware F6](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 30 — Firmware POST/diagnostics:** Real stage diagnostics. Simulated POST failure and intelligible diagnostic output remain. **Detailed tasks:** [Firmware F7](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 31 — Firmware setup UI:** System / Boot / Security / Recovery. Persistent firmware setup settings and behavioural tests remain. **Detailed tasks:** [Firmware F8–F10](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 32 — Firmware updater:** Signed A/B or recoverable update path. Signed, recoverable firmware update and interrupted-update tests remain. **Detailed tasks:** [Firmware F11–F13](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
- [ ] **Phase 33 — First physical firmware target:** One exact coreboot-supported machine. Exact target selected; no approved physical firmware flash or repeatable physical acceptance yet. **Detailed tasks:** [Firmware F0, F2, physical milestone](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md), [Compaq 610 target](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/HARDWARE_TARGET_COMPAQ_610.md).
- [ ] **Phase 34 — DRAM/platform ownership:** Board-specific RAM/platform init. Board-specific cold boot and DRAM/platform initialisation remain. **Detailed tasks:** [Firmware F3–F4](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).

### Embedded controller and optional hardware

- [ ] **Phase 35 — Embedded controller:** Open/custom EC firmware. JoshEC implementation and safe bench validation remain. **Detailed tasks:** [JoshEC phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.
- [ ] **Phase 36 — Power-button policy:** Button → controlled power/start event. Physical button-to-host startup trace remains. **Detailed tasks:** [Power policy phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.
- [ ] **Phase 37 — Custom hardware — optional endgame:** Open motherboard/controller. Optional custom hardware endgame; not required for OS 1.0. **Detailed tasks:** [Optional hardware phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.

### Linux-backed product track (separate from native phases)

- [x] Accelerated ISO compilation and reusable checksum-verified artifact — [product post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580544485).
- [x] BIOS and UEFI Wayland desktop boot, terminal, audio service, HTTPS and Firefox persistence — [product post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580544485).
- [x] Product changes merged and post-merge acceptance passed — [product post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580544485).
- [ ] Boot the verified live image on a physical laptop without modifying its internal disk.
- [ ] Verify physical Wi-Fi, audible audio, YouTube playback and supported hardware.
- [ ] Verify real scanner operation with ParrisScan on Linux and JoshRS launch.
- [ ] Permanent installation with explicit target selection and recovery.
- [ ] System updates, rollback, security and hardware support matrix.

### Current integration gates

- [x] Native ELF bootstrap merged and post-merge CI passed — [merged ELF bootstrap PR #33](https://github.com/joshuaparris-max/JoshOS/pull/33), [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535).
- [x] Legacy and UEFI bootloader/recovery test job passed — [legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785).
- [ ] Complete coreboot integration and merge verified firmware PR — [legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785).
- [ ] General multi-page ELF loading and multiple isolated native processes.
- [ ] Complete application catalogue and DoctorSuite integration verification in their respective repositories.
- [ ] Physical full-stack verification and documented recovery; no firmware flash without explicit approval and recovery preparation.

Detailed task lists: [kernel roadmap](KERNEL_ROADMAP.md), [bootloader roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md), [power-on-to-desktop roadmap](POWER_ON_TO_DESKTOP_ROADMAP.md), [product roadmap](product/ROADMAP.md).

---

## Whole-stack ownership map

| Phase | Layer to build | Canonical home | First concrete milestone | Done enough to move on |
|---:|---|---|---|---|
| 0 | Whole-stack contracts | JoshBIOS + canonical Josh OS | Freeze names, responsibilities and Josh Boot Protocol v0 | Every layer knows exactly what it receives and hands to the next |
| 1 | JoshBootloader → real Josh kernel | JoshBIOS / `boot/` | FAT32 + ELF64 + x86-64 long mode | JoshBootloader boots the canonical Josh kernel without Limine in QEMU |
| 2 | Exceptions and fault handling | Josh kernel | GDT, TSS, IDT, page fault, GP fault, double fault | Deliberate faults produce useful serial + graphical panic output |
| 3 | Physical memory | Josh kernel | Page-frame allocator based on firmware memory map | Allocate/free thousands of pages and detect invalid frees |
| 4 | Virtual memory | Josh kernel | Josh-owned page tables | Kernel no longer relies indefinitely on bootloader-created mappings |
| 5 | Kernel heap | Josh kernel | Small-object allocator | Kernel modules can allocate dynamic structures reliably |
| 6 | Interrupts and time | Josh kernel | APIC/timer + interrupt-driven keyboard | No keyboard polling; stable monotonic clock exists |
| 7 | CPU/SMP | Josh kernel | CPUID + multiple-core startup | QEMU with several CPUs boots and executes work on them |
| 8 | Device model | Josh kernel | PCI/PCIe enumeration + driver matching | Josh OS lists QEMU devices using its own discovery code |
| 9 | Input | Josh kernel | PS/2 mouse → unified input events | Real pointer moves a cursor; keyboard/mouse share a clean event API |
| 10 | Processes | Josh kernel | Context switching + scheduler | Two independent tasks demonstrably execute concurrently |
| 11 | User/kernel boundary | Josh kernel | Ring 3 + syscall ABI | First userspace program prints through a syscall |
| 12 | Init/services | Josh userspace | Josh init + logging/service supervisor | Kernel launches Josh init; init starts multiple real services |
| 13 | Storage | Kernel + userspace | QEMU block driver + partitions + filesystem | Create/read/edit a file and retain it after reboot |
| 14 | Files/security model | Userspace + kernel | Handles + capabilities/permissions | Separate apps cannot access resources they were not granted |
| 15 | Native graphics architecture | Kernel + userspace | Surface/buffer abstraction | Separate processes can submit surfaces to the desktop |
| 16 | Native compositor | Josh userspace | Move Josh Window System out of the browser prototype | Real Josh processes get movable/resizable/snappable windows |
| 17 | Native desktop | Josh userspace | Dock, launcher, settings, notifications | Stage 0 experience works without Chromium underneath |
| 18 | Networking | Kernel + service | NIC → Ethernet → ARP → IPv4 → DHCP → DNS → TCP | Josh OS obtains an IP and fetches data from another machine |
| 19 | USB | Josh kernel | xHCI + enumeration + HID | USB keyboard and mouse work on modern hardware |
| 20 | Audio | Kernel + service | Virtual audio device first | Application plays PCM audio through a Josh audio service |
| 21 | Power management | Kernel + services | ACPI parsing + shutdown/reboot | Proper ACPI shutdown/reboot; suspend/resume follows later |
| 22 | Installer | Josh product | Disk installation | Boot live USB → install → remove USB → Josh OS boots itself |
| 23 | Updates/recovery | Whole stack | Previous-known-good boot | Deliberately break current build and automatically recover |
| 24 | UEFI JoshBootloader | JoshBIOS | `.efi` loader + GOP + memory map + `ExitBootServices()` | Josh's own UEFI loader boots Josh kernel without Limine |
| 25 | Secure/measured boot | JoshBIOS + loader | Image signatures + TPM measurements | Tampered kernel is rejected and valid build boots |
| 26 | JoshFirmware in emulation | JoshBIOS / `firmware/` | coreboot/QEMU payload | QEMU starts in our firmware environment and reaches JoshBootloader |
| 27 | CPU reset / early firmware | JoshFirmware | Earliest serial marker possible | From virtual CPU reset we can trace execution through our firmware stack |
| 28 | Firmware hardware discovery | JoshFirmware | PCI/storage/USB/display inventory | Firmware independently discovers everything needed to boot |
| 29 | ACPI/SMBIOS generation | JoshFirmware | Josh-created platform tables | Josh kernel successfully consumes tables produced by JoshFirmware |
| 30 | Firmware POST/diagnostics | JoshBIOS | Real stage diagnostics | Fail simulated hardware init and get an intelligible diagnostic screen |
| 31 | Firmware setup UI | JoshBIOS | System / Boot / Security / Recovery | Settings persist and alter subsequent boots |
| 32 | Firmware updater | JoshBIOS | Signed A/B or recoverable update path | Interrupted/bad update cannot brick the VM/target |
| 33 | First physical firmware target | JoshFirmware | One exact coreboot-supported machine | Repeatable cold boot → JoshBootloader → Josh kernel |
| 34 | DRAM/platform ownership | JoshFirmware | Board-specific RAM/platform init | Cold boots repeatedly with correct RAM and no vendor BIOS |
| 35 | Embedded controller | Future JoshEC area/repository | Open/custom EC firmware | Josh code handles power button, battery/charger/events on chosen hardware |
| 36 | Power-button policy | JoshEC / firmware | Button → controlled power/start event | Trace a physical power-button press into our own firmware policy |
| 37 | Custom hardware — optional endgame | Separate hardware project | Open motherboard/controller | Almost every programmable element from button to desktop is ours |

---

# Programme order

The numbering above describes the whole ownership map. It does **not** mean we should attack the physically lowest layer first.

The efficient path is to make the real OS coherent first, then descend underneath it.

## Track A — complete the real OS path first

The immediate engineering chain is:

```text
Existing BIOS / UEFI
        ↓
   JoshBootloader
        ↓
    FAT32 reader
        ↓
    ELF64 loader
        ↓
  x86-64 long mode
        ↓
 Josh Boot Protocol
        ↓
     Josh kernel
        ↓
exceptions + memory + interrupts
        ↓
processes + syscalls
        ↓
    Josh userspace
        ↓
   Josh compositor
        ↓
    Josh desktop
```

This is the highest-value sequence because both ends already exist:

- JoshBootloader already has a working Stage 1/Stage 2 legacy path and QEMU proof.
- The canonical Josh x86-64 kernel already boots through Limine and renders its own graphical shell.

The first major integration goal is therefore:

> **JoshBootloader boots the canonical Josh kernel without Limine.**

That requires FAT32/GPT as needed, ELF64 validation/loading, long mode, memory-map/framebuffer/ACPI hand-off and the versioned Josh Boot Protocol.

---

## Track B — then descend into firmware

Once the Josh-owned bootloader/kernel/userspace chain is coherent:

```text
JoshFirmware
     ↓
CPU / chipset
     ↓
DRAM
     ↓
PCI / storage / display
     ↓
ACPI / SMBIOS
     ↓
JoshBIOS
     ↓
JoshBootloader
     ↓
Josh kernel
```

Start this in emulation and on explicit supported firmware foundations.

Do **not** attempt “generic PC firmware”. Firmware is motherboard-specific.

The progression should be:

1. QEMU/coreboot development target.
2. Earliest possible serial output.
3. Platform discovery and tables.
4. Josh-facing firmware UX.
5. Recovery/update mechanisms.
6. One exact recoverable physical development machine.
7. Only then deeper board-specific ownership such as DRAM/platform init.

---

## Track C — embedded controller and the physical power-button path

If the goal eventually includes Josh code before the host CPU starts executing normal firmware, create a dedicated embedded-controller programme.

Possible structure:

```text
JoshEC/
├── src/
│   ├── power.c
│   ├── buttons.c
│   ├── battery.c
│   ├── thermal.c
│   └── host_interface.c
├── boards/
└── docs/
```

A controlled development target could use an open MCU such as an STM32- or RP2040-class controller before any attempt to replace a proprietary laptop EC.

The conceptual flow is:

```text
physical button
      ↓
debounce
      ↓
power policy
      ↓
power/reset control signals
      ↓
host platform starts
      ↓
JoshFirmware
```

This is where “program from the button onward” becomes an embedded-systems project as well as an operating-system project.

### Important boundary

Software can control power-state signals.

Software does **not** create the electrical rails themselves.

Generating and regulating +12 V, +5 V, +3.3 V, CPU core voltages, DDR signalling and similar behaviour is power electronics / board design. Owning those layers would mean a custom hardware programme, not another C module.

---

# Phase details

## Phase 0 — contracts

Before more implementation divergence:

- finalise JoshFirmware / JoshBIOS / JoshBootloader / Josh Boot Protocol / Josh kernel naming;
- define required versus optional boot fields;
- version every cross-layer structure;
- define error/failure destinations;
- define build IDs carried across firmware → loader → kernel → userspace;
- build conformance fixtures.

**Proof:** the same kernel-side boot-context tests can validate both Limine-derived and JoshBootloader-derived information.

## Phase 1 — JoshBootloader boots the real kernel

Implement:

- block-read abstraction;
- partition discovery;
- FAT32;
- ELF64 parser with malformed-image tests;
- PT_LOAD loading and BSS zeroing;
- x86-64 page-table bootstrap;
- long-mode transition;
- known stack/register contract;
- Josh Boot Protocol v0 builder;
- memory map;
- framebuffer;
- ACPI/SMBIOS pointers;
- serial diagnostics.

**Proof:** QEMU reaches the canonical kernel's normal boot-success marker without Limine.

## Phases 2–11 — turn the demonstrator into a kernel

In order:

1. exceptions and panic path;
2. physical allocator;
3. kernel-owned paging;
4. heap;
5. APIC/timer/interrupts;
6. CPU feature model and later SMP;
7. device discovery;
8. event-driven input;
9. scheduler/processes;
10. Ring 3 transition;
11. syscall ABI.

Do not add userspace until memory protection and failure reporting are reliable enough to make bugs understandable.

## Phases 12–17 — become an operating system

Build:

- init;
- service supervision;
- logs;
- sessions;
- storage/filesystem;
- application handles/capabilities;
- native surfaces;
- compositor;
- native desktop.

The Stage 0 browser shell is a behavioural prototype. Preserve its useful App/Window/Setting/Notification concepts while replacing DOM/Chromium implementation details.

**Proof:** the familiar Josh desktop runs using real Josh processes and surfaces, with no Chromium underneath.

## Phases 18–21 — become useful on hardware

Add:

- networking;
- USB/xHCI;
- audio;
- ACPI/power management.

Prefer QEMU-friendly first drivers, then build a named physical-hardware support matrix.

“No driver” is better than claiming a generic driver that only worked once.

## Phases 22–25 — become installable, recoverable and trustworthy

Implement:

- installer;
- update model;
- previous-known-good;
- rescue/recovery environment;
- Josh UEFI loader;
- Secure/verified boot;
- TPM measured boot where appropriate.

**Proof:** intentionally corrupt a new update and demonstrate automatic recovery to a known-good system.

## Phases 26–34 — own firmware

Start with QEMU/coreboot and progress cautiously toward a real board.

Firmware programme requirements include:

- CPU reset path;
- early execution environment;
- CPU/chipset bring-up;
- DRAM training/validation;
- PCI/PCIe;
- boot storage;
- USB input for setup;
- display;
- RTC;
- ACPI;
- SMBIOS;
- TPM/security information;
- firmware setup;
- POST/diagnostics;
- update/rollback.

### Physical firmware rule

Never flash experimental firmware merely because the code compiles.

Before a physical target is considered supported:

- exact model/revision documented;
- known-good firmware backed up;
- external recovery programmer tested;
- flash voltage/wiring documented;
- cold/warm boots repeated;
- RAM capacity verified;
- storage/input/display verified;
- ACPI/SMBIOS validated;
- recovery tested.

## Phases 35–37 — own the layers below normal PC firmware

These are separate disciplines:

### JoshEC

Embedded firmware for power-button events, battery/charger state, thermal events and host communication.

### Power policy

Control when the host powers on/off/resets, and expose meaningful state to firmware/OS.

### Custom hardware

Optional long-term work involving PCB/FPGA/power electronics if we want to control programmable hardware boundaries that commercial PCs keep closed.

This is not required for Josh OS to be a legitimate operating system. It is the optional “how far can we take ownership?” endgame.

---

# Ultimate milestone

Do not define the end goal merely as:

> Josh OS boots.

Define it as:

> **Josh Full Stack 1.0:** one documented machine can go from a physical power-button press to an interactive Josh OS desktop through an auditable chain in which every programmable layer is either Josh-written or an explicitly documented dependency.

Target chain:

```text
Power button
     ↓
JoshEC
     ↓
CPU reset
     ↓
JoshFirmware
     ↓
JoshBIOS
     ↓
JoshBootloader
     ↓
Josh Boot Protocol
     ↓
Josh kernel
     ↓
Josh init
     ↓
Josh services
     ↓
Josh compositor
     ↓
Josh desktop
     ↓
Josh applications
```

## Full-stack 1.0 evidence

A credible full-stack claim requires:

- exact hardware target named;
- every software/firmware dependency documented;
- source + reproducible builds for Josh-owned layers;
- automated virtual tests wherever possible;
- repeatable physical cold boots;
- failure diagnostics at each major boundary;
- bootloader/kernel/userspace version traceability;
- clean shutdown/reboot;
- recovery from a deliberately broken software update;
- recovery from a deliberately broken firmware update where the platform permits;
- security state visible rather than implied;
- no fake capability.

---

# Engineering principles

1. **Own a layer only when we can test it.**
2. **Emulation before physical risk.**
3. **One exact supported board beats “generic PC support”.**
4. **Failure paths are features.**
5. **No blank-screen failures when serial/diagnostic output is possible.**
6. **No fake UI for capabilities that do not exist yet.**
7. **Shared concepts survive implementation changes.**
8. **Keep mature reference paths until Josh replacements reach parity.**
9. **Metrics inform engineering; they do not override architectural clarity.**
10. **Every milestone needs visible proof.**

---

# Immediate next milestone

The original milestone — JoshBootloader enters the canonical x86-64 Josh kernel without Limine in QEMU — has been demonstrated. The native ELF64 bootstrap and product BIOS/UEFI acceptance have also passed. The next native milestone is a general multi-page ELF loader and multiple isolated processes; the parallel firmware milestone is the verified coreboot-to-JoshBootloader-to-kernel chain. The product milestone is physical live USB verification before permanent installation.

Follow the progress checklist above and the detailed roadmaps; do not repeat already verified work or treat virtual tests as physical hardware certification.
