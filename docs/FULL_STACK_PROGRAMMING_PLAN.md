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

## Native delivery order — runnable outcomes first

**Verified native vertical-slice evidence (21 December 2026 AEDT):** [PR #93](https://github.com/joshuaparris-max/JoshOS/pull/93) and [PR #95](https://github.com/joshuaparris-max/JoshOS/pull/95) merged after full native CI; isolated native init, shell, bounded VFS handles, blocking input/IPC, child launch/reap and supervised restart, and a separately compiled compositor with two native clients now run in QEMU. Actual framebuffer tests verify focus, movement, independent updates and disconnect. The session uses bounded BSP integer-only preemption; general SMP scheduling, floating-point context, file-backed executable launch, persistent user workspace, general compositor controls and physical hardware acceptance remain open. [Exact acceptance run](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530). Product Safe Graphics, automatic fallback and local diagnostic export are merged in [PR #67](https://github.com/joshuaparris-max/JoshOS/pull/67), with [post-merge VM acceptance](https://github.com/joshuaparris-max/JoshOS/actions/runs/50686066610); the offline T61 is not physically verified.

**Next deliverable: a small, independent native userspace system, not a larger set of green phase boxes.** The 38-phase checklist below is an evidence index, not execution order or an estimate of remaining effort. Preserve completed work; allow a proven design to be replaced and reopen affected evidence when a regression invalidates it.

| Order | Outcome and exit test | Existing scope |
|---|---|---|
| 1 — processes and authority | Two simultaneously runnable isolated CPL3 tasks with distinct page mappings; real exit/wait/reap and contained faults; timer-driven user preemption with a CPU hog and a progressing peer; blocked input/IPC wait wakes without polling; bounded copy-in/out, explicit handles/rights, errors and negative tests. | P10.07–10, P11.02–08, P14.01/04/08–14, P9.07 integration |
| 2 — executable to shell | Load multiple ELF segments and zero BSS, reject overlap/W+X, reclaim every allocation on failure/exit; launch native init and two ordinary programs from a validated image; interactive userspace shell reads/writes a file, starts and waits for a child and handles failure. | P12.02–10, P13.07–12, P14.01–07 |
| 3 — usable native desktop | A minimal service/compositor renders two independently owned windows, routes focused input, handles disconnect, and restores a real saved file/session; use a software framebuffer first. | P15–17 and only required portions of P18–21 |
| 4 — daily-use hardware and recovery | Finish the drivers/network/storage features needed by the previous outcomes; prove safe installation/update/recovery on disposable images and then a named physical target. Broaden support only when the preceding user journey works. | Remaining P8, P13–14, P18–25; firmware P26+ only as justified |

**Scope control:** finish a thin end-to-end slice before expanding a subsystem. Keep existing verified QEMU drivers working; do not start more peripheral breadth solely to complete a phase. Phase 8's boot-time device model is verified; further PCI/driver breadth remains deferred unless needed to unblock a slice or a physical fault. Existing independently completed PRs can be integrated after review and exact-head CI; no new competing workstream. One native critical path; Linux-backed Personal and read-only physical bring-up remain separate and may progress without waiting for the native desktop.

**Scheduler boundary:** the current per-CPU cooperative scheduler is a developmental baseline, not a general-purpose scheduler. Do not enable arbitrary kernel preemption or task migration until allocator, page tables/TLB, run queues, driver/DMA ownership, VFS and interrupt/lock ordering have been audited and stressed. Bounded BSP user-mode preemption, isolated-task exit/fault/reap and blocking process wait (including invalid/cyclic wait rejection) are now verified. Next prove atomic input/IPC condition-check/block/wake (including lost-wake/deadlock negative tests), then extend across CPUs. Input polling is an experimental ABI, not desktop readiness.

**ABI/security boundary:** ABI 0.x is experimental. Preserve current callers or version a deliberate break; do not promise permanent ABI stability. Before expanding native application syscalls, prove a single copy-in/out path, process-owned generation-checked handles, rights attenuation, close/reap and denied cross-process access; no raw kernel pointers or arbitrary physical I/O to Ring 3. Existing diagnostic syscalls remain development-only until authority is enforced. Define the error contract before adding a new public call. User-controlled input must be tested negatively as well as on the happy path.

**Physical feedback gate:** capture a read-only native boot on the owner's named T61 (BIOS, external VGA, actual CPU/GPU/memory/PCI inventory, input, ACPI and boot identity; no internal disk writes). Record cold/warm boot and failure/recovery evidence for each runnable milestone before claiming hardware parity. Use a known-good boot USB, preserve Linux Mint, and retain diagnostic markers. If the target is unavailable, explicitly mark physical acceptance blocked and continue hardware-independent work. Do not confuse the Linux-backed T61 safe-graphics test with native-kernel parity. No firmware flashing or installation without explicit approval.

**Evidence and maintenance:** check the existing Pn.xx row once, with a single exact-commit test or artifact reference. The linked detailed roadmaps and UN IDs are requirement/provenance references, not a second live status ledger. Generate all subtotals and phase flags using `python3 tools/plan_counts.py --write`; CI validates the derived views. Do not maintain duplicate counts or create new IDs to represent the same outcome. Report runnable outcomes, measured failures and blockers first; the count is only an audit view. Firmware wire changes are exceptional: prefer existing boot context or kernel discovery, with versioned optional extensions only when data must cross the boundary.

## Progress checklist — all 38 phases (evidence index)

**Evidence checkpoint: 21 December 2026.** **10/38 phases fully checked; 186/465 phase subtasks checked.** These are task counts, not percentages of engineering effort. Phase boxes now close only when every listed required subtask is checked; earlier first-milestone successes remain recorded in their nested tasks (including phases 1 and 11). Checked subtasks retain the detailed roadmap's recorded status or cite verified evidence. Unchecked includes partial, not yet implemented, and not yet reconciled; it does not imply that no code exists. Existing original task IDs are preserved; Pn.xx are stable master checklist references, not new duplicate engineering work. Use the linked source roadmaps for detailed requirements; their old checkboxes are historical snapshots, not independent live ledgers. Generate this index's derived counts from its task rows. Physical validation is separate from QEMU. Phase 37 is optional. Product and integration gates below are separate and are not included in the phase subtask count.

### Contracts and boot

- [x] **Phase 0 — Whole-stack contracts:** Freeze names, responsibilities and Josh Boot Protocol v0. Verified complete for experimental ABI 0.1 and supported QEMU paths; [main-to-main conformance](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666), [producer recovery](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869).
  - **Subtasks: 15/15 checked.** The IDs below are stable summary IDs, not replacements for existing roadmap task IDs. A phase closes only when every required subtask is verified.
  - [x] **P0.01** — Document the canonical names and ownership of JoshFirmware, JoshBIOS, JoshBootloader, Josh Boot Protocol, Josh kernel and JoshOS — [responsibility map](POWER_ON_TO_DESKTOP_ROADMAP.md#01-naming-and-responsibility).
  - [x] **P0.02** — Define the initial fixed-width v0 boot structure, magic, version, size, memory map and framebuffer layout — [current protocol header](../kernel/src/josh_boot_protocol.h) (currently ABI 0.1).
  - [x] **P0.03** — Convert Josh and Limine handoffs to a common internal boot context — [K0](KERNEL_ROADMAP.md#k0--boot-contract-hardening), [kernel adapter](../kernel/src/boot_josh.c).
  - [x] **P0.04** — Implement initial validation for magic/version, required flags, framebuffer and bounded memory-map entries — [kernel adapter](../kernel/src/boot_josh.c).
  - [x] **P0.05** — Create host validation/malformed-input fixtures and pass the native host test gate — [host fixtures](../kernel/tests/test_boot_josh.c), [native post-merge tests](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535).
  - [x] **P0.06** — Demonstrate legacy JoshBootloader → canonical kernel handoff without Limine in QEMU — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785).
  - [x] **P0.07** — Freeze and publish the actual v0.x wire contract, replacing illustrative/stale fields in [BOOT_ABI.md](BOOT_ABI.md) with exact structure sizes, offsets, endianness, alignment, physical-address rules and required/optional field semantics. Confirm the owner boundaries in both repositories. — Published in [canonical ABI 0.1](https://github.com/joshuaparris-max/JoshOS/blob/1ead5c0ed9a1eac4167a5a96098faa2ee30110f2/docs/BOOT_ABI.md) and [producer ownership](https://github.com/Parris-Tech-Services/JoshBIOS/blob/b3e14b6ec1b0dc7ccdb3ac35d11bb31b9411bb35/docs/BOOT_ABI.md); eight compiler/header/architecture checks passed against exact source blobs. Experimental wire baseline; subsequent conformance verified below.
  - [x] **P0.08** — Specify extension/version compatibility and reject unknown required capabilities; define the minimum accepted minor version and test incompatible major, undersized and forward-compatible optional extensions. — Compatibility policy and malformed/optional-extension fixtures passed in both [consumer CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666) and [producer CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869).
  - [x] **P0.09** — Reconcile kernel and bootloader ABI definitions with one canonical schema or automated byte-layout comparison, including assembly offsets. Prevent cross-repo drift in CI. — Exact header, compiler/architecture layout and assembly-offset comparisons pass in permanent cross-repository CI ([consumer](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666), [producer](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869)).
  - [x] **P0.10** — Define memory ownership, lifetime, reserved ranges, pointer accessibility, map overlap/overflow policy and debug metadata retention; validate malformed inputs without trusting unbounded addresses. — Bounded reads, metadata snapshots, entry/framebuffer checks and allocator ownership policy implemented; producer map bounds enforced. [Contract](BOOT_ABI.md); [verified fixtures and boots](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666). Trusted firmware boundary, not arbitrary-RAM attestation.
  - [x] **P0.11** — Document and reconcile BIOS and UEFI producer/consumer fields, including EFI tables, boot device, command line, loader identity/version and optional metadata (entropy, modules, health and security). Distinguish implemented fields from deferred capabilities. — Actual BIOS/UEFI fields and explicitly deferred metadata reconciled in [canonical contract](BOOT_ABI.md); both real handoffs verified in [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666).
  - [x] **P0.12** — Version cross-layer interfaces and define immutable firmware, loader, kernel and userspace build identities; propagate/log them at the supported handoffs. — Versioned interfaces and source identity markers, firmware/loader/kernel/media/embedded-userspace digests recorded in [artifact](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666/artifacts/17348692720); [native regression CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584098145).
  - [x] **P0.13** — Define failure codes, diagnostic destinations and recovery responsibility for each boundary (firmware, loader, kernel, init, desktop); preserve serial evidence. — Failure and recovery owners documented in [contract](BOOT_ABI.md); negative configuration, rollback and BIOS/UEFI recovery passed in [producer CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869). Native init/desktop policy is specified, not claimed shipped.
  - [x] **P0.14** — Run shared ABI conformance fixtures against both producers and consumers, including invalid structures, missing required fields, optional extensions and version mismatches. — Shared malformed/compatibility fixtures compiled against both real headers; real producers validated through VM output and negative/recovery tests. [Consumer CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666), [producer CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869).
  - [x] **P0.15** — Verify the same pinned kernel through Limine BIOS/UEFI and JoshBootloader BIOS/UEFI, with matching contract evidence; record a reproducible compatibility matrix and formally approve the experimental v0 freeze. Keep physical parity as a separate gate. — Experimental ABI 0.1 freeze accepted for supported QEMU paths: four successful boots, byte-identical kernel extracted from all three media, exact source/firmware provenance. [Matrix](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666), [artifact](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666/artifacts/17348692720). Physical parity remains separate.
- [x] **Phase 1 — JoshBootloader → real Josh kernel:** FAT32 + ELF64 + x86-64 long mode. Verified complete for the supported QEMU legacy BIOS path, including static ELF rejection and recovery; [full CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987), [boot evidence](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987/artifacts/17349513262). Physical boot remains a separate gate. **Detailed tasks:** [Bootloader B1–B5, B15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md).
  - **Subtasks: 26/26 checked.** Source: [Bootloader roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md) B1–B5, B15.
  - [x] **P1.01** — block-read abstraction.
  - [x] **P1.02** — BIOS disk path isolated behind an INT 13h EDD adapter.
  - [x] **P1.03** — MBR/GPT partition discovery (GPT host-tested; MBR used by the integration image).
  - [x] **P1.04** — FAT32 reader.
  - [x] **P1.05** — 8.3 path lookup.
  - [x] **P1.06** — file size/range validation.
  - [x] **P1.07** — short-read/corruption/error handling.
  - [x] **P1.08** — validate ELF magic/class/endianness/machine.
  - [x] **P1.09** — inspect program headers.
  - [x] **P1.10** — reject overlapping/invalid ranges.
  - [x] **P1.11** — load PT_LOAD segments.
  - [x] **P1.12** — zero BSS.
  - [x] **P1.13** — honour alignment.
  - [x] **P1.14** — track loaded physical/virtual ranges.
  - [x] **P1.15** — expose entry point.
  - [x] **P1.16** — **UN-20261024-025-0093** reject unsupported relocation models explicitly. — Explicitly reject ET_DYN, ET_REL, PT_DYNAMIC, PT_INTERP and allocated REL/RELA/RELR in shared parser; host and actual VM rejection fixtures passed. [Merged PR #9](https://github.com/Parris-Tech-Services/JoshBIOS/pull/9).
  - [x] **P1.17** — verify long-mode CPU support.
  - [x] **P1.18** — build required page tables.
  - [x] **P1.19** — enable PAE/long mode/paging in correct sequence.
  - [x] **P1.20** — install temporary GDT.
  - [x] **P1.21** — establish known stack.
  - [x] **P1.22** — establish known register contract.
  - [x] **P1.23** — **UN-20261024-025-0107** jump to canonical kernel entry. — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987)
  - [x] **P1.24** — Legacy BIOS E820/VBE platform handoff and filesystem-based kernel discovery verified — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987)
  - [x] **P1.25** — Boot canonical kernel without Limine in QEMU — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987)
  - [x] **P1.26** — Add explicit negative fixtures for unsupported relocation models and repeat the complete legacy integration matrix; retain Limine reference. See Phase 24 for UEFI parity and Phase 0 for ABI freeze. — 14/14 additional legacy cases passed, with 128/256/512 MiB RAM, 1024×768 and 640×480 VBE, missing/corrupt/unsupported/staging-overlap candidate rejection, valid fallback and no handoff on exhausted candidates. Existing rollback, recovery, malformed config, UEFI and byte-identical Limine reference plus local 32-bit regression passed. [CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987), [verified raw logs and hashes](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50585613987/artifacts/17349513262). Merged tree verified identical to tested candidate.

### Native kernel

- [x] **Phase 2 — Exceptions and fault handling:** GDT, TSS, IDT, page fault, GP fault, double fault. Verified complete for supported native QEMU paths, including bounded stack traces and graphical panic screenshots. [Full CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937), [diagnostic evidence](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937/artifacts/17351540908). **Detailed tasks:** [Kernel K1](KERNEL_ROADMAP.md).
  - **Subtasks: 16/16 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K1.
  - [x] **P2.01** — GDT owned by the kernel.
  - [x] **P2.02** — TSS.
  - [x] **P2.03** — IDT.
  - [x] **P2.04** — exception stubs.
  - [x] **P2.05** — page-fault handler.
  - [x] **P2.06** — general-protection-fault handler.
  - [x] **P2.07** — double-fault strategy.
  - [x] **P2.08** — register dump.
  - [x] **P2.09** — **UN-20261024-152-0059** stack trace groundwork where feasible. — Frame-pointer groundwork: walk only the prevalidated owned bootstrap stack; max 12 frames, aligned monotonic links and executable kernel text return addresses. Invalid bounds, cycles and depth limit verified by host fixtures; four real fault traces passed.
  - [x] **P2.10** — **UN-20261024-152-0060** graphical + serial panic path. — Serial-first panic path with bounded allocation-free validated framebuffer rendering, recursive-fault guard and bounded UART polling. Five real graphical fault screenshots passed; early-fault path safely skips unavailable graphics.
  - [x] **P2.11** — invalid opcode.
  - [x] **P2.12** — double fault (forced #GP delivery failure).
  - [x] **P2.13** — divide-by-zero.
  - [x] **P2.14** — page fault.
  - [x] **P2.15** — general protection fault.
  - [x] **P2.16** — Verify graphical panic and bounded stack-trace output in deliberate fault tests. — Six real QEMU fault cases passed (UD, DE, PF, GP, DF and early UD), including five 1280x800 screenshots checked against actual pixels, four two-frame traces, seeded registers including RSP, exact CR2, and intentional trace skip for early/DF. Normal boot, keyboard and Ring 3 regression passed. [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937), [raw serial/screens/symbols](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937/artifacts/17351540908). Merged implementation tree identical to tested PR tree.
- [x] **Phase 3 — Physical memory:** Page-frame allocator based on firmware memory map. Allocator and deterministic tests recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); physical memory compatibility remains separate. **Detailed tasks:** [Kernel K2](KERNEL_ROADMAP.md).
  - **Subtasks: 8/8 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K2.
  - [x] **P3.01** — reserve kernel image.
  - [x] **P3.02** — reserve boot structures still in use.
  - [x] **P3.03** — reserve framebuffer.
  - [x] **P3.04** — reserve ACPI/firmware regions appropriately.
  - [x] **P3.05** — page-aligned allocation/free.
  - [x] **P3.06** — double-free detection in debug builds.
  - [x] **P3.07** — statistics for total/used/free pages.
  - [x] **P3.08** — deterministic allocator tests with synthetic memory maps.
- [x] **Phase 4 — Virtual memory:** Josh-owned page tables. Verified complete for the supported single-core native QEMU paths: protected critical stacks and isolated address-space creation, mapping and reclamation ([post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599553422)). SMP synchronisation and physical hardware remain separate. **Detailed tasks:** [Kernel K3](KERNEL_ROADMAP.md).
  - **Subtasks: 9/9 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K3.
  - [x] **P4.01** — own page tables after boot.
  - [x] **P4.02** — map kernel with explicit permissions.
  - [x] **P4.03** — NX where supported.
  - [x] **P4.04** — read-only kernel text/rodata after init.
  - [x] **P4.05** — framebuffer mapping.
  - [x] **P4.06** — MMIO mapping API.
  - [x] **P4.07** — temporary mapping mechanism.
  - [x] **P4.08** — **UN-20261024-152-0108** guard pages around critical stacks — [native boot, exception and Ring 3 smoke](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599553422).
  - [x] **P4.09** — **UN-20261024-152-0109** address-space abstraction for future processes — [two-root isolation, lifecycle and PMM-accounting runtime test](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599553422).
- [x] **Phase 5 — Kernel heap:** Small-object allocator. Heap milestone recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); broader SMP hardening remains separate. **Detailed tasks:** [Kernel K4](KERNEL_ROADMAP.md).
  - **Subtasks: 6/6 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K4.
  - [x] **P5.01** — small-object allocator.
  - [x] **P5.02** — page-backed heap growth.
  - [x] **P5.03** — allocation failure semantics.
  - [x] **P5.04** — zeroed allocation helper.
  - [x] **P5.05** — debug poisoning/canaries where useful.
  - [x] **P5.06** — leak/accounting hooks for tests.
- [x] **Phase 6 — Interrupts and time:** APIC/timer + interrupt-driven keyboard. Timer and IRQ milestone recorded complete in the [kernel roadmap](KERNEL_ROADMAP.md); keyboard IRQ smoke passed in [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535). **Detailed tasks:** [Kernel K5](KERNEL_ROADMAP.md).
  - **Subtasks: 8/8 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K5.
  - [x] **P6.01** — PIC transition/disable strategy.
  - [x] **P6.02** — local APIC detection.
  - [x] **P6.03** — IOAPIC where applicable.
  - [x] **P6.04** — timer source selection.
  - [x] **P6.05** — monotonic time.
  - [x] **P6.06** — sleep/deadline primitive.
  - [x] **P6.07** — interrupt-safe event queue.
  - [x] **P6.08** — replace keyboard polling with interrupt-driven input.
- [x] **Phase 7 — CPU/SMP:** CPUID + multiple-core startup. Verified complete for native QEMU xAPIC paths: four online CPUs, cross-core IPI round trips, concurrent PMM/heap operations and independent per-core cooperative scheduling ([green native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596)). Physical validation, x2APIC and thread migration remain separate. **Detailed tasks:** [Kernel K6](KERNEL_ROADMAP.md).
  - **Subtasks: 10/10 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K6.
  - [x] **P7.01** — CPUID capability inventory.
  - [x] **P7.02** — required-feature validation.
  - [x] **P7.03** — per-CPU state.
  - [x] **P7.04** — **UN-20261024-152-0160** application processor startup — [INIT/SIPI, per-AP GDT/TSS and online handshake](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596).
  - [x] **P7.05** — per-CPU stacks.
  - [x] **P7.06** — interrupt routing.
  - [x] **P7.07** — spinlock primitives.
  - [x] **P7.08** — **UN-20261024-152-0164** cross-CPU signalling — [serialized BSP/AP IPI round trips](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596).
  - [x] **P7.09** — **UN-20261024-152-0165** SMP-safe allocator and scheduler work — [concurrent PMM/heap accounting and independent scheduler switches](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596).
  - [x] **P7.10** — Boot with multiple virtual CPUs and prove independent work executes on application processors — [four online QEMU CPUs with verified independent work](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596).
- [x] **Phase 8 — Device model:** PCI/PCIe enumeration + driver matching. Verified for the native boot-time segment-0 device model: typed MMIO/PIO resource reservations, exclusive AHCI/e1000 ownership, capability-scoped userspace inventory and four QEMU configurations. Firmware-owned/unknown apertures remain read-only; hotplug, ECAM, IOMMU and physical certification are not claimed. **Detailed tasks:** [Kernel K7](KERNEL_ROADMAP.md).
  - **Subtasks: 7/7 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K7.
  - [x] **P8.01** — **UN-20261024-152-0177** PCI/PCIe enumeration. — [native PCI CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598077646)
  - [x] **P8.02** — **UN-20261024-152-0178** BAR parsing. — BAR-decode host tests in the same run
  - [x] **P8.03** — **UN-20261024-152-0179** MMIO/PIO resource model. — Boot-lifetime typed aperture sets, size/bounds and same-space non-overlap checks, config restoration/quarantine, AHCI/e1000 bounds; [PCI contract](PCI_DEVICE_MODEL.md), [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50686619424).
  - [x] **P8.04** — **UN-20261024-152-0180** device/driver matching. — e1000 and AHCI PCI matching in [native storage CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598323835)
  - [x] **P8.05** — **UN-20261024-152-0181** structured device tree/inventory exposed to userspace later. — Read-only 24-byte BDF inventory, explicit HANDLE_QUERY grant, validated Ring 3 copy-out and denied/invalid-pointer tests; [PR #92](https://github.com/joshuaparris-max/JoshOS/pull/92), [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50686619424).
  - [x] **P8.06** — **UN-20261024-152-0182** clear ownership/lifetime rules. — Exclusive boot-BSP claim, immutable inventory and reservations until shutdown, repeated-claim rejection, matched-driver enable checks and documented future NVMe adoption; [PCI contract](PCI_DEVICE_MODEL.md), [PR #94](https://github.com/joshuaparris-max/JoshOS/pull/94).
  - [x] **P8.07** — Verify native PCI/device inventory, resource bounds and driver matching against a QEMU device matrix. — Four passing configurations: Q35/e1000, Q35/VirtIO, i440FX/no NIC, Q35 PCIe-to-PCI bridged e1000; host bounds, live PIO/MMIO, unique BDF, ownership and Ring 3 ABI; [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50686619424).
- [x] **Phase 9 — Input:** PS/2 mouse → unified input events. Verified keyboard, PS/2 mouse, unified event queue, key state/modifiers, repeat, pointer events and the bounded Ring 3 input API; no blocking wait/wakeup primitive is claimed. **Detailed tasks:** [Kernel K8](KERNEL_ROADMAP.md).
  - **Subtasks: 7/7 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K8.
  - [x] **P9.01** — **UN-20261024-152-0192** PS/2 interrupt-driven keyboard. — [native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535)
  - [x] **P9.02** — **UN-20261024-152-0193** PS/2 mouse where useful for early desktop work. — Auxiliary-port init, IRQ12 handling and 3-byte packet decoding; QEMU monitor injection verifies `JOSHOS_INPUT_POINTER_OK` and `JOSHOS_INPUT_BUTTON_OK` ([run 50601406237](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601406237), [issue #63](https://github.com/joshuaparris-max/JoshOS/issues/63)).
  - [x] **P9.03** — **UN-20261024-152-0194** input event abstraction. — Unified bounded queue with key and pointer event types plus repeat/button metadata; host queue tests cover FIFO ordering and boundedness ([test_input.c](../kernel/tests/test_input.c)).
  - [x] **P9.04** — **UN-20261024-152-0195** key state/modifiers. — Shift/Ctrl/Alt decoder state and modifier propagation; host tests cover press/release and extended-key handling ([test_keyboard_decode.c](../kernel/tests/test_keyboard_decode.c)).
  - [x] **P9.05** — **UN-20261024-152-0196** repeat. — 500 ms delay and 50 ms repeat interval; host tests cover repeat timing, modifier updates, release and cancellation, and QEMU verifies `JOSHOS_INPUT_REPEAT_OK` ([test_input_repeat.c](../kernel/tests/test_input_repeat.c), [run 50601406237](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601406237)).
  - [x] **P9.06** — **UN-20261024-152-0197** pointer events. — Pointer-move and left/right/middle button events with current button mask; host tests cover signed deltas, Y-axis conversion, button transitions and overflow handling ([test_mouse_decode.c](../kernel/tests/test_mouse_decode.c)).
  - [x] **P9.07** — **UN-20261024-152-0198** userspace-facing input queue later. — Fixed 20-byte event ABI, non-blocking `JOSH_SYS_INPUT_READ` and `JOSH_SYS_INPUT_DROPPED` syscalls (ABI 0.2), bounded batch drain and overflow count. Host tests cover batch FIFO/backpressure; the Ring 3 test seeds a full queue, reads bounded batches, rejects invalid user pointers and reports dropped events ([issue #70](https://github.com/joshuaparris-max/JoshOS/issues/70), [PR #74](https://github.com/joshuaparris-max/JoshOS/pull/74), [run 50602496393](https://github.com/joshuaparris-max/JoshOS/actions/runs/50602496393)).
- [ ] **Phase 10 — Processes:** Context switching + scheduler. Partial — kernel-thread scheduler, context switching, guarded per-thread stacks, process/address-space object with per-task CR3/rsp0 switching, Ring 3 transition, user-task process lifecycle, exit-to-scheduler/wait/reap and CPL3 fault containment are verified; two independently mapped Ring 3 tasks, blocked process waits and bounded bootstrap-CPU timer preemption are also verified. General kernel/SMP preemption, migration, FPU context, and blocking input/IPC remain open. **Detailed tasks:** [Kernel K9](KERNEL_ROADMAP.md).
  - **Subtasks: 9/10 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K9.
  - [x] **P10.01** — **UN-20261024-152-0206** kernel thread primitive. — `scheduler_create_kernel_thread()` with guarded stacks; boot scheduler self-test and Phase 7 per-CPU independent-work proof ([scheduler.c](../kernel/src/scheduler.c), [run 50601146596](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596)).
  - [x] **P10.02** — **UN-20261024-152-0207** scheduler. — Fair cooperative round-robin scheduler with per-CPU scheduling state; boot self-test and Phase 7 SMP proof ([scheduler.c](../kernel/src/scheduler.c), [run 50601146596](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596)).
  - [x] **P10.03** — **UN-20261024-152-0208** context switching. — x86-64 callee-saved context switch exercised by the scheduler self-test and SMP independent-work test ([context_switch.S](../kernel/src/context_switch.S), [run 50601146596](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596)).
  - [x] **P10.04** — **UN-20261024-152-0209** per-thread kernel stack. — Scheduler thread slots allocate and verify guarded 16 KiB stacks through the Phase 4 stack arena ([paging.c](../kernel/src/paging.c), [run 50599553422](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599553422)).
  - [x] **P10.05** — **UN-20261024-152-0210** process/address-space object. — `process_t` owns a user address space, pid/thread identity, guarded kernel-stack reference and lifecycle/exit status; `scheduler_create_task_thread()` carries the address-space root and scheduler switching activates per-task CR3 and TSS `rsp0` ([PR #80](https://github.com/joshuaparris-max/JoshOS/pull/80), [run 50604445200](https://github.com/joshuaparris-max/JoshOS/actions/runs/50604445200)).
  - [x] **P10.06** — **UN-20261024-152-0211** user-mode transition. — Ring 3 entry, syscall dispatch and successful user exit verified by the native ELF bootstrap ([PR #33](https://github.com/joshuaparris-max/JoshOS/pull/33), [run 50580897535](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535)).
  - [x] **P10.07** — **UN-20261024-152-0212** process lifecycle. — User-mode process entry under the scheduler, `PROCESS_RUNNING`/`PROCESS_EXITED`/`PROCESS_FAULTED` lifecycle, and reap through `process_destroy()` ([PR #86](https://github.com/joshuaparris-max/JoshOS/pull/86), [run 50616852091](https://github.com/joshuaparris-max/JoshOS/actions/runs/50616852091)).
  - [x] **P10.08** — **UN-20261024-152-0213** wait/exit. — `JOSH_SYS_EXIT` marks the process exited and returns control to the scheduler; `process_wait()` waits and returns status; user-program exit status `0x2a` and wait/reap verified in boot self-test ([PR #86](https://github.com/joshuaparris-max/JoshOS/pull/86), [run 50616852091](https://github.com/joshuaparris-max/JoshOS/actions/runs/50616852091)).
  - [ ] **P10.09** — **UN-20261024-152-0214** basic signals/events only if the Josh process model needs them.
  - [x] **P10.10** — Run two isolated native tasks with distinct address spaces, scheduling, exit and fault recovery. — Two READY Ring 3 tasks with independent frames at identical user virtual addresses, contained fault and successful exit/reap, blocked wait/wake, and bounded BSP timer preemption against a non-yielding task ([main CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50618778932)); general SMP scheduling remains open.
- [ ] **Phase 11 — User/kernel boundary:** Ring 3 + syscall ABI. First native ELF64 Ring 3 program, syscall and successful exit verified: [merged ELF bootstrap PR #33](https://github.com/joshuaparris-max/JoshOS/pull/33), [native post-merge CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535). General ELF loader and full ABI are not complete. **Detailed tasks:** [Kernel K10](KERNEL_ROADMAP.md), [Kernel K11](KERNEL_ROADMAP.md). **First milestone verified; remaining phase-level tasks are tracked below.**
  - **Subtasks: 4/8 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K10.
  - [x] **P11.01** — Execute first native ELF64 Ring 3 bootstrap with validated page permissions, syscall and successful exit — [native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535)
  - [x] **P11.02** — **UN-20261024-152-0222** explicit syscall numbering/versioning. — Explicit ABI 0.5 version and numbered shared native definitions; prior PCI numbers preserved. Experimental, not a stable public ABI. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P11.03** — **UN-20261024-152-0223** argument validation.
  - [x] **P11.04** — **UN-20261024-152-0224** user-pointer validation/copy helpers. — Shared bounded copy-in/out, whole-range validation and kernel bounce buffers for the existing non-preemptible syscall/mapping contract; negative Ring 3 tests include invalid, overflowing, read-only and cross-page buffers ([main CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50618241588)). Concurrent mapping pinning remains future work.
  - [ ] **P11.05** — **UN-20261024-152-0225** stable error model.
  - [x] **P11.06** — **UN-20261024-152-0226** capability/handle model groundwork. — Bounded process-owned opaque handle table; non-reused tokens, rights attenuation, close/reset and cross-table denial tests; static console/input grants enforced at the syscall boundary ([PR #91](https://github.com/joshuaparris-max/JoshOS/pull/91), [exact kernel CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50619098815)). General file/IPC handles and public handle API remain open.
  - [ ] **P11.07** — **UN-20261024-152-0227** generated or shared syscall definitions where practical.
  - [ ] **P11.08** — **UN-20261024-152-0228** ABI tests.

### Native userspace and desktop

- [ ] **Phase 12 — Init/services:** Josh init + logging/service supervisor. Bounded in-memory static ELF64 multi-segment loading with rollback is verified. General executable launch, native init, service supervisor and logging remain. **Detailed tasks:** [Kernel K11](KERNEL_ROADMAP.md).
  - **Subtasks: 4/10 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K11.
  - [x] **P12.01** — Single-page ELF bootstrap verified; not a general executable loader — [native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535)
  - [ ] **P12.02** — **UN-20261024-152-0236** executable loader. — Bounded static ET_EXEC image loading now verified by P12.09; general runtime/file-backed executable launch remains open.
  - [x] **P12.03** — **UN-20261024-152-0237** first userspace init. — Independently compiled CPL3 init launches and waits for native shell. [PR #93](https://github.com/joshuaparris-max/JoshOS/pull/93); [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P12.04** — **UN-20261024-152-0238** service supervisor. — Initial shell restart supervision proven; general service dependency and policy management remain open. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P12.05** — **UN-20261024-152-0239** logging service.
  - [ ] **P12.06** — **UN-20261024-152-0240** shell moved out of the kernel. — Interactive shell is a separate native ELF in the opt-in native session ISO; default kernel diagnostic shell has not been removed. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P12.07** — **UN-20261024-152-0241** session service.
  - [ ] **P12.08** — **UN-20261024-152-0242** recovery/rescue target.
  - [x] **P12.09** — Map multiple ELF PT_LOAD segments with correct page permissions, BSS, guarded stack and failure cleanup. — Two independently loaded static ELF64 images, RX code, RW/NX data and zeroed BSS, unmapped stack guard, forced partial-allocation rollback and full reap/reclamation verified ([exact kernel CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50619098815)). Bounded BSP-only in-memory loading, not a filesystem/runtime loader.
  - [x] **P12.10** — Launch native init from a validated image and verify service startup, supervision and failure handling. — Validated embedded native init starts shell, supervises failure/restart and reaps children; successful and failing child programs exercised. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
- [ ] **Phase 13 — Storage:** QEMU block driver + partitions + filesystem. Partial — block API, PCI storage discovery, AHCI driver/runtime, partition parsing, VFS/mounts, caching, flush semantics and the persistent cross-reboot file proof are verified; NVMe I/O and the filesystem decision remain. **Detailed tasks:** [Kernel K12](KERNEL_ROADMAP.md).
  - **Subtasks: 10/12 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K12.
  - [x] **P13.01** — **UN-20261024-152-0252** block-device API. — block tests in [native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598323835)
  - [x] **P13.02** — **UN-20261024-152-0253** PCI storage discovery. — PCI storage classification (PR #44) and AHCI discovery in the same run
  - [x] **P13.03** — **UN-20261024-152-0254** one QEMU-friendly storage driver. — AHCI QEMU driver
  - [x] **P13.04** — **UN-20261024-152-0255** AHCI. — AHCI read/write/FLUSH/readback smoke in the same run
  - [ ] **P13.05** — **UN-20261024-152-0256** NVMe.
  - [x] **P13.06** — **UN-20261024-152-0257** partition parsing. — partition parser and host tests
  - [ ] **P13.07** — **UN-20261024-152-0258** filesystem decision.
  - [x] **P13.08** — **UN-20261024-152-0259** VFS. — VFS/tmpfs host tests
  - [x] **P13.09** — **UN-20261024-152-0260** mounts. — root and /data mount tests
  - [x] **P13.10** — **UN-20261024-152-0261** caching. — block-cache hit/write-through/invalidate/flush tests
  - [x] **P13.11** — **UN-20261024-152-0262** write ordering and flush semantics. — cache flush tests and AHCI FLUSH/readback markers
  - [x] **P13.12** — Create, edit and read back a native file across a VM reboot on a disposable disk; verify corruption and flush behavior. — PFS create/write/flush/readback and corruption detection across a real reboot on one disposable AHCI image; the root cause was writing to tmpfs `/phase13.dat` instead of `/persist/phase13.dat`. Evidence: [native CI run 50604430207](https://github.com/joshuaparris-max/JoshOS/actions/runs/50604430207), PR #49. PFS is a minimal flat store; no general hierarchical FS is claimed.
- [ ] **Phase 14 — Files/security model:** Handles + capabilities/permissions. Native file handles, permissions, capability isolation and negative tests remain. **Detailed tasks:** [Kernel K13](KERNEL_ROADMAP.md), [Kernel K19](KERNEL_ROADMAP.md).
  - **Subtasks: 1/16 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K13, K19.
  - [x] **P14.01** — **UN-20261024-152-0270** file/object handles. — Process-owned file/object tokens, rights attenuation, scoped RAM VFS, duplicate/final-close semantics, denied stale and foreign tokens. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P14.02** — **UN-20261024-152-0271** directory iteration.
  - [ ] **P14.03** — **UN-20261024-152-0272** metadata model.
  - [ ] **P14.04** — **UN-20261024-152-0273** permissions/capabilities.
  - [ ] **P14.05** — **UN-20261024-152-0274** namespace/mount model.
  - [ ] **P14.06** — **UN-20261024-152-0275** device nodes only if they fit the Josh model.
  - [ ] **P14.07** — **UN-20261024-152-0276** stable application-facing file service above raw kernel APIs.
  - [ ] **P14.08** — **UN-20261024-152-0379** W^X memory policy.
  - [ ] **P14.09** — **UN-20261024-152-0380** NX.
  - [ ] **P14.10** — **UN-20261024-152-0381** SMEP/SMAP where available.
  - [ ] **P14.11** — **UN-20261024-152-0382** user/kernel isolation.
  - [ ] **P14.12** — **UN-20261024-152-0383** randomised identifiers/ASLR strategy where meaningful.
  - [ ] **P14.13** — **UN-20261024-152-0384** entropy subsystem.
  - [ ] **P14.14** — **UN-20261024-152-0385** capability-based authority or another explicit permission model.
  - [ ] **P14.15** — **UN-20261024-152-0386** signed/verified executable policy if adopted.
  - [ ] **P14.16** — **UN-20261024-152-0387** fuzzable parsers for filesystem/network/protocol inputs.
- [ ] **Phase 15 — Native graphics architecture:** Surface/buffer abstraction. Framebuffer foundation exists; independent process surfaces and buffer protocol remain. **Detailed tasks:** [Kernel K16](KERNEL_ROADMAP.md).
  - **Subtasks: 0/7 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K16.
  - [ ] **P15.01** — **UN-20261024-152-0341** generic framebuffer surface abstraction.
  - [ ] **P15.02** — **UN-20261024-152-0342** damage tracking.
  - [ ] **P15.03** — **UN-20261024-152-0343** compositor-facing buffer model.
  - [ ] **P15.04** — **UN-20261024-152-0344** input-to-surface routing.
  - [ ] **P15.05** — **UN-20261024-152-0345** display modes.
  - [ ] **P15.06** — **UN-20261024-152-0346** multi-monitor model.
  - [ ] **P15.07** — **UN-20261024-152-0347** GPU acceleration only after the software path is stable.
- [ ] **Phase 16 — Native compositor:** Move Josh Window System out of the browser prototype. Native multi-process compositor still requires end-to-end evidence. **Detailed tasks:** [Kernel K16](KERNEL_ROADMAP.md), [Product roadmap](product/ROADMAP.md).
  - **Subtasks: 1/5 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K16; [Product experience roadmap](product/OS_EXPERIENCE_ROADMAP.md) P6/P14.
  - [ ] **P16.01** — Define native compositor IPC and surface lifecycle, referencing Phase 15 buffer contracts. — Bounded parent/child IPC, authenticated sender and copied client tile lifecycle verified; general surface/buffer contracts remain open. [PR #95](https://github.com/joshuaparris-max/JoshOS/pull/95)
  - [ ] **P16.02** — Move window creation, focus, stacking and clipping outside the kernel into a real compositor service. — Independent userspace compositor controls two clients, focus and positions; general stacking/clipping lifecycle remains open. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P16.03** — Implement move, resize, minimise, maximise and snap for independent native process windows. — Keyboard-controlled movement and close verified; resizing, minimise, maximise and snap remain open. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [ ] **P16.04** — Route keyboard and pointer events with focus isolation; handle client disconnect and redraw. — Focused keyboard input, independent update and disconnect/redraw verified; pointer routing remains open. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
  - [x] **P16.05** — Verify two native clients submit buffers and render in separate movable windows without Chromium or Linux. — Two separately compiled native clients submit pixels through IPC; QEMU framebuffer assertions verify focus, independent updates, movement, disconnect and continued interaction without Linux or Chromium. [native compositor/session CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50687299530)
- [ ] **Phase 17 — Native desktop:** Dock, launcher, settings, notifications. Native desktop remains distinct from the working Linux-backed desktop. **Detailed tasks:** [Product roadmap](product/ROADMAP.md), [Power-on-to-desktop roadmap](POWER_ON_TO_DESKTOP_ROADMAP.md).
  - **Subtasks: 0/17 checked.** Source: [Product experience roadmap](product/OS_EXPERIENCE_ROADMAP.md) P4–P8.
  - [ ] **P17.01** — **UN-20261024-154-0165** canonical App model. (native implementation)
  - [ ] **P17.02** — **UN-20261024-154-0166** canonical Window model. (native implementation)
  - [ ] **P17.03** — **UN-20261024-154-0167** focus/stacking. (native implementation)
  - [ ] **P17.04** — **UN-20261024-154-0168** move/resize/minimise/maximise. (native implementation)
  - [ ] **P17.05** — **UN-20261024-154-0169** snapping. (native implementation)
  - [ ] **P17.06** — **UN-20261024-154-0170** workspaces if they solve a real need. (native implementation)
  - [ ] **P17.07** — **UN-20261024-154-0171** launcher / command palette. (native implementation)
  - [ ] **P17.08** — **UN-20261024-154-0172** dock. (native implementation)
  - [ ] **P17.09** — **UN-20261024-154-0173** status/menu area. (native implementation)
  - [ ] **P17.10** — **UN-20261024-154-0174** notifications. (native implementation)
  - [ ] **P17.11** — **UN-20261024-154-0175** Settings. (native implementation)
  - [ ] **P17.12** — **UN-20261024-154-0176** Files. (native implementation)
  - [ ] **P17.13** — **UN-20261024-154-0177** Terminal. (native implementation)
  - [ ] **P17.14** — **UN-20261024-154-0178** Text Editor. (native implementation)
  - [ ] **P17.15** — Run native launcher/dock, settings persistence and notification service.
  - [ ] **P17.16** — Verify native session startup and recovery; demonstrate a usable desktop without Linux or Chromium.
  - [ ] **P17.17** — Verify keyboard navigation and accessibility against the shared product design rules.

### Devices, installation and security

- [ ] **Phase 18 — Networking:** NIC → Ethernet → ARP → IPv4 → DHCP → DNS → TCP. Protocol codecs, loopback, e1000 bring-up, ARP cache/routing state and live ICMP exist; DHCP, DNS and TCP end-to-end tests remain. The QEMU e1000 path is verified live by [network smoke CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599182575). **Detailed tasks:** [Kernel K14](KERNEL_ROADMAP.md).
  - **Subtasks: 14/21 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K14.
  - [x] **P18.01** — network device abstraction.
  - [x] **P18.02** — loopback device + live kernel self-test.
  - [x] **P18.03** — **UN-20261024-152-0288** first QEMU NIC driver.
  - [x] **P18.04** — Ethernet frame encode/decode primitives.
  - [x] **P18.05** — ARP packet encode/decode primitives.
  - [x] **P18.06** — IPv4 packet encode/decode + header checksum primitives.
  - [x] **P18.07** — ICMP echo validation/reply primitive.
  - [x] **P18.08** — UDP datagram encode/decode + IPv4 pseudo-header checksum primitive.
  - [x] **P18.09** — DHCP OFFER/ACK reply parser.
  - [x] **P18.10** — DNS A-query builder + A-response parser.
  - [x] **P18.11** — TCP segment parser + IPv4 checksum primitive.
  - [x] **P18.12** — **UN-20261024-152-0297** ARP cache and neighbour state.
  - [x] **P18.13** — **UN-20261024-152-0298** IPv4 interface/routing state.
  - [x] **P18.14** — **UN-20261024-152-0299** live ICMP over a NIC.
  - [ ] **P18.15** — **UN-20261024-152-0300** live UDP endpoints.
  - [ ] **P18.16** — **UN-20261024-152-0301** DHCP client state machine, timers and lease renewal.
  - [ ] **P18.17** — **UN-20261024-152-0302** DNS resolver transport/cache.
  - [ ] **P18.18** — **UN-20261024-152-0303** TCP connection state machine, retransmission, flow control and timers.
  - [ ] **P18.19** — **UN-20261024-152-0304** sockets or deliberately chosen Josh networking API.
  - [ ] **P18.20** — **UN-20261024-152-0305** later IPv6.
  - [ ] **P18.21** — Obtain a native IP address and perform a real end-to-end fetch from another machine in a controlled test.
- [ ] **Phase 19 — USB:** xHCI + enumeration + HID. Native xHCI, device enumeration and HID acceptance remain. **Detailed tasks:** [Kernel K15](KERNEL_ROADMAP.md).
  - **Subtasks: 0/9 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K15.
  - [ ] **P19.01** — **UN-20261024-152-0324** controller discovery.
  - [ ] **P19.02** — **UN-20261024-152-0325** xHCI first for modern machines.
  - [ ] **P19.03** — **UN-20261024-152-0326** transfer rings.
  - [ ] **P19.04** — **UN-20261024-152-0327** hub enumeration.
  - [ ] **P19.05** — **UN-20261024-152-0328** HID keyboard/mouse.
  - [ ] **P19.06** — **UN-20261024-152-0329** mass storage.
  - [ ] **P19.07** — **UN-20261024-152-0330** hotplug.
  - [ ] **P19.08** — **UN-20261024-152-0331** power/state handling.
  - [ ] **P19.09** — Verify keyboard and mouse enumeration and events on a QEMU xHCI target before physical USB tests.
- [ ] **Phase 20 — Audio:** Virtual audio device first. Native PCM device and audio service remain; Linux PipeWire is a separate track. **Detailed tasks:** [Kernel K17](KERNEL_ROADMAP.md).
  - **Subtasks: 0/6 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K17.
  - [ ] **P20.01** — **UN-20261024-152-0355** audio device abstraction.
  - [ ] **P20.02** — **UN-20261024-152-0356** one virtual/test driver.
  - [ ] **P20.03** — **UN-20261024-152-0357** stream/ring-buffer model.
  - [ ] **P20.04** — **UN-20261024-152-0358** mixer/service in userspace where practical.
  - [ ] **P20.05** — **UN-20261024-152-0359** real hardware expansion later.
  - [ ] **P20.06** — Verify PCM playback through native audio service with a real virtual device.
- [ ] **Phase 21 — Power management:** ACPI parsing + shutdown/reboot. ACPI S5 power-off and FADT reset-register reboot are verified in QEMU; CPU idle and suspend/resume remain. **Detailed tasks:** [Kernel K18](KERNEL_ROADMAP.md).
  - **Subtasks: 4/8 checked.** Source: [Kernel roadmap](KERNEL_ROADMAP.md) K18.
  - [x] **P21.01** — **UN-20261024-152-0365** ACPI discovery/parsing. — MADT, FADT power fields and a bounded DSDT `_S5` package parse; host fixtures cover FADT/S5 and absent/malformed fallbacks ([test_acpi.c](../kernel/tests/test_acpi.c), [PR #50](https://github.com/joshuaparris-max/JoshOS/pull/50)). Not a general AML evaluator.
  - [x] **P21.02** — **UN-20261024-152-0366** clean power-off. — PM1 S5 power-off verified in a disposable QEMU VM; host tests cover the two-phase PM1a/PM1b write sequence ([run 50598935677](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598935677)).
  - [x] **P21.03** — **UN-20261024-152-0367** reboot paths. — FADT reset-register reboot verified in QEMU, with the 8042 path retained as documented fallback; host tests cover reset-register writes ([PR #50](https://github.com/joshuaparris-max/JoshOS/pull/50)).
  - [ ] **P21.04** — **UN-20261024-152-0368** CPU idle.
  - [ ] **P21.05** — **UN-20261024-152-0369** suspend/resume design.
  - [ ] **P21.06** — **UN-20261024-152-0370** laptop lid/battery model later.
  - [ ] **P21.07** — **UN-20261024-152-0371** wake events.
  - [x] **P21.08** — Verify controlled shutdown and reboot in QEMU; test suspend/resume on supported hardware separately. — Shutdown and reboot verified in disposable QEMU runs with retained `power-smoke-*.log` evidence ([run 50598935677](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598935677)); suspend/resume on supported hardware remains open under P21.05.
- [ ] **Phase 22 — Installer:** Disk installation. Partial — a read-only target-definition, inventory and approval planner plus a guarded disposable-image executor for partition/filesystem creation and marker installation are merged; full OS payload installation, bootloader installation and first-boot proof remain. **Detailed tasks:** [Product roadmap](product/ROADMAP.md), [Power-on-to-desktop roadmap](POWER_ON_TO_DESKTOP_ROADMAP.md).
  - **Subtasks: 2/7 checked.** Source: [Product roadmap](product/ROADMAP.md); [Product experience roadmap](product/OS_EXPERIENCE_ROADMAP.md) P5/P10.
  - [x] **P22.01** — Define explicit supported installation targets, minimum space and boot mode. — planner validation (GPT/MBR vs UEFI/legacy, 20 GiB root minimum, 512 MiB ESP) in [product CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598721953)
  - [x] **P22.02** — Build read-only disk inventory and explicit user approval for the exact target; never assume or erase the host disk. — read-only lsblk/fixture inventory, live-device and removable refusal, explicit reuse gates; no execution path
  - [ ] **P22.03** — Implement partition/filesystem creation and verified installation onto a disposable VM disk. — Guarded disposable-image execution verified GPT ESP+ext4 creation and marker installation (PR #58, [CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50600851699)); full OS payload and boot remain.
  - [ ] **P22.04** — Install bootloader and boot entry for supported BIOS/UEFI modes.
  - [ ] **P22.05** — Verify first boot with USB removed, account/session setup and persistence.
  - [ ] **P22.06** — Test interrupted installation, non-destructive recovery and rollback.
  - [ ] **P22.07** — Verify physical installation only after explicit approval and a tested backup.
- [ ] **Phase 23 — Updates/recovery:** Previous-known-good boot. Partial — bootloader previous-good and recovery fallback passed ([legacy and UEFI recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785)); full OS update/rollback not complete. **Detailed tasks:** [Bootloader B8–B9](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [Product roadmap](product/ROADMAP.md).
  - **Subtasks: 1/20 checked.** Source: [Bootloader roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md) B8–B9; [Product experience roadmap](product/OS_EXPERIENCE_ROADMAP.md) P9.
  - [x] **P23.01** — Verify malformed boot configuration, previous-known-good fallback and recovery kernel fallback in QEMU — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785)
  - [ ] **P23.02** — selected entry ID.
  - [ ] **P23.03** — attempt counter.
  - [ ] **P23.04** — pending-good flag.
  - [ ] **P23.05** — last successful entry.
  - [ ] **P23.06** — last failure stage.
  - [ ] **P23.07** — update generation.
  - [ ] **P23.08** — locate recovery kernel/image.
  - [ ] **P23.09** — verify it.
  - [ ] **P23.10** — load it.
  - [ ] **P23.11** — pass recovery reason/boot health.
  - [ ] **P23.12** — show what layer is updating.
  - [ ] **P23.13** — distinguish firmware/bootloader/kernel/base OS/apps.
  - [ ] **P23.14** — download before reboot where possible.
  - [ ] **P23.15** — preserve previous-known-good.
  - [ ] **P23.16** — clear restart requirement.
  - [ ] **P23.17** — progress based on real work.
  - [ ] **P23.18** — interruption-safe design.
  - [ ] **P23.19** — understandable rollback.
  - [ ] **P23.20** — Deliberately break a new OS update and demonstrate automatic recovery to the known-good version without losing user data.
- [ ] **Phase 24 — UEFI JoshBootloader:** `.efi` loader + GOP + memory map + `ExitBootServices()`. Verified in OVMF: the Josh-owned UEFI loader boots the canonical kernel without Limine, reaches `JOSHOS_BOOT_OK`, and passes recovery plus malformed-config and corrupt-kernel fixtures; [UEFI CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50593009404). The explicitly deferred UEFI block path (P24.08) remains open. **Detailed tasks:** [Bootloader B5, B15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [ABI](BOOT_ABI.md).
  - **Subtasks: 9/10 checked.** Source: [Bootloader roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md) B1/B5/B15; [ABI](BOOT_ABI.md).
  - [x] **P24.01** — Build and boot UEFI image in OVMF; recovery fallback smoke test passed — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785)
  - [x] **P24.02** — file/block access. — [UEFI OVMF boot](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50593009404) loads config and kernel from the FAT volume
  - [x] **P24.03** — GOP framebuffer. — `JOSHUEFI_GOP_OK`
  - [x] **P24.04** — UEFI memory map. — `JOSHUEFI_MEMORY_MAP_OK`
  - [x] **P24.05** — ACPI/SMBIOS tables. — `JOSHOS_RSDP_OK` / `JOSHOS_SMBIOS_OK` are now required by `uefi-smoke`
  - [x] **P24.06** — loaded-image/device path. — the loader opens the volume from the `LoadedImage` protocol's device handle; no separate `DevicePath` traversal is used
  - [x] **P24.07** — final ExitBootServices sequence. — `JOSHUEFI_EXIT_BOOT_SERVICES_OK`
  - [ ] **P24.08** — **UN-20261024-025-0059** UEFI file/block path later.
  - [x] **P24.09** — Verify Josh-owned UEFI loader loads the exact canonical kernel without Limine and reaches JOSHOS_BOOT_OK, with GOP and final memory map evidence. — [UEFI CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50593009404); exact-kernel conformance in [Phase 0 main-to-main matrix](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666)
  - [x] **P24.10** — Reconcile the UEFI contract with Phase 0 and exercise invalid-image/fallback matrix; merge current integration after passing evidence. — [Phase 0 conformance](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666) and [UEFI malformed-config / corrupt-kernel fixtures](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50593009404) passed
- [ ] **Phase 25 — Secure/measured boot:** Image signatures + TPM measurements. Partial — kernel SHA-256 hashing is implemented in both loaders and its digest is displayed and verified; signature policy, module hashing and TPM measurement remain. **Detailed tasks:** [Bootloader B10–B11](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md), [Firmware F12](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 1/20 checked.** Source: [Bootloader roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOTLOADER_ROADMAP.md) B10–B11; [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F12.
  - [ ] **P25.01** — **UN-20261024-025-0271** hash kernel/modules. — kernel SHA-256 is implemented in both loaders; module hashing awaits module support
  - [x] **P25.02** — **UN-20261024-025-0272** display hashes in diagnostics. — `JOSHBOOT_KERNEL_SHA256` / `JOSHUEFI_KERNEL_SHA256` in [run 50594654398](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50594654398); the bridge and OVMF smoke tests compare the digest with `sha256sum` of the kernel
  - [ ] **P25.03** — **UN-20261024-025-0273** optional signature metadata.
  - [ ] **P25.04** — **UN-20261024-025-0274** verification result in Josh Boot Protocol.
  - [ ] **P25.05** — **UN-20261024-025-0275** development override clearly marked.
  - [ ] **P25.06** — **UN-20261024-025-0276** later release-key enforcement.
  - [ ] **P25.07** — measure bootloader config/kernel/modules.
  - [ ] **P25.08** — extend defined PCRs.
  - [ ] **P25.09** — expose event log pointer/data.
  - [ ] **P25.10** — pass state to kernel.
  - [ ] **P25.11** — **TASK-00935** reproducible builds.
  - [ ] **P25.12** — **TASK-00936** release signing.
  - [ ] **P25.13** — **TASK-00937** measured boot.
  - [ ] **P25.14** — **TASK-00938** TPM event log.
  - [ ] **P25.15** — **TASK-00939** Secure Boot-compatible UEFI path if adopted.
  - [ ] **P25.16** — **TASK-00940** firmware write-protection strategy.
  - [ ] **P25.17** — **TASK-00941** update signature verification.
  - [ ] **P25.18** — **TASK-00942** development/release trust separation.
  - [ ] **P25.19** — **TASK-00943** secrets/keys never embedded in public source.
  - [ ] **P25.20** — Demonstrate valid signed image boots and tampered image is rejected, with trustworthy measurement and recovery evidence.

### Firmware and physical target

- [ ] **Phase 26 — JoshFirmware in emulation:** coreboot/QEMU payload. Verified in emulation: pinned coreboot builds and boots SeaBIOS → JoshBootloader → canonical JoshOS kernel with ordered serial markers; malformed-config, recovery and rollback fixtures pass; independent CI runs produced a byte-identical ROM. Pinned toolchain/container and explicit image size/layout checks remain. **Detailed tasks:** [Firmware F1, F15](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 13/15 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F1/F15.
  - [ ] **P26.01** — **TASK-00876** establish reproducible firmware build container/toolchain.
  - [x] **P26.02** — **TASK-00877** boot a JoshFirmware/JoshBIOS payload under a supported virtual firmware environment. — [coreboot QEMU CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016)
  - [x] **P26.03** — **TASK-00878** serial console from earliest practical stage. — [coreboot QEMU evidence](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016/artifacts/17349883454)
  - [x] **P26.04** — **TASK-00879** deterministic build metadata. — two independent CI runs produced the same ROM SHA-256 (`f85f223d…f2d5`): [run 50586562016](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016), [run 50587964001](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50587964001)
  - [x] **P26.05** — **TASK-00880** CI launches firmware → JoshBootloader → test payload. — [coreboot QEMU CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016)
  - [x] **P26.06** — **TASK-00881** record firmware stage timings. — [firmware-timings.json](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016/artifacts/17349883454)
  - [x] **P26.07** — reproducible build. — [coreboot QEMU CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50587964001) reproduced the byte-identical ROM from [run 50586562016](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016); pinned-toolchain enforcement remains P26.01
  - [ ] **P26.08** — image size/layout constraints.
  - [x] **P26.09** — firmware boots in QEMU. — [coreboot QEMU CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016)
  - [x] **P26.10** — serial milestones appear. — [ordered markers](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016/artifacts/17349883454)
  - [x] **P26.11** — bootloader is found. — [JOSHBOOT_PARTITION_OK/FAT32_OK](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016/artifacts/17349883454)
  - [x] **P26.12** — kernel hand-off occurs. — [JOSHOS_BOOT_OK](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50586562016/artifacts/17349883454)
  - [x] **P26.13** — failure/recovery fixtures behave as expected. — [coreboot failure/recovery CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50590855266) rejected malformed configs, fell back through previous to recovery, and rolled back after three pending-current boots
  - [x] **P26.14** — Configure parallel CI lanes for bootloader and coreboot and run the legacy/UEFI acceptance job — [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785)
  - [x] **P26.15** — Verify pinned coreboot firmware build, ordered boot chain, ROM checksum and artifact evidence; merge firmware PR only after both lanes pass. — [both CI lanes passed and PR #7 merged](https://github.com/Parris-Tech-Services/JoshBIOS/pull/7)
- [ ] **Phase 27 — CPU reset / early firmware:** Earliest serial marker possible. Ordered timing tooling exists; reset-to-loader trace still requires successful firmware integration. **Detailed tasks:** [Firmware F1, F3](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/16 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F3/F14.
  - [ ] **P27.01** — **TASK-00882** reset-vector path understood.
  - [ ] **P27.02** — **TASK-00883** CPU microcode policy.
  - [ ] **P27.03** — **TASK-00884** early temporary execution environment.
  - [ ] **P27.04** — **TASK-00885** chipset/SoC initialisation.
  - [ ] **P27.05** — **TASK-00886** clock/timer availability.
  - [ ] **P27.06** — **TASK-00887** cache configuration required during bring-up.
  - [ ] **P27.07** — **TASK-00888** CPU feature discovery.
  - [ ] **P27.08** — **TASK-00889** bootstrap processor/application processor policy.
  - [ ] **P27.09** — **TASK-00890** platform watchdog handling.
  - [ ] **P27.10** — reset → first serial marker.
  - [ ] **P27.11** — reset → DRAM ready.
  - [ ] **P27.12** — DRAM ready → display.
  - [ ] **P27.13** — display → firmware ready.
  - [ ] **P27.14** — firmware ready → JoshBootloader.
  - [ ] **P27.15** — total firmware duration.
  - [ ] **P27.16** — Capture a reproducible trace from virtual reset through the first firmware serial marker to JoshBootloader.
- [ ] **Phase 28 — Firmware hardware discovery:** PCI/storage/USB/display inventory. Native firmware platform device discovery acceptance remains. **Detailed tasks:** [Firmware F5](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/10 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F5.
  - [ ] **P28.01** — **TASK-00897** SPI/flash access.
  - [ ] **P28.02** — **TASK-00898** RTC.
  - [ ] **P28.03** — **TASK-00899** essential PCI/PCIe enumeration.
  - [ ] **P28.04** — **TASK-00900** boot storage visibility.
  - [ ] **P28.05** — **TASK-00901** USB keyboard for setup/boot selection where practical.
  - [ ] **P28.06** — **TASK-00902** display/console path.
  - [ ] **P28.07** — **TASK-00903** TPM detection.
  - [ ] **P28.08** — **TASK-00904** basic temperature/fan information if safely accessible.
  - [ ] **P28.09** — **TASK-00905** firmware settings storage.
  - [ ] **P28.10** — Verify firmware discovers boot storage, PCI, display and input in the named emulated hardware profile.
- [ ] **Phase 29 — ACPI/SMBIOS generation:** Josh-created platform tables. Josh-generated ACPI/SMBIOS tables consumed by the kernel remain. **Detailed tasks:** [Firmware F6](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/9 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F6.
  - [ ] **P29.01** — **TASK-00906** ACPI RSDP/tables.
  - [ ] **P29.02** — **TASK-00907** MADT/APIC information.
  - [ ] **P29.03** — **TASK-00908** FADT/power information.
  - [ ] **P29.04** — **TASK-00909** MCFG where appropriate.
  - [ ] **P29.05** — **TASK-00910** HPET/table data if used.
  - [ ] **P29.06** — **TASK-00911** SMBIOS.
  - [ ] **P29.07** — **TASK-00912** board/vendor identification.
  - [ ] **P29.08** — **TASK-00913** firmware version/build information.
  - [ ] **P29.09** — Validate generated ACPI/SMBIOS checksums and structure bounds; boot canonical kernel and prove it consumes those tables.
- [ ] **Phase 30 — Firmware POST/diagnostics:** Real stage diagnostics. Simulated POST failure and intelligible diagnostic output remain. **Detailed tasks:** [Firmware F7](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/12 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F7.
  - [ ] **P30.01** — **TASK-00914** appears only after display is reliable.
  - [ ] **P30.02** — **TASK-00915** does not block boot for decorative animation.
  - [ ] **P30.03** — **TASK-00916** key hints use real supported keys/actions.
  - [ ] **P30.04** — **TASK-00917** version/build available.
  - [ ] **P30.05** — **TASK-00918** optional quiet/verbose mode.
  - [ ] **P30.06** — **TASK-00919** serial logging continues underneath.
  - [ ] **P30.07** — explicit failed stage.
  - [ ] **P30.08** — board ID.
  - [ ] **P30.09** — error code.
  - [ ] **P30.10** — recovery action.
  - [ ] **P30.11** — log/serial availability.
  - [ ] **P30.12** — Inject a simulated hardware initialisation failure and verify visible stage/error/recovery diagnostics with serial evidence.
- [ ] **Phase 31 — Firmware setup UI:** System / Boot / Security / Recovery. Persistent firmware setup settings and behavioural tests remain. **Detailed tasks:** [Firmware F8–F10](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/31 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F8–F10.
  - [ ] **P31.01** — CPU.
  - [ ] **P31.02** — RAM.
  - [ ] **P31.03** — board.
  - [ ] **P31.04** — firmware build.
  - [ ] **P31.05** — time/date.
  - [ ] **P31.06** — default boot entry.
  - [ ] **P31.07** — boot-device order.
  - [ ] **P31.08** — timeout.
  - [ ] **P31.09** — one-time next boot.
  - [ ] **P31.10** — external media policy.
  - [ ] **P31.11** — TPM state.
  - [ ] **P31.12** — Secure Boot state when relevant.
  - [ ] **P31.13** — firmware verification state.
  - [ ] **P31.14** — development/release mode.
  - [ ] **P31.15** — reset firmware settings.
  - [ ] **P31.16** — boot recovery image.
  - [ ] **P31.17** — previous-known-good firmware.
  - [ ] **P31.18** — diagnostics.
  - [ ] **P31.19** — firmware update/recovery.
  - [ ] **P31.20** — internal system disk.
  - [ ] **P31.21** — USB/removable media.
  - [ ] **P31.22** — network boot later if explicitly supported.
  - [ ] **P31.23** — firmware recovery image.
  - [ ] **P31.24** — **TASK-00920** versioned settings schema.
  - [ ] **P31.25** — **TASK-00921** defaults.
  - [ ] **P31.26** — **TASK-00922** validation.
  - [ ] **P31.27** — **TASK-00923** recovery from corrupt settings.
  - [ ] **P31.28** — **TASK-00924** atomic update where possible.
  - [ ] **P31.29** — **TASK-00925** reset-to-default.
  - [ ] **P31.30** — **TASK-00926** migration between firmware versions.
  - [ ] **P31.31** — Provide firmware device inventory UI and verify setup settings persist and change boot behavior across reset.
- [ ] **Phase 32 — Firmware updater:** Signed A/B or recoverable update path. Signed, recoverable firmware update and interrupted-update tests remain. **Detailed tasks:** [Firmware F11–F13](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/14 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F11/F13.
  - [ ] **P32.01** — **TASK-00927** signed firmware artefacts.
  - [ ] **P32.02** — **TASK-00928** board identity check.
  - [ ] **P32.03** — **TASK-00929** image compatibility check.
  - [ ] **P32.04** — **TASK-00930** power/interruption strategy.
  - [ ] **P32.05** — **TASK-00931** previous-known-good or recovery image.
  - [ ] **P32.06** — **TASK-00932** update status logging.
  - [ ] **P32.07** — **TASK-00933** explicit development override.
  - [ ] **P32.08** — **TASK-00934** anti-rollback policy only once recovery is mature.
  - [ ] **P32.09** — external programmer for development boards.
  - [ ] **P32.10** — protected recovery region where hardware permits.
  - [ ] **P32.11** — removable recovery media.
  - [ ] **P32.12** — previous-known-good image.
  - [ ] **P32.13** — minimal firmware recovery UI.
  - [ ] **P32.14** — Exercise invalid signature, wrong board, interrupted update and known-good rollback in emulation before any physical test.
- [ ] **Phase 33 — First physical firmware target:** One exact coreboot-supported machine. Exact target selected; no approved physical firmware flash or repeatable physical acceptance yet. **Detailed tasks:** [Firmware F0, F2, physical milestone](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md), [Compaq 610 target](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/HARDWARE_TARGET_COMPAQ_610.md).
  - **Subtasks: 1/37 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F0/F2/physical milestone; [Compaq 610](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/HARDWARE_TARGET_COMPAQ_610.md).
  - [x] **P33.01** — choose one exact development system — DadLAN Laptop #10 / Compaq 610.
  - [ ] **P33.02** — **TASK-00868** capture exact baseboard/revision and firmware identifiers.
  - [ ] **P33.03** — **TASK-00869** identify firmware flash chip.
  - [ ] **P33.04** — **TASK-00870** obtain/read a known-good firmware image.
  - [ ] **P33.05** — **TASK-00871** verify external programmer compatibility.
  - [ ] **P33.06** — **TASK-00872** document recovery wiring and voltage.
  - [ ] **P33.07** — **TASK-00873** preserve vendor-specific board data where required.
  - [ ] **P33.08** — **TASK-00874** test recovery procedure before flashing experimental firmware.
  - [ ] **P33.09** — **TASK-00875** keep experimental and release keys separate.
  - [ ] **P33.10** — manufacturer/model/revision.
  - [ ] **P33.11** — CPU/SoC.
  - [ ] **P33.12** — chipset/PCH.
  - [ ] **P33.13** — DRAM topology.
  - [ ] **P33.14** — SPI flash part and size.
  - [ ] **P33.15** — EC/super-I/O.
  - [ ] **P33.16** — storage controllers.
  - [ ] **P33.17** — network devices.
  - [ ] **P33.18** — display/graphics path.
  - [ ] **P33.19** — USB controllers.
  - [ ] **P33.20** — TPM.
  - [ ] **P33.21** — firmware recovery method.
  - [ ] **P33.22** — known binary blobs.
  - [ ] **P33.23** — unsupported features.
  - [ ] **P33.24** — **TASK-00944** exact board documented.
  - [ ] **P33.25** — **TASK-00945** recovery tested.
  - [ ] **P33.26** — **TASK-00946** repeated cold boot.
  - [ ] **P33.27** — **TASK-00947** repeated warm reboot.
  - [ ] **P33.28** — **TASK-00948** correct RAM amount.
  - [ ] **P33.29** — **TASK-00949** boot storage visible.
  - [ ] **P33.30** — **TASK-00950** keyboard/setup path.
  - [ ] **P33.31** — **TASK-00951** display path.
  - [ ] **P33.32** — **TASK-00952** ACPI/SMBIOS sanity.
  - [ ] **P33.33** — **TASK-00953** JoshBootloader hand-off.
  - [ ] **P33.34** — **TASK-00954** canonical Josh kernel boot.
  - [ ] **P33.35** — **TASK-00955** clean shutdown/reboot from OS.
  - [ ] **P33.36** — **TASK-00956** known limitations documented.
  - [ ] **P33.37** — Explicitly confirm supported board revision and owner approval; never flash experimental firmware without verified external recovery.
- [ ] **Phase 34 — DRAM/platform ownership:** Board-specific RAM/platform init. Board-specific cold boot and DRAM/platform initialisation remain. **Detailed tasks:** [Firmware F3–F4](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md).
  - **Subtasks: 0/7 checked.** Source: [Firmware roadmap](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/FIRMWARE_ROADMAP.md) F4; Phase 27 CPU bring-up.
  - [ ] **P34.01** — **TASK-00891** supported DRAM topology documented.
  - [ ] **P34.02** — **TASK-00892** training path understood.
  - [ ] **P34.03** — **TASK-00893** failure diagnostics.
  - [ ] **P34.04** — **TASK-00894** detected capacity passed forward.
  - [ ] **P34.05** — **TASK-00895** memory test hook for diagnostics.
  - [ ] **P34.06** — **TASK-00896** cold-boot and warm-reboot repeatability.
  - [ ] **P34.07** — Implement and validate board-specific platform bring-up with documented vendor dependencies; demonstrate correct RAM and repeatable cold boots without vendor BIOS on approved target.

### Embedded controller and optional hardware

- [ ] **Phase 35 — Embedded controller:** Open/custom EC firmware. JoshEC implementation and safe bench validation remain. **Detailed tasks:** [JoshEC phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.
  - **Subtasks: 0/6 checked.** Source: [JoshEC phase details](#phases-3537--own-the-layers-below-normal-pc-firmware).
  - [ ] **P35.01** — Define JoshEC scope and supported bench MCU/board, with explicit vendor/physical dependencies.
  - [ ] **P35.02** — Define versioned host interface, GPIO mapping and safe default states.
  - [ ] **P35.03** — Implement power-button event capture and debounce on isolated bench hardware.
  - [ ] **P35.04** — Implement battery/charger state reporting and thermal/event monitoring against simulated peripherals.
  - [ ] **P35.05** — Add watchdog, reset handling, firmware build and automated host fixtures.
  - [ ] **P35.06** — Verify bench firmware behavior and fail-safe operation; do not connect to proprietary laptop control lines until electrical design and recovery are approved.
- [ ] **Phase 36 — Power-button policy:** Button → controlled power/start event. Physical button-to-host startup trace remains. **Detailed tasks:** [Power policy phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.
  - **Subtasks: 0/5 checked.** Source: [Power policy phase details](#phases-3537--own-the-layers-below-normal-pc-firmware).
  - [ ] **P36.01** — Specify power-state machine and transitions, including safe reset and fault states.
  - [ ] **P36.02** — Define electrical interface and timing boundaries with approved bench circuitry; keep voltage regulation separate from software.
  - [ ] **P36.03** — Implement and test debounced button → authorised power request → host reset/start event.
  - [ ] **P36.04** — Add shutdown, long-press, watchdog and brownout failure handling with safe defaults.
  - [ ] **P36.05** — Record a repeatable timestamped physical button-to-firmware trace on the documented safe target.
- [ ] **Phase 37 — Custom hardware — optional endgame:** Open motherboard/controller. Optional custom hardware endgame; not required for OS 1.0. **Detailed tasks:** [Optional hardware phase details](#phases-3537--own-the-layers-below-normal-pc-firmware) — dedicated detailed implementation checklist still needed.
  - **Subtasks: 0/5 checked.** Source: [Optional hardware phase details](#phases-3537--own-the-layers-below-normal-pc-firmware).
  - [ ] **P37.01** — Decide whether optional custom hardware is in scope and define what is deliberately vendor-owned.
  - [ ] **P37.02** — Document hardware requirements and safe architecture, including recovery/test interfaces.
  - [ ] **P37.03** — Design and review schematic/PCB or FPGA/MCU prototype with appropriate electrical expertise.
  - [ ] **P37.04** — Build a safe prototype, validate power/reset/clock/communication and recovery on bench.
  - [ ] **P37.05** — Demonstrate the documented programmable chain from power button to desktop on the selected prototype.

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

These are subsystem requirements, not a serial execution queue. Follow the native delivery order at the top of this plan. With the exception/memory/interrupt foundations already present, prioritise process isolation, blocking/wakeup, preemption and the security boundary over additional peripheral coverage.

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

Follow the runnable-outcome sequence at the top; use the checklist only as the evidence index. Do not repeat verified work or treat virtual tests as physical hardware certification.

## Cross-portfolio reuse constraint (2026-12-20)
Consult [PORTFOLIO_INTEGRATION.md](product/PORTFOLIO_INTEGRATION.md) before selecting a new implementation task. Preserve existing phase/UN IDs and evidence; product PORT/HW/UX/SIG work is tracked separately and does not alter the native denominator. Use existing build coordination and verification contracts where supported; native kernel drivers/services still require native implementations and evidence. Run portfolio capability review and Linux-backed hardware recovery alongside independent native tasks. No new completion is asserted by this documentation update.

## Product ISO preinstallation requirement (separate from native phase counts)

[COL-01–07](product/ROADMAP.md#josh-collection--default-preinstalled-home-built-software-and-games-port-0506) extends PORT-05/06: every product ISO includes the maximum safe verified offline subset of the owner's existing software and games, with real launcher entries and an inventory. Cloud-only applications are labelled; native ports follow runtime capability and are not counted as complete merely because the product ISO ships them.
