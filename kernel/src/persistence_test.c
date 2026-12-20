#include "persistence_test.h"
#include "block.h"
#include "keyboard.h"
#include "partition.h"
#include "pfs.h"
#include "serial.h"
#include "vfs.h"
#include <stddef.h>
#include <stdint.h>

#define PERSISTENCE_FILE_NAME "/persist/phase13.dat"
#define PERSISTENCE_FILE_BASENAME "phase13.dat"
#define PERSISTENCE_FILE_SIZE 768u

static uint8_t payload[PERSISTENCE_FILE_SIZE];
static uint8_t readback[PERSISTENCE_FILE_SIZE];

static int bytes_equal(const uint8_t *left, const uint8_t *right, size_t length) {
    for (size_t i = 0; i < length; ++i) if (left[i] != right[i]) return 0;
    return 1;
}

static int find_partition(const block_device_t **device_out, partition_t *partition_out) {
    for (uint32_t index = 0; index < block_count(); ++index) {
        const block_device_t *device = block_get(index);
        if (!device || device->sector_size != PFS_SECTOR_SIZE) continue;
        partition_table_t table;
        if (partition_scan(device, &table) != PARTITION_OK) continue;
        for (uint32_t part = 0; part < table.count; ++part) {
            if (table.entries[part].sector_count < PFS_TOTAL_SECTORS) continue;
            *device_out = device;
            *partition_out = table.entries[part];
            return 1;
        }
    }
    return 0;
}

static void build_payload(void) {
    static const char tag[] = "JOSHOS-PHASE13-PERSISTENCE";
    for (size_t i = 0; i < sizeof(payload); ++i) {
        payload[i] = (uint8_t)(i * 37u + 11u);
    }
    for (size_t i = 0; i < sizeof(tag) - 1u && i < sizeof(payload); ++i) {
        payload[i] = (uint8_t)tag[i];
    }
}

static int create_and_flush_file(void) {
    uint32_t handle = 0;
    if (vfs_open(PERSISTENCE_FILE_NAME,
                 VFS_OPEN_READ | VFS_OPEN_WRITE | VFS_OPEN_CREATE | VFS_OPEN_TRUNC,
                 &handle) != VFS_OK) {
        return 0;
    }
    serial_write("JOSHOS_PERSIST_FILE_CREATE_OK\n");

    size_t written = 0;
    if (vfs_write(handle, payload, sizeof(payload), &written) != VFS_OK ||
        written != sizeof(payload)) {
        (void)vfs_close(handle);
        return 0;
    }
    serial_write("JOSHOS_PERSIST_FILE_WRITE_OK\n");

    if (vfs_flush(handle) != VFS_OK) {
        (void)vfs_close(handle);
        return 0;
    }
    serial_write("JOSHOS_PERSIST_FILE_FLUSH_OK\n");
    return vfs_close(handle) == VFS_OK;
}

static int verify_readback(void) {
    uint32_t handle = 0;
    if (vfs_open(PERSISTENCE_FILE_NAME, VFS_OPEN_READ, &handle) != VFS_OK) return 0;
    size_t read = 0;
    vfs_status_t read_status = vfs_read(handle, readback, sizeof(readback), &read);
    vfs_status_t close_status = vfs_close(handle);
    return read_status == VFS_OK && close_status == VFS_OK &&
           read == sizeof(readback) &&
           bytes_equal(readback, payload, sizeof(payload));
}

static int verify_and_corrupt_file(const block_device_t *device,
                                   const partition_t *partition) {
    vfs_dirent_t entry;
    if (vfs_list("/persist", 0, &entry) != VFS_OK ||
        entry.type != VFS_NODE_FILE || entry.size != PERSISTENCE_FILE_SIZE) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(PERSISTENCE_FILE_BASENAME); ++i) {
        if (entry.name[i] != PERSISTENCE_FILE_BASENAME[i]) return 0;
    }
    if (!verify_readback()) return 0;
    serial_write("JOSHOS_PERSIST_FILE_READBACK_OK\n");

    uint8_t sector[PFS_SECTOR_SIZE];
    uint64_t data_lba = partition->first_lba + PFS_RECORD_DATA_SECTOR(0);
    if (block_read(device, data_lba, 1, sector) != BLOCK_OK) return 0;
    sector[0] ^= 0xffu;
    if (block_write(device, data_lba, 1, sector) != BLOCK_OK) return 0;
    if (block_flush(device) != BLOCK_OK) return 0;

    uint32_t handle = 0;
    vfs_status_t corrupt_open =
        vfs_open(PERSISTENCE_FILE_NAME, VFS_OPEN_READ, &handle);
    if (corrupt_open == VFS_OK) {
        (void)vfs_close(handle);
        return 0;
    }
    if (corrupt_open != VFS_IO_ERROR) return 0;
    serial_write("JOSHOS_PERSIST_CORRUPTION_DETECTED\n");
    return 1;
}

int persistence_test_run(void) {
    const block_device_t *device = 0;
    partition_t partition;
    if (!find_partition(&device, &partition)) {
        serial_write("JOSHOS_ERROR_PERSIST_NO_DISK\n");
        return 0;
    }

    static pfs_t filesystem;
    vfs_status_t status = pfs_mount(
        &filesystem, device, partition.first_lba, partition.sector_count);
    if (status == VFS_NOT_FOUND) {
        status = pfs_format(
            &filesystem, device, partition.first_lba, partition.sector_count);
        if (status != VFS_OK) {
            serial_write("JOSHOS_ERROR_PERSIST_FORMAT\n");
            return 0;
        }
        serial_write("JOSHOS_PERSIST_FORMAT_OK\n");
        status = pfs_mount(
            &filesystem, device, partition.first_lba, partition.sector_count);
    }
    if (status != VFS_OK) {
        serial_write("JOSHOS_ERROR_PERSIST_MOUNT\n");
        return 0;
    }
    serial_write("JOSHOS_PERSIST_MOUNT_OK\n");

    if (vfs_mount("/persist", &filesystem, pfs_ops()) != VFS_OK) {
        serial_write("JOSHOS_ERROR_PERSIST_MOUNT\n");
        return 0;
    }

    build_payload();
    uint32_t handle = 0;
    vfs_status_t open_status = vfs_open(PERSISTENCE_FILE_NAME, VFS_OPEN_READ, &handle);
    if (open_status == VFS_OK) {
        (void)vfs_close(handle);
        if (!verify_and_corrupt_file(device, &partition)) {
            serial_write("JOSHOS_ERROR_PERSIST_READBACK\n");
            return 0;
        }
    } else if (open_status == VFS_NOT_FOUND) {
        if (!create_and_flush_file()) {
            serial_write("JOSHOS_ERROR_PERSIST_CREATE\n");
            return 0;
        }
        if (!verify_readback()) {
            serial_write("JOSHOS_ERROR_PERSIST_PRE_REBOOT_READ\n");
            return 0;
        }
        serial_write("JOSHOS_PERSIST_PRE_REBOOT_READ_OK\n");
        serial_write("JOSHOS_PERSIST_REBOOT\n");
        keyboard_reboot();
        return 0;
    } else {
        serial_write("JOSHOS_ERROR_PERSIST_READBACK\n");
        return 0;
    }

    serial_write("JOSHOS_PERSIST_TEST_OK\n");
    return 1;
}
