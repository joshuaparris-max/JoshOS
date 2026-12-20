#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "../src/pci.h"

static void test_config_address(void) {
    assert(pci_config_address(0, 0, 0, 0) == 0x80000000u);
    assert(pci_config_address(2, 3, 1, 0x14) ==
           (0x80000000u | (2u << 16) | (3u << 11) | (1u << 8) | 0x14u));
    assert((pci_config_address(255, 31, 7, 0xff) & 3u) == 0);
}

static void test_memory_bar(void) {
    pci_device_t device = {0};
    pci_bar_t bar;

    device.bars[0] = 0xfebc0000u;
    assert(pci_decode_bar(&device, 0, &bar) == PCI_OK);
    assert(!bar.is_io);
    assert(!bar.is_64bit);
    assert(bar.base == 0xfebc0000u);

    device.bars[1] = 0x0000c001u;
    assert(pci_decode_bar(&device, 1, &bar) == PCI_OK);
    assert(bar.is_io);
    assert(bar.base == 0x0000c000u);

    device.bars[2] = 0x34567004u;
    device.bars[3] = 0x00000012u;
    assert(pci_decode_bar(&device, 2, &bar) == PCI_OK);
    assert(bar.is_64bit);
    assert(bar.base == UINT64_C(0x0000001234567000));
}

static void test_invalid_bars(void) {
    pci_device_t device = {0};
    pci_bar_t bar;
    assert(pci_decode_bar(NULL, 0, &bar) == PCI_BAD_ARGUMENT);
    assert(pci_decode_bar(&device, 6, &bar) == PCI_BAD_ARGUMENT);
    assert(pci_decode_bar(&device, 0, &bar) == PCI_NOT_FOUND);
    device.bars[0] = 0xffffffffu;
    assert(pci_decode_bar(&device, 0, &bar) == PCI_NOT_FOUND);
    device.bars[5] = 0x4u;
    assert(pci_decode_bar(&device, 5, &bar) == PCI_UNSUPPORTED_BAR);
}

typedef struct {
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t revision;
    uint8_t header_type;
    uint8_t interrupt_line;
    uint8_t interrupt_pin;
    uint32_t bars[6];
} fake_pci_device_t;

typedef struct {
    const fake_pci_device_t *devices;
    unsigned count;
} fake_pci_bus_t;

static uint32_t fake_pci_read32(void *context, uint8_t bus, uint8_t device,
                                uint8_t function, uint8_t offset) {
    const fake_pci_bus_t *fake = context;
    uint8_t aligned = (uint8_t)(offset & 0xfcu);

    for (unsigned i = 0; i < fake->count; ++i) {
        const fake_pci_device_t *entry = &fake->devices[i];
        if (entry->bus != bus || entry->device != device ||
            entry->function != function) {
            continue;
        }

        switch (aligned) {
            case 0x00u:
                return ((uint32_t)entry->device_id << 16) | entry->vendor_id;
            case 0x08u:
                return ((uint32_t)entry->class_code << 24) |
                       ((uint32_t)entry->subclass << 16) |
                       ((uint32_t)entry->prog_if << 8) | entry->revision;
            case 0x0cu:
                return (uint32_t)entry->header_type << 16;
            case 0x3cu:
                return ((uint32_t)entry->interrupt_pin << 8) |
                       entry->interrupt_line;
            default:
                if (aligned >= 0x10u && aligned <= 0x24u) {
                    return entry->bars[(aligned - 0x10u) / 4u];
                }
                return 0;
        }
    }

    return UINT32_MAX;
}

typedef struct {
    unsigned visited;
    unsigned ahci;
    unsigned nvme;
    unsigned ide;
    uint32_t ahci_bar5;
    uint8_t ahci_revision;
    uint8_t ahci_interrupt_line;
} visit_counts_t;

static void visit_device(const pci_device_t *device, void *context) {
    visit_counts_t *counts = context;
    ++counts->visited;

    switch (pci_classify_storage(device)) {
        case PCI_STORAGE_AHCI:
            ++counts->ahci;
            counts->ahci_bar5 = device->bars[5];
            counts->ahci_revision = device->revision;
            counts->ahci_interrupt_line = device->interrupt_line;
            break;
        case PCI_STORAGE_NVME: ++counts->nvme; break;
        case PCI_STORAGE_IDE: ++counts->ide; break;
        default: break;
    }
}

static void test_classification(void) {
    pci_device_t device = {0};

    assert(pci_classify_storage(NULL) == PCI_STORAGE_NONE);

    device.class_code = 0x02;
    assert(pci_classify_storage(&device) == PCI_STORAGE_NONE);

    device.class_code = 0x01;
    device.subclass = 0x06;
    device.prog_if = 0x01;
    assert(pci_classify_storage(&device) == PCI_STORAGE_AHCI);

    device.subclass = 0x06;
    device.prog_if = 0x00;
    assert(pci_classify_storage(&device) == PCI_STORAGE_OTHER);

    device.subclass = 0x08;
    device.prog_if = 0x02;
    assert(pci_classify_storage(&device) == PCI_STORAGE_NVME);

    device.subclass = 0x01;
    device.prog_if = 0x8a;
    assert(pci_classify_storage(&device) == PCI_STORAGE_IDE);

    device.subclass = 0x04;
    device.prog_if = 0x00;
    assert(pci_classify_storage(&device) == PCI_STORAGE_RAID);

    device.subclass = 0x80;
    assert(pci_classify_storage(&device) == PCI_STORAGE_OTHER);
}

static void test_scan(void) {
    static const fake_pci_device_t devices[] = {
        {
            .bus = 0, .device = 1, .function = 0,
            .vendor_id = 0x8086, .device_id = 0x2922,
            .class_code = 0x01, .subclass = 0x06, .prog_if = 0x01,
            .revision = 0x05, .header_type = 0x00,
            .interrupt_line = 11, .interrupt_pin = 1,
            .bars = {0, 0, 0, 0, 0, 0xfebf0000u}
        },
        {
            .bus = 0, .device = 2, .function = 0,
            .vendor_id = 0x1b36, .device_id = 0x0010,
            .class_code = 0x01, .subclass = 0x08, .prog_if = 0x02
        },
        {
            .bus = 0, .device = 3, .function = 0,
            .vendor_id = 0x1234, .device_id = 0x1111,
            .class_code = 0x02, .subclass = 0x00, .prog_if = 0x00,
            .header_type = 0x80
        },
        {
            .bus = 0, .device = 3, .function = 1,
            .vendor_id = 0x1234, .device_id = 0x2222,
            .class_code = 0x01, .subclass = 0x01, .prog_if = 0x8a
        }
    };
    fake_pci_bus_t fake = {
        .devices = devices,
        .count = sizeof(devices) / sizeof(devices[0])
    };
    pci_config_access_t access = {
        .context = &fake,
        .read32 = fake_pci_read32
    };
    pci_scan_summary_t summary;
    visit_counts_t visits = {0};

    assert(pci_scan(&access, &summary, visit_device, &visits) == PCI_OK);
    assert(summary.device_count == 4);
    assert(summary.mass_storage_count == 3);
    assert(summary.ahci_count == 1);
    assert(summary.nvme_count == 1);
    assert(visits.visited == 4);
    assert(visits.ahci == 1);
    assert(visits.nvme == 1);
    assert(visits.ide == 1);
    assert(visits.ahci_bar5 == 0xfebf0000u);
    assert(visits.ahci_revision == 0x05);
    assert(visits.ahci_interrupt_line == 11);
}

static void test_scan_skips_non_multifunction_second_function(void) {
    static const fake_pci_device_t devices[] = {
        {
            .bus = 0, .device = 4, .function = 0,
            .vendor_id = 0x8086, .device_id = 0x2922,
            .class_code = 0x01, .subclass = 0x06, .prog_if = 0x01
        },
        {
            .bus = 0, .device = 4, .function = 1,
            .vendor_id = 0x1234, .device_id = 0x2222,
            .class_code = 0x01, .subclass = 0x01, .prog_if = 0x8a
        }
    };
    fake_pci_bus_t fake = {
        .devices = devices,
        .count = sizeof(devices) / sizeof(devices[0])
    };
    pci_config_access_t access = {
        .context = &fake,
        .read32 = fake_pci_read32
    };
    pci_scan_summary_t summary;
    visit_counts_t visits = {0};

    assert(pci_scan(&access, &summary, visit_device, &visits) == PCI_OK);
    assert(summary.device_count == 1);
    assert(summary.ahci_count == 1);
    assert(visits.visited == 1);
    assert(visits.ide == 0);
}

static void test_scan_validation(void) {
    pci_config_access_t access = {0};
    pci_scan_summary_t summary;

    assert(pci_scan(NULL, &summary, NULL, NULL) == PCI_BAD_ARGUMENT);
    assert(pci_scan(&access, &summary, NULL, NULL) == PCI_BAD_ARGUMENT);
    access.read32 = fake_pci_read32;
    assert(pci_scan(&access, NULL, NULL, NULL) == PCI_BAD_ARGUMENT);
}

static void test_resources(void) {
    pci_device_t d = {0};
    pci_resource_t r;
    d.bars[0] = 0xfebc0000u;
    assert(pci_resource_from_mask(&d, 0, 0xfffe0000u, 0, &r) == PCI_OK);
    assert(r.size == 0x20000u && r.base == 0xfebc0000u && !r.is_io);
    assert(pci_resource_contains(&r, 0, 0x20000u));
    assert(pci_resource_contains(&r, 0x1ffffu, 1));
    assert(!pci_resource_contains(&r, 0x1ffffu, 2));
    assert(!pci_resource_contains(&r, UINT64_MAX, 1));
    assert(!pci_resource_contains(&r, 0, 0));
    pci_resource_t other = {.base = r.base + r.size, .size = 1};
    assert(!pci_resources_overlap(&r, &other));
    other.base--;
    assert(pci_resources_overlap(&r, &other));
    assert(pci_resources_overlap(&other, &r));
    other.is_io = 1;
    assert(!pci_resources_overlap(&r, &other));
    other = (pci_resource_t){.base = UINT64_MAX, .size = 2};
    assert(!pci_resource_contains(&other, 0, 1));
    assert(!pci_resources_overlap(&r, &other));
    assert(pci_resource_from_mask(&d, 0, 0xfffa0000u, 0, &r) == PCI_RESOURCE_BOUNDS);
    d.bars[1] = 0xc001u;
    assert(pci_resource_from_mask(&d, 1, 0xffe1u, 0, &r) == PCI_OK);
    assert(r.is_io && r.size == 32u && r.base == 0xc000u);
    d.bars[2] = 0x00000004u;
    d.bars[3] = 0x00000012u;
    assert(pci_resource_from_mask(&d, 2, 0xffe00004u, UINT32_MAX, &r) == PCI_OK);
    assert(r.is_64bit && r.size == 0x200000u);
    assert(pci_resource_from_mask(&d, 3, UINT32_MAX, 0, &r) == PCI_UNSUPPORTED_BAR);
    d.vendor_id = 0x8086u; d.device_id = 0x100eu; d.class_code = 2u;
    assert(pci_match_driver(&d) == PCI_DRIVER_E1000);
    d.class_code = 1u; d.subclass = 6u; d.prog_if = 1u;
    assert(pci_match_driver(&d) == PCI_DRIVER_AHCI);
    d.prog_if = 0;
    assert(pci_match_driver(&d) == PCI_DRIVER_NONE);
    assert(pci_device_owner(&d) == PCI_DRIVER_NONE);
    assert(!pci_resource_at(&d, 0, &r));
    assert(pci_claim_pio(&d, PCI_DRIVER_E1000, 1, 1, &r) == PCI_BAD_ARGUMENT);
    assert(pci_claim_mmio(&d, PCI_DRIVER_AHCI, 0, 1, &r) == PCI_BAD_ARGUMENT);
}

int main(void) {
    test_resources();
    test_config_address();
    test_memory_bar();
    test_invalid_bars();
    for (int status = PCI_OK; status <= PCI_CONFIG_RESTORE_FAILED; ++status) {
        assert(pci_status_string((pci_status_t)status) != NULL);
    }
    assert(pci_status_string((pci_status_t)999) != NULL);
    test_classification();
    test_scan();
    test_scan_skips_non_multifunction_second_function();
    test_scan_validation();
    puts("PCI helper and discovery tests passed");
    return 0;
}
