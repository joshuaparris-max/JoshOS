#include "block.h"
#include "pfs.h"
#include "vfs.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SECTOR_SIZE 512u
#define BASE_LBA 8u
#define DISK_SECTORS 64u
#define FILE_SIZE 768u
#define PARTITION_SECTORS (DISK_SECTORS - BASE_LBA)

static uint8_t disk[SECTOR_SIZE * DISK_SECTORS];
static int failures;
static int flushes;
static pfs_t filesystem;

static void expect(const char *name, int condition) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static block_status_t mem_read(void *context, uint64_t lba, uint32_t count, void *buffer) {
    uint8_t *bytes = context;
    if (lba >= DISK_SECTORS || count > DISK_SECTORS - lba) return BLOCK_OUT_OF_RANGE;
    memcpy(buffer, bytes + lba * SECTOR_SIZE, (size_t)count * SECTOR_SIZE);
    return BLOCK_OK;
}

static block_status_t mem_write(void *context, uint64_t lba, uint32_t count, const void *buffer) {
    uint8_t *bytes = context;
    if (lba >= DISK_SECTORS || count > DISK_SECTORS - lba) return BLOCK_OUT_OF_RANGE;
    memcpy(bytes + lba * SECTOR_SIZE, buffer, (size_t)count * SECTOR_SIZE);
    return BLOCK_OK;
}

static block_status_t mem_flush(void *context) {
    (void)context;
    flushes++;
    return BLOCK_OK;
}

static block_device_t make_device(void) {
    block_device_t device = {
        .name = "mem0",
        .sector_size = SECTOR_SIZE,
        .sector_count = DISK_SECTORS,
        .writable = 1,
        .context = disk,
        .read = mem_read,
        .write = mem_write,
        .flush = mem_flush
    };
    return device;
}

static void fill_payload(uint8_t *buffer, size_t length) {
    static const char tag[] = "JOSHOS-PHASE13-PERSISTENCE";
    for (size_t i = 0; i < length; ++i) buffer[i] = (uint8_t)(i * 37u + 11u);
    for (size_t i = 0; i < sizeof(tag) - 1u && i < length; ++i) buffer[i] = (uint8_t)tag[i];
}

static int mount_and_bind(block_device_t *device) {
    if (pfs_mount(&filesystem, device, BASE_LBA, PARTITION_SECTORS) != VFS_OK) return 0;
    vfs_init();
    return vfs_mount("/persist", &filesystem, pfs_ops()) == VFS_OK;
}

int main(void) {
    memset(disk, 0, sizeof(disk));
    block_device_t device = make_device();

    expect("blank partition is not a filesystem",
           pfs_mount(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_NOT_FOUND);
    expect("format", pfs_format(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_OK);
    expect("mount after format",
           pfs_mount(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_OK);
    vfs_init();
    expect("mount VFS", vfs_mount("/persist", &filesystem, pfs_ops()) == VFS_OK);

    uint32_t handle = 0;
    expect("create file", vfs_open("/persist/phase13.dat",
           VFS_OPEN_READ | VFS_OPEN_WRITE | VFS_OPEN_CREATE | VFS_OPEN_TRUNC,
           &handle) == VFS_OK);

    uint8_t payload[FILE_SIZE];
    uint8_t buffer[FILE_SIZE];
    fill_payload(payload, sizeof(payload));
    size_t written = 0;
    expect("write file", vfs_write(handle, payload, sizeof(payload), &written) == VFS_OK &&
           written == sizeof(payload));

    int flush_before = flushes;
    expect("flush file", vfs_flush(handle) == VFS_OK && flushes == flush_before + 1);
    expect("seek after write", vfs_seek(handle, 0) == VFS_OK);
    memset(buffer, 0, sizeof(buffer));
    size_t read = 0;
    expect("read before reboot", vfs_read(handle, buffer, sizeof(buffer), &read) == VFS_OK &&
           read == sizeof(payload) && memcmp(buffer, payload, sizeof(payload)) == 0);
    expect("close file", vfs_close(handle) == VFS_OK);

    vfs_dirent_t entry;
    expect("list root", vfs_list("/persist", 0, &entry) == VFS_OK &&
           entry.type == VFS_NODE_FILE && entry.size == FILE_SIZE &&
           strcmp(entry.name, "phase13.dat") == 0);
    expect("list past end", vfs_list("/persist", 1, &entry) == VFS_NOT_FOUND);

    vfs_init();
    expect("remount after simulated reboot",
           pfs_mount(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_OK);
    expect("remount VFS after simulated reboot",
           vfs_mount("/persist", &filesystem, pfs_ops()) == VFS_OK);
    expect("open persisted file",
           vfs_open("/persist/phase13.dat", VFS_OPEN_READ, &handle) == VFS_OK);
    memset(buffer, 0, sizeof(buffer));
    read = 0;
    expect("read persisted file", vfs_read(handle, buffer, sizeof(buffer), &read) == VFS_OK &&
           read == sizeof(payload) && memcmp(buffer, payload, sizeof(payload)) == 0);
    expect("close persisted file", vfs_close(handle) == VFS_OK);

    expect("missing file", vfs_open("/persist/missing", VFS_OPEN_READ, &handle) == VFS_NOT_FOUND);
    expect("nested path rejected",
           vfs_open("/persist/sub/file", VFS_OPEN_READ | VFS_OPEN_CREATE,
                    &handle) == VFS_BAD_ARGUMENT);
    expect("directories unsupported",
           vfs_mkdir("/persist/sub", VFS_PERM_READ | VFS_PERM_WRITE) == VFS_BAD_ARGUMENT);

    expect("open read-only", vfs_open("/persist/phase13.dat", VFS_OPEN_READ, &handle) == VFS_OK);
    expect("write on read-only handle denied",
           vfs_write(handle, payload, 1, &written) == VFS_PERMISSION);
    expect("close read-only", vfs_close(handle) == VFS_OK);

    expect("open write-only", vfs_open("/persist/phase13.dat", VFS_OPEN_WRITE, &handle) == VFS_OK);
    expect("read on write-only handle denied",
           vfs_read(handle, buffer, 1, &read) == VFS_PERMISSION);
    expect("close write-only", vfs_close(handle) == VFS_OK);

    expect("open for capacity", vfs_open("/persist/phase13.dat", VFS_OPEN_WRITE, &handle) == VFS_OK);
    expect("seek to capacity", vfs_seek(handle, PFS_FILE_CAPACITY) == VFS_OK);
    expect("write at capacity rejected",
           vfs_write(handle, payload, 1, &written) == VFS_NO_SPACE);
    expect("seek past capacity rejected",
           vfs_seek(handle, PFS_FILE_CAPACITY + 1u) == VFS_BAD_ARGUMENT);
    expect("close capacity handle", vfs_close(handle) == VFS_OK);

    expect("open truncate",
           vfs_open("/persist/phase13.dat",
                    VFS_OPEN_READ | VFS_OPEN_WRITE | VFS_OPEN_TRUNC,
                    &handle) == VFS_OK);
    const char short_data[] = "short";
    expect("write after truncate",
           vfs_write(handle, short_data, sizeof(short_data) - 1u, &written) == VFS_OK &&
           written == sizeof(short_data) - 1u);
    expect("flush after truncate", vfs_flush(handle) == VFS_OK);
    expect("close after truncate", vfs_close(handle) == VFS_OK);

    expect("rebind truncated filesystem", mount_and_bind(&device));
    expect("open truncated file",
           vfs_open("/persist/phase13.dat", VFS_OPEN_READ, &handle) == VFS_OK);
    memset(buffer, 0, sizeof(buffer));
    read = 0;
    expect("read truncated file", vfs_read(handle, buffer, sizeof(buffer), &read) == VFS_OK &&
           read == sizeof(short_data) - 1u && memcmp(buffer, short_data, read) == 0);
    expect("close truncated file", vfs_close(handle) == VFS_OK);

    disk[(BASE_LBA + PFS_RECORD_DATA_SECTOR(0)) * SECTOR_SIZE] ^= 0xffu;
    vfs_init();
    expect("mount with corrupted file payload",
           pfs_mount(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_OK);
    expect("bind corrupted file payload",
           vfs_mount("/persist", &filesystem, pfs_ops()) == VFS_OK);
    vfs_status_t corrupt_open =
        vfs_open("/persist/phase13.dat", VFS_OPEN_READ, &handle);
    expect("corrupted file payload rejected", corrupt_open == VFS_IO_ERROR);
    if (corrupt_open == VFS_OK) (void)vfs_close(handle);

    disk[BASE_LBA * SECTOR_SIZE + 508u] ^= 0xffu;
    expect("corrupted superblock rejected",
           pfs_mount(&filesystem, &device, BASE_LBA, PARTITION_SECTORS) == VFS_IO_ERROR);

    if (failures) return 1;
    puts("persistent filesystem tests passed");
    return 0;
}
