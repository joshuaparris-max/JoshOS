#include "pci.h"
#include "io.h"
#include "spinlock.h"

#define PCI_CONFIG_ADDRESS 0xCF8u
#define PCI_CONFIG_DATA    0xCFCu

#define PCI_VENDOR_NONE 0xffffu
#define PCI_HEADER_MULTIFUNCTION 0x80u
#define PCI_HEADER_TYPE_MASK 0x7fu
#define PCI_HEADER_NORMAL 0x00u

#define PCI_COMMAND_IO         0x0001u
#define PCI_COMMAND_MEMORY     0x0002u
#define PCI_COMMAND_BUS_MASTER 0x0004u

#define PCI_CLASS_MASS_STORAGE 0x01u
#define PCI_SUBCLASS_IDE       0x01u
#define PCI_SUBCLASS_RAID      0x04u
#define PCI_SUBCLASS_SATA      0x06u
#define PCI_SUBCLASS_NVM       0x08u
#define PCI_PROGIF_AHCI        0x01u
#define PCI_PROGIF_NVME        0x02u

static pci_device_t devices[PCI_MAX_DEVICES];
static uint32_t device_count;
static pci_driver_t owners[PCI_MAX_DEVICES];
static pci_resource_t claimed_resources[PCI_MAX_DEVICES][6];
static uint8_t quarantined[PCI_MAX_DEVICES];
static uint8_t claimed_bars[PCI_MAX_DEVICES];
static int truncated;
static spinlock_t config_lock = SPINLOCK_INIT;
static int initialized;

uint32_t pci_config_address(uint8_t bus, uint8_t device,
                            uint8_t function, uint8_t offset) {
    return UINT32_C(0x80000000)
        | ((uint32_t)bus << 16)
        | ((uint32_t)(device & 0x1fu) << 11)
        | ((uint32_t)(function & 0x07u) << 8)
        | ((uint32_t)offset & 0xfcu);
}

uint32_t pci_config_read32(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset) {
    uint64_t flags = spin_lock_irqsave(&config_lock);
    outl(PCI_CONFIG_ADDRESS, pci_config_address(bus, device, function, offset));
    uint32_t result = inl(PCI_CONFIG_DATA);
    spin_unlock_irqrestore(&config_lock, flags);
    return result;
}

uint16_t pci_config_read16(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset) {
    uint32_t value = pci_config_read32(bus, device, function, offset);
    uint32_t shift = (uint32_t)(offset & 2u) * 8u;
    return (uint16_t)(value >> shift);
}

uint8_t pci_config_read8(uint8_t bus, uint8_t device,
                         uint8_t function, uint8_t offset) {
    uint32_t value = pci_config_read32(bus, device, function, offset);
    uint32_t shift = (uint32_t)(offset & 3u) * 8u;
    return (uint8_t)(value >> shift);
}

void pci_config_write16(uint8_t bus, uint8_t device,
                        uint8_t function, uint8_t offset, uint16_t value) {
    if (offset & 1u) return;
    uint64_t flags = spin_lock_irqsave(&config_lock);
    outl(PCI_CONFIG_ADDRESS, pci_config_address(bus, device, function, offset));
    /* Do not write back adjacent W1C status bits. */
    outw((uint16_t)(PCI_CONFIG_DATA + (offset & 2u)), value);
    spin_unlock_irqrestore(&config_lock, flags);
}

pci_storage_kind_t pci_classify_storage(const pci_device_t *device) {
    if (!device || device->class_code != PCI_CLASS_MASS_STORAGE) {
        return PCI_STORAGE_NONE;
    }

    if (device->subclass == PCI_SUBCLASS_SATA &&
        device->prog_if == PCI_PROGIF_AHCI) {
        return PCI_STORAGE_AHCI;
    }
    if (device->subclass == PCI_SUBCLASS_NVM &&
        device->prog_if == PCI_PROGIF_NVME) {
        return PCI_STORAGE_NVME;
    }
    if (device->subclass == PCI_SUBCLASS_IDE) return PCI_STORAGE_IDE;
    if (device->subclass == PCI_SUBCLASS_RAID) return PCI_STORAGE_RAID;
    return PCI_STORAGE_OTHER;
}

static uint32_t read32(const pci_config_access_t *access, uint8_t bus,
                       uint8_t slot, uint8_t function, uint8_t offset) {
    return access->read32(access->context, bus, slot, function, offset);
}

static void read_bars(const pci_config_access_t *access, uint8_t bus,
                      uint8_t slot, uint8_t function, pci_device_t *out) {
    for (uint8_t i = 0; i < 6; ++i) out->bars[i] = 0;
    if ((out->header_type & PCI_HEADER_TYPE_MASK) != PCI_HEADER_NORMAL) return;
    for (uint8_t i = 0; i < 6; ++i) {
        out->bars[i] = read32(
            access, bus, slot, function, (uint8_t)(0x10u + i * 4u));
    }
}

static int read_function(const pci_config_access_t *access, uint8_t bus,
                         uint8_t slot, uint8_t function, pci_device_t *out) {
    uint32_t id = read32(access, bus, slot, function, 0x00);
    uint16_t vendor = (uint16_t)id;
    if (vendor == PCI_VENDOR_NONE) return 0;

    uint32_t class_revision = read32(access, bus, slot, function, 0x08);
    uint32_t header = read32(access, bus, slot, function, 0x0c);
    uint32_t interrupt = read32(access, bus, slot, function, 0x3c);

    out->bus = bus;
    out->device = slot;
    out->function = function;
    out->vendor_id = vendor;
    out->device_id = (uint16_t)(id >> 16);
    out->revision = (uint8_t)class_revision;
    out->prog_if = (uint8_t)(class_revision >> 8);
    out->subclass = (uint8_t)(class_revision >> 16);
    out->class_code = (uint8_t)(class_revision >> 24);
    out->header_type = (uint8_t)(header >> 16);
    out->interrupt_line = (uint8_t)interrupt;
    out->interrupt_pin = (uint8_t)(interrupt >> 8);
    read_bars(access, bus, slot, function, out);
    return 1;
}

static void append_device(const pci_device_t *device) {
    if (device_count < PCI_MAX_DEVICES) devices[device_count++] = *device;
}

static void record_device(const pci_device_t *device,
                          pci_scan_summary_t *summary,
                          pci_device_visitor_fn visitor,
                          void *visitor_context) {
    ++summary->device_count;

    pci_storage_kind_t storage = pci_classify_storage(device);
    if (storage != PCI_STORAGE_NONE) {
        ++summary->mass_storage_count;
        if (storage == PCI_STORAGE_AHCI) ++summary->ahci_count;
        if (storage == PCI_STORAGE_NVME) ++summary->nvme_count;
    }

    if (visitor) visitor(device, visitor_context);
}

static void scan_extra_functions(const pci_config_access_t *access,
                                 uint8_t bus, uint8_t slot,
                                 pci_scan_summary_t *summary,
                                 pci_device_visitor_fn visitor,
                                 void *visitor_context) {
    for (uint8_t function = 1; function < 8u; ++function) {
        pci_device_t found;
        if (read_function(access, bus, slot, function, &found)) {
            record_device(&found, summary, visitor, visitor_context);
        }
    }
}

static void scan_slot(const pci_config_access_t *access, uint8_t bus,
                      uint8_t slot, pci_scan_summary_t *summary,
                      pci_device_visitor_fn visitor, void *visitor_context) {
    pci_device_t first;
    if (!read_function(access, bus, slot, 0, &first)) return;
    record_device(&first, summary, visitor, visitor_context);
    if ((first.header_type & PCI_HEADER_MULTIFUNCTION) != 0) {
        scan_extra_functions(
            access, bus, slot, summary, visitor, visitor_context);
    }
}

pci_status_t pci_scan(const pci_config_access_t *access,
                      pci_scan_summary_t *summary,
                      pci_device_visitor_fn visitor, void *visitor_context) {
    if (!access || !access->read32 || !summary) return PCI_BAD_ARGUMENT;

    *summary = (pci_scan_summary_t){0};
    for (uint16_t bus = 0; bus < 256u; ++bus) {
        for (uint8_t slot = 0; slot < 32u; ++slot) {
            scan_slot(access, (uint8_t)bus, slot, summary, visitor,
                      visitor_context);
        }
    }
    return PCI_OK;
}

static uint32_t host_config_read32(void *context, uint8_t bus, uint8_t device,
                                   uint8_t function, uint8_t offset) {
    (void)context;
    return pci_config_read32(bus, device, function, offset);
}

static void append_visitor(const pci_device_t *device, void *context) {
    (void)context;
    append_device(device);
}

void pci_init(void) {
    /* Inventory pointers and claims remain valid until shutdown. */
    if (initialized) return;
    initialized = 1;
    device_count = 0;

    pci_config_access_t access = {
        .context = 0,
        .read32 = host_config_read32
    };
    pci_scan_summary_t summary;
    (void)pci_scan(&access, &summary, append_visitor, 0);
    truncated = summary.device_count > PCI_MAX_DEVICES;
}

uint32_t pci_device_count(void) {
    return device_count;
}

const pci_device_t *pci_device_at(uint32_t index) {
    if (index >= device_count) return 0;
    return &devices[index];
}

const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id) {
    for (uint32_t i = 0; i < device_count; ++i) {
        if (devices[i].vendor_id == vendor_id && devices[i].device_id == device_id) {
            return &devices[i];
        }
    }
    return 0;
}

const pci_device_t *pci_find_class(uint8_t class_code, uint8_t subclass,
                                   uint32_t start_index) {
    for (uint32_t i = start_index; i < device_count; ++i) {
        if (devices[i].class_code == class_code && devices[i].subclass == subclass) {
            return &devices[i];
        }
    }
    return 0;
}

pci_status_t pci_decode_bar(const pci_device_t *device, uint8_t index,
                            pci_bar_t *bar) {
    if (!device || !bar || index >= 6u) return PCI_BAD_ARGUMENT;
    if ((device->header_type & PCI_HEADER_TYPE_MASK) != PCI_HEADER_NORMAL)
        return PCI_UNSUPPORTED_BAR;
    /* A 64-bit BAR consumes two slots; its high dword is not a BAR. */
    for (uint8_t i = 0; i < index; ++i) {
        uint32_t v = device->bars[i];
        if (!(v & 1u) && ((v >> 1) & 3u) == 2u) {
            if (i + 1u == index) return PCI_UNSUPPORTED_BAR;
            ++i;
        }
    }
    uint32_t low = device->bars[index];
    if (low == 0 || low == UINT32_MAX) return PCI_NOT_FOUND;

    bar->base = 0;
    bar->is_io = 0;
    bar->is_64bit = 0;
    bar->prefetchable = 0;

    if (low & 1u) {
        bar->is_io = 1;
        bar->base = low & ~UINT32_C(3);
        return PCI_OK;
    }

    uint8_t type = (uint8_t)((low >> 1) & 3u);
    bar->prefetchable = (uint8_t)((low >> 3) & 1u);
    if (type == 0u) {
        bar->base = low & ~UINT32_C(0x0f);
        return PCI_OK;
    }
    if (type == 2u) {
        if (index >= 5u) return PCI_UNSUPPORTED_BAR;
        bar->is_64bit = 1;
        bar->base = (uint64_t)(low & ~UINT32_C(0x0f))
                  | ((uint64_t)device->bars[index + 1u] << 32);
        return PCI_OK;
    }
    return PCI_UNSUPPORTED_BAR;
}

pci_driver_t pci_match_driver(const pci_device_t *device) {
    if (!device) return PCI_DRIVER_NONE;
    if (device->vendor_id == 0x8086u && device->device_id == 0x100eu &&
        device->class_code == 0x02u && device->subclass == 0)
        return PCI_DRIVER_E1000;
    if (pci_classify_storage(device) == PCI_STORAGE_AHCI)
        return PCI_DRIVER_AHCI;
    return PCI_DRIVER_NONE;
}

int pci_resource_contains(const pci_resource_t *r, uint64_t offset,
                          uint64_t length) {
    return r && r->size && length && offset < r->size &&
           length <= r->size - offset && r->size - 1u <= UINT64_MAX - r->base;
}

int pci_resources_overlap(const pci_resource_t *a, const pci_resource_t *b) {
    if (!a || !b || a->is_io != b->is_io ||
        !pci_resource_contains(a, 0, a->size) ||
        !pci_resource_contains(b, 0, b->size)) return 0;
    return a->base <= b->base ? b->base - a->base < a->size :
                                a->base - b->base < b->size;
}

pci_status_t pci_resource_from_mask(const pci_device_t *device, uint8_t index,
    uint32_t mask_low, uint32_t mask_high, pci_resource_t *out) {
    if (!out) return PCI_BAD_ARGUMENT;
    *out = (pci_resource_t){0};
    pci_bar_t bar;
    pci_status_t status = pci_decode_bar(device, index, &bar);
    if (status != PCI_OK) return status;
    uint64_t limit = bar.is_64bit ? UINT64_MAX : UINT32_MAX;
    if (bar.is_io && !(mask_low & 0xffff0000u)) limit = UINT16_MAX;
    uint64_t mask = (uint64_t)(mask_low & (bar.is_io ? ~UINT32_C(3) :
                                                      ~UINT32_C(15)));
    if (bar.is_64bit) mask |= (uint64_t)mask_high << 32;
    mask &= limit;
    uint64_t size = ((~mask) & limit) + 1u;
    if (!bar.base || !mask || !size || (size & (size - 1u)) ||
        (bar.base & (size - 1u)) || bar.base > limit ||
        size - 1u > limit - bar.base ||
        (bar.is_io && (bar.base > UINT16_MAX ||
                       size - 1u > UINT16_MAX - bar.base)))
        return PCI_RESOURCE_BOUNDS;
    *out = (pci_resource_t){bar.base, size, bar.is_io, bar.is_64bit,
                            bar.prefetchable};
    return PCI_OK;
}

static int device_index(const pci_device_t *device) {
    for (uint32_t i = 0; i < device_count; ++i)
        if (device == &devices[i]) return (int)i;
    return -1;
}

pci_driver_t pci_device_owner(const pci_device_t *device) {
    int i = device_index(device);
    return i < 0 ? PCI_DRIVER_NONE : owners[i];
}

int pci_inventory_truncated(void) { return truncated; }

int pci_inventory_read(uint32_t index, pci_inventory_record_t *out) {
    if (!out || index >= device_count) return 0;
    const pci_device_t *d = &devices[index];
    *out = (pci_inventory_record_t){
        .vendor_id = d->vendor_id, .device_id = d->device_id,
        .bus = d->bus, .device = d->device, .function = d->function,
        .revision = d->revision, .class_code = d->class_code,
        .subclass = d->subclass, .prog_if = d->prog_if,
        .header_type = d->header_type, .matched_driver = pci_match_driver(d),
        .owner = owners[index],
        .claimed_bar = owners[index] ? claimed_bars[index] : UINT8_MAX,
        .claim_size = owners[index] ? claimed_resources[index][claimed_bars[index]].size : 0
    };
    return 1;
}

int pci_resource_at(const pci_device_t *device, uint8_t index,
                    pci_resource_t *out) {
    if (!out) return 0;
    *out = (pci_resource_t){0};
    int i = device_index(device);
    if (i < 0 || index >= 6u || !owners[i] ||
        !claimed_resources[i][index].size) return 0;
    *out = claimed_resources[i][index];
    return 1;
}

static void select_config(const pci_device_t *d, uint8_t offset) {
    outl(PCI_CONFIG_ADDRESS, pci_config_address(d->bus, d->device,
                                               d->function, offset));
}

/* Size every assigned, supported endpoint BAR as one transaction. All
 * six original BAR dwords and the command register are restored before
 * publishing ownership. Never size unknown/firmware display or live devices.
 * No hotplug or concurrent driver attach: the boot BSP is the sole writer. */
static pci_status_t claim_resources(const pci_device_t *device, pci_driver_t driver,
    uint8_t index, uint64_t length, uint8_t is_io, pci_resource_t *out) {
    if (!out) return PCI_BAD_ARGUMENT;
    *out = (pci_resource_t){0};
    int i = device_index(device);
    if (i < 0 || driver == PCI_DRIVER_NONE || pci_match_driver(device) != driver ||
        !length || index >= 6u) return PCI_BAD_ARGUMENT;
    if (quarantined[i]) return PCI_CONFIG_RESTORE_FAILED;
    if (owners[i] != PCI_DRIVER_NONE) return PCI_ALREADY_CLAIMED;
    pci_bar_t primary;
    pci_status_t status = pci_decode_bar(device, index, &primary);
    if (status != PCI_OK) return status;
    if (primary.is_io != is_io || !primary.base) return PCI_RESOURCE_BOUNDS;

    pci_resource_t staged[6] = {0};
    uint64_t flags = spin_lock_irqsave(&config_lock);
    for (uint8_t n = 0; n < 6u; ++n) {
        select_config(device, (uint8_t)(0x10u + n * 4u));
        if (inl(PCI_CONFIG_DATA) != device->bars[n]) {
            spin_unlock_irqrestore(&config_lock, flags);
            return PCI_RESOURCE_BOUNDS;
        }
    }
    select_config(device, 0x04);
    uint16_t command = inw(PCI_CONFIG_DATA);
    uint16_t disabled = command & (uint16_t)~(PCI_COMMAND_IO |
        PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER);
    outw(PCI_CONFIG_DATA, disabled);
    if (inw(PCI_CONFIG_DATA) & (PCI_COMMAND_IO | PCI_COMMAND_MEMORY |
                               PCI_COMMAND_BUS_MASTER)) {
        outw(PCI_CONFIG_DATA, command);
        if (inw(PCI_CONFIG_DATA) != command) quarantined[i] = 1;
        spin_unlock_irqrestore(&config_lock, flags);
        return quarantined[i] ? PCI_CONFIG_RESTORE_FAILED : PCI_RESOURCE_BOUNDS;
    }

    for (uint8_t n = 0; n < 6u; ++n) {
        pci_bar_t bar;
        pci_status_t decoded = pci_decode_bar(device, n, &bar);
        if (decoded != PCI_OK || !bar.base) continue;
        uint8_t offset = (uint8_t)(0x10u + n * 4u);
        select_config(device, offset);
        outl(PCI_CONFIG_DATA, UINT32_MAX);
        if (bar.is_64bit) {
            select_config(device, (uint8_t)(offset + 4u));
            outl(PCI_CONFIG_DATA, UINT32_MAX);
        }
        select_config(device, offset);
        uint32_t low = inl(PCI_CONFIG_DATA), high = 0;
        if (bar.is_64bit) {
            select_config(device, (uint8_t)(offset + 4u));
            high = inl(PCI_CONFIG_DATA);
            outl(PCI_CONFIG_DATA, device->bars[n + 1u]);
        }
        select_config(device, offset);
        outl(PCI_CONFIG_DATA, device->bars[n]);
        status = pci_resource_from_mask(device, n, low, high, &staged[n]);
        if (status != PCI_OK) break;
        if (bar.is_64bit) ++n;
    }

    /* Verify restoration independently, including the unsized BAR slots.
     * On a broken restore, keep decode/DMA disabled and quarantine. */
    for (uint8_t n = 0; n < 6u; ++n) {
        select_config(device, (uint8_t)(0x10u + n * 4u));
        if (inl(PCI_CONFIG_DATA) != device->bars[n]) quarantined[i] = 1;
    }
    select_config(device, 0x04);
    if (!quarantined[i]) {
        outw(PCI_CONFIG_DATA, command);
        if (inw(PCI_CONFIG_DATA) != command) quarantined[i] = 1;
    }
    if (quarantined[i]) outw(PCI_CONFIG_DATA, disabled);
    spin_unlock_irqrestore(&config_lock, flags);
    if (quarantined[i]) return PCI_CONFIG_RESTORE_FAILED;
    if (status != PCI_OK) return status;
    if (!pci_resource_contains(&staged[index], 0, length))
        return PCI_RESOURCE_BOUNDS;

    /* No overlapping reservations in the same address space. The I/O port
     * space and MMIO space are independent even at the same numeric base. */
    for (uint8_t n = 0; n < 6u; ++n) {
        if (!staged[n].size) continue;
        for (uint8_t k = 0; k < n; ++k)
            if (pci_resources_overlap(&staged[n], &staged[k]))
                return PCI_RESOURCE_CONFLICT;
        for (uint32_t d = 0; d < device_count; ++d) {
            if (!owners[d]) continue;
            for (uint8_t k = 0; k < 6u; ++k)
                if (pci_resources_overlap(&staged[n], &claimed_resources[d][k]))
                    return PCI_RESOURCE_CONFLICT;
        }
    }

    for (uint8_t n = 0; n < 6u; ++n) claimed_resources[i][n] = staged[n];
    claimed_bars[i] = index;
    owners[i] = driver;
    *out = staged[index];
    return PCI_OK;
}

pci_status_t pci_claim_mmio(const pci_device_t *device, pci_driver_t driver,
    uint8_t index, uint64_t length, pci_resource_t *out) {
    return claim_resources(device, driver, index, length, 0, out);
}

pci_status_t pci_claim_pio(const pci_device_t *device, pci_driver_t driver,
    uint8_t index, uint64_t length, pci_resource_t *out) {
    return claim_resources(device, driver, index, length, 1, out);
}

pci_status_t pci_enable_memory_busmaster(const pci_device_t *device) {
    int i = device_index(device);
    if (i < 0) return PCI_BAD_ARGUMENT;
    if (quarantined[i]) return PCI_CONFIG_RESTORE_FAILED;
    pci_driver_t matched = pci_match_driver(device);
    /* Legacy unmatched driver path remains until the separate NVMe lane
     * adopts the same claim API. Current matched drivers cannot bypass it. */
    if (matched != PCI_DRIVER_NONE && owners[i] != matched) return PCI_BAD_ARGUMENT;
    uint16_t command = pci_config_read16(
        device->bus, device->device, device->function, 0x04);
    command |= PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER;
    pci_config_write16(
        device->bus, device->device, device->function, 0x04, command);
    uint16_t verify = pci_config_read16(
        device->bus, device->device, device->function, 0x04);
    if ((verify & (PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER))
        != (PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER)) {
        return PCI_NOT_FOUND;
    }
    return PCI_OK;
}

const char *pci_status_string(pci_status_t status) {
    switch (status) {
        case PCI_OK: return "ok";
        case PCI_BAD_ARGUMENT: return "invalid argument";
        case PCI_NOT_FOUND: return "PCI resource not found";
        case PCI_TABLE_FULL: return "PCI device table full";
        case PCI_UNSUPPORTED_BAR: return "unsupported PCI BAR";
        case PCI_RESOURCE_BOUNDS: return "invalid PCI resource bounds";
        case PCI_ALREADY_CLAIMED: return "PCI device already claimed";
        case PCI_RESOURCE_CONFLICT: return "overlapping PCI resources";
        case PCI_CONFIG_RESTORE_FAILED: return "PCI configuration restore failed";
        default: return "unknown PCI error";
    }
}
