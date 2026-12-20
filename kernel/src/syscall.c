#include "syscall.h"
#include "cpu.h"
#include "paging.h"
#include "user_copy.h"
#include "process.h"
#include "pci.h"
#include "scheduler.h"
#include "serial.h"
#include "native_session.h"
#include "timer.h"
#include "vfs.h"
#include "gfx.h"
#include <stdint.h>

#define MAX_SERIAL_WRITE UINT64_C(512)
#define CR3_ADDRESS_MASK UINT64_C(0x000ffffffffff000)
static uint64_t probe_root;
static uint64_t probe_thread;

void syscall_enable_boot_probe(uint64_t root) {
    probe_root = root;
    probe_thread = scheduler_current_thread_id();
}

static int trusted_boot_probe(void) {
    return probe_root && probe_thread &&
        scheduler_current_thread_id() == probe_thread &&
        (cpu_read_cr3() & CR3_ADDRESS_MASK) == probe_root;
}

static int io_allowed(handle_kind_t kind, uint32_t rights) {
    return trusted_boot_probe() || process_current_has_right(kind, rights);
}

static __attribute__((noreturn)) void syscall_exit(uint64_t status) {
    serial_write("JOSHOS_USERSPACE_EXIT_STATUS=");
    serial_write_hex64(status);
    serial_write("\nJOSHOS_USERSPACE_EXIT_OK\n");
    __asm__ volatile ("cli" ::: "memory");
    for (;;) __asm__ volatile ("hlt");
}

static int token_allows(uint64_t token, handle_kind_t kind, uint32_t rights, handle_entry_t *out) {
    handle_entry_t entry;
    if (!process_current_lookup(token, &entry) || entry.kind != kind ||
        (entry.rights & rights) != rights) return 0;
    if (out) *out = entry;
    return 1;
}

/* The initial workspace is a single explicitly granted RAM directory.
 * Do not allow slashes, dot components, control bytes or arbitrary paths. */
static int workspace_path(uint64_t address, char out[VFS_PATH_MAX + 1u]) {
    const char prefix[] = "/workspace/";
    for (size_t i = 0; i < sizeof(prefix) - 1u; ++i) out[i] = prefix[i];
    for (size_t i = 0; i <= VFS_NAME_MAX; ++i) {
        char ch;
        if (address > UINT64_MAX - i || !user_copy_from(&ch, address + i, 1)) return 0;
        if (ch == 0) {
            out[sizeof(prefix) - 1u + i] = 0;
            return i != 0;
        }
        if (i == VFS_NAME_MAX || !((ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_')) return 0;
        out[sizeof(prefix) - 1u + i] = ch;
    }
    return 0;
}

static uint64_t file_open(uint64_t token, uint64_t address, uint64_t flags) {
    if ((flags & ~(uint64_t)(VFS_OPEN_READ | VFS_OPEN_WRITE | VFS_OPEN_CREATE | VFS_OPEN_TRUNC)) ||
        !(flags & (VFS_OPEN_READ | VFS_OPEN_WRITE)) ||
        ((flags & (VFS_OPEN_CREATE | VFS_OPEN_TRUNC)) && !(flags & VFS_OPEN_WRITE)))
        return JOSH_ERR_INVALID;
    uint32_t rights = (uint32_t)flags & (HANDLE_READ | HANDLE_WRITE);
    if (!token_allows(token, HANDLE_WORKSPACE, rights, 0)) return JOSH_ERR_DENIED;
    char path[VFS_PATH_MAX + 1u];
    if (!workspace_path(address, path)) return JOSH_ERR_INVALID;
    uint32_t file;
    vfs_status_t result = vfs_open(path, (uint32_t)flags, &file);
    if (result == VFS_NOT_FOUND) return JOSH_ERR_NOT_FOUND;
    if (result == VFS_PERMISSION) return JOSH_ERR_DENIED;
    if (result != VFS_OK) return JOSH_ERR_IO;
    uint64_t handle = process_current_attach_file(file, rights);
    if (!handle) { (void)vfs_close(file); return JOSH_ERR_RESOURCE; }
    return handle;
}

static uint64_t file_io(uint64_t token, uint64_t address, uint64_t length, int write) {
    handle_entry_t entry;
    uint8_t buffer[JOSH_IO_MAX];
    if (!token_allows(token, HANDLE_FILE, write ? HANDLE_WRITE : HANDLE_READ, &entry))
        return JOSH_ERR_DENIED;
    if (length > sizeof(buffer)) return JOSH_ERR_INVALID;
    if (!length) return 0;
    size_t done = 0;
    if (write) {
        if (!user_copy_from(buffer, address, length)) return JOSH_ERR_INVALID;
        if (vfs_write(entry.object, buffer, length, &done) != VFS_OK) return JOSH_ERR_IO;
    } else {
        if (!user_copy_range(address, length, 1)) return JOSH_ERR_INVALID;
        if (vfs_read(entry.object, buffer, length, &done) != VFS_OK) return JOSH_ERR_IO;
        if (!user_copy_to(address, buffer, done)) return JOSH_ERR_INVALID;
    }
    return done;
}

static uint64_t input_wait(uint64_t token, uint64_t address, uint64_t ticks) {
    if (!token_allows(token, HANDLE_INPUT, HANDLE_READ, 0)) return JOSH_ERR_DENIED;
    if (ticks > JOSH_INPUT_MAX_TICKS || !user_copy_range(address, sizeof(input_event_t), 1))
        return JOSH_ERR_INVALID;
    uint64_t now = timer_ticks();
    if (UINT64_MAX - now < ticks) return JOSH_ERR_INVALID;
    int ready = scheduler_wait_input(now + ticks);
    if (ready < 0) return JOSH_ERR_IO;
    if (!ready) return 0;
    input_event_t event;
    if (!input_pop(&event) || !user_copy_to(address, &event, sizeof(event))) return JOSH_ERR_IO;
    return 1;
}

static uint32_t display_colour(uint32_t rgb) {
    return gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}
static int display_bounds(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint64_t sw = gfx_width(), sh = gfx_height();
    return sw && sh && sw <= 4096u && sh <= 4096u && w && h &&
        x < sw && y < sh && w <= sw - x && h <= sh - y;
}
static uint64_t display_rect(uint64_t token, uint64_t address) {
    if (!token_allows(token, HANDLE_DISPLAY, HANDLE_WRITE, 0)) return JOSH_ERR_DENIED;
    josh_display_rect_t rect;
    if (!user_copy_from(&rect, address, sizeof(rect)) ||
        !display_bounds(rect.x, rect.y, rect.width, rect.height)) return JOSH_ERR_INVALID;
    gfx_rect((int)rect.x, (int)rect.y, (int)rect.width, (int)rect.height,
             display_colour(rect.rgb));
    return 0;
}
static uint64_t display_tile(uint64_t token, uint64_t address) {
    if (!token_allows(token, HANDLE_DISPLAY, HANDLE_WRITE, 0)) return JOSH_ERR_DENIED;
    josh_display_tile_t tile;
    if (!user_copy_from(&tile, address, sizeof(tile)) || !tile.scale || tile.scale > 32u ||
        !display_bounds(tile.x, tile.y, tile.scale * 8u, tile.scale * 8u)) return JOSH_ERR_INVALID;
    for (uint32_t y = 0; y < 8u; ++y)
        for (uint32_t x = 0; x < 8u; ++x)
            gfx_rect((int)(tile.x + x * tile.scale), (int)(tile.y + y * tile.scale),
                     (int)tile.scale, (int)tile.scale, display_colour(tile.pixels[y*8u+x]));
    return 0;
}

void syscall_dispatch(syscall_frame_t *frame) {
    if (!frame || (frame->cs & 3u) != 3u || (frame->ss & 3u) != 3u) {
        serial_write("JOSHOS_ERROR_SYSCALL_NOT_RING3\n");
        __asm__ volatile ("cli" ::: "memory");
        for (;;) __asm__ volatile ("hlt");
    }

    static int ring3_proved;
    if (!ring3_proved) {
        serial_write("JOSHOS_RING3_SYSCALL_OK\n");
        ring3_proved = 1;
    }

    switch (frame->rax) {
        case JOSH_SYS_WRITE: {
            char buffer[MAX_SERIAL_WRITE];
            if (!io_allowed(HANDLE_CONSOLE, HANDLE_WRITE) ||
                frame->rsi == 0 || frame->rsi > sizeof(buffer) ||
                !user_copy_from(buffer, frame->rdi, frame->rsi)) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            serial_write_n(buffer, frame->rsi);
            frame->rax = frame->rsi;
            return;
        }

        case JOSH_SYS_EXIT:
            if (process_mark_exit_current(frame->rdi)) {
                serial_write("JOSHOS_PROCESS_EXIT_STATUS=");
                serial_write_hex64(frame->rdi);
                serial_write("\nJOSHOS_PROCESS_EXIT_OK\n");
                scheduler_exit_current();
            }
            if (trusted_boot_probe()) syscall_exit(frame->rdi);
            frame->rax = JOSH_SYS_ERROR;
            return;

        case JOSH_SYS_GETPID:
            frame->rax = scheduler_current_thread_id();
            return;

        case JOSH_SYS_INPUT_READ: {
            if (!io_allowed(HANDLE_INPUT, HANDLE_READ) ||
                frame->rsi > JOSH_INPUT_MAX_BATCH) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            if (frame->rsi == 0) {
                frame->rax = 0;
                return;
            }
            uint64_t bytes = frame->rsi * (uint64_t)sizeof(input_event_t);
            /* Validate before consuming input. The queue is currently single
             * consumer on the owning CPU; the user mapping is immutable while
             * this non-preemptible syscall runs. No user pointer reaches it. */
            if (!user_copy_range(frame->rdi, bytes, 1)) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            input_event_t batch[INPUT_QUEUE_MAX_EVENTS];
            uint64_t count = input_pop_batch(batch, frame->rsi);
            if (count && !user_copy_to(frame->rdi, batch, count * sizeof(batch[0]))) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            frame->rax = count;
            return;
        }

        case JOSH_SYS_INPUT_DROPPED:
            frame->rax = io_allowed(HANDLE_INPUT, HANDLE_QUERY) ?
                input_dropped_events() : JOSH_SYS_ERROR;
            return;

        case JOSH_SYS_PCI_COUNT:
            frame->rax = process_current_has_right(HANDLE_PCI_INVENTORY, HANDLE_QUERY)
                && !pci_inventory_truncated() ? pci_device_count() : JOSH_SYS_ERROR;
            return;
        case JOSH_SYS_PCI_READ: {
            pci_inventory_record_t record;
            if (!process_current_has_right(HANDLE_PCI_INVENTORY, HANDLE_QUERY) ||
                pci_inventory_truncated() || frame->rdi >= pci_device_count() ||
                !pci_inventory_read((uint32_t)frame->rdi, &record) ||
                !user_copy_to(frame->rsi, &record, sizeof(record))) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            frame->rax = sizeof(record);
            return;
        }

        case JOSH_SYS_ABI:
            frame->rax = (JOSH_SYSCALL_ABI_MAJOR << 16u) | JOSH_SYSCALL_ABI_MINOR;
            return;
        case JOSH_SYS_HANDLE_GET: {
            if (frame->rdi < HANDLE_CONSOLE || frame->rdi == HANDLE_PCI_INVENTORY || frame->rdi == HANDLE_FILE || frame->rdi > HANDLE_DISPLAY ||
                !frame->rsi || frame->rsi > 15u) { frame->rax = JOSH_ERR_INVALID; return; }
            uint64_t token = process_current_handle((handle_kind_t)frame->rdi, (uint32_t)frame->rsi);
            frame->rax = token ? token : (uint64_t)JOSH_ERR_DENIED;
            return;
        }
        case JOSH_SYS_HANDLE_DUP: {
            if (!frame->rsi || frame->rsi > 15u) { frame->rax = JOSH_ERR_INVALID; return; }
            uint64_t token = process_current_duplicate(frame->rdi, (uint32_t)frame->rsi);
            frame->rax = token ? token : (uint64_t)JOSH_ERR_DENIED;
            return;
        }
        case JOSH_SYS_HANDLE_CLOSE:
            frame->rax = process_current_close(frame->rdi) ? 0 : (uint64_t)JOSH_ERR_DENIED;
            return;
        case JOSH_SYS_INPUT_WAIT:
            frame->rax = input_wait(frame->rdi, frame->rsi, frame->rdx);
            return;
        case JOSH_SYS_FILE_OPEN:
            frame->rax = file_open(frame->rdi, frame->rsi, frame->rdx);
            return;
        case JOSH_SYS_FILE_READ:
            frame->rax = file_io(frame->rdi, frame->rsi, frame->rdx, 0);
            return;
        case JOSH_SYS_FILE_WRITE:
            frame->rax = file_io(frame->rdi, frame->rsi, frame->rdx, 1);
            return;
        case JOSH_SYS_SPAWN:
            frame->rax = token_allows(frame->rdi, HANDLE_PROGRAM, HANDLE_EXEC, 0) ?
                native_session_spawn(frame->rsi) : (uint64_t)JOSH_ERR_DENIED;
            return;
        case JOSH_SYS_WAIT: {
            if (!user_copy_range(frame->rsi, sizeof(uint64_t), 1)) {
                frame->rax = JOSH_ERR_INVALID; return;
            }
            uint64_t status;
            process_status_t result = process_wait_child(frame->rdi, &status);
            if (result != PROCESS_OK) {
                frame->rax = result == PROCESS_AUTHORITY_ERROR ?
                    JOSH_ERR_DENIED : JOSH_ERR_IO;
                return;
            }
            frame->rax = user_copy_to(frame->rsi, &status, sizeof(status)) ? 0 : JOSH_ERR_INVALID;
            return;
        }
        case JOSH_SYS_CONSOLE_WRITE: {
            char buffer[JOSH_IO_MAX];
            if (!token_allows(frame->rdi, HANDLE_CONSOLE, HANDLE_WRITE, 0)) {
                frame->rax = JOSH_ERR_DENIED; return;
            }
            if (frame->rdx > sizeof(buffer) ||
                !user_copy_from(buffer, frame->rsi, frame->rdx)) {
                frame->rax = JOSH_ERR_INVALID; return;
            }
            serial_write_n(buffer, frame->rdx);
            frame->rax = frame->rdx;
            return;
        }
        case JOSH_SYS_PARENT:
            frame->rax = process_current_parent();
            return;
        case JOSH_SYS_IPC_SEND: {
            uint8_t buffer[JOSH_IPC_MAX];
            if (!frame->rdx || frame->rdx > sizeof(buffer) ||
                !user_copy_from(buffer, frame->rsi, frame->rdx)) {
                frame->rax = JOSH_ERR_INVALID; return;
            }
            frame->rax = (uint64_t)process_current_ipc_send(frame->rdi, buffer, (uint32_t)frame->rdx);
            return;
        }
        case JOSH_SYS_IPC_RECV: {
            josh_ipc_packet_t packet;
            uint64_t now = timer_ticks();
            if (frame->rsi > JOSH_INPUT_MAX_TICKS || UINT64_MAX - now < frame->rsi ||
                !user_copy_range(frame->rdi, sizeof(packet), 1)) {
                frame->rax = JOSH_ERR_INVALID; return;
            }
            int64_t result = process_current_ipc_receive(&packet, now + frame->rsi);
            if (result > 0 && !user_copy_to(frame->rdi, &packet, sizeof(packet))) result = JOSH_ERR_IO;
            frame->rax = (uint64_t)result;
            return;
        }
        case JOSH_SYS_DISPLAY_INFO:
            if (!token_allows(frame->rdi, HANDLE_DISPLAY, HANDLE_QUERY, 0) ||
                gfx_width() > 4096u || gfx_height() > 4096u) { frame->rax = JOSH_ERR_DENIED; return; }
            frame->rax = (gfx_width() << 32u) | gfx_height();
            return;
        case JOSH_SYS_DISPLAY_RECT:
            frame->rax = display_rect(frame->rdi, frame->rsi);
            return;
        case JOSH_SYS_DISPLAY_TILE:
            frame->rax = display_tile(frame->rdi, frame->rsi);
            return;
        default:
            frame->rax = JOSH_SYS_ERROR;
            return;
    }
}
