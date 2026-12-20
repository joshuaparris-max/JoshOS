#ifndef JOSHOS_PFS_H
#define JOSHOS_PFS_H

#include "block.h"
#include "vfs.h"
#include <stdint.h>

#define PFS_SECTOR_SIZE 512u
#define PFS_MAX_FILES 4u
#define PFS_DATA_SECTORS 4u
#define PFS_FILE_CAPACITY (PFS_SECTOR_SIZE * PFS_DATA_SECTORS)
#define PFS_TOTAL_SECTORS (1u + PFS_MAX_FILES * (1u + PFS_DATA_SECTORS))
#define PFS_MAX_OPEN 4u

#define PFS_RECORD_HEADER_SECTOR(slot) \
    (1u + (uint64_t)(slot) * (1u + PFS_DATA_SECTORS))
#define PFS_RECORD_DATA_SECTOR(slot) (PFS_RECORD_HEADER_SECTOR(slot) + 1u)

typedef struct {
    int used;
    uint32_t slot;
    uint32_t flags;
    uint64_t offset;
    uint32_t permissions;
    uint32_t size;
    char name[VFS_NAME_MAX + 1u];
    uint8_t data[PFS_FILE_CAPACITY];
} pfs_open_t;

typedef struct {
    const block_device_t *device;
    uint64_t base_lba;
    uint64_t sector_count;
    int mounted;
    pfs_open_t open[PFS_MAX_OPEN];
} pfs_t;

const vfs_fs_ops_t *pfs_ops(void);
vfs_status_t pfs_format(pfs_t *filesystem, const block_device_t *device,
                        uint64_t base_lba, uint64_t sector_count);
vfs_status_t pfs_mount(pfs_t *filesystem, const block_device_t *device,
                       uint64_t base_lba, uint64_t sector_count);

#endif
