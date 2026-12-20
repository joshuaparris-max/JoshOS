#include "acpi.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MEMORY_BYTES 65536u
#define RSDP_ADDR 0x1000u
#define XSDT_ADDR 0x2000u
#define MADT_ADDR 0x3000u
#define RSDT_ADDR 0x4000u
#define FADT_ADDR 0x5000u
#define DSDT_ADDR 0x6000u

static unsigned char memory[MEMORY_BYTES];
static int failures;

static void expect(const char *name, int ok) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void put16(unsigned char *p, uint16_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (i * 8u));
}

static void put64(unsigned char *p, uint64_t value) {
    put32(p, (uint32_t)value);
    put32(p + 4, (uint32_t)(value >> 32));
}

static unsigned char checksum(const unsigned char *p, size_t length) {
    unsigned char sum = 0;
    for (size_t i = 0; i < length; ++i) sum = (unsigned char)(sum + p[i]);
    return sum;
}

static void fix_checksum(unsigned char *p, size_t length, size_t field) {
    p[field] = 0;
    p[field] = (unsigned char)(0u - checksum(p, length));
}

static void make_sdt_header(
    unsigned char *p,
    const char signature[4],
    uint32_t length
) {
    memset(p, 0, length);
    memcpy(p, signature, 4);
    put32(p + 4, length);
    p[8] = 1;
    memcpy(p + 10, "JOSHOS", 6);
    memcpy(p + 16, "JOSHTEST", 8);
    put32(p + 24, 1);
    memcpy(p + 28, "JOSH", 4);
    put32(p + 32, 1);
}

static void build_madt(void) {
    unsigned char *madt = memory + MADT_ADDR;
    const uint32_t length = 94;
    make_sdt_header(madt, "APIC", length);
    put32(madt + 36, 0xfee00000u);
    put32(madt + 40, 1u);

    unsigned offset = 44;
    unsigned char *e = madt + offset;
    e[0] = 0; e[1] = 8; e[2] = 0; e[3] = 0; put32(e + 4, 1); offset += 8;
    e = madt + offset;
    e[0] = 0; e[1] = 8; e[2] = 1; e[3] = 1; put32(e + 4, 1); offset += 8;
    e = madt + offset;
    e[0] = 1; e[1] = 12; e[2] = 2; e[3] = 0;
    put32(e + 4, 0xfec00000u); put32(e + 8, 0); offset += 12;
    e = madt + offset;
    e[0] = 2; e[1] = 10; e[2] = 0; e[3] = 0;
    put32(e + 4, 2); put16(e + 8, 0x000fu); offset += 10;
    e = madt + offset;
    e[0] = 5; e[1] = 12; put16(e + 2, 0);
    put64(e + 4, UINT64_C(0xfee00000)); offset += 12;

    expect("MADT length fixture", offset == length);
    fix_checksum(madt, length, 9);
}

static void build_xsdt(void) {
    unsigned char *xsdt = memory + XSDT_ADDR;
    make_sdt_header(xsdt, "XSDT", 52);
    put64(xsdt + 36, MADT_ADDR);
    put64(xsdt + 44, FADT_ADDR);
    fix_checksum(xsdt, 52, 9);
}

static void build_rsdt(void) {
    unsigned char *rsdt = memory + RSDT_ADDR;
    make_sdt_header(rsdt, "RSDT", 44);
    put32(rsdt + 36, MADT_ADDR);
    put32(rsdt + 40, FADT_ADDR);
    fix_checksum(rsdt, 44, 9);
}

static size_t encode_aml_integer(unsigned char *p, uint8_t value) {
    if (value <= 1u) {
        p[0] = value;
        return 1u;
    }
    p[0] = 0x0au;
    p[1] = value;
    return 2u;
}

static void build_dsdt(uint8_t sleep_type_a, uint8_t sleep_type_b) {
    unsigned char *dsdt = memory + DSDT_ADDR;
    unsigned char elements[8];
    size_t element_bytes = 0;
    element_bytes += encode_aml_integer(elements + element_bytes, sleep_type_a);
    element_bytes += encode_aml_integer(elements + element_bytes, sleep_type_b);
    element_bytes += encode_aml_integer(elements + element_bytes, 0);
    element_bytes += encode_aml_integer(elements + element_bytes, 0);

    size_t package_length = 1u + 1u + element_bytes;
    size_t length = 36u + 5u + 1u + package_length;
    make_sdt_header(dsdt, "DSDT", (uint32_t)length);

    unsigned offset = 36u;
    dsdt[offset++] = 0x08u;
    dsdt[offset++] = '_';
    dsdt[offset++] = 'S';
    dsdt[offset++] = '5';
    dsdt[offset++] = '_';
    dsdt[offset++] = 0x12u;
    dsdt[offset++] = (unsigned char)package_length;
    dsdt[offset++] = 4u;
    memcpy(dsdt + offset, elements, element_bytes);
    offset += element_bytes;

    expect("DSDT length fixture", offset == length);
    fix_checksum(dsdt, length, 9);
}

static void build_fadt(void) {
    unsigned char *fadt = memory + FADT_ADDR;
    const uint32_t length = 148u;
    make_sdt_header(fadt, "FACP", length);
    put32(fadt + 40, DSDT_ADDR);
    put32(fadt + 64, 0x604u);
    put32(fadt + 68, 0u);
    fadt[89] = 2u;
    put32(fadt + 112, 1u << 10);
    fadt[116] = 1u;
    fadt[117] = 8u;
    fadt[118] = 0u;
    fadt[119] = 1u;
    put64(fadt + 120, 0xcf9u);
    fadt[128] = 0x06u;
    fix_checksum(fadt, length, 9);
}

static void build_rsdp(unsigned revision) {
    unsigned char *rsdp = memory + RSDP_ADDR;
    memset(rsdp, 0, 36);
    memcpy(rsdp, "RSD PTR ", 8);
    memcpy(rsdp + 9, "JOSHOS", 6);
    rsdp[15] = (unsigned char)revision;
    put32(rsdp + 16, RSDT_ADDR);

    if (revision >= 2) {
        put32(rsdp + 20, 36);
        put64(rsdp + 24, XSDT_ADDR);
    }

    fix_checksum(rsdp, 20, 8);
    if (revision >= 2) fix_checksum(rsdp, 36, 32);
}

static void build_fixture(unsigned revision) {
    memset(memory, 0, sizeof(memory));
    build_madt();
    build_dsdt(0, 0);
    build_fadt();
    build_xsdt();
    build_rsdt();
    build_rsdp(revision);
}

static int reader(
    uint64_t physical,
    void *destination,
    size_t length,
    void *context
) {
    (void)context;
    if (physical > MEMORY_BYTES ||
        length > MEMORY_BYTES - (size_t)physical) {
        return 0;
    }
    memcpy(destination, memory + (size_t)physical, length);
    return 1;
}

static void test_valid_xsdt(void) {
    build_fixture(2);
    acpi_platform_info_t info;
    expect("XSDT discover",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("CPU count", info.cpu_count == 2);
    expect("CPU APIC ids",
           info.cpus[0].apic_id == 0 && info.cpus[1].apic_id == 1);
    expect("LAPIC address", info.local_apic_address == UINT64_C(0xfee00000));
    expect("IOAPIC count", info.ioapic_count == 1);
    expect("IOAPIC address",
           info.ioapics[0].physical_address == UINT64_C(0xfec00000));

    uint32_t gsi;
    uint16_t flags;
    expect("resolve overridden IRQ0",
           acpi_resolve_isa_irq(&info, 0, &gsi, &flags) &&
           gsi == 2 && flags == 0x000f);
    expect("resolve default IRQ1",
           acpi_resolve_isa_irq(&info, 1, &gsi, &flags) &&
           gsi == 1 && flags == 0);
    expect("FADT found", info.power.found);
    expect("PM1a control block",
           info.power.pm1a_control_block == 0x604u &&
           info.power.pm1_control_length == 2u);
    expect("ACPI reset register",
           info.power.reset_supported &&
           info.power.reset_register_address == 0xcf9u &&
           info.power.reset_value == 0x06u);
    expect("DSDT S5 sleep types",
           info.power.s5_valid &&
           info.power.s5_sleep_type_a == 0 &&
           info.power.s5_sleep_type_b == 0);
}

static void test_s5_byte_prefix(void) {
    build_fixture(2);
    build_dsdt(5, 7);
    acpi_platform_info_t info;
    expect("S5 byte-prefixed discover",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("S5 byte-prefixed values",
           info.power.s5_valid &&
           info.power.s5_sleep_type_a == 5 &&
           info.power.s5_sleep_type_b == 7);
}

static void test_missing_fadt(void) {
    build_fixture(2);
    unsigned char *xsdt = memory + XSDT_ADDR;
    put64(xsdt + 44, 0);
    fix_checksum(xsdt, 52, 9);
    acpi_platform_info_t info;
    expect("discover without FADT",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("power unavailable without FADT", !info.power.found);
}

static void test_bad_fadt_ignored(void) {
    build_fixture(2);
    memory[FADT_ADDR + 10] ^= 1u;
    acpi_platform_info_t info;
    expect("bad FADT ignored",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("bad FADT power unavailable", !info.power.found);

    build_fixture(2);
    memory[DSDT_ADDR + 10] ^= 1u;
    expect("bad DSDT does not break MADT/FADT",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("bad DSDT leaves FADT but no S5",
           info.power.found && !info.power.s5_valid);
}

static void test_rsdt_fallback(void) {
    build_fixture(1);
    acpi_platform_info_t info;
    expect("RSDT discover",
           acpi_discover(RSDP_ADDR, reader, 0, &info) == ACPI_OK);
    expect("RSDT CPUs", info.cpu_count == 2);
}

static void test_bad_checksum(void) {
    build_fixture(2);
    memory[RSDP_ADDR + 10] ^= 1u;
    acpi_platform_info_t info;
    expect("RSDP checksum rejected",
           acpi_discover(RSDP_ADDR, reader, 0, &info) ==
               ACPI_BAD_CHECKSUM);
}

static void test_bad_entry_length(void) {
    build_fixture(2);
    unsigned char *madt = memory + MADT_ADDR;
    madt[45] = 1;
    fix_checksum(madt, 94, 9);
    acpi_platform_info_t info;
    expect("short MADT entry rejected",
           acpi_discover(RSDP_ADDR, reader, 0, &info) ==
               ACPI_BAD_LENGTH);
}

int main(void) {
    test_valid_xsdt();
    test_s5_byte_prefix();
    test_missing_fadt();
    test_bad_fadt_ignored();
    test_rsdt_fallback();
    test_bad_checksum();
    test_bad_entry_length();
    for (int status = ACPI_OK; status <= ACPI_TOO_MANY_ENTRIES; ++status) {
        expect("ACPI status string", acpi_status_string((acpi_status_t)status) != NULL);
    }
    expect("unknown ACPI status string", acpi_status_string((acpi_status_t)999) != NULL);

    if (failures) return 1;
    puts("ACPI MADT parser tests passed");
    return 0;
}
