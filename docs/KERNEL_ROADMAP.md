# Josh kernel roadmap

This is the detailed roadmap for the canonical native x86-64 Josh kernel in `kernel/`.

The kernel already boots through Limine, receives a framebuffer and memory map, renders a graphical shell, accepts basic PS/2 keyboard input, and emits a CI boot marker. The next work should turn that demonstrator into a real kernel without losing its current observability.

## Principles

1. Keep every major milestone bootable.
2. Prefer explicit subsystem boundaries over framework-like abstraction.
3. Serial diagnostics remain available even when graphics fail.
4. Validate all firmware/bootloader-provided data.
5. Add a subsystem only when the previous layer can be tested.
6. The kernel exposes mechanisms; policy belongs in userspace where practical.
7. Security boundaries are architectural, not a final polishing pass.

## First physical target

The first selected physical development machine is **DadLAN Laptop #10 / Compaq 610**. Current status is **Selected**, not supported. The exact machine inventory, boot-test sequence and firmware recovery gates are owned by [JoshBIOS's Compaq 610 hardware target document](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/HARDWARE_TARGET_COMPAQ_610.md).

Use this machine to drive concrete early decisions, but keep hardware-specific quirks behind the appropriate platform or driver boundary. Do not fork the Josh kernel for this laptop, and do not infer generic PC support from success on this one target.

---

## K0 — Boot contract hardening

### Goals

- [x] Introduce a boot-adapter layer instead of reading Limine request structures throughout kernel code.
- [x] Define an internal Josh-owned boot-context representation.
- [x] Validate framebuffer geometry and address arithmetic.
- [x] Validate/sanitise memory-map entries.
- [ ] **UN-20261024-152-0033** Preserve raw boot-protocol metadata for debug builds.
- [x] Add support for Josh Boot Protocol alongside Limine.
- [ ] **UN-20261024-152-0035** Keep Limine as a reference boot path until the JoshBootloader path is equally reliable.

The Josh-owned `boot_context_t` now preserves framebuffer data, a bounded internal memory-map representation, usable-memory accounting and firmware-table pointers without leaking Limine structures into the rest of the kernel. Josh Boot Protocol entries are range-checked for overflow, zero-length entries are discarded, and unknown/reserved memory is kept non-usable by default.

JoshOS CI run `35345674776` passed the host protocol tests plus the Limine boot path at commit `2c65821`. JoshBIOS cross-repo run `35345724402` checked out that exact JoshOS commit and booted it through the JoshBootloader path to `JOSHOS_BOOT_OK`.

### Exit test

The same kernel source tree now boots through both supported adapters and reaches the same `JOSHOS_BOOT_OK` milestone in QEMU. Limine remains the reference path while JoshBootloader gains UEFI and physical-hardware parity.

---

## K1 — Exceptions before features

Implement:

- [x] GDT owned by the kernel;
- [x] TSS;
- [x] IDT;
- [x] exception stubs;
- [x] page-fault handler;
- [x] general-protection-fault handler;
- [x] double-fault strategy;
- [x] register dump;
- [x] **UN-20261024-152-0059** stack trace groundwork where feasible;
- [x] **UN-20261024-152-0060** graphical + serial panic path.

The kernel installs its own 64-bit GDT and TSS before loading the IDT. TSS IST1 points at a dedicated 16 KiB emergency stack and exception vector 8 selects that IST for double-fault entry. CI deliberately makes #GP delivery fail, forcing the CPU into vector 8, and requires the double-fault panic marker and zero error code. Josh-owned x86-64 assembly stubs now normalise all vectors into a canonical exception frame and preserve RAX, RBX, RCX, RDX, RSI, RDI, RBP, RSP and R8–R15 before entering C. The serial panic reports those registers alongside vector, error code, RIP, CS and RFLAGS; page faults also report CR2. CI seeds known RAX and R15 values immediately before an invalid opcode and requires the panic dump to recover both values exactly. The verified Phase 2 implementation preserves frame pointers, walks only the prevalidated owned bootstrap stack (maximum 12 return addresses, monotonically increasing aligned frame links, text-range return targets), and renders a bounded allocation-free panic display using the validated framebuffer. Early faults, double-fault unwind, unknown stack ranges and non-owned page-table roots retain serial-only or unavailable-trace diagnostics as appropriate. The actual fault matrix requires independent QEMU screenshot evidence, not just a success marker. Full unwinding of arbitrary thread/user stacks, symbolisation in-kernel and recovery from corrupt page tables remain out of scope.

### Test cases

Deliberately trigger:

- [x] invalid opcode;
- [x] double fault (forced #GP delivery failure);
- [x] divide-by-zero;
- [x] page fault;
- [x] general protection fault.

CI now deliberately exercises invalid opcode (#UD), divide error (#DE), page fault (#PF), general protection (#GP), and the dedicated double-fault/IST path. GitHub Actions run `35346395226` verified all five reach their expected serial panic markers; the page-fault test additionally verifies `CR2=0x00007FFFFFFFF000`, and the invalid-opcode test verifies seeded values at opposite ends of the saved general-purpose register frame.

### Verified Phase 2 acceptance — 20 December 2026

- [Merged PR #39](https://github.com/joshuaparris-max/JoshOS/pull/39), main implementation `e8cbe83dfe8f1449c4f7edfcd61f53c09babdcaa`. The main implementation tree `42220556ca010bb77c4d9c3b263a839222668106` is identical to the tested candidate tree.
- [Native CI PASS](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937); [raw serial logs, five QEMU framebuffer screenshots, symbol tables and hash manifest](https://github.com/joshuaparris-max/JoshOS/actions/runs/50589665937/artifacts/17351540908). All six deliberate faults passed. Four ordinary post-paging faults produced two bounded kernel return addresses and stopped at the synthetic stack terminator. Double-fault and early fault reported unavailable trace without following untrusted stack pointers. Five post-paging cases rendered verified 1280×800 panic screenshots; early fault explicitly skipped graphics. All serial and screenshot hashes independently checked.
- Host fixtures covered invalid frame links, alignment, bounds, bad return addresses, depth cap, invalid framebuffer metadata and framebuffer canaries. The UD test additionally verified the actual saved RSP against the seeded pre-fault stack register R14. Existing keyboard IRQ, Ring 3 syscall and normal native boot regression tests passed.
- Scope: bounded groundwork for the owned bootstrap stack, not a general DWARF unwinder or arbitrary process stack walker. Non-owned roots, early faults and unsupported framebuffer mappings retain serial diagnostics. No physical-device recovery or fully corrupted page-table recovery is claimed. No Linux product or firmware code changed.

---

## K2 — Physical memory

Build a physical page-frame allocator from the boot memory map.

Requirements:

- [x] reserve kernel image;
- [x] reserve boot structures still in use;
- [x] reserve framebuffer;
- [x] reserve ACPI/firmware regions appropriately;
- [x] page-aligned allocation/free;
- [x] double-free detection in debug builds;
- [x] statistics for total/used/free pages;
- [x] deterministic allocator tests with synthetic memory maps.

The current range-based allocator consumes the sanitised boot memory map, excludes the low 1 MiB bootstrap area, removes kernel/framebuffer ranges explicitly and treats non-usable/ACPI regions as unavailable. JoshBootloader's live boot structures are below the allocator floor; Limine bootloader/firmware regions remain non-usable through the adapter. Host tests exercise reservation boundaries, alignment, invalid frees, double-free detection, accounting and a 4096-frame allocate/free stress cycle.

JoshOS CI run `35395723343` booted through Limine with the allocator and the first Josh-owned paging handoff. JoshBIOS cross-repo run `35395898854` then loaded the same kernel from FAT32 and reached `JOSHOS_PAGING_OWNED_OK` and `JOSHOS_BOOT_OK`.

---

## K3 — Virtual memory

- [x] own page tables after boot;
- [x] map kernel with explicit permissions;
- [x] NX where supported;
- [x] read-only kernel text/rodata after init;
- [x] framebuffer mapping;
- [x] MMIO mapping API;
- [x] temporary mapping mechanism;
- [x] **UN-20261024-152-0108** guard pages around critical stacks;
- [x] **UN-20261024-152-0109** address-space abstraction for future processes.

The kernel now allocates its own x86-64 page-table hierarchy from the PMM, switches CR3, and verifies that it is executing on the Josh-owned root. The higher-half kernel maps text read-only/executable, rodata read-only/NX, and data/BSS read-write/NX. The physical direct map is NX, the framebuffer is mapped read-write/NX with cache-disabling flags, and dedicated MMIO plus one-page temporary mapping APIs exist for devices and firmware-table access.

The paging-transition stack retains its unmapped guard pages. The bounded kernel stack arena now maps supervisor-only RW/NX stack pages between two unmapped virtual guards; the active double-fault IST, scheduler thread stacks, per-CPU stack allocations and Ring 3 kernel-entry stack use it. Every allocation checks the guard and stack mappings; dead scheduler slots reuse their kernel-lifetime stacks.

The user address-space API now tracks live roots, inherits shared supervisor mappings without promoting them to user access, rejects W+X, and reclaims private page-table frames for inactive roots while leaving caller-owned mapped leaf frames intact. The live test creates two distinct roots, maps the same virtual address to separate physical frames with different permissions, checks inaccessible ranges and rejected mappings, destroys one without disrupting the other, and checks that PMM frame accounting returns to baseline. This is a bounded single-core lifecycle; general process scheduling, SMP safety and physical validation remain separate.

[PR #52](https://github.com/joshuaparris-max/JoshOS/pull/52) merged these changes. [Post-merge native CI run 50599553422](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599553422) passed host tests, native ISO boot (including JOSHOS_ADDRESS_SPACE_LIFECYCLE_OK), storage, networking, keyboard, exception faults and Ring 3 syscall smoke (including JOSHOS_GUARDED_USER_KERNEL_STACK_OK).

GitHub Actions run `35407321192` verified CR3 ownership and the RX/RO/RW/NX/framebuffer/guard invariants in QEMU before continuing to `JOSHOS_BOOT_OK`.

---

## K4 — Kernel allocation

- [x] small-object allocator;
- [x] page-backed heap growth;
- [x] allocation failure semantics;
- [x] zeroed allocation helper;
- [x] debug poisoning/canaries where useful;
- [x] leak/accounting hooks for tests.

The kernel heap is backed by contiguous PMM page runs and provides `kmalloc`, `kzalloc` and `kfree`. It splits and coalesces free blocks, returns null on allocation failure, records failure/allocation/region statistics, poisons allocated/freed payloads, and places a canary immediately after the requested payload. Host tests exercise growth, alignment, zeroing, accounting, coalescing/double-free behaviour and canary corruption; the live kernel also runs `heap_self_test()` after switching to Josh-owned page tables.

GitHub Actions run `35407321192` passed the heap host tests and required both `JOSHOS_HEAP_OK` and `JOSHOS_HEAP_SELF_TEST_OK` during the QEMU boot. The allocator is still single-core infrastructure; SMP-safe locking is tracked separately in K6.

---

## K5 — Interrupts and time

- [x] PIC transition/disable strategy;
- [x] local APIC detection;
- [x] IOAPIC where applicable;
- [x] timer source selection;
- [x] monotonic time;
- [x] sleep/deadline primitive;
- [x] interrupt-safe event queue;
- [x] replace keyboard polling with interrupt-driven input.

ACPI RSDP/RSDT/XSDT/MADT parsing now supplies LAPIC, IOAPIC, CPU and ISA-interrupt-override topology. The kernel masks the legacy PIC, enables/maps xAPIC, masks IOAPIC redirection entries by default, and routes only explicitly configured IRQs. The initial clock source is the PIT at 100 Hz through IOAPIC IRQ0; it provides monotonic ticks/nanoseconds and a halt-based millisecond sleep primitive.

Input uses a single-producer/single-consumer interrupt-safe event ring. The PS/2 driver enables IRQ1 in the 8042, routes it through the IOAPIC, decodes Set-1 make/break/modifier events and pushes them into that queue. `keyboard_poll()` is retained only as a compatibility queue consumer; it no longer polls the hardware ports.

GitHub Actions run `35407321192` booted the real ISO with two vCPUs and required `JOSHOS_ACPI_MADT_OK`, `JOSHOS_APIC_OK`, `JOSHOS_IOAPIC_OK`, `JOSHOS_TIMER_IRQ_OK` and `JOSHOS_INTERRUPT_INPUT_READY`. Its separate keyboard IRQ step then used the QEMU monitor `sendkey a` command and required `JOSHOS_KEYBOARD_IRQ_OK`, proving a real emulated PS/2 interrupt reached the kernel event consumer.

---

## K6 — CPU and SMP

After single-core correctness:

- [x] CPUID capability inventory;
- [x] required-feature validation;
- [x] per-CPU state;
- [x] **UN-20261024-152-0160** application processor startup;
- [x] per-CPU stacks;
- [x] interrupt routing;
- [x] spinlock primitives;
- [x] **UN-20261024-152-0164** cross-CPU signalling;
- [x] **UN-20261024-152-0165** SMP-safe allocator and scheduler work.

CPUID inventory records APIC/x2APIC, MSR, TSC, PAE, NX, invariant TSC, SMEP and SMAP capability; the boot path validates its required CPU feature set and enables EFER.NXE before installing the owned mappings. ACPI CPU entries are converted into a bounded per-CPU topology with a identified BSP, per-CPU state and dedicated 32 KiB kernel-stack allocations. IRQ routing targets the BSP's local APIC ID, and x86 spinlocks include try-lock plus IRQ-save/restore forms with a host contention stress test.

The kernel now boots APs using its own conventional-memory INIT/SIPI trampoline, switches them into the owned CR3, installs per-AP GDT/TSS with guarded exception stacks and loads the shared IDT. The local xAPIC ID is read on each processor. Each AP independently initializes its cooperative scheduler, runs context-switch tests and publishes its online handshake. The temporary executable low-memory mapping is removed or returned to NX after startup.

PMM and heap operations are serialized with IRQ-safe spinlocks in the kernel and unprivileged spinlocks in host tests; guarded stack allocation is also serialized. Each CPU owns an independent scheduler pool and bootstrap thread. The runtime proof holds distinct physical frames and heap allocations simultaneously across processors, checks their contents and uniqueness, releases them into concurrent allocator stress and independent context switches, and checks allocator accounting. Serialized BSP-to-AP-to-BSP IPI round trips avoid vector coalescing. The scope is xAPIC and CPU-pinned cooperative kernel threads; migration, general preemption, x2APIC and physical validation are not claimed.

[PR #59](https://github.com/joshuaparris-max/JoshOS/pull/59) merged after [full native CI run 50601146596](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596) passed the host tests, four-vCPU native boot requiring JOSHOS_SMP_AP_STARTUP_OK, JOSHOS_SMP_CROSS_CPU_IPI_OK, JOSHOS_SMP_ALLOCATOR_SCHEDULER_OK, JOSHOS_SMP_INDEPENDENT_WORK_OK and online count 4, plus all storage, network, keyboard, exception, Ring 3 and ACPI power regression tests. The merged tree differs from the tested head only by the unrelated agent-execution documentation.

GitHub Actions run `35407321192` required `JOSHOS_SMP_MULTICPU_OK`, `JOSHOS_PERCPU_STACKS_OK` and `JOSHOS_IPI_OK` on a `-smp 2` QEMU boot.

---

## K7 — Device discovery and driver framework

See the [authoritative Phase 8 checklist](FULL_STACK_PROGRAMMING_PLAN.md#master-checklist) for live task states and the [PCI device model contract](PCI_DEVICE_MODEL.md) for ABI, resource and ownership boundaries.

- **UN-20261024-152-0177** PCI/PCIe enumeration; native segment-0 BDF inventory.
- **UN-20261024-152-0178** BAR parsing; 32-/64-bit continuation and PIO validation.
- **UN-20261024-152-0179** MMIO/PIO resource model; typed bounded apertures, overlap checks and verified configuration restoration.
- **UN-20261024-152-0180** device/driver matching; existing AHCI and e1000 class/ID matching.
- **UN-20261024-152-0181** structured device inventory; capability-scoped 24-byte Ring 3 records and validated copy-out.
- **UN-20261024-152-0182** clear ownership/lifetime rules; exclusive boot-BSP claim, quarantine on failed restoration and immutable boot-lifetime reservations.

Evidence: [PR #92](https://github.com/joshuaparris-max/JoshOS/pull/92), [PR #94](https://github.com/joshuaparris-max/JoshOS/pull/94) and [native CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50686619424). The full suite passed including the four QEMU device configurations, host BAR/range tests, granted/denied userspace inventory, storage, networking and persistence. The scope is boot-time device ownership, not hotplug, unknown firmware BAR sizing, bridge-window assignment, ECAM, IOMMU or physical hardware certification. The separate NVMe driver lane must adopt the same claim contract when integrated.

First drivers should be chosen for testability and usefulness, not novelty.

---

## K8 — Input

Move beyond legacy keyboard polling:

- [x] **UN-20261024-152-0192** PS/2 interrupt-driven keyboard;
- [x] **UN-20261024-152-0193** PS/2 mouse where useful for early desktop work;
- [x] **UN-20261024-152-0194** input event abstraction;
- [x] **UN-20261024-152-0195** key state/modifiers;
- [x] **UN-20261024-152-0196** repeat;
- [x] **UN-20261024-152-0197** pointer events;
- [x] **UN-20261024-152-0198** userspace-facing input queue later.

The native kernel owns the PS/2 keyboard and auxiliary mouse interrupts, decodes key and three-byte mouse packets, and delivers key, pointer-move and pointer-button events through the unified bounded input queue. Key state/modifiers and repeat (500 ms delay, 50 ms interval) are covered by host tests in [test_keyboard_decode.c](../kernel/tests/test_keyboard_decode.c), [test_input.c](../kernel/tests/test_input.c) and [test_input_repeat.c](../kernel/tests/test_input_repeat.c); mouse packet decoding and button transitions are covered by [test_mouse_decode.c](../kernel/tests/test_mouse_decode.c). QEMU monitor injection in [input-smoke](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601406237) verifies `JOSHOS_MOUSE_IRQ_CONFIG_OK`, `JOSHOS_INPUT_POINTER_OK`, `JOSHOS_INPUT_BUTTON_OK`, `JOSHOS_INPUT_KEY_OK`, `JOSHOS_INPUT_REPEAT_OK` and `JOSHOS_KEYBOARD_IRQ_OK`. The Ring 3 boundary now exposes the fixed 20-byte event ABI through non-blocking `JOSH_SYS_INPUT_READ` and `JOSH_SYS_INPUT_DROPPED` syscalls (ABI minor 0.2), with bounded batch reads and a test-only full-queue Ring 3 run ([run 50602496393](https://github.com/joshuaparris-max/JoshOS/actions/runs/50602496393), [issue #70](https://github.com/joshuaparris-max/JoshOS/issues/70), [PR #74](https://github.com/joshuaparris-max/JoshOS/pull/74)). Scope: no blocking wait/wakeup primitive, userspace C library wrapper, USB HID, scroll wheel, absolute pointer devices or physical hardware validation.

USB HID is a later major milestone rather than being hidden inside “mouse support”.

---

## K9 — Processes and threads

- [x] **UN-20261024-152-0206** kernel thread primitive;
- [x] **UN-20261024-152-0207** scheduler;
- [x] **UN-20261024-152-0208** context switching;
- [x] **UN-20261024-152-0209** per-thread kernel stack;
- [x] **UN-20261024-152-0210** process/address-space object;
- [x] **UN-20261024-152-0211** user-mode transition;
- [x] **UN-20261024-152-0212** process lifecycle;
- [x] **UN-20261024-152-0213** wait/exit;
- [ ] **UN-20261024-152-0214** basic signals/events only if the Josh process model needs them.

Verified on current main: `scheduler_create_kernel_thread()` creates kernel threads with guarded 16 KiB stacks; the cooperative scheduler and `context_switch.S` passed the boot scheduler self-test and the Phase 7 per-CPU independent-work proof ([scheduler.c](../kernel/src/scheduler.c), [context_switch.S](../kernel/src/context_switch.S), [Phase 7 CI run 50601146596](https://github.com/joshuaparris-max/JoshOS/actions/runs/50601146596)). The address-space object itself is verified by [P4.09](FULL_STACK_PROGRAMMING_PLAN.md#phase-4--virtual-memory), and Ring 3 entry, syscalls and successful exit are verified by the [ELF bootstrap CI run 50580897535](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535).

The process/task boundary now includes a `process_t` object owning a user address space, pid/thread identity, guarded kernel-stack reference, lifecycle state and exit status. `scheduler_create_task_thread()` carries the task's address-space root, and the scheduler activates the next task's CR3 and per-CPU TSS `rsp0` during context switching. The boot self-test creates two tasks with distinct address spaces, runs each through both roots and stacks across yields, verifies lifecycle transitions and destroys both cleanly ([PR #80](https://github.com/joshuaparris-max/JoshOS/pull/80), [CI run 50604445200](https://github.com/joshuaparris-max/JoshOS/actions/runs/50604445200)); markers: `JOSHOS_PROCESS_CR3_SWITCH_OK`, `JOSHOS_PROCESS_RSP0_SWITCH_OK`, `JOSHOS_PROCESS_LIFECYCLE_OK`, `JOSHOS_PROCESS_OBJECT_OK`.

The lifecycle boundary now supports user-mode process entry under the scheduler, `JOSH_SYS_EXIT` routing to `scheduler_exit_current()`, blocking `process_wait()` followed by `process_destroy()` reaping, and minimal CPL3 fault containment into `PROCESS_FAULTED`. The boot self-test runs a real user program that exits with status `0x2a`, verifies wait/reap and scheduler continuation, then runs a user `ud2` program and verifies the fault is contained and the scheduler resumes ([PR #86](https://github.com/joshuaparris-max/JoshOS/pull/86), [CI run 50606035606](https://github.com/joshuaparris-max/JoshOS/actions/runs/50606035606)); markers: `JOSHOS_PROCESS_EXIT_OK`, `JOSHOS_PROCESS_EXIT_TO_SCHEDULER_OK`, `JOSHOS_PROCESS_WAIT_REAP_OK`, `JOSHOS_PROCESS_FAULT_OK`, `JOSHOS_PROCESS_CPL3_FAULT_OK`, `JOSHOS_PROCESS_LIFECYCLE_SELFTEST_OK`.

**P10.10 remains open — two-task end-to-end proof still required.** Single-user-task exit/wait/reap and CPL3 fault containment are verified, but a single end-to-end run of two isolated user tasks with distinct address spaces, interleaved scheduling, exit and fault recovery is not yet claimed. Signals/events, interrupt-enabled preemption and general fault recovery remain out of scope.

Define the process model before copying POSIX by habit.

---

## K10 — Syscall ABI

- [ ] **UN-20261024-152-0222** explicit syscall numbering/versioning;
- [ ] **UN-20261024-152-0223** argument validation;
- [ ] **UN-20261024-152-0224** user-pointer validation/copy helpers;
- [ ] **UN-20261024-152-0225** stable error model;
- [ ] **UN-20261024-152-0226** capability/handle model groundwork;
- [ ] **UN-20261024-152-0227** generated or shared syscall definitions where practical;
- [ ] **UN-20261024-152-0228** ABI tests.

The first ABI should be deliberately small.

---

## K11 — Init and userspace

- [ ] **UN-20261024-152-0236** executable loader;
  - IN PROGRESS. The ELF64 validator now feeds a host-tested 4 KiB page preparation helper covering file bytes, BSS, padding and permission flags. Address-space mapping, failure cleanup and executing an ELF entry in Ring 3 remain open. The existing Ring 3 smoke uses a raw probe.
- [ ] **UN-20261024-152-0237** first userspace init;
- [ ] **UN-20261024-152-0238** service supervisor;
- [ ] **UN-20261024-152-0239** logging service;
- [ ] **UN-20261024-152-0240** shell moved out of the kernel;
- [ ] **UN-20261024-152-0241** session service;
- [ ] **UN-20261024-152-0242** recovery/rescue target.

The graphical shell currently in the kernel should become a test/demo path once real userspace exists.

---

## K12 — Storage

Start with a clean block-device boundary.

- [x] **UN-20261024-152-0252** block-device API;
- [x] **UN-20261024-152-0253** PCI storage discovery;
- [x] **UN-20261024-152-0254** one QEMU-friendly storage driver;
- [x] **UN-20261024-152-0255** AHCI;
- [ ] **UN-20261024-152-0256** NVMe;
- [x] **UN-20261024-152-0257** partition parsing;
- [ ] **UN-20261024-152-0258** filesystem decision;
- [x] **UN-20261024-152-0259** VFS;
- [x] **UN-20261024-152-0260** mounts;
- [x] **UN-20261024-152-0261** caching;
- [x] **UN-20261024-152-0262** write ordering and flush semantics.

Evidence: host tests and the AHCI read/write/FLUSH/readback QEMU smoke in [native main CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598323835). NVMe I/O, the filesystem decision and the persistent cross-reboot file proof remain.

Data integrity outranks filesystem feature count.

---

## K13 — Files and capabilities

- [ ] **UN-20261024-152-0270** file/object handles;
- [ ] **UN-20261024-152-0271** directory iteration;
- [ ] **UN-20261024-152-0272** metadata model;
- [ ] **UN-20261024-152-0273** permissions/capabilities;
- [ ] **UN-20261024-152-0274** namespace/mount model;
- [ ] **UN-20261024-152-0275** device nodes only if they fit the Josh model;
- [ ] **UN-20261024-152-0276** stable application-facing file service above raw kernel APIs.

Do not expose kernel internals as the permanent Josh app API.

---

## K14 — Networking

The first native networking slice is deliberately driver-independent and host-testable.

- [x] network device abstraction;
- [x] loopback device + live kernel self-test;
- [x] **UN-20261024-152-0288** first QEMU NIC driver;
- [x] Ethernet frame encode/decode primitives;
- [x] ARP packet encode/decode primitives;
- [x] IPv4 packet encode/decode + header checksum primitives;
- [x] ICMP echo validation/reply primitive;
- [x] UDP datagram encode/decode + IPv4 pseudo-header checksum primitive;
- [x] DHCP OFFER/ACK reply parser;
- [x] DNS A-query builder + A-response parser;
- [x] TCP segment parser + IPv4 checksum primitive;
- [x] **UN-20261024-152-0297** ARP cache and neighbour state;
- [x] **UN-20261024-152-0298** IPv4 interface/routing state;
- [x] **UN-20261024-152-0299** live ICMP over a NIC;
- [ ] **UN-20261024-152-0300** live UDP endpoints;
- [ ] **UN-20261024-152-0301** DHCP client state machine, timers and lease renewal;
- [ ] **UN-20261024-152-0302** DNS resolver transport/cache;
- [ ] **UN-20261024-152-0303** TCP connection state machine, retransmission, flow control and timers;
- [ ] **UN-20261024-152-0304** sockets or deliberately chosen Josh networking API;
- [ ] **UN-20261024-152-0305** later IPv6.

The checked wire-format items are primitives, not a complete TCP/IP stack. Host tests exercise valid, truncated, malformed and checksum paths; the `net_stack` tests cover bounded ARP neighbour state, IPv4 interface/routing, ARP request/reply and live ICMP message handling. Kernel CI still requires the loopback self-test marker, and `make network-smoke` boots QEMU with `-nic user,model=e1000` and requires `JOSHOS_NET_INTERFACE_OK`, `JOSHOS_NET_ARP_OK` and `JOSHOS_NET_ICMP_OK`. A missing QEMU NIC is non-fatal for normal boot and reports `JOSHOS_E1000_ABSENT`. DHCP, UDP endpoints, DNS transport and TCP state machines remain open.

Verified native-network runs include:

- `35396861756` — freestanding packet code builds and the existing kernel boot remains green;
- `35396967862` — network-device and packet host tests green;
- `35396982548` — live kernel loopback self-test green;
- `35397002256` — normal boot smoke explicitly requires `JOSHOS_NET_LOOPBACK_OK`;
- `50599182575` — host network tests and live QEMU e1000 ARP/ICMP smoke green (`JOSHOS_NET_ARP_OK`, `JOSHOS_NET_ICMP_OK`); [workflow run](https://github.com/joshuaparris-max/JoshOS/actions/runs/50599182575).

Networking must include packet validation and hostile-input testing from the start.

---

## K15 — USB

Treat USB as its own programme:

- [ ] **UN-20261024-152-0324** controller discovery;
- [ ] **UN-20261024-152-0325** xHCI first for modern machines;
- [ ] **UN-20261024-152-0326** transfer rings;
- [ ] **UN-20261024-152-0327** hub enumeration;
- [ ] **UN-20261024-152-0328** HID keyboard/mouse;
- [ ] **UN-20261024-152-0329** mass storage;
- [ ] **UN-20261024-152-0330** hotplug;
- [ ] **UN-20261024-152-0331** power/state handling.

---

## K16 — Graphics

The existing framebuffer is a good bootstrap path.

Progression:

- [ ] **UN-20261024-152-0341** generic framebuffer surface abstraction;
- [ ] **UN-20261024-152-0342** damage tracking;
- [ ] **UN-20261024-152-0343** compositor-facing buffer model;
- [ ] **UN-20261024-152-0344** input-to-surface routing;
- [ ] **UN-20261024-152-0345** display modes;
- [ ] **UN-20261024-152-0346** multi-monitor model;
- [ ] **UN-20261024-152-0347** GPU acceleration only after the software path is stable.

The product track can mature its compositor model on Linux first; the kernel track should eventually host the same conceptual Window/Surface contracts.

---

## K17 — Audio

- [ ] **UN-20261024-152-0355** audio device abstraction;
- [ ] **UN-20261024-152-0356** one virtual/test driver;
- [ ] **UN-20261024-152-0357** stream/ring-buffer model;
- [ ] **UN-20261024-152-0358** mixer/service in userspace where practical;
- [ ] **UN-20261024-152-0359** real hardware expansion later.

---

## K18 — Power management

- [x] **UN-20261024-152-0365** ACPI discovery/parsing;
- [x] **UN-20261024-152-0366** clean power-off;
- [x] **UN-20261024-152-0367** reboot paths;
- [ ] **UN-20261024-152-0368** CPU idle;
- [ ] **UN-20261024-152-0369** suspend/resume design;
- [ ] **UN-20261024-152-0370** laptop lid/battery model later;
- [ ] **UN-20261024-152-0371** wake events.

The native kernel now parses MADT, FADT power fields and a bounded DSDT `_S5` package. PR #50 adds PM1 S5 power-off, an FADT reset-register reboot path with an 8042 fallback, host fixtures, and disposable shutdown/reboot QEMU tests. The verified QEMU logs show `JOSHOS_ACPI_FADT_OK`, `JOSHOS_ACPI_S5_OK`, `JOSHOS_ACPI_RESET_OK`, `JOSHOS_POWEROFF_REQUEST` and `JOSHOS_REBOOT_REQUEST`/`JOSHOS_REBOOT_ACPI`; the VM exits after each request ([run 50598935677](https://github.com/joshuaparris-max/JoshOS/actions/runs/50598935677)). Scope: the `_S5` scan is not a general AML evaluator; reset-register support is System I/O, 8-bit; memory reset and unsupported registers use the 8042 fallback; no physical hardware is claimed. CPU idle, suspend/resume, lid/battery and wake events remain open.

Suspend/resume should be treated as a system-wide checkpoint/restore problem, not one ACPI call.

---

## K19 — Security hardening

- [ ] **UN-20261024-152-0379** W^X memory policy;
- [ ] **UN-20261024-152-0380** NX;
- [ ] **UN-20261024-152-0381** SMEP/SMAP where available;
- [ ] **UN-20261024-152-0382** user/kernel isolation;
- [ ] **UN-20261024-152-0383** randomised identifiers/ASLR strategy where meaningful;
- [ ] **UN-20261024-152-0384** entropy subsystem;
- [ ] **UN-20261024-152-0385** capability-based authority or another explicit permission model;
- [ ] **UN-20261024-152-0386** signed/verified executable policy if adopted;
- [ ] **UN-20261024-152-0387** fuzzable parsers for filesystem/network/protocol inputs.

---

## K20 — Reliability and testability

### Unit/host tests

Extract pure logic for host testing:

- allocators;
- memory-map normalisation;
- ELF parsing;
- filesystem parsers;
- packet parsing;
- boot protocol validation.

### VM integration

Test:

- multiple RAM sizes;
- multiple CPU counts;
- BIOS and UEFI;
- expected panic paths;
- reboot;
- recovery kernel;
- invalid boot data;
- storage corruption simulations where practical.

### Physical

Start with the selected Compaq 610 target. Record each subsystem result rather than using a single pass/fail label. Add it to the support matrix only after repeated cold boots and documented subsystem results; add further hardware only after the first target has a repeatable baseline.

---

## Kernel “1.0” bar

The native kernel should not be called 1.0 merely because it has many drivers.

A credible 1.0 native base should have:

- protected userspace;
- stable syscall ABI;
- scheduler;
- memory safety boundaries at process level;
- storage/filesystem with recovery strategy;
- networking;
- USB keyboard/mouse/storage;
- usable graphics path;
- audio path;
- clean shutdown/reboot;
- update/recovery integration;
- repeatable VM tests;
- at least one explicitly supported physical development system.

The Josh OS product may reach its own 1.x milestones on Linux well before the native kernel reaches this point.
