#include "boot_internal.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int failures;
static const char test_command_line[] = "josh.boot=normal";

static void expect(const char *name, int condition) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void valid_info(JoshBootInfo *info, JoshMemoryMapEntry *entries, uint32_t *framebuffer) {
    memset(info, 0, sizeof(*info));
    memset(entries, 0, sizeof(JoshMemoryMapEntry) * 2);
    info->magic = JOSH_BOOT_INFO_MAGIC;
    info->abi_major = JOSH_BOOT_ABI_MAJOR;
    info->abi_minor = JOSH_BOOT_ABI_MINOR;
    info->total_size = sizeof(*info);
    info->flags =
        JOSH_BOOT_FLAG_MEMORY_MAP |
        JOSH_BOOT_FLAG_FRAMEBUFFER |
        JOSH_BOOT_FLAG_RSDP |
        JOSH_BOOT_FLAG_SMBIOS |
        JOSH_BOOT_FLAG_CMDLINE;
    info->rsdp_phys = UINT64_C(0x000f0000);
    info->smbios_phys = UINT64_C(0x000f1000);
    info->command_line_address = (uintptr_t)test_command_line;
    info->command_line_length = sizeof(test_command_line) - 1u;
    info->memory_map_address = (uintptr_t)entries;
    info->memory_map_entries = 2;
    info->memory_map_entry_size = sizeof(*entries);
    entries[0].base = 0x100000;
    entries[0].length = 64u * 1024u * 1024u;
    entries[0].type = JOSH_MEMORY_USABLE;
    entries[1].base = 0;
    entries[1].length = 0x100000;
    entries[1].type = JOSH_MEMORY_RESERVED;
    info->framebuffer.address = (uintptr_t)framebuffer;
    info->framebuffer.width = 8;
    info->framebuffer.height = 8;
    info->framebuffer.pitch = 32;
    info->framebuffer.bpp = 32;
    info->framebuffer.red_mask_size = 8; info->framebuffer.red_mask_shift = 16;
    info->framebuffer.green_mask_size = 8; info->framebuffer.green_mask_shift = 8;
    info->framebuffer.blue_mask_size = 8; info->framebuffer.blue_mask_shift = 0;
    info->kernel_phys_start = 0x200000;
    info->kernel_phys_end = 0x210000;
    info->kernel_virt_start = UINT64_C(0xffffffff80000000);
    info->kernel_virt_end = UINT64_C(0xffffffff80010000);
    info->kernel_entry = UINT64_C(0xffffffff80001000);
}

int main(void) {
    JoshBootInfo info;
    JoshMemoryMapEntry entries[2];
    uint32_t framebuffer[64];
    boot_context_t context;

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    expect("valid boot info", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_OK);
    expect("usable memory", context.usable_memory_mib == 64);
    expect("memory map count", context.memory_map_count == 2);
    expect("usable region copied",
           context.memory_map[0].base == UINT64_C(0x100000) &&
           context.memory_map[0].length == UINT64_C(64) * 1024u * 1024u &&
           context.memory_map[0].type == BOOT_MEMORY_USABLE);
    expect("reserved region copied",
           context.memory_map[1].base == 0 &&
           context.memory_map[1].length == UINT64_C(0x100000) &&
           context.memory_map[1].type == BOOT_MEMORY_RESERVED);
    expect("framebuffer copied", (uintptr_t)context.framebuffer.address == 0xe0000000u);
    expect("RSDP copied", context.rsdp_phys == UINT64_C(0x000f0000));
    expect("SMBIOS copied", context.smbios_phys == UINT64_C(0x000f1000));
    expect("command line copied", strcmp(context.command_line, test_command_line) == 0);
    expect("Josh identity physical map", context.physical_memory_offset == 0);
    expect("Josh physical map limit", context.physical_memory_limit == UINT64_C(0x100000000));
    expect("kernel physical bounds",
           context.kernel_phys_start == UINT64_C(0x200000) &&
           context.kernel_phys_end == UINT64_C(0x210000));

    valid_info(&info, entries, framebuffer);
    info.magic ^= 1;
    expect("bad magic rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.flags &= ~JOSH_BOOT_FLAG_MEMORY_MAP;
    expect("missing required map flag rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.framebuffer.pitch = 4;
    expect("bad framebuffer pitch rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_UNSUPPORTED_FRAMEBUFFER);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.rsdp_phys = 0;
    expect("advertised RSDP without pointer rejected",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.smbios_phys = 0;
    expect("advertised SMBIOS without pointer rejected",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.command_line_address = 0;
    expect("advertised command line without pointer rejected",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.command_line_length = BOOT_COMMAND_LINE_MAX + 1u;
    expect("oversized command line rejected",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    entries[1].length = 0;
    expect("zero-length map accepted",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_OK);
    expect("zero-length region skipped", context.memory_map_count == 1);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    entries[0].base = UINT64_MAX - 10;
    entries[0].length = 20;
    expect("overflowing memory entry rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);


    valid_info(&info, entries, framebuffer);
    info.abi_major++;
    expect("unknown major rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.abi_minor = 0;
    expect("old minor rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.total_size = sizeof(info) - 1;
    expect("short record rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    struct { JoshBootInfo info; uint64_t extra; } extended;
    valid_info(&extended.info, entries, framebuffer);
    extended.info.framebuffer.address = 0xe0000000u;
    extended.info.abi_minor++;
    extended.info.total_size = sizeof(extended);
    extended.info.flags |= (1u << 15);
    extended.extra = UINT64_C(0x12345678);
    expect("forward optional extension accepted",
           boot_josh_context_init(&context, &extended.info, UINT64_MAX) == BOOT_OK);
    extended.info.flags |= (1u << 16);
    expect("unknown required extension rejected",
           boot_josh_context_init(&context, &extended.info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    expect("out of map record rejected before dereference",
           boot_josh_context_init(&context, (const JoshBootInfo *)(uintptr_t)JOSH_BOOT_PHYSICAL_LIMIT,
                                  JOSH_BOOT_PHYSICAL_LIMIT) == BOOT_INVALID_BOOT_INFO);
    valid_info(&info, entries, framebuffer);
    info.memory_map_address = UINT64_MAX - 8;
    expect("overflowing map pointer rejected before dereference",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_NO_MEMORY_MAP);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.command_line_address = UINT64_MAX - 2;
    expect("overflowing command line rejected before dereference",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.kernel_entry = info.kernel_virt_end;
    expect("entry outside image rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.framebuffer.red_mask_shift = info.framebuffer.green_mask_shift;
    expect("overlapping RGB masks rejected",
           boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_UNSUPPORTED_FRAMEBUFFER);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.rsdp_phys = JOSH_BOOT_PHYSICAL_LIMIT - 1;
    expect("RSDP beyond identity map rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.flags = JOSH_BOOT_FLAG_MEMORY_MAP | JOSH_BOOT_FLAG_FRAMEBUFFER;
    info.rsdp_phys = 0;
    info.smbios_phys = 0;
    info.command_line_address = 0;
    info.command_line_length = 0;
    expect("minimum required fields accepted", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_OK);
    expect("absent optionals zeroed", !context.rsdp_phys && !context.smbios_phys && !context.command_line[0]);

    static const char loader_name[] = "JoshBootloader BIOS";
    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.firmware_type = JOSH_FIRMWARE_LEGACY_BIOS;
    info.boot_drive = 0x80u;
    info.flags |= JOSH_BOOT_FLAG_LOADER_NAME;
    info.bootloader_name_address = (uintptr_t)loader_name;
    info.bootloader_name_length = sizeof(loader_name) - 1u;
    expect("loader metadata accepted", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_OK);
    expect("loader name copied", strcmp(context.loader_name, loader_name) == 0);
    expect("firmware and boot drive copied", context.firmware_type == JOSH_FIRMWARE_LEGACY_BIOS && context.boot_drive == 0x80u);
    expect("raw prefix preserved", context.josh_raw_size == sizeof(info) &&
           memcmp(context.josh_raw_prefix, &info, sizeof(info)) == 0);
    info.magic = 0;
    expect("snapshot independent of original storage", context.josh_raw_prefix[0] == 0x4a);
    valid_info(&info, entries, framebuffer);
    info.framebuffer.address = 0xe0000000u;
    info.flags |= JOSH_BOOT_FLAG_LOADER_NAME;
    info.bootloader_name_address = UINT64_MAX - 1;
    info.bootloader_name_length = 8;
    expect("overflowing loader name rejected", boot_josh_context_init(&context, &info, UINT64_MAX) == BOOT_INVALID_BOOT_INFO);

    if (failures) return 1;
    puts("Josh Boot Protocol adapter tests passed");
    return 0;
}
