# Native PCI device model — Phase 8

The native kernel currently enumerates segment 0 with x86 configuration mechanism 1. BDF records are boot-lifetime stable; the bounded 256-function inventory fails explicitly on overflow. The discovery snapshot is read-only, including raw endpoint BARs. A 64-bit BAR consumes two slots. Unknown, unassigned, unsupported and firmware-owned apertures are not destructively sized.

## Resource and driver ownership

The boot BSP is the sole enumeration and attachment writer, before AP startup. AHCI and e1000 match the existing PCI class/ID rules and acquire the device once. Claim sizes every assigned supported BAR of that endpoint in one serialized config transaction: save command, disable memory/I/O decode and bus mastering, size BARs, restore and verify all BAR dwords, then restore command. Failed restoration quarantines the device with decode/DMA disabled where hardware permits. A claim is published only after bounds and same-address-space non-overlap checks. PIO ranges are limited to the x86 16-bit port space; MMIO and PIO are separate spaces. Both claim entry points accept a minimum required length. No destructive sizing of a live device and no second claim. A successful claim persists until shutdown, including on a later driver-init failure. There is no detach or hotplug path, and no user-accessible raw configuration or DMA interface. AHCI checks every implemented port against the actual aperture; e1000 checks its register window before mapping.

The separate NVMe driver lane is not merged at this revision and retains the legacy unmatched kernel config path pending adoption. Firmware/unknown device BAR lengths, bridge windows, multi-segment ECAM, MSI/MSI-X, IOMMU and live hardware reset/detach are not claimed.

## Userspace ABI 0.3

A trusted kernel caller may explicitly grant HANDLE_PCI_INVENTORY with HANDLE_QUERY using process_spawn_elf_with_inventory. Existing spawn callers receive no grant. JOSH_SYS_PCI_COUNT (6) returns the count; JOSH_SYS_PCI_READ (7) accepts the index in rdi and the destination in rsi, returning 24 on success. Both return UINT64_MAX on denied authority or invalid requests. The bounded read validates the user destination via the existing copy-out helper. The 24-byte record carries vendor/device IDs, bus/device/function, revision, class/subclass/prog-if/header, matched driver, owner, primary claimed BAR and size. It contains no kernel or physical addresses. Driver ownership is a boot-time snapshot; claims are immutable once the initial drivers are active.

## Acceptance

Host tests exercise BAR decoding, 32-/64-bit and PIO sizing, unsupported/continuation slots, bounds and range conflicts. The native Ring 3 process test verifies an explicitly granted inventory query, denial without a grant, index/range/RX-page rejection and process isolation. The normal QEMU smoke invokes the device matrix and verifies unique BDFs, e1000 and AHCI match/ownership, MMIO and PIO apertures, unmatched VirtIO, absence of a NIC and bridge traversal. These are VM tests, not physical hardware certification.
