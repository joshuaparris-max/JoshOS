#!/usr/bin/env python3
"""Compare the frozen ABI 0.1 with both C headers and assembly handoffs.
No downloads, external execution of the producer, or writes outside a tempdir.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
LAYOUT = {
    "JoshMemoryMapEntry": (24, {"base": (0, 8), "length": (8, 8), "type": (16, 4), "flags": (20, 4)}),
    "JoshFramebufferInfo": (48, {
        "address": (0, 8), "width": (8, 4), "height": (12, 4), "pitch": (16, 4),
        "bpp": (20, 4), "red_mask_size": (24, 4), "red_mask_shift": (28, 4),
        "green_mask_size": (32, 4), "green_mask_shift": (36, 4),
        "blue_mask_size": (40, 4), "blue_mask_shift": (44, 4)}),
    "JoshBootInfo": (224, {
        "magic": (0, 8), "abi_major": (8, 4), "abi_minor": (12, 4), "total_size": (16, 4),
        "flags": (20, 4), "firmware_type": (24, 4), "boot_drive": (28, 4),
        "memory_map_address": (32, 8), "memory_map_entries": (40, 4), "memory_map_entry_size": (44, 4),
        "framebuffer": (48, 48), "kernel_phys_start": (96, 8), "kernel_phys_end": (104, 8),
        "kernel_virt_start": (112, 8), "kernel_virt_end": (120, 8), "rsdp_phys": (128, 8),
        "smbios_phys": (136, 8), "command_line_address": (144, 8), "command_line_length": (152, 4),
        "reserved0": (156, 4), "bootloader_name_address": (160, 8), "bootloader_name_length": (168, 4),
        "reserved1": (172, 4), "kernel_entry": (176, 8), "reserved": (184, 40)}),
}
CONSTANTS = {
    "JOSH_BOOT_INFO_MAGIC": 0x30494248534f4a4a,
    "JOSH_LOADER_MAGIC1": 0x544f4f4248534f4a,
    "JOSH_LOADER_MAGIC2": 0x0030564f544f5250,
    "JOSH_BOOT_ABI_MAJOR": 0, "JOSH_BOOT_ABI_MINOR": 1,
    "JOSH_FIRMWARE_LEGACY_BIOS": 1, "JOSH_FIRMWARE_UEFI": 2,
    "JOSH_BOOT_MAX_MEMORY_ENTRIES": 128,
    "JOSH_BOOT_REQUIRED_EXTENSION_MASK": 0xffff0000,
    **{"JOSH_BOOT_FLAG_" + name: 1 << i for i, name in enumerate(
        ["MEMORY_MAP", "FRAMEBUFFER", "RSDP", "SMBIOS", "CMDLINE", "LOADER_NAME"])},
    **{"JOSH_MEMORY_" + name: i + 1 for i, name in enumerate(
        ["USABLE", "RESERVED", "ACPI_RECLAIMABLE", "ACPI_NVS", "BAD"])},
}


def run(*args):
    subprocess.run([str(a) for a in args], check=True)


def check_headers(peer):
    kernel = ROOT / "kernel/src/josh_boot_protocol.h"
    producer = peer / "boot/protocol.h"
    assertions = []
    for name, (size, fields) in LAYOUT.items():
        assertions += [
            f'_Static_assert(sizeof({name}) == {size}, "{name} size");',
            f'_Static_assert(_Alignof({name}) == 1, "{name} alignment");',
        ]
        for field, (offset, length) in fields.items():
            assertions += [
                f'_Static_assert(__builtin_offsetof({name}, {field}) == {offset}, "{name}.{field} offset");',
                f'_Static_assert(sizeof((({name}*)0)->{field}) == {length}, "{name}.{field} size");',
            ]
    for name, value in CONSTANTS.items():
        assertions.append(f'_Static_assert({name} == {value}ULL, "{name} value");')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        test = tmp / "layout.c"
        test.write_text("\n".join(assertions) + "\n")
        for header in (kernel, producer):
            for compiler in ("gcc", "clang"):
                for bits in ("-m32", "-m64"):
                    run(compiler, bits, "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-ffreestanding", "-fsyntax-only", "-include", header, test)
                    print(f"ABI layout PASS: {header.name} {compiler} {bits}", flush=True)
        # Run the exact same consumer/fixture code against each real C definition.
        # The producer header is preincluded, so the consumer's guard suppresses
        # its duplicate declaration. This tests the peer wire schema, not a mock.
        for header in (kernel, producer):
            binary = tmp / "fixture"
            run("gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", ROOT / "kernel/src", "-include", header,
                *(["-DJOSHOS_JOSH_BOOT_PROTOCOL_H"] if header == producer else []),
                ROOT / "kernel/tests/test_boot_josh.c",
                ROOT / "kernel/src/boot_josh.c", "-o", binary)
            run(binary)
            print(f"Shared malformed/compatibility fixtures PASS: {header.name}", flush=True)


def check_assembly(peer):
    for name in ("boot/stage2.S", "boot/uefi/handoff.S"):
        source = (peer / name).read_text()
        for reg, constant in (("rdi", "JOSH_LOADER_MAGIC1"), ("rsi", "JOSH_LOADER_MAGIC2")):
            value = CONSTANTS[constant]
            pattern = rf"\bmovabsq?\s+\$0x0*{value:x},\s*%{reg}\b"
            if not re.search(pattern, source, re.I):
                raise RuntimeError(f"{name}: wrong {constant} handoff register")
        if not re.search(r"\bmov(?:abs)?q?\s+[^,\n]+,\s*%rdx\b", source):
            raise RuntimeError(f"{name}: missing boot-info register")
    stage2 = (peer / "boot/stage2.S").read_text()
    for literal in ("movl $0, %es:20(%di)", "movl $24, %ecx", "addw $24, %di", "cmpw $128, e820_count"):
        if literal not in stage2:
            raise RuntimeError(f"Legacy E820 assembly layout drift: {literal}")
    print("Assembly handoff constants and E820 stride/offset PASS")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: check_boot_wire.py /path/to/JoshBIOS")
    peer = Path(sys.argv[1]).resolve()
    check_headers(peer)
    check_assembly(peer)
