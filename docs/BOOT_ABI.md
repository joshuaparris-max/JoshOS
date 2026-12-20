# Josh Boot Protocol — frozen wire ABI 0.1

**Status: verified experimental ABI 0.1 freeze, 20 December 2026 (Phase 0 complete).** This freezes the existing 0.1 byte layout and field meanings, not a new ABI version or a production/physical-hardware certification. The Phase 0 compatibility enforcement, shared fixtures, memory-ownership hardening and conformance matrix are implemented and tested in the linked PRs below; final main-to-main verification passed. The wire layout is unchanged; compatibility and bounds enforcement are implemented separately.

## Ownership and scope

- [JoshOS](https://github.com/joshuaparris-max/JoshOS) owns this canonical wire specification, the native x86-64 kernel, its consumer header [josh_boot_protocol.h](../kernel/src/josh_boot_protocol.h), [adapter](../kernel/src/boot_josh.c), normalised internal boot context and Limine reference adapter. JoshOS owns the kernel's memory ownership and runtime interfaces after handoff.
- [JoshBIOS](https://github.com/Parris-Tech-Services/JoshBIOS) owns motherboard-specific JoshFirmware, JoshBIOS setup/boot policy, JoshBootloader firmware adapters, disk/filesystem and ELF loading, bootstrap mappings and producer [boot/protocol.h](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/boot/protocol.h). Its local 32-bit kernel is a regression payload, not the canonical JoshOS kernel. Its [ABI document](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/docs/BOOT_ABI.md) references this contract.
- Changes to the wire contract require coordinated review and verification in both repositories. Neither a second independent kernel nor a divergent wire format is the integration mechanism. Limine remains an independent reference path; its own protocol is not this wire format. Linux-backed JoshOS is a separate product track.

## Iteration rule

Keep the existing 0.1 baseline as an interoperability fixture, not a reason to freeze the kernel's internal design. First derive new information from existing validated boot metadata, ACPI/SMBIOS discovery or a kernel-owned adapter. Only when information genuinely must cross the firmware/loader boundary, use the already documented optional append-only extension mechanism; test old producer/new consumer and new producer/old consumer. Negotiate required capabilities explicitly. Do not change reserved words or silently change the layout. Internal boot-context refactors do not require a JoshBIOS PR or cross-repo wire release. Run cross-repo conformance for actual wire changes; ordinary native feature work uses the native acceptance path. Userspace ABI 0.x remains experimental and separately versioned.

## Architecture and entry contract

The handoff target is x86-64 long mode, paging enabled, kernel image loaded and mapped at its ELF virtual addresses, interrupts disabled, a usable mapped bootstrap stack, and physical addresses used by this protocol identity-mapped for early access. Producers must establish a valid C execution environment (including direction flag clear). The native kernel takes over CPU tables and paging during its own initialisation. The loader jumps to the ELF entry, not a firmware C ABI function.

| Register | Value |
|---|---|
| RDI | 0x544f4f4248534f4a (JOSH_LOADER_MAGIC1) |
| RSI | 0x0030564f544f5250 (JOSH_LOADER_MAGIC2) |
| RDX | Physical address of the identity-accessible JoshBootInfo |
| RSP | Valid mapped bootstrap stack; current producers use 16-byte aligned stack before jump |
| RIP | kernel_entry (virtual ELF entry) |

The native `kmain(uint64_t loader_magic1, uint64_t loader_magic2, const void *loader_payload)` receives those first three register values. Both magic registers must match for the Josh adapter to be selected; a partial Josh magic match is rejected, and neither match selects the Limine adapter. BIOS stage2 and the UEFI assembly handoff establish these registers. UEFI uses its Microsoft x64 convention internally, not on the final kernel boundary. UEFI must finish ExitBootServices before the final jump. Legacy addresses such as 0x58000 (boot-info) and 0x90000 (stack) are implementation details, not fixed ABI locations.

## Encoding and exact wire layouts

All integer fields are unsigned, fixed-width, little-endian; u32 = 4 bytes, u64 = 8 bytes. No native pointers, compiler-sized enums or implicit padding are on the wire. All three C records use packed layout, alignment 1 byte. Producers should place records and arrays in naturally aligned, readable memory where practical; the byte offsets below are normative, not dependent on compiler alignment or host pointer width. A 0.1 producer emits exactly 224 bytes and 24-byte memory-map strides. The framebuffer is embedded, not a pointer.

### JoshBootInfo — 224 bytes

| Offset (decimal / hex) | Bytes | Field | Meaning |
|---:|---:|---|---|
| 0 / 0x00 | 8 | `magic` | Required: 0x30494248534f4a4a. |
| 8 / 0x08 | 4 | `abi_major` | Required: 0. |
| 12 / 0x0c | 4 | `abi_minor` | Required for 0.1 producer: 1. |
| 16 / 0x10 | 4 | `total_size` | Required for 0.1 producer: 224 bytes. |
| 20 / 0x14 | 4 | `flags` | Presence bits; memory map and framebuffer required. |
| 24 / 0x18 | 4 | `firmware_type` | Producer sets 1 (legacy BIOS) or 2 (UEFI); retained for diagnostics. |
| 28 / 0x1c | 4 | `boot_drive` | Legacy BIOS DL zero-extended; current UEFI producer leaves zero. Not a universal disk ID; retained for diagnostics. |
| 32 / 0x20 | 8 | `memory_map_address` | Required nonzero physical pointer to entries. |
| 40 / 0x28 | 4 | `memory_map_entries` | Required entry count, 1–128. |
| 44 / 0x2c | 4 | `memory_map_entry_size` | Required entry stride in bytes; 24 for 0.1 producer. |
| 48 / 0x30 | 48 | `framebuffer` | Required embedded 48-byte framebuffer record. |
| 96 / 0x60 | 8 | `kernel_phys_start` | Required physical image start. |
| 104 / 0x68 | 8 | `kernel_phys_end` | Required exclusive physical image end; greater than start. |
| 112 / 0x70 | 8 | `kernel_virt_start` | Required virtual image start. |
| 120 / 0x78 | 8 | `kernel_virt_end` | Required exclusive virtual image end; greater than start. |
| 128 / 0x80 | 8 | `rsdp_phys` | Optional physical ACPI RSDP pointer, nonzero when present. |
| 136 / 0x88 | 8 | `smbios_phys` | Optional physical SMBIOS entry-point pointer, nonzero when present. |
| 144 / 0x90 | 8 | `command_line_address` | Optional physical address of counted ASCII bytes. |
| 152 / 0x98 | 4 | `command_line_length` | Optional byte count excluding NUL, 1–127 if present. |
| 156 / 0x9c | 4 | `reserved0` | Reserved; producer zero. |
| 160 / 0xa0 | 8 | `bootloader_name_address` | Optional physical address of counted loader-name bytes; copied into the kernel context. |
| 168 / 0xa8 | 4 | `bootloader_name_length` | Optional byte count excluding NUL, 1–127 if present. |
| 172 / 0xac | 4 | `reserved1` | Reserved; producer zero. |
| 176 / 0xb0 | 8 | `kernel_entry` | Required nonzero virtual ELF entry address. |
| 184 / 0xb8 | 40 | `reserved` | Five reserved u64 words; producer zero. |

### JoshMemoryMapEntry — 24 bytes

| Offset (decimal / hex) | Bytes | Field | Meaning |
|---:|---:|---|---|
| 0 / 0x00 | 8 | `base` | Physical start (bytes). |
| 8 / 0x08 | 8 | `length` | Length in bytes; zero-length entries are skipped by the consumer. |
| 16 / 0x10 | 4 | `type` | Memory type code; see below. |
| 20 / 0x14 | 4 | `flags` | Producer attributes; copied through, not an allocation permission. |

### JoshFramebufferInfo — 48 bytes

| Offset (decimal / hex) | Bytes | Field | Meaning |
|---:|---:|---|---|
| 0 / 0x00 | 8 | `address` | Physical base of linear framebuffer. |
| 8 / 0x08 | 4 | `width` | Width in pixels, nonzero. |
| 12 / 0x0c | 4 | `height` | Height in pixels, nonzero. |
| 16 / 0x10 | 4 | `pitch` | Bytes per row; nonzero, divisible by four, at least width × 4. |
| 20 / 0x14 | 4 | `bpp` | Bits per pixel; currently exactly 32. |
| 24 / 0x18 | 4 | `red_mask_size` | Red bit count, 1–32. |
| 28 / 0x1c | 4 | `red_mask_shift` | Red least-significant bit, 0–31. |
| 32 / 0x20 | 4 | `green_mask_size` | Green bit count, 1–32. |
| 36 / 0x24 | 4 | `green_mask_shift` | Green least-significant bit, 0–31. |
| 40 / 0x28 | 4 | `blue_mask_size` | Blue bit count, 1–32. |
| 44 / 0x2c | 4 | `blue_mask_shift` | Blue least-significant bit, 0–31. |

## Flags and enumerations

| Bit | Mask | Name | Meaning |
|---:|---:|---|---|
| 0 | 0x01 | MEMORY_MAP | Required |
| 1 | 0x02 | FRAMEBUFFER | Required |
| 2 | 0x04 | RSDP | Optional ACPI pointer |
| 3 | 0x08 | SMBIOS | Optional SMBIOS pointer |
| 4 | 0x10 | CMDLINE | Optional counted nonempty command line |
| 5 | 0x20 | LOADER_NAME | Optional counted loader name |

Required mask = 0x03; defined mask = 0x3f. Producers clear undefined bits, absent optional fields and all reserved words. Bits 6–15 are reserved for ignorable optional extensions; bits 16–31 are reserved for required capabilities. This consumer rejects every set bit in 16–31 because no extended required capability is implemented. Producers of ABI 0.1 continue clearing undefined bits. The kernel ignores unknown optional bits and reserved words.

Firmware type: 1 = legacy BIOS; 2 = UEFI. Both headers define these values; the adapter retains the producer value for diagnostics. No new field or binary change is required to document it. The boot drive is not a portable UEFI device path.

Memory types: 1 usable; 2 reserved; 3 ACPI reclaimable; 4 ACPI NVS; 5 bad. Unknown types are treated as reserved by the kernel. Flags are copied without interpreting them as new memory types. BIOS translates E820; UEFI maps conventional memory to usable, ACPI reclaim/NVS and unusable memory to their respective codes, other types to reserved; current UEFI producer sets entry flags to zero.

## Address, lifetime and validation rules

All address fields are physical byte addresses except kernel_virt_start, kernel_virt_end and kernel_entry. Physical and virtual image bounds are half-open [start, end); producer must load/map the complete image and make entry lie within its executable mapped range. Values must not wrap. A 64-bit physical address field does not imply arbitrary high physical memory is mapped: both current Josh producers establish a 0–4 GiB identity map, the consumer sets physical_memory_offset=0 and physical_memory_limit=0x100000000. The boot record, referenced readable buffers, active bootstrap structures and framebuffer must be accessible in that mapping when used. Firmware tables must be accessible for subsequent consumers; their lengths/lifetimes must follow their own formats. Physical memory-map descriptors may describe memory above 4 GiB without making it immediately accessible.

The producer must keep the record, memory-map array, strings, stack, page tables, image and firmware metadata valid until the kernel has copied or safely replaced them, and prevent allocation from overwriting live data. Memory descriptors use half-open physical ranges, must not wrap, and must not mislabel occupied or unsafe memory as available for allocation. The kernel adapter copies map entries and command line, retains framebuffer and table addresses and builds a normalised internal context. See the lifetime and allocator policy below. This contract states producer obligations, not claims that the current consumer detects every invalid pointer.

Framebuffer: linear 32-bit RGB pixels, pitch in bytes; each component's size + shift must be at most 32. Producer must use non-overlapping contiguous RGB masks and provide enough mapped bytes for pitch × height, wholly below 4 GiB. Current validation checks each component and rejects overlapping RGB masks. No separate pixel-format or alpha field exists. BIOS uses VBE; UEFI uses GOP.

Command line: flag clear means empty/absent, fields zero; flag set means nonzero address, 1–127 printable ASCII bytes (0x20–0x7e), no included terminator. Kernel copies the bytes and adds NUL. Loader name uses a nonempty counted printable name, excluding any trailing NUL; current producers send "JoshBootloader BIOS" or "JoshBootloader UEFI". It is informational, not a version/build identity. The consumer bounds and copies 1–127 printable ASCII bytes and adds NUL. RSDP/SMBIOS are independent optional fields; if a flag is set the respective pointer must be nonzero. A clear flag means absent regardless of the field's value to the current adapter.

## Version and existing acceptance behaviour

For this baseline, producers set major=0, minor=1, total_size=224, all reserved fields zero. Existing field offsets and meanings are frozen; incompatible changes require a coordinated new major, optional append-only extensions require a new minor and explicit compatibility policy. Do not overload reserved fields or infer support from a higher version. The current consumer checks magic, major=0, minor>=1, total_size>=224, mandatory flags, ordered image bounds and nonzero entry. It accepts 1–128 memory entries with stride 24–4096 bytes, rejects wrapping base+length, skips empty ranges and rejects an entirely empty map. It checks framebuffer and optional table/command-line fields as described. The consumer now bounds the boot record, memory map and command-line reads to the accessible bootstrap mapping; validates the RSDP/SMBIOS minimum prefix bounds, kernel physical limit and entry-in-image range; and rejects unknown required capabilities. This does not prove physical addresses identify valid RAM, nor validate full table lengths or reserved words. Overlapping memory ranges are handled by the PMM policy below. This is a trusted early-boot boundary, not an untrusted-input parser guarantee. Phase 0 memory-ownership policy, shared fixtures and conformance acceptance are verified within this trusted-bootstrap scope; physical parity remains separate.

There are no EFI system-table, modules/initrd, entropy, boot-health, TPM/security state, firmware log, stable boot-device identity or loader-version fields in ABI 0.1. Do not reinterpret reserved words as any of these. Recovery metadata may exist separately on disk; it is not a field in this wire structure. Desktop, filesystem, syscall, networking and application ABIs are out of scope.

## Verification and evidence

- Source headers checked at Git blob IDs `b5b559f0ebb32bb9c9cfc86203bc9806325a2e06` (kernel) and `0d7055bf8af4194173a52085605a83039a2ed8b6` (loader). Both have identical record layouts. All 40 field offsets, three sizes and three packed alignments checked with C11 static assertions against each exact header using GCC and Clang in freestanding 32-bit and 64-bit modes (8 compiler/header/architecture combinations passed). The current permanent checker compares both real headers and assembly constants on relevant changes in both repositories.
- Native [host and QEMU CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50580897535) passed.
- JoshBIOS [bootloader CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50580925785) passed the legacy bridge and UEFI/recovery test steps. Current UEFI source constructs this record, captures GOP and memory map, exits boot services and jumps via the [handoff stub](https://github.com/Parris-Tech-Services/JoshBIOS/blob/main/boot/uefi/handoff.S); it is no longer just an entry scaffold. Complete pinned cross-repository conformance and physical verification remain separate tasks.
- [Master checklist](FULL_STACK_PROGRAMMING_PLAN.md#contracts-and-boot).

## Lifetime, allocator ownership and debug evidence (P0.10)

The boot record's known 224-byte prefix, validated memory-map entries, command line and loader name are copied into kernel-owned storage before PMM starts. The raw prefix is diagnostic data only: its original address fields are not live pointers after handoff. Limine has no Josh wire prefix. Its metadata is converted independently. The loader must keep live bootstrap data safe until the kernel switches CR3 and stack as appropriate.

Legacy stage2 places its bootstrap stack, record and tables below 1 MiB; the PMM excludes that entire low region. The current UEFI producer allocates its metadata, stack and bootstrap tables as EfiLoaderData below 4 GiB, and translates loader memory to reserved, not usable. These reservations are deliberately conservative; no early reclamation is promised. Kernel image and framebuffer ranges are explicitly excluded by PMM. ACPI/reserved/bad ranges win over overlapping usable ranges, usable ranges are merged, and the PMM clips to the mapped physical limit. The adapter's usable-MiB figure remains a raw firmware estimate, not the PMM's allocatable count. ACPI table contents are read through the kernel's bounded ACPI parser after paging ownership.

A range check prevents arithmetic overflow or a read outside the declared early map; it cannot prove that a malicious firmware pointer names real RAM. The trust boundary still requires a conforming loader/firmware. Stronger physical-range provenance and exhaustive malformed-pointer recovery are separate future hardening; do not treat these checks as a hostile-firmware sandbox.

## Producer/consumer field reconciliation (P0.11)

| Information | BIOS producer | UEFI producer | ABI 0.1 consumer |
|---|---|---|---|
| Firmware type / boot drive | 1 / DL | 2 / zero | retained for diagnostics, not portable disk identity |
| Memory map | E820 24-byte entries | final translated GetMemoryMap | bounded copy; PMM ownership policy above |
| Framebuffer | VBE linear 32bpp | GOP 32bpp | mapped RGB geometry and disjoint masks |
| ACPI / SMBIOS | scan legacy firmware areas | EFI configuration tables | optional physical pointers; ACPI parser handles table content |
| Command line | boot config | boot config | counted printable ASCII or absent |
| Loader name | JoshBootloader BIOS | JoshBootloader UEFI | validated, copied and logged; not a version |
| EFI system table / portable device path | not present | used internally, not exported | no ABI 0.1 field |
| Entropy / modules / initrd | not exported | not exported | deferred, no field |
| Health / recovery | separate boot-health storage | separate boot-health storage | no wire field; do not infer healthy userspace |
| Security / TPM / signatures | not exported | not exported | deferred, no field |
| Build identities | source/artifact evidence | source/artifact evidence | no wire build-ID field; source markers and exact artifact hashes establish experimental traceability |

No reserved bytes are repurposed. Future data must use a coordinated versioned extension.

## Version and build provenance (P0.12)

The wire interface is ABI 0.1; the independent native bootstrap syscall numbering is experimental 0.1 (`kernel/src/syscall.h`), with WRITE=1, EXIT=2, GETPID=3. Boot configuration and persistent health-record formats are owned/versioned by JoshBootloader separately. They do not extend the wire ABI. Native init/service IPC and compositor protocols are not yet implemented and must be versioned before general use.

The native kernel logs JOSHOS_KERNEL_SOURCE=<git revision> at entry. The embedded userspace probe logs JOSHOS_USERSPACE_SOURCE=<same revision>:embedded-elf-probe-v1 when loaded; it is part of that kernel artifact, not a separately deployed init. Dirty or non-Git builds must not masquerade as clean release revisions. The source revision alone is not the binary identity; the evidence manifest also records SHA-256 of the built kernel, ISO, loader binaries and reference firmware. The ABI matrix requires the runtime kernel source marker to match the recorded revision across all four boot paths. The final matrix explicitly selects and hashes both SeaBIOS and OVMF reference firmware files, records package versions, compares kernel bytes extracted from all three boot media, and records the embedded ELF probe digest. External firmware is not Josh-owned. The host manifest is provenance, not cryptographic guest attestation. Coreboot ROM identity and product/userspace service identities require evidence for those supported paths as they land.

## Failure contract and recovery ownership (P0.13)

Success markers never override an error at an earlier required boundary. Keep unmodified serial logs and source/artifact hashes. The following is the experimental policy; future recovery UI/service implementations are not claimed as shipped.

| Boundary / owner | Failure code or stable diagnostic prefix | Destination / recovery |
|---|---|---|
| Board reset / JoshFirmware | proposed JOSHFW_ERROR_<stage> (coreboot logs retained until Josh diagnostics exist) | stop unsafe bring-up; known-good firmware or external recovery, never blind flash |
| Firmware policy / JoshBIOS | proposed JOSHBIOS_ERROR_<stage>; local regression payload has separate markers | diagnostic/setup or recovery entry; do not claim boot success |
| Legacy loader / JoshBootloader | JOSHBOOT_ERROR_* (CPU_LONG_MODE, STAGING_MEMORY, FILESYSTEM_LOAD, ELF64, etc.) | fail closed or select configured previous/recovery candidate where supported; preserve serial output |
| UEFI loader / JoshBootloader | JOSHUEFI_ERROR_* (FILESYSTEM, ELF64, GOP, PAGING, EXIT_BOOT_SERVICES, etc.) | return EFI error before handoff; configured candidate fallback where implemented; never continue after failed ExitBootServices |
| Wire adapter / JoshOS kernel | JOSHOS_ERROR_UNSUPPORTED_BOOT_PROTOCOL, INVALID_BOOT_INFO, NO_MEMORY_MAP, NO_FRAMEBUFFER, UNSUPPORTED_FRAMEBUFFER, NO_PHYSICAL_MAP (JOSHOS_ERROR_ prefix) | halt on invalid contract before allocator; keep serial diagnostic; no claim of recovery until reboot/loader policy |
| Kernel execution / JoshOS | JOSHOS_ERROR_* or JOSHOS_PANIC_HALT and fault/register evidence | halt safely, retain serial; recovery on next boot through configured loader policy |
| Native init/services / JoshOS | proposed JOSHINIT_ERROR_<service> | future rescue target, do not mark boot healthy |
| Desktop/session / JoshOS | proposed JOSHDESKTOP_ERROR_<stage> | future safe shell or recovery desktop, do not mark desktop ready |

JOSHOS_BOOT_OK proves the tested kernel milestone, not successful init, desktop, health acknowledgement or hardware support. The native Ring 3 bootstrap success/exit markers are independent. The existing bootloader rollback and recovery tests prove their own fallback mechanisms, not an implemented OS-wide health acknowledgement service. Phase 23 and the init/desktop phases own that later work.

## Phase 0 coordinated acceptance checkpoint

- [Native PR #36](https://github.com/joshuaparris-max/JoshOS/pull/36) and [producer PR #8](https://github.com/Parris-Tech-Services/JoshBIOS/pull/8) passed and were merged.
- [Four-path PR matrix](https://github.com/joshuaparris-max/JoshOS/actions/runs/50583811718), [evidence artifact](https://github.com/joshuaparris-max/JoshOS/actions/runs/50583811718/artifacts/17348564080): exact tested kernel source a0a156f5bd39b2acd62223add28e0dd8b00c1901 (PR merge ref), producer source 4684f9fee028d718da202e9c4be08df7f02b05e9, kernel SHA-256 cd56acde14f2b00df5d5ce231b7971533449411536bcbae07ad660dca830e65c. All four boot paths passed, including actual loader name, firmware type and kernel source evidence.
- [Native full CI](https://github.com/joshuaparris-max/JoshOS/actions/runs/50583811725) and [producer recovery/negative CI](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50583827303) passed. Earlier UEFI test summaries were not reliable: the original shell recipe could print success after a missing marker. The corrected tests stop on failures and explicitly select the supported e1000 NIC.
- Both repositories' conformance workflows use the other canonical main branch for ongoing drift detection, not a frozen development branch. The shared fixture executable is run against both real header definitions; real producer output is checked by the VM matrix, with producer config/recovery fixtures separately.
- Final post-merge provenance gate includes exact firmware and media byte checks. Do not conflate the experimental v0 freeze with native init/service maturity, complete security hardening, coreboot acceptance or physical hardware support.

### Final Phase 0 acceptance — 20 December 2026

- [Main-to-main four-path conformance PASS](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666); [immutable run evidence](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584278666/artifacts/17348692720). Kernel source `e3fae90d70d122e4369f7390dd9aae6e7b6b503a`; producer source `89272b213b01621836ea4c2bb327b7cb75348fdc`.
- Kernel SHA-256 `2da116e32a5d88ab7118448382bd9b94cf900787feffd1a5e21ebbe335fd41e0` matched the kernel extracted from the ISO and both JoshBootloader disk images. All four serial logs contain the pinned kernel source and `JOSHOS_BOOT_OK`. Artifact includes actual firmware ROM, embedded ELF, bootloader and media hashes.
- [Producer negative-config, rollback and BIOS/UEFI recovery PASS](https://github.com/Parris-Tech-Services/JoshBIOS/actions/runs/50584211869); [native post-merge regression PASS](https://github.com/joshuaparris-max/JoshOS/actions/runs/50584098145).
- Experimental ABI 0.1 freeze accepted on the user's instruction to complete Phase 0. No wire layout change, no v1 release, no cryptographic attestation claim, no physical or coreboot acceptance. Native init and desktop recovery responsibilities are specified, not yet implemented. Physical firmware and hardware gates remain separate.
