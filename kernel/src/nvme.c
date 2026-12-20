#include "nvme.h"
#include "paging.h"
#include "pci.h"
#include "pmm.h"
#include <stddef.h>
#include <stdint.h>

#define NVME_REG_CAP 0x00u
#define NVME_REG_INTMS 0x0cu
#define NVME_REG_CC 0x14u
#define NVME_REG_CSTS 0x1cu
#define NVME_REG_AQA 0x24u
#define NVME_REG_ASQ 0x28u
#define NVME_REG_ACQ 0x30u
#define NVME_REG_DOORBELL 0x1000u
#define NVME_MMIO_SIZE 0x2000u

#define NVME_QUEUE_ENTRIES 4u
#define NVME_COMMAND_TIMEOUT 2000000u
#define NVME_NSID 1u

#define NVME_CAP_MQES_MASK 0xffffu
#define NVME_CAP_DSTRD_SHIFT 32u
#define NVME_CAP_MPSMIN_SHIFT 48u
#define NVME_CAP_MPSMIN_MASK 0x0fu

#define NVME_CC_ENABLE 0x00000001u
#define NVME_CSTS_READY 0x00000001u

#define NVME_ADM_CREATE_SQ 0x01u
#define NVME_ADM_CREATE_CQ 0x05u
#define NVME_ADM_IDENTIFY 0x06u
#define NVME_IDENTIFY_NAMESPACE 0x00u
#define NVME_QUEUE_PHYSICALLY_CONTIGUOUS 0x00000001u

#define NVME_OPC_FLUSH 0x00u
#define NVME_OPC_WRITE 0x01u
#define NVME_OPC_READ 0x02u

typedef struct {
    uint8_t opcode;
    uint8_t flags;
    uint16_t command_id;
    uint32_t namespace_id;
    uint32_t cdw2;
    uint32_t cdw3;
    uint64_t metadata;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} __attribute__((packed)) nvme_sqe_t;

typedef struct {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t command_id;
    uint16_t status;
} __attribute__((packed)) nvme_cqe_t;

typedef struct {
    nvme_sqe_t *sq;
    volatile nvme_cqe_t *cq;
    uint64_t sq_phys;
    uint64_t cq_phys;
    uint32_t entries;
    uint32_t queue_id;
    uint32_t sq_tail;
    uint32_t cq_head;
    uint32_t phase;
} nvme_queue_t;

typedef struct {
    const boot_context_t *boot;
    volatile uint8_t *mmio;
    uint32_t doorbell_stride;
    nvme_queue_t admin;
    nvme_queue_t io;
    uint64_t dma_phys;
    uint8_t *dma;
    uint64_t sectors;
    uint32_t sector_size;
    uint16_t next_cid;
    block_device_t block;
} nvme_disk_t;

_Static_assert(sizeof(nvme_sqe_t) == 64, "NVMe submission entry layout changed");
_Static_assert(sizeof(nvme_cqe_t) == 16, "NVMe completion entry layout changed");

static nvme_disk_t disks[NVME_MAX_DISKS];
static uint32_t disk_count;

static block_status_t nvme_read(void *context, uint64_t lba, uint32_t count,
                                void *buffer);
static block_status_t nvme_write(void *context, uint64_t lba, uint32_t count,
                                 const void *buffer);
static block_status_t nvme_flush(void *context);

static void zero_bytes(void *pointer, size_t length) {
    uint8_t *bytes = pointer;
    for (size_t i = 0; i < length; ++i) bytes[i] = 0;
}

static uint32_t mmio_read32(nvme_disk_t *disk, uint32_t offset) {
    return *(volatile uint32_t *)(disk->mmio + offset);
}

static void mmio_write32(nvme_disk_t *disk, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(disk->mmio + offset) = value;
}

static uint64_t mmio_read64(nvme_disk_t *disk, uint32_t offset) {
    uint64_t low = mmio_read32(disk, offset);
    uint64_t high = mmio_read32(disk, offset + 4u);
    return low | (high << 32);
}

static void mmio_write64(nvme_disk_t *disk, uint32_t offset, uint64_t value) {
    mmio_write32(disk, offset, (uint32_t)value);
    mmio_write32(disk, offset + 4u, (uint32_t)(value >> 32));
}

static int wait_for_value(nvme_disk_t *disk, uint32_t offset, uint32_t mask,
                          uint32_t value) {
    for (uint32_t i = 0; i < NVME_COMMAND_TIMEOUT; ++i) {
        if ((mmio_read32(disk, offset) & mask) == value) return 1;
        __asm__ volatile ("pause");
    }
    return 0;
}

static int allocate_frame(uint64_t *physical_out, void **pointer_out) {
    uint64_t physical = pmm_alloc_frame();
    if (physical == UINT64_MAX) return 0;
    void *pointer = paging_direct_pointer(physical);
    if (!pointer) {
        (void)pmm_free_frame(physical);
        return 0;
    }
    zero_bytes(pointer, PMM_PAGE_SIZE);
    *physical_out = physical;
    *pointer_out = pointer;
    return 1;
}

static uint32_t doorbell_offset(const nvme_disk_t *disk, uint32_t queue_id,
                                int completion) {
    return NVME_REG_DOORBELL +
           (queue_id * 2u + (completion ? 1u : 0u)) * disk->doorbell_stride;
}

static nvme_status_t submit_command(nvme_disk_t *disk, nvme_queue_t *queue,
                                    nvme_sqe_t *sqe) {
    uint16_t command_id = disk->next_cid++;
    if (disk->next_cid == 0) disk->next_cid = 1;
    sqe->command_id = command_id;

    queue->sq[queue->sq_tail] = *sqe;
    __asm__ volatile ("" ::: "memory");

    uint32_t tail = queue->sq_tail + 1u;
    if (tail >= queue->entries) tail = 0;
    queue->sq_tail = tail;
    mmio_write32(disk, doorbell_offset(disk, queue->queue_id, 0), tail);

    for (uint32_t spin = 0; spin < NVME_COMMAND_TIMEOUT; ++spin) {
        uint16_t status = queue->cq[queue->cq_head].status;
        if ((status & 1u) != queue->phase) {
            __asm__ volatile ("pause");
            continue;
        }

        uint16_t completed_id = queue->cq[queue->cq_head].command_id;
        uint16_t completion_status = (uint16_t)(status >> 1);
        uint32_t head = queue->cq_head + 1u;
        if (head >= queue->entries) {
            head = 0;
            queue->phase ^= 1u;
        }
        queue->cq_head = head;
        mmio_write32(disk, doorbell_offset(disk, queue->queue_id, 1), head);

        if (completed_id != command_id) return NVME_IO_ERROR;
        if (completion_status != 0) return NVME_IO_ERROR;
        __asm__ volatile ("" ::: "memory");
        return NVME_OK;
    }
    return NVME_TIMEOUT;
}

static uint64_t get_le64(const uint8_t *bytes) {
    uint64_t value = 0;
    for (size_t i = 0; i < 8u; ++i) value |= (uint64_t)bytes[i] << (i * 8u);
    return value;
}

static nvme_status_t identify_namespace(nvme_disk_t *disk) {
    nvme_sqe_t sqe = {0};
    sqe.opcode = NVME_ADM_IDENTIFY;
    sqe.namespace_id = NVME_NSID;
    sqe.prp1 = disk->dma_phys;
    sqe.cdw10 = NVME_IDENTIFY_NAMESPACE;

    nvme_status_t status = submit_command(disk, &disk->admin, &sqe);
    if (status != NVME_OK) return status;
    __asm__ volatile ("" ::: "memory");

    const uint8_t *identify = disk->dma;
    uint64_t sectors = get_le64(identify);
    if (sectors == 0) return NVME_NO_NAMESPACE;

    uint8_t flbas = identify[26];
    uint32_t format_offset = 128u + (uint32_t)(flbas & 0x0fu) * 4u;
    uint8_t lbads = identify[format_offset + 2u];
    if (lbads < 9u || lbads > 12u) return NVME_UNSUPPORTED;

    disk->sectors = sectors;
    disk->sector_size = 1u << lbads;
    return NVME_OK;
}

static nvme_status_t create_io_queues(nvme_disk_t *disk) {
    nvme_sqe_t sqe = {0};
    sqe.opcode = NVME_ADM_CREATE_CQ;
    sqe.prp1 = disk->io.cq_phys;
    sqe.cdw10 = ((disk->io.entries - 1u) << 16) | disk->io.queue_id;
    sqe.cdw11 = NVME_QUEUE_PHYSICALLY_CONTIGUOUS;

    nvme_status_t status = submit_command(disk, &disk->admin, &sqe);
    if (status != NVME_OK) return status;

    zero_bytes(&sqe, sizeof(sqe));
    sqe.opcode = NVME_ADM_CREATE_SQ;
    sqe.prp1 = disk->io.sq_phys;
    sqe.cdw10 = ((disk->io.entries - 1u) << 16) | disk->io.queue_id;
    sqe.cdw11 = NVME_QUEUE_PHYSICALLY_CONTIGUOUS | (disk->io.queue_id << 16);
    return submit_command(disk, &disk->admin, &sqe);
}

static nvme_status_t init_disk(nvme_disk_t *disk, const boot_context_t *boot,
                               volatile uint8_t *mmio) {
    zero_bytes(disk, sizeof(*disk));
    disk->boot = boot;
    disk->mmio = mmio;
    disk->next_cid = 1;

    uint64_t cap = mmio_read64(disk, NVME_REG_CAP);
    uint32_t max_entries = (uint32_t)(cap & NVME_CAP_MQES_MASK);
    if (max_entries < NVME_QUEUE_ENTRIES - 1u) return NVME_UNSUPPORTED;
    if (((cap >> NVME_CAP_MPSMIN_SHIFT) & NVME_CAP_MPSMIN_MASK) != 0) {
        return NVME_UNSUPPORTED;
    }

    uint32_t stride_shift = (uint32_t)((cap >> NVME_CAP_DSTRD_SHIFT) & 0x0fu);
    if (stride_shift > 6u) return NVME_UNSUPPORTED;
    disk->doorbell_stride = 4u << stride_shift;

    uint32_t cc = mmio_read32(disk, NVME_REG_CC);
    if (cc & NVME_CC_ENABLE) {
        mmio_write32(disk, NVME_REG_CC, cc & ~NVME_CC_ENABLE);
        if (!wait_for_value(disk, NVME_REG_CSTS, NVME_CSTS_READY, 0)) {
            return NVME_TIMEOUT;
        }
    }
    mmio_write32(disk, NVME_REG_INTMS, UINT32_MAX);

    void *pointer;
    if (!allocate_frame(&disk->admin.sq_phys, &pointer)) return NVME_NO_MEMORY;
    disk->admin.sq = pointer;
    if (!allocate_frame(&disk->admin.cq_phys, &pointer)) return NVME_NO_MEMORY;
    disk->admin.cq = (volatile nvme_cqe_t *)pointer;
    if (!allocate_frame(&disk->io.sq_phys, &pointer)) return NVME_NO_MEMORY;
    disk->io.sq = pointer;
    if (!allocate_frame(&disk->io.cq_phys, &pointer)) return NVME_NO_MEMORY;
    disk->io.cq = (volatile nvme_cqe_t *)pointer;
    if (!allocate_frame(&disk->dma_phys, &pointer)) return NVME_NO_MEMORY;
    disk->dma = pointer;

    disk->admin.entries = NVME_QUEUE_ENTRIES;
    disk->admin.queue_id = 0;
    disk->admin.sq_tail = 0;
    disk->admin.cq_head = 0;
    disk->admin.phase = 1;

    disk->io.entries = NVME_QUEUE_ENTRIES;
    disk->io.queue_id = 1;
    disk->io.sq_tail = 0;
    disk->io.cq_head = 0;
    disk->io.phase = 1;

    uint32_t aqa = ((NVME_QUEUE_ENTRIES - 1u) << 16) |
                   (NVME_QUEUE_ENTRIES - 1u);
    mmio_write32(disk, NVME_REG_AQA, aqa);
    mmio_write64(disk, NVME_REG_ASQ, disk->admin.sq_phys);
    mmio_write64(disk, NVME_REG_ACQ, disk->admin.cq_phys);

    uint32_t enable = NVME_CC_ENABLE | (6u << 16) | (4u << 20);
    mmio_write32(disk, NVME_REG_CC, enable);
    if (!wait_for_value(disk, NVME_REG_CSTS, NVME_CSTS_READY,
                        NVME_CSTS_READY)) {
        return NVME_TIMEOUT;
    }

    nvme_status_t status = identify_namespace(disk);
    if (status != NVME_OK) return status;
    status = create_io_queues(disk);
    if (status != NVME_OK) return status;

    zero_bytes(&disk->block, sizeof(disk->block));
    disk->block.name[0] = 'n';
    disk->block.name[1] = 'v';
    disk->block.name[2] = 'm';
    disk->block.name[3] = 'e';
    disk->block.name[4] = '0';
    disk->block.name[5] = '\0';
    disk->block.sector_size = disk->sector_size;
    disk->block.sector_count = disk->sectors;
    disk->block.writable = 1;
    disk->block.context = disk;
    disk->block.read = nvme_read;
    disk->block.write = nvme_write;
    disk->block.flush = nvme_flush;
    return block_register(&disk->block, 0) == BLOCK_OK ? NVME_OK
                                                       : NVME_IO_ERROR;
}

static block_status_t nvme_transfer(nvme_disk_t *disk, uint64_t lba,
                                    uint32_t count, void *buffer, int write) {
    if (!disk || !buffer) return BLOCK_BAD_ARGUMENT;
    if (lba >= disk->sectors || count > disk->sectors - lba) {
        return BLOCK_OUT_OF_RANGE;
    }

    uint8_t *bytes = buffer;
    for (uint32_t sector = 0; sector < count; ++sector) {
        if (write) {
            for (uint32_t i = 0; i < disk->sector_size; ++i) {
                disk->dma[i] = bytes[(size_t)sector * disk->sector_size + i];
            }
            __asm__ volatile ("" ::: "memory");
        }

        nvme_sqe_t sqe = {0};
        sqe.opcode = write ? NVME_OPC_WRITE : NVME_OPC_READ;
        sqe.namespace_id = NVME_NSID;
        sqe.prp1 = disk->dma_phys;
        sqe.cdw10 = (uint32_t)(lba + sector);
        sqe.cdw11 = (uint32_t)((lba + sector) >> 32);
        sqe.cdw12 = 0;

        nvme_status_t status = submit_command(disk, &disk->io, &sqe);
        if (status != NVME_OK) return BLOCK_IO_ERROR;
        __asm__ volatile ("" ::: "memory");

        if (!write) {
            for (uint32_t i = 0; i < disk->sector_size; ++i) {
                bytes[(size_t)sector * disk->sector_size + i] = disk->dma[i];
            }
        }
    }
    return BLOCK_OK;
}

static block_status_t nvme_read(void *context, uint64_t lba, uint32_t count,
                                void *buffer) {
    return nvme_transfer(context, lba, count, buffer, 0);
}

static block_status_t nvme_write(void *context, uint64_t lba, uint32_t count,
                                 const void *buffer) {
    return nvme_transfer(context, lba, count, (void *)buffer, 1);
}

static block_status_t nvme_flush(void *context) {
    nvme_disk_t *disk = context;
    if (!disk) return BLOCK_BAD_ARGUMENT;
    nvme_sqe_t sqe = {0};
    sqe.opcode = NVME_OPC_FLUSH;
    sqe.namespace_id = NVME_NSID;
    return submit_command(disk, &disk->io, &sqe) == NVME_OK ? BLOCK_OK
                                                            : BLOCK_IO_ERROR;
}

nvme_status_t nvme_probe(const boot_context_t *boot) {
    if (!boot) return NVME_BAD_ARGUMENT;
    disk_count = 0;
    int controller_found = 0;
    nvme_status_t last_status = NVME_NO_NAMESPACE;

    for (uint32_t i = 0; i < pci_device_count(); ++i) {
        const pci_device_t *device = pci_device_at(i);
        if (!device || pci_classify_storage(device) != PCI_STORAGE_NVME) {
            continue;
        }
        controller_found = 1;

        pci_bar_t bar;
        if (pci_decode_bar(device, 0, &bar) != PCI_OK || bar.is_io ||
            bar.base == 0) {
            last_status = NVME_MMIO_ERROR;
            continue;
        }
        if (pci_enable_memory_busmaster(device) != PCI_OK) {
            last_status = NVME_IO_ERROR;
            continue;
        }

        void *mapped = paging_map_mmio(bar.base, NVME_MMIO_SIZE);
        if (!mapped) {
            last_status = NVME_MMIO_ERROR;
            continue;
        }

        nvme_status_t status = init_disk(&disks[disk_count], boot, mapped);
        if (status != NVME_OK) {
            last_status = status;
            continue;
        }
        disk_count++;
        return NVME_OK;
    }

    return controller_found ? last_status : NVME_NO_CONTROLLER;
}

uint32_t nvme_disk_count(void) {
    return disk_count;
}

const block_device_t *nvme_disk(uint32_t index) {
    return index < disk_count ? &disks[index].block : 0;
}

const char *nvme_status_string(nvme_status_t status) {
    switch (status) {
        case NVME_OK: return "ok";
        case NVME_BAD_ARGUMENT: return "bad argument";
        case NVME_NO_CONTROLLER: return "no NVMe controller";
        case NVME_NO_NAMESPACE: return "no NVMe namespace";
        case NVME_NO_MEMORY: return "no DMA memory";
        case NVME_MMIO_ERROR: return "NVMe MMIO mapping failed";
        case NVME_TIMEOUT: return "NVMe timeout";
        case NVME_IO_ERROR: return "NVMe I/O error";
        case NVME_UNSUPPORTED: return "unsupported NVMe geometry";
        default: return "unknown NVMe error";
    }
}
