#include "pfs.h"
#include <stddef.h>
#include <stdint.h>

#define PFS_SUPER_MAGIC "JOSHPFS1"
#define PFS_RECORD_MAGIC "PFR1"
#define PFS_VERSION 1u
#define PFS_HEADER_CRC_OFFSET (PFS_SECTOR_SIZE - 4u)

typedef struct {
    uint32_t permissions;
    uint32_t size;
    uint32_t data_crc;
    char name[VFS_NAME_MAX + 1u];
} pfs_record_t;

static void zero_bytes(void *pointer, size_t length) {
    uint8_t *bytes = pointer;
    for (size_t i = 0; i < length; ++i) bytes[i] = 0;
}

static void bytes_copy(void *destination, const void *source, size_t length) {
    uint8_t *out = destination;
    const uint8_t *in = source;
    for (size_t i = 0; i < length; ++i) out[i] = in[i];
}

static int bytes_equal(const void *left, const void *right, size_t length) {
    const uint8_t *a = left;
    const uint8_t *b = right;
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

static size_t string_length(const char *text) {
    size_t length = 0;
    while (text && text[length]) length++;
    return length;
}

static int strings_equal(const char *left, const char *right) {
    size_t length = string_length(left);
    if (length != string_length(right)) return 0;
    return bytes_equal(left, right, length + 1u);
}

static uint32_t get32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static void put32(uint8_t *bytes, uint32_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static uint32_t crc32(const uint8_t *data, size_t length) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (uint32_t bit = 0; bit < 8u; ++bit) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static int valid_name(const uint8_t *name) {
    for (size_t length = 0; length <= VFS_NAME_MAX; ++length) {
        if (name[length] == 0) {
            if (length == 0) return 0;
            if (length == 1 && name[0] == '.') return 0;
            if (length == 2 && name[0] == '.' && name[1] == '.') return 0;
            for (size_t i = 0; i < length; ++i) {
                if (name[i] == '/') return 0;
            }
            return 1;
        }
    }
    return 0;
}

static int path_is_root(const char *path) {
    return path && path[0] == '/' && path[1] == '\0';
}

static int path_name(const char *path, char name[VFS_NAME_MAX + 1u]) {
    if (!path || path[0] != '/') return 0;
    size_t length = string_length(path);
    if (length < 2u || length > VFS_NAME_MAX + 1u) return 0;
    if (path[length - 1u] == '/') return 0;
    for (size_t i = 1; i < length; ++i) if (path[i] == '/') return 0;
    for (size_t i = 0; i < length - 1u; ++i) name[i] = path[i + 1u];
    name[length - 1u] = '\0';
    if (strings_equal(name, ".") || strings_equal(name, "..")) return 0;
    return 1;
}

static void copy_name_from_header(char destination[VFS_NAME_MAX + 1u], const uint8_t *source) {
    size_t i = 0;
    while (i < VFS_NAME_MAX && source[i]) {
        destination[i] = (char)source[i];
        i++;
    }
    destination[i] = '\0';
}

static void copy_name_to_header(uint8_t *destination, const char *source) {
    zero_bytes(destination, VFS_NAME_MAX + 1u);
    size_t i = 0;
    while (source && source[i] && i < VFS_NAME_MAX) {
        destination[i] = (uint8_t)source[i];
        i++;
    }
}

static int names_equal(const char *left, const char *right) {
    return strings_equal(left, right);
}

static vfs_status_t read_sector(pfs_t *filesystem, uint64_t lba, void *buffer) {
    if (!filesystem || !filesystem->device || lba >= filesystem->sector_count) return VFS_IO_ERROR;
    if (block_read(filesystem->device, filesystem->base_lba + lba, 1, buffer) != BLOCK_OK) {
        return VFS_IO_ERROR;
    }
    return VFS_OK;
}

static vfs_status_t write_sector(pfs_t *filesystem, uint64_t lba, const void *buffer) {
    if (!filesystem || !filesystem->device || lba >= filesystem->sector_count) return VFS_IO_ERROR;
    if (block_write(filesystem->device, filesystem->base_lba + lba, 1, buffer) != BLOCK_OK) {
        return VFS_IO_ERROR;
    }
    return VFS_OK;
}

static vfs_status_t write_superblock(pfs_t *filesystem) {
    uint8_t superblock[PFS_SECTOR_SIZE];
    zero_bytes(superblock, sizeof(superblock));
    bytes_copy(superblock, PFS_SUPER_MAGIC, 8u);
    put32(superblock + 8u, PFS_VERSION);
    put32(superblock + 12u, PFS_SECTOR_SIZE);
    put32(superblock + 16u, PFS_MAX_FILES);
    put32(superblock + 20u, PFS_DATA_SECTORS);
    put32(superblock + PFS_HEADER_CRC_OFFSET, crc32(superblock, PFS_HEADER_CRC_OFFSET));
    return write_sector(filesystem, 0, superblock);
}

static int decode_record(const uint8_t *header, pfs_record_t *record) {
    int all_zero = 1;
    for (size_t i = 0; i < PFS_SECTOR_SIZE; ++i) {
        if (header[i]) {
            all_zero = 0;
            break;
        }
    }
    if (all_zero) return 0;

    if (!bytes_equal(header, PFS_RECORD_MAGIC, 4u)) return -1;
    if (get32(header + PFS_HEADER_CRC_OFFSET) != crc32(header, PFS_HEADER_CRC_OFFSET)) return -1;
    if (!valid_name(header + 16u)) return -1;

    uint32_t size = get32(header + 8u);
    if (size > PFS_FILE_CAPACITY) return -1;
    if (record) {
        record->permissions = get32(header + 4u);
        record->size = size;
        record->data_crc = get32(header + 12u);
        copy_name_from_header(record->name, header + 16u);
    }
    return 1;
}

static vfs_status_t write_record_header(pfs_t *filesystem, uint32_t slot,
                                        const pfs_record_t *record) {
    uint8_t header[PFS_SECTOR_SIZE];
    zero_bytes(header, sizeof(header));
    bytes_copy(header, PFS_RECORD_MAGIC, 4u);
    put32(header + 4u, record->permissions);
    put32(header + 8u, record->size);
    put32(header + 12u, record->data_crc);
    copy_name_to_header(header + 16u, record->name);
    put32(header + PFS_HEADER_CRC_OFFSET, crc32(header, PFS_HEADER_CRC_OFFSET));
    return write_sector(filesystem, PFS_RECORD_HEADER_SECTOR(slot), header);
}

static vfs_status_t write_record_data(pfs_t *filesystem, uint32_t slot,
                                      const uint8_t *data, uint32_t size) {
    uint8_t sector[PFS_SECTOR_SIZE];
    for (uint32_t index = 0; index < PFS_DATA_SECTORS; ++index) {
        uint32_t offset = index * PFS_SECTOR_SIZE;
        zero_bytes(sector, sizeof(sector));
        if (offset < size) {
            uint32_t take = size - offset;
            if (take > PFS_SECTOR_SIZE) take = PFS_SECTOR_SIZE;
            bytes_copy(sector, data + offset, take);
        }
        vfs_status_t status = write_sector(
            filesystem, PFS_RECORD_DATA_SECTOR(slot) + index, sector);
        if (status != VFS_OK) return status;
    }
    return VFS_OK;
}

static vfs_status_t read_record_data(pfs_t *filesystem, uint32_t slot,
                                     const pfs_record_t *record, uint8_t *data) {
    zero_bytes(data, PFS_FILE_CAPACITY);
    for (uint32_t index = 0; index < PFS_DATA_SECTORS; ++index) {
        vfs_status_t status = read_sector(
            filesystem, PFS_RECORD_DATA_SECTOR(slot) + index,
            data + index * PFS_SECTOR_SIZE);
        if (status != VFS_OK) return status;
    }
    if (crc32(data, record->size) != record->data_crc) return VFS_IO_ERROR;
    return VFS_OK;
}

static vfs_status_t find_record(pfs_t *filesystem, const char *name,
                                uint32_t *slot_out, uint32_t *free_slot_out,
                                pfs_record_t *record_out) {
    uint32_t free_slot = PFS_MAX_FILES;
    for (uint32_t slot = 0; slot < PFS_MAX_FILES; ++slot) {
        uint8_t header[PFS_SECTOR_SIZE];
        vfs_status_t status = read_sector(
            filesystem, PFS_RECORD_HEADER_SECTOR(slot), header);
        if (status != VFS_OK) return VFS_IO_ERROR;
        pfs_record_t record;
        int state = decode_record(header, &record);
        if (state < 0) return VFS_IO_ERROR;
        if (state == 0) {
            if (free_slot == PFS_MAX_FILES) free_slot = slot;
            continue;
        }
        if (names_equal(record.name, name)) {
            *slot_out = slot;
            if (record_out) *record_out = record;
            if (free_slot_out) *free_slot_out = free_slot;
            return VFS_OK;
        }
    }
    if (free_slot_out) *free_slot_out = free_slot;
    return VFS_NOT_FOUND;
}

static vfs_status_t op_mkdir(void *context, const char *path, uint32_t permissions) {
    (void)context;
    (void)path;
    (void)permissions;
    return VFS_BAD_ARGUMENT;
}

static vfs_status_t op_open(void *context, const char *path, uint32_t flags,
                            uint32_t *handle_out) {
    pfs_t *filesystem = context;
    if (!filesystem || !filesystem->mounted || !path || !handle_out) return VFS_BAD_ARGUMENT;
    if ((flags & (VFS_OPEN_READ | VFS_OPEN_WRITE)) == 0) return VFS_BAD_ARGUMENT;
    if (path_is_root(path)) return VFS_IS_DIRECTORY;

    char name[VFS_NAME_MAX + 1u];
    if (!path_name(path, name)) return VFS_BAD_ARGUMENT;

    uint32_t slot = 0;
    uint32_t free_slot = PFS_MAX_FILES;
    pfs_record_t record;
    vfs_status_t status = find_record(filesystem, name, &slot, &free_slot, &record);
    if (status == VFS_IO_ERROR) return VFS_IO_ERROR;

    uint8_t data[PFS_FILE_CAPACITY];
    int existed = 0;
    if (status == VFS_NOT_FOUND) {
        if (!(flags & VFS_OPEN_CREATE)) return VFS_NOT_FOUND;
        if (free_slot == PFS_MAX_FILES) return VFS_NO_SPACE;
        slot = free_slot;
        zero_bytes(&record, sizeof(record));
        record.permissions = VFS_PERM_READ | VFS_PERM_WRITE;
        record.size = 0;
        record.data_crc = 0;
        bytes_copy(record.name, name, string_length(name) + 1u);
        zero_bytes(data, sizeof(data));
        status = write_record_data(filesystem, slot, data, 0);
        if (status != VFS_OK) return status;
        status = write_record_header(filesystem, slot, &record);
        if (status != VFS_OK) return status;
    } else {
        existed = 1;
        if ((flags & VFS_OPEN_READ) && !(record.permissions & VFS_PERM_READ)) {
            return VFS_PERMISSION;
        }
        if ((flags & VFS_OPEN_WRITE) && !(record.permissions & VFS_PERM_WRITE)) {
            return VFS_PERMISSION;
        }
        status = read_record_data(filesystem, slot, &record, data);
        if (status != VFS_OK) return status;
    }

    if (existed && (flags & VFS_OPEN_TRUNC) && (flags & VFS_OPEN_WRITE)) {
        record.size = 0;
        record.data_crc = 0;
        zero_bytes(data, sizeof(data));
        status = write_record_data(filesystem, slot, data, 0);
        if (status != VFS_OK) return status;
        status = write_record_header(filesystem, slot, &record);
        if (status != VFS_OK) return status;
    }

    uint32_t open_slot = PFS_MAX_OPEN;
    for (uint32_t i = 0; i < PFS_MAX_OPEN; ++i) {
        if (!filesystem->open[i].used) {
            open_slot = i;
            break;
        }
    }
    if (open_slot == PFS_MAX_OPEN) return VFS_NO_SPACE;

    pfs_open_t *open = &filesystem->open[open_slot];
    open->used = 1;
    open->slot = slot;
    open->flags = flags;
    open->offset = 0;
    open->permissions = record.permissions;
    open->size = record.size;
    bytes_copy(open->name, record.name, sizeof(open->name));
    bytes_copy(open->data, data, sizeof(open->data));
    *handle_out = open_slot;
    return VFS_OK;
}

static vfs_status_t op_close(void *context, uint32_t handle) {
    pfs_t *filesystem = context;
    if (!filesystem || handle >= PFS_MAX_OPEN || !filesystem->open[handle].used) {
        return VFS_BAD_HANDLE;
    }
    filesystem->open[handle].used = 0;
    return VFS_OK;
}

static vfs_status_t op_read(void *context, uint32_t handle, void *buffer,
                            size_t length, size_t *read_out) {
    pfs_t *filesystem = context;
    if (!filesystem || !read_out || (!buffer && length != 0) ||
        handle >= PFS_MAX_OPEN || !filesystem->open[handle].used) {
        return VFS_BAD_HANDLE;
    }
    pfs_open_t *open = &filesystem->open[handle];
    if (!(open->flags & VFS_OPEN_READ)) return VFS_PERMISSION;
    if (open->offset >= open->size) {
        *read_out = 0;
        return VFS_OK;
    }
    size_t available = (size_t)(open->size - open->offset);
    size_t take = length < available ? length : available;
    if (take != 0) bytes_copy(buffer, open->data + open->offset, take);
    open->offset += take;
    *read_out = take;
    return VFS_OK;
}

static vfs_status_t op_write(void *context, uint32_t handle, const void *buffer,
                             size_t length, size_t *written_out) {
    pfs_t *filesystem = context;
    if (!filesystem || !written_out || (!buffer && length != 0) ||
        handle >= PFS_MAX_OPEN || !filesystem->open[handle].used) {
        return VFS_BAD_HANDLE;
    }
    pfs_open_t *open = &filesystem->open[handle];
    if (!(open->flags & VFS_OPEN_WRITE)) return VFS_PERMISSION;
    if (open->offset > PFS_FILE_CAPACITY ||
        length > (size_t)PFS_FILE_CAPACITY - (size_t)open->offset) {
        return VFS_NO_SPACE;
    }

    uint8_t updated[PFS_FILE_CAPACITY];
    bytes_copy(updated, open->data, sizeof(updated));
    if (length != 0) bytes_copy(updated + open->offset, buffer, length);

    uint64_t new_offset = open->offset + length;
    uint32_t new_size = open->size;
    if (new_offset > new_size) new_size = (uint32_t)new_offset;

    pfs_record_t record;
    record.permissions = open->permissions;
    record.size = new_size;
    record.data_crc = crc32(updated, new_size);
    bytes_copy(record.name, open->name, sizeof(record.name));

    vfs_status_t status = write_record_data(filesystem, open->slot, updated, new_size);
    if (status != VFS_OK) return status;
    status = write_record_header(filesystem, open->slot, &record);
    if (status != VFS_OK) return status;

    bytes_copy(open->data, updated, sizeof(open->data));
    open->offset = new_offset;
    open->size = new_size;
    *written_out = length;
    return VFS_OK;
}

static vfs_status_t op_seek(void *context, uint32_t handle, uint64_t offset) {
    pfs_t *filesystem = context;
    if (!filesystem || handle >= PFS_MAX_OPEN || !filesystem->open[handle].used) {
        return VFS_BAD_HANDLE;
    }
    if (offset > PFS_FILE_CAPACITY) return VFS_BAD_ARGUMENT;
    filesystem->open[handle].offset = offset;
    return VFS_OK;
}

static vfs_status_t op_list(void *context, const char *path, uint32_t index,
                            vfs_dirent_t *entry_out) {
    pfs_t *filesystem = context;
    if (!filesystem || !filesystem->mounted || !path || !entry_out) return VFS_BAD_ARGUMENT;
    if (!path_is_root(path)) return VFS_NOT_DIRECTORY;

    uint32_t seen = 0;
    for (uint32_t slot = 0; slot < PFS_MAX_FILES; ++slot) {
        uint8_t header[PFS_SECTOR_SIZE];
        vfs_status_t status = read_sector(
            filesystem, PFS_RECORD_HEADER_SECTOR(slot), header);
        if (status != VFS_OK) return VFS_IO_ERROR;
        pfs_record_t record;
        int state = decode_record(header, &record);
        if (state < 0) return VFS_IO_ERROR;
        if (state == 0) continue;
        if (seen++ != index) continue;
        zero_bytes(entry_out, sizeof(*entry_out));
        bytes_copy(entry_out->name, record.name, string_length(record.name) + 1u);
        entry_out->type = VFS_NODE_FILE;
        entry_out->permissions = record.permissions;
        entry_out->size = record.size;
        return VFS_OK;
    }
    return VFS_NOT_FOUND;
}

static vfs_status_t op_flush(void *context, uint32_t handle) {
    pfs_t *filesystem = context;
    if (!filesystem || handle >= PFS_MAX_OPEN || !filesystem->open[handle].used) {
        return VFS_BAD_HANDLE;
    }
    if (!filesystem->device) return VFS_IO_ERROR;
    return block_flush(filesystem->device) == BLOCK_OK ? VFS_OK : VFS_IO_ERROR;
}

static const vfs_fs_ops_t operations = {
    .mkdir = op_mkdir,
    .open = op_open,
    .close = op_close,
    .read = op_read,
    .write = op_write,
    .seek = op_seek,
    .list = op_list,
    .flush = op_flush
};

const vfs_fs_ops_t *pfs_ops(void) {
    return &operations;
}

vfs_status_t pfs_format(pfs_t *filesystem, const block_device_t *device,
                        uint64_t base_lba, uint64_t sector_count) {
    if (!filesystem || !device || device->sector_size != PFS_SECTOR_SIZE ||
        sector_count < PFS_TOTAL_SECTORS) {
        return VFS_BAD_ARGUMENT;
    }

    zero_bytes(filesystem, sizeof(*filesystem));
    filesystem->device = device;
    filesystem->base_lba = base_lba;
    filesystem->sector_count = sector_count;

    uint8_t zero[PFS_SECTOR_SIZE];
    zero_bytes(zero, sizeof(zero));
    for (uint64_t lba = 0; lba < PFS_TOTAL_SECTORS; ++lba) {
        vfs_status_t status = write_sector(filesystem, lba, zero);
        if (status != VFS_OK) return status;
    }

    vfs_status_t status = write_superblock(filesystem);
    if (status != VFS_OK) return status;
    if (block_flush(device) != BLOCK_OK) return VFS_IO_ERROR;
    filesystem->mounted = 1;
    return VFS_OK;
}

vfs_status_t pfs_mount(pfs_t *filesystem, const block_device_t *device,
                       uint64_t base_lba, uint64_t sector_count) {
    if (!filesystem || !device || device->sector_size != PFS_SECTOR_SIZE ||
        sector_count < PFS_TOTAL_SECTORS) {
        return VFS_BAD_ARGUMENT;
    }

    zero_bytes(filesystem, sizeof(*filesystem));
    filesystem->device = device;
    filesystem->base_lba = base_lba;
    filesystem->sector_count = sector_count;

    uint8_t superblock[PFS_SECTOR_SIZE];
    vfs_status_t status = read_sector(filesystem, 0, superblock);
    if (status != VFS_OK) return status;
    if (!bytes_equal(superblock, PFS_SUPER_MAGIC, 8u)) return VFS_NOT_FOUND;
    if (get32(superblock + 8u) != PFS_VERSION ||
        get32(superblock + 12u) != PFS_SECTOR_SIZE ||
        get32(superblock + 16u) != PFS_MAX_FILES ||
        get32(superblock + 20u) != PFS_DATA_SECTORS ||
        get32(superblock + PFS_HEADER_CRC_OFFSET) !=
            crc32(superblock, PFS_HEADER_CRC_OFFSET)) {
        return VFS_IO_ERROR;
    }
    filesystem->mounted = 1;
    return VFS_OK;
}
