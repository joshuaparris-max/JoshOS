#ifndef JOSHOS_PCI_H
#define JOSHOS_PCI_H

#include <stdint.h>

#define PCI_MAX_DEVICES 256u

#define PCI_CLASS_MASS_STORAGE 0x01u
#define PCI_SUBCLASS_SATA 0x06u
#define PCI_PROGIF_AHCI 0x01u
#define PCI_SUBCLASS_NVM 0x08u
#define PCI_PROGIF_NVME 0x02u

typedef enum {
    PCI_OK = 0,
    PCI_BAD_ARGUMENT,
    PCI_NOT_FOUND,
    PCI_TABLE_FULL,
    PCI_UNSUPPORTED_BAR,
    PCI_RESOURCE_BOUNDS,
    PCI_ALREADY_CLAIMED,
    PCI_RESOURCE_CONFLICT,
    PCI_CONFIG_RESTORE_FAILED
} pci_status_t;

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
} pci_device_t;

typedef struct {
    uint64_t base;
    uint8_t is_io;
    uint8_t is_64bit;
    uint8_t prefetchable;
} pci_bar_t;

/* Assigned aperture, not a mapped pointer. Size zero is never a resource. */
typedef struct {
    uint64_t base;
    uint64_t size;
    uint8_t is_io;
    uint8_t is_64bit;
    uint8_t prefetchable;
} pci_resource_t;

typedef enum {
    PCI_DRIVER_NONE = 0,
    PCI_DRIVER_E1000,
    PCI_DRIVER_AHCI
} pci_driver_t;

typedef enum {
    PCI_STORAGE_NONE = 0,
    PCI_STORAGE_IDE,
    PCI_STORAGE_AHCI,
    PCI_STORAGE_NVME,
    PCI_STORAGE_RAID,
    PCI_STORAGE_OTHER
} pci_storage_kind_t;

typedef uint32_t (*pci_config_read32_fn)(void *context, uint8_t bus,
                                         uint8_t device, uint8_t function,
                                         uint8_t offset);

typedef struct {
    void *context;
    pci_config_read32_fn read32;
} pci_config_access_t;

typedef struct {
    uint32_t device_count;
    uint32_t mass_storage_count;
    uint32_t ahci_count;
    uint32_t nvme_count;
} pci_scan_summary_t;

typedef void (*pci_device_visitor_fn)(const pci_device_t *device,
                                      void *context);

uint32_t pci_config_address(uint8_t bus, uint8_t device,
                            uint8_t function, uint8_t offset);
uint32_t pci_config_read32(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset);
uint16_t pci_config_read16(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset);
uint8_t pci_config_read8(uint8_t bus, uint8_t device,
                         uint8_t function, uint8_t offset);
void pci_config_write16(uint8_t bus, uint8_t device,
                        uint8_t function, uint8_t offset, uint16_t value);

void pci_init(void);
pci_storage_kind_t pci_classify_storage(const pci_device_t *device);
pci_status_t pci_scan(const pci_config_access_t *access,
                      pci_scan_summary_t *summary,
                      pci_device_visitor_fn visitor, void *visitor_context);
uint32_t pci_device_count(void);
const pci_device_t *pci_device_at(uint32_t index);
const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id);
const pci_device_t *pci_find_class(uint8_t class_code, uint8_t subclass,
                                   uint32_t start_index);
pci_status_t pci_decode_bar(const pci_device_t *device, uint8_t index,
                            pci_bar_t *bar);
/* Stable 24-byte userspace record. No physical address or kernel pointer.
 * BDF uniquely identifies a function in the boot-time segment-0 inventory.
 * claim_size is zero for unclaimed/unsized resources. */
typedef struct {
    uint16_t vendor_id, device_id;
    uint8_t bus, device, function, revision;
    uint8_t class_code, subclass, prog_if, header_type;
    uint8_t matched_driver, owner, claimed_bar, reserved;
    uint64_t claim_size;
} pci_inventory_record_t;
_Static_assert(sizeof(pci_inventory_record_t) == 24, "PCI inventory ABI");
_Static_assert(__builtin_offsetof(pci_inventory_record_t, claim_size) == 16,
               "PCI inventory size offset");
int pci_inventory_read(uint32_t index, pci_inventory_record_t *out);
int pci_inventory_truncated(void);
pci_driver_t pci_match_driver(const pci_device_t *device);
pci_status_t pci_resource_from_mask(const pci_device_t *device, uint8_t index,
    uint32_t mask_low, uint32_t mask_high, pci_resource_t *out);
int pci_resource_contains(const pci_resource_t *resource, uint64_t offset,
                          uint64_t length);
int pci_resources_overlap(const pci_resource_t *a, const pci_resource_t *b);
/* Copy a sized aperture from a claimed device. Unsized firmware-owned,
 * unassigned, unsupported and continuation BARs return false. */
int pci_resource_at(const pci_device_t *device, uint8_t index,
                    pci_resource_t *out);
/* BSP boot-only, before driver activation. Claim persists for this boot:
 * failures after activation are quarantined; no detach/reset/hotplug yet. */
pci_status_t pci_claim_mmio(const pci_device_t *device, pci_driver_t driver,
    uint8_t index, uint64_t length, pci_resource_t *out);
pci_status_t pci_claim_pio(const pci_device_t *device, pci_driver_t driver,
    uint8_t index, uint64_t length, pci_resource_t *out);
pci_driver_t pci_device_owner(const pci_device_t *device);
pci_status_t pci_enable_memory_busmaster(const pci_device_t *device);
const char *pci_status_string(pci_status_t status);

#endif
