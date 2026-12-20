#include "process.h"
#include "cpu.h"
#include "gdt.h"
#include "interrupts.h"
#include "timer.h"
#include "paging.h"
#include "pmm.h"
#include "scheduler.h"
#include "serial.h"
#include "userspace.h"
#include "user_elf.h"
#include "vfs.h"
#include <stddef.h>
#include <stdint.h>

#define CR3_ADDRESS_MASK UINT64_C(0x000ffffffffff000)
#define USER_CODE_BASE UINT64_C(0x0000400000400000)
#define USER_STACK_BASE UINT64_C(0x00007fffffffd000)
#define USER_STACK_TOP (USER_STACK_BASE + PMM_PAGE_SIZE)
#define PROCESS_IMAGE_MAX_PAGES 128u

struct process {
    uint64_t pid;
    uint64_t parent_id;
    process_state_t state;
    uint64_t exit_status;
    paging_address_space_t address_space;
    uint64_t kernel_stack_base;
    uint64_t kernel_stack_top;
    uint64_t thread_id;
    thread_entry_t entry;
    void *argument;
    uint8_t user_mode;
    uint64_t user_entry;
    uint64_t user_stack_top;
    handle_table_t handles;
    josh_ipc_packet_t mailbox[4];
    uint32_t mailbox_head, mailbox_count;
    uint32_t owned_count;
    uint64_t owned_frames[PROCESS_IMAGE_MAX_PAGES + 1u];
};

static process_t processes[PROCESS_MAX];
/* Explicitly scoped integer-only BSP preemption until FPU/context and shared
 * subsystem ownership have been audited. All other users remain cooperative. */
static int user_preemption_lane;
static uint64_t user_preemption_ticks;

static void clear_process(process_t *process) {
    process->pid = 0;
    process->parent_id = 0;
    process->state = PROCESS_UNUSED;
    process->exit_status = 0;
    process->address_space.root_phys = 0;
    process->kernel_stack_base = 0;
    process->kernel_stack_top = 0;
    process->thread_id = 0;
    process->entry = 0;
    process->argument = 0;
    process->user_mode = 0;
    process->user_entry = 0;
    process->user_stack_top = 0;
    handle_reset(&process->handles);
    process->mailbox_head = 0;
    process->mailbox_count = 0;
    process->owned_count = 0;
}

static process_t *find_by_thread_id(uint64_t thread_id) {
    if (thread_id == 0) return 0;
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        if (processes[i].state != PROCESS_UNUSED &&
            processes[i].thread_id == thread_id) {
            return &processes[i];
        }
    }
    return 0;
}

int process_current_has_right(handle_kind_t kind, uint32_t rights) {
    process_t *process = find_by_thread_id(scheduler_current_thread_id());
    return process && process->user_mode && process->state == PROCESS_RUNNING &&
        handle_has_right(&process->handles, kind, rights);
}

static process_t *current_user(void) {
    process_t *p = find_by_thread_id(scheduler_current_thread_id());
    return p && p->user_mode && p->state == PROCESS_RUNNING ? p : 0;
}
int process_grant_display(process_t *p) {
    return p && p->state == PROCESS_READY && p->parent_id == 0 &&
        handle_grant(&p->handles, HANDLE_DISPLAY, HANDLE_WRITE | HANDLE_QUERY) != 0;
}
uint64_t process_current_parent(void) {
    process_t *p = current_user();
    return p ? p->parent_id : 0;
}
static int mailbox_ready(void *context) {
    process_t *p = context;
    return p && p->mailbox_count != 0;
}
int64_t process_current_ipc_send(uint64_t target, const void *bytes, uint32_t length) {
    if (!bytes || !length || length > JOSH_IPC_MAX) return JOSH_ERR_INVALID;
    uint64_t flags = interrupts_save_disable();
    process_t *sender = current_user();
    process_t *receiver = find_by_thread_id(target);
    int64_t result = JOSH_ERR_DENIED;
    if (!sender || !receiver || sender == receiver ||
        (receiver->state != PROCESS_READY && receiver->state != PROCESS_RUNNING) ||
        (receiver->parent_id != sender->pid && sender->parent_id != receiver->pid)) goto done;
    if (receiver->mailbox_count == 4u) { result = JOSH_ERR_RESOURCE; goto done; }
    uint32_t slot = (receiver->mailbox_head + receiver->mailbox_count) % 4u;
    josh_ipc_packet_t *packet = &receiver->mailbox[slot];
    packet->sender = sender->pid;
    packet->length = length;
    packet->reserved = 0;
    const uint8_t *src = bytes;
    for (uint32_t i = 0; i < JOSH_IPC_MAX; ++i) packet->bytes[i] = i < length ? src[i] : 0;
    receiver->mailbox_count++;
    scheduler_notify_events();
    result = length;
done:
    interrupts_restore(flags);
    return result;
}
int64_t process_current_ipc_receive(josh_ipc_packet_t *packet, uint64_t deadline) {
    process_t *p = current_user();
    if (!p || !packet) return JOSH_ERR_DENIED;
    uint64_t flags = interrupts_save_disable();
    int ready = scheduler_wait_event(mailbox_ready, p, deadline);
    int64_t result = ready < 0 ? JOSH_ERR_IO : 0;
    if (ready > 0 && p->mailbox_count) {
        *packet = p->mailbox[p->mailbox_head];
        p->mailbox_head = (p->mailbox_head + 1u) % 4u;
        --p->mailbox_count;
        result = packet->length;
    }
    interrupts_restore(flags);
    return result;
}
static int grant_session(process_t *p, uint32_t workspace, int launch) {
    if (!p || p->state != PROCESS_BUILDING || (workspace & ~(HANDLE_READ | HANDLE_WRITE))) return 0;
    if (workspace && !handle_grant(&p->handles, HANDLE_WORKSPACE, workspace)) return 0;
    if (launch && !handle_grant(&p->handles, HANDLE_PROGRAM, HANDLE_EXEC)) return 0;
    return 1;
}
uint64_t process_current_handle(handle_kind_t kind, uint32_t rights) {
    process_t *p = current_user();
    return p ? handle_find(&p->handles, kind, rights) : 0;
}
uint64_t process_current_duplicate(uint64_t token, uint32_t rights) {
    process_t *p = current_user();
    return p ? handle_attenuate(&p->handles, token, rights) : 0;
}
int process_current_lookup(uint64_t token, handle_entry_t *entry) {
    process_t *p = current_user();
    return p && handle_lookup(&p->handles, token, entry);
}
uint64_t process_current_attach_file(uint32_t file, uint32_t rights) {
    process_t *p = current_user();
    return p ? handle_grant_object(&p->handles, HANDLE_FILE, rights, file) : 0;
}
static int close_handle(process_t *p, uint64_t token) {
    handle_entry_t entry;
    if (!handle_lookup(&p->handles, token, &entry)) return 0;
    if (!handle_close(&p->handles, token)) return 0;
    if (entry.kind != HANDLE_FILE) return 1;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        handle_entry_t *other = &p->handles.entries[i];
        if (other->token && other->kind == HANDLE_FILE && other->object == entry.object) return 1;
    }
    return vfs_close(entry.object) == VFS_OK;
}
int process_current_close(uint64_t token) {
    process_t *p = current_user();
    return p && close_handle(p, token);
}
static void close_process_handles(process_t *p) {
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i)
        if (p->handles.entries[i].token) (void)close_handle(p, p->handles.entries[i].token);
}
process_status_t process_wait_child(uint64_t pid, uint64_t *status) {
    process_t *parent = current_user();
    if (!parent || !pid) return PROCESS_BAD_ARGUMENT;
    process_t *child = find_by_thread_id(pid);
    if (!child || child->parent_id != parent->pid) return PROCESS_AUTHORITY_ERROR;
    process_status_t result = process_wait(child, status);
    return result == PROCESS_OK ? process_destroy(child) : result;
}

static void process_thread_entry(void *argument) {
    process_t *process = (process_t *)argument;
    if (!process || process->state != PROCESS_READY) {
        return;
    }

    process->state = PROCESS_RUNNING;
    if (process->user_mode) {
        if (!process->user_entry || !process->user_stack_top) {
            process->state = PROCESS_FAULTED;
            process->exit_status = 0;
            return;
        }
        if (user_preemption_lane && (scheduler_current_thread_id() >> 32) == 0)
            user_enter_interruptible(process->address_space.root_phys,
                                     process->user_entry, process->user_stack_top);
        user_enter(process->address_space.root_phys,
                   process->user_entry,
                   process->user_stack_top);
    }

    process->entry(process->argument);
    process->state = PROCESS_EXITED;
    process->exit_status = 0;
}

static process_status_t start_process_task(process_t *process) {
    uint64_t thread_id = 0;
    if (!scheduler_create_task_thread(
            process_thread_entry, process,
            process->address_space.root_phys, &thread_id)) {
        return PROCESS_SCHEDULER_ERROR;
    }

    thread_info_t thread_info;
    if (!scheduler_thread_info(thread_id, &thread_info)) {
        /* Creation succeeded on this same CPU. A missing thread means
         * corrupt scheduler state; never free a possibly runnable root. */
        serial_write("JOSHOS_ERROR_CREATED_THREAD_LOST\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    process->pid = thread_id;
    process->thread_id = thread_id;
    process->kernel_stack_base = thread_info.kernel_stack_base;
    process->kernel_stack_top = thread_info.kernel_stack_top;
    return PROCESS_OK;
}

void process_init(void) {
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        clear_process(&processes[i]);
    }
}

process_status_t process_create(
    thread_entry_t entry,
    void *argument,
    process_t **process_out
) {
    if (!entry || !process_out) return PROCESS_BAD_ARGUMENT;
    *process_out = 0;

    process_t *process = 0;
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        if (processes[i].state == PROCESS_UNUSED) {
            process = &processes[i];
            break;
        }
    }
    if (!process) return PROCESS_TABLE_FULL;

    clear_process(process);
    if (paging_create_user_address_space(&process->address_space) != PAGING_OK) {
        clear_process(process);
        return PROCESS_PAGING_ERROR;
    }

    process->entry = entry;
    process->argument = argument;
    process->state = PROCESS_READY;

    process_status_t status = start_process_task(process);
    if (status != PROCESS_OK) {
        (void)paging_destroy_user_address_space(&process->address_space);
        clear_process(process);
        return status;
    }

    *process_out = process;
    return PROCESS_OK;
}

process_status_t process_create_user(
    uint64_t entry,
    uint64_t user_stack_top,
    process_t **process_out
) {
    if (!entry || !user_stack_top || !process_out) return PROCESS_BAD_ARGUMENT;
    *process_out = 0;

    process_t *process = 0;
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        if (processes[i].state == PROCESS_UNUSED) {
            process = &processes[i];
            break;
        }
    }
    if (!process) return PROCESS_TABLE_FULL;

    clear_process(process);
    if (paging_create_user_address_space(&process->address_space) != PAGING_OK) {
        clear_process(process);
        return PROCESS_PAGING_ERROR;
    }

    process->user_mode = 1;
    process->user_entry = entry;
    process->user_stack_top = user_stack_top;
    process->state = PROCESS_READY;

    process_status_t status = start_process_task(process);
    if (status != PROCESS_OK) {
        (void)paging_destroy_user_address_space(&process->address_space);
        clear_process(process);
        return status;
    }

    *process_out = process;
    return PROCESS_OK;
}

/* The existing paging layer owns page tables, not leaf frames. Destroy
 * the inactive space before freeing loader-owned frames. Failed cleanup
 * quarantines the process slot rather than reusing live memory. */
static process_status_t release_process_image(process_t *process) {
    if (process->address_space.root_phys &&
        paging_destroy_user_address_space(&process->address_space) != PAGING_OK)
        return PROCESS_PAGING_ERROR;
    while (process->owned_count) {
        uint64_t frame = process->owned_frames[process->owned_count - 1u];
        if (pmm_free_frame(frame) != PMM_OK) return PROCESS_PAGING_ERROR;
        --process->owned_count;
    }
    return PROCESS_OK;
}

static process_status_t spawn_elf_bounded(const void *image, size_t size,
    uint32_t console_rights, uint32_t input_rights, uint32_t inventory_rights,
    uint32_t workspace, int launch, uint64_t parent_id, uint32_t frame_budget,
    process_t **process_out) {
    if (!process_out) return PROCESS_BAD_ARGUMENT;
    *process_out = 0;
    uint64_t owner = scheduler_current_thread_id();
    if (!owner || (owner >> 32) || !image || !size) return PROCESS_BAD_ARGUMENT;
    if ((console_rights & ~HANDLE_WRITE) ||
        (input_rights & ~(HANDLE_READ | HANDLE_QUERY)) ||
        (inventory_rights & ~HANDLE_QUERY) ||
        (workspace & ~(HANDLE_READ | HANDLE_WRITE))) return PROCESS_AUTHORITY_ERROR;

    user_elf_plan_t plan;
    if (user_elf_validate(image, size, &plan) != USER_ELF_OK)
        return PROCESS_BAD_IMAGE;
    uint64_t total_pages = 0;
    /* Validate the entire load plan and reserve a guard below the stack
     * before allocating or publishing anything. */
    for (uint16_t i = 0; i < plan.segment_count; ++i) {
        user_elf_segment_t segment;
        if (user_elf_segment(image, size, i, &segment) != USER_ELF_OK)
            return PROCESS_BAD_IMAGE;
        uint64_t first = segment.virtual_address & ~(PMM_PAGE_SIZE - 1u);
        uint64_t end = (segment.virtual_address + segment.memory_size +
                        PMM_PAGE_SIZE - 1u) & ~(PMM_PAGE_SIZE - 1u);
        if (end > USER_STACK_BASE - PMM_PAGE_SIZE) return PROCESS_BAD_IMAGE;
        uint64_t pages = (end - first) / PMM_PAGE_SIZE;
        if (pages > PROCESS_IMAGE_MAX_PAGES - total_pages)
            return PROCESS_IMAGE_LIMIT;
        total_pages += pages;
    }

    process_t *process = 0;
    for (uint32_t i = 0; i < PROCESS_MAX; ++i)
        if (processes[i].state == PROCESS_UNUSED) { process = &processes[i]; break; }
    if (!process) return PROCESS_TABLE_FULL;
    clear_process(process);
    process->state = PROCESS_BUILDING;
    process_status_t status = PROCESS_PAGING_ERROR;
    if (paging_create_user_address_space(&process->address_space) != PAGING_OK)
        goto fail;
    for (uint16_t i = 0; i < plan.segment_count; ++i) {
        user_elf_segment_t segment;
        if (user_elf_segment(image, size, i, &segment) != USER_ELF_OK) {
            status = PROCESS_BAD_IMAGE;
            goto fail;
        }
        uint64_t first = segment.virtual_address & ~(PMM_PAGE_SIZE - 1u);
        uint64_t end = (segment.virtual_address + segment.memory_size +
                        PMM_PAGE_SIZE - 1u) & ~(PMM_PAGE_SIZE - 1u);
        for (uint64_t va = first; va < end; va += PMM_PAGE_SIZE) {
            if (process->owned_count >= frame_budget) {
                status = PROCESS_NO_MEMORY;
                goto fail;
            }
            uint64_t frame = pmm_alloc_frame();
            if (frame == UINT64_MAX) { status = PROCESS_NO_MEMORY; goto fail; }
            process->owned_frames[process->owned_count++] = frame;
            void *page = paging_direct_pointer(frame);
            uint32_t perms = 0;
            if (!page || user_elf_prepare_page(image, size, va, page,
                    PMM_PAGE_SIZE, &perms) != USER_ELF_OK) {
                status = PROCESS_BAD_IMAGE;
                goto fail;
            }
            if (paging_map_user_page(&process->address_space, va, frame,
                    !!(perms & USER_ELF_PF_W), !!(perms & USER_ELF_PF_X)) != PAGING_OK) {
                status = PROCESS_PAGING_ERROR;
                goto fail;
            }
        }
    }
    if (process->owned_count >= frame_budget) {
        status = PROCESS_NO_MEMORY;
        goto fail;
    }
    uint64_t stack_frame = pmm_alloc_frame();
    if (stack_frame == UINT64_MAX) { status = PROCESS_NO_MEMORY; goto fail; }
    process->owned_frames[process->owned_count++] = stack_frame;
    uint64_t *stack_page = paging_direct_pointer(stack_frame);
    if (!stack_page) { status = PROCESS_PAGING_ERROR; goto fail; }
    for (uint32_t i = 0; i < PMM_PAGE_SIZE / 8u; ++i) stack_page[i] = 0;
    if (paging_map_user_page(&process->address_space, USER_STACK_BASE,
                             stack_frame, 1, 0) != PAGING_OK) {
        status = PROCESS_PAGING_ERROR;
        goto fail;
    }
    if ((console_rights && !handle_grant(&process->handles, HANDLE_CONSOLE, console_rights)) ||
        (input_rights && !handle_grant(&process->handles, HANDLE_INPUT, input_rights)) ||
        (inventory_rights && !handle_grant(&process->handles, HANDLE_PCI_INVENTORY, inventory_rights))) {
        status = PROCESS_AUTHORITY_ERROR;
        goto fail;
    }
    if (!grant_session(process, workspace, launch)) { status = PROCESS_AUTHORITY_ERROR; goto fail; }
    process->parent_id = parent_id;
    process->user_mode = 1;
    process->user_entry = plan.entry;
    process->user_stack_top = USER_STACK_TOP;
    /* Only this cooperative BSP owns construction. IRQs never schedule CPL0.
     * No ready task exists until every segment and authority check passed. */
    process->state = PROCESS_READY;
    status = start_process_task(process);
    if (status != PROCESS_OK) {
        process->state = PROCESS_BUILDING;
        goto fail;
    }
    *process_out = process;
    return PROCESS_OK;
fail:
    if (release_process_image(process) != PROCESS_OK) return PROCESS_PAGING_ERROR;
    clear_process(process);
    return status;
}

process_status_t process_spawn_elf(const void *image, size_t size,
    uint32_t console_rights, uint32_t input_rights, process_t **process_out) {
    return spawn_elf_bounded(image, size, console_rights, input_rights, 0, 0, 0, 0,
                             PROCESS_IMAGE_MAX_PAGES + 1u, process_out);
}

process_status_t process_spawn_elf_with_inventory(const void *image, size_t size,
    uint32_t console_rights, uint32_t input_rights, uint32_t inventory_rights,
    process_t **process_out) {
    return spawn_elf_bounded(image, size, console_rights, input_rights, inventory_rights,
        0, 0, 0, PROCESS_IMAGE_MAX_PAGES + 1u, process_out);
}

process_status_t process_spawn_session_elf(const void *image, size_t size,
    uint32_t console, uint32_t input, uint32_t workspace, int launch, process_t **out) {
    process_t *parent = current_user();
    if (parent && (!handle_has_right(&parent->handles, HANDLE_PROGRAM, HANDLE_EXEC) ||
        (console && !handle_has_right(&parent->handles, HANDLE_CONSOLE, console)) ||
        (input && !handle_has_right(&parent->handles, HANDLE_INPUT, input)) ||
        (workspace && !handle_has_right(&parent->handles, HANDLE_WORKSPACE, workspace))))
        return PROCESS_AUTHORITY_ERROR;
    return spawn_elf_bounded(image, size, console, input, 0, workspace, launch,
        parent ? parent->pid : 0, PROCESS_IMAGE_MAX_PAGES + 1u, out);
}

paging_address_space_t *process_address_space(process_t *process) {
    if (!process || process->state == PROCESS_UNUSED) return 0;
    return &process->address_space;
}

process_status_t process_destroy(process_t *process) {
    if (!process || process->state == PROCESS_UNUSED) {
        return PROCESS_BAD_ARGUMENT;
    }
    if (process->state != PROCESS_EXITED &&
        process->state != PROCESS_FAULTED) {
        return PROCESS_NOT_EXITED;
    }

    thread_info_t thread_info;
    if (scheduler_thread_info(process->thread_id, &thread_info) &&
        thread_info.state != THREAD_DEAD) {
        return PROCESS_NOT_EXITED;
    }

    close_process_handles(process);
    if (release_process_image(process) != PROCESS_OK) return PROCESS_PAGING_ERROR;
    clear_process(process);
    return PROCESS_OK;
}

process_status_t process_wait(process_t *process, uint64_t *status_out) {
    if (!process || process->state == PROCESS_UNUSED) {
        return PROCESS_BAD_ARGUMENT;
    }
    if (process->thread_id == scheduler_current_thread_id()) {
        return PROCESS_BAD_ARGUMENT;
    }

    if ((process->state == PROCESS_READY || process->state == PROCESS_RUNNING) &&
        !scheduler_wait_thread(process->thread_id)) return PROCESS_SCHEDULER_ERROR;
    if (process->state != PROCESS_EXITED && process->state != PROCESS_FAULTED)
        return PROCESS_NOT_EXITED;

    if (status_out) *status_out = process->exit_status;
    return PROCESS_OK;
}

/* Only session-created userspace descendants can be cancelled. They execute
 * on this BSP, and all blocking syscalls release CPU ownership with no
 * external locks held. No cross-CPU kill or arbitrary kernel cancellation. */
static int reap_descendants(process_t *parent) {
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        process_t *child = &processes[i];
        if (child->state == PROCESS_UNUSED || child->parent_id != parent->pid) continue;
        if (!reap_descendants(child)) return 0;
        if (child->state == PROCESS_READY || child->state == PROCESS_RUNNING) {
            if (!scheduler_cancel_thread(child->thread_id)) return 0;
            child->state = PROCESS_FAULTED;
            child->exit_status = UINT64_MAX;
        }
        if (process_destroy(child) != PROCESS_OK) return 0;
    }
    return 1;
}
static void terminate_descendants(process_t *p) {
    if (reap_descendants(p)) return;
    serial_write("JOSHOS_ERROR_DESCENDANT_REAP\n");
    for (;;) __asm__ volatile ("cli; hlt");
}
int process_mark_exit_current(uint64_t status) {
    process_t *process = find_by_thread_id(scheduler_current_thread_id());
    if (!process || process->state != PROCESS_RUNNING) return 0;
    terminate_descendants(process);
    close_process_handles(process);
    process->state = PROCESS_EXITED;
    process->exit_status = status;
    return 1;
}

int process_mark_fault_current(uint64_t vector, uint64_t error_code) {
    process_t *process = find_by_thread_id(scheduler_current_thread_id());
    if (!process || process->state != PROCESS_RUNNING) return 0;
    terminate_descendants(process);
    close_process_handles(process);
    process->state = PROCESS_FAULTED;
    process->exit_status =
        (vector << 32) | (error_code & UINT64_C(0xffffffff));
    return 1;
}

process_status_t process_get_info(
    const process_t *process,
    process_info_t *info_out
) {
    if (!process || !info_out || process->state == PROCESS_UNUSED) {
        return PROCESS_BAD_ARGUMENT;
    }

    info_out->pid = process->pid;
    info_out->thread_id = process->thread_id;
    info_out->state = process->state;
    info_out->exit_status = process->exit_status;
    info_out->address_space_root = process->address_space.root_phys;
    info_out->kernel_stack_base = process->kernel_stack_base;
    info_out->kernel_stack_top = process->kernel_stack_top;
    return PROCESS_OK;
}

uint32_t process_live_count(void) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < PROCESS_MAX; ++i) {
        if (processes[i].state == PROCESS_READY ||
            processes[i].state == PROCESS_RUNNING) {
            ++count;
        }
    }
    return count;
}

typedef struct {
    uint64_t roots[2];
    uint64_t stack_tops[2];
    uint32_t runs;
} process_test_observation_t;

static void process_test_worker(void *argument) {
    process_test_observation_t *observation = argument;
    for (uint32_t i = 0; i < 2u; ++i) {
        observation->roots[i] = cpu_read_cr3() & CR3_ADDRESS_MASK;
        observation->stack_tops[i] = gdt_get_kernel_stack();
        ++observation->runs;
        if (i == 0) scheduler_yield();
    }
}

int process_self_test(void) {
    if (process_live_count() != 0) return 0;

    process_test_observation_t a_observation = {0};
    process_test_observation_t b_observation = {0};
    process_t *a = 0;
    process_t *b = 0;

    if (process_create(process_test_worker, &a_observation, &a) != PROCESS_OK) {
        return 0;
    }
    if (process_create(process_test_worker, &b_observation, &b) != PROCESS_OK) {
        return 0;
    }

    process_info_t a_info;
    process_info_t b_info;
    if (process_get_info(a, &a_info) != PROCESS_OK ||
        process_get_info(b, &b_info) != PROCESS_OK) return 0;
    if (a_info.state != PROCESS_READY || b_info.state != PROCESS_READY) return 0;
    if (a_info.address_space_root == b_info.address_space_root) return 0;
    if (a_info.kernel_stack_base == 0 ||
        b_info.kernel_stack_base == 0 ||
        a_info.kernel_stack_top <= a_info.kernel_stack_base ||
        b_info.kernel_stack_top <= b_info.kernel_stack_base ||
        a_info.kernel_stack_base == b_info.kernel_stack_base ||
        a_info.kernel_stack_top == b_info.kernel_stack_top) return 0;

    for (uint32_t guard = 0; guard < 32u && process_live_count() != 0; ++guard) {
        scheduler_yield();
    }
    if (process_live_count() != 0) return 0;

    if (process_get_info(a, &a_info) != PROCESS_OK ||
        process_get_info(b, &b_info) != PROCESS_OK) return 0;
    if (a_info.state != PROCESS_EXITED || b_info.state != PROCESS_EXITED) return 0;
    if (a_info.exit_status != 0 || b_info.exit_status != 0) return 0;

    if (a_observation.runs != 2u || b_observation.runs != 2u) return 0;
    if (a_observation.roots[0] != a_info.address_space_root ||
        a_observation.roots[1] != a_info.address_space_root ||
        b_observation.roots[0] != b_info.address_space_root ||
        b_observation.roots[1] != b_info.address_space_root) return 0;
    if (a_observation.stack_tops[0] != a_info.kernel_stack_top ||
        a_observation.stack_tops[1] != a_info.kernel_stack_top ||
        b_observation.stack_tops[0] != b_info.kernel_stack_top ||
        b_observation.stack_tops[1] != b_info.kernel_stack_top) return 0;
    if ((cpu_read_cr3() & CR3_ADDRESS_MASK) != paging_current_root()) return 0;

    serial_write("JOSHOS_PROCESS_CR3_SWITCH_OK\n");
    serial_write("JOSHOS_PROCESS_RSP0_SWITCH_OK\n");
    serial_write("JOSHOS_PROCESS_LIFECYCLE_OK\n");

    if (process_destroy(a) != PROCESS_OK || process_destroy(b) != PROCESS_OK) {
        return 0;
    }
    if (process_live_count() != 0) return 0;

    serial_write("JOSHOS_PROCESS_OBJECT_OK\n");
    return 1;
}

static const uint8_t process_exit_program[] = {
    0x48, 0xc7, 0xc0, 0x02, 0x00, 0x00, 0x00, /* mov $JOSH_SYS_EXIT, %rax */
    0x48, 0xc7, 0xc7, 0x2a, 0x00, 0x00, 0x00, /* mov $0x2a, %rdi */
    0xcd, 0x80,                               /* int $0x80 */
    0x0f, 0x0b                                /* ud2 fallback */
};

static const uint8_t process_fault_program[] = {
    0x0f, 0x0b                                /* ud2 */
};

static int create_user_test_process(
    const uint8_t *code,
    size_t code_length,
    process_t **process_out,
    uint64_t *code_frame_out,
    uint64_t *stack_frame_out
) {
    if (!code || !process_out || !code_frame_out || !stack_frame_out) return 0;
    if (code_length > PMM_PAGE_SIZE) return 0;

    uint64_t code_frame = pmm_alloc_frame();
    uint64_t stack_frame = pmm_alloc_frame();
    if (code_frame == UINT64_MAX || stack_frame == UINT64_MAX) {
        if (code_frame != UINT64_MAX) (void)pmm_free_frame(code_frame);
        if (stack_frame != UINT64_MAX) (void)pmm_free_frame(stack_frame);
        return 0;
    }

    uint8_t *code_page = paging_direct_pointer(code_frame);
    uint8_t *stack_page = paging_direct_pointer(stack_frame);
    if (!code_page || !stack_page) {
        (void)pmm_free_frame(code_frame);
        (void)pmm_free_frame(stack_frame);
        return 0;
    }
    for (size_t i = 0; i < PMM_PAGE_SIZE; ++i) {
        code_page[i] = 0;
        stack_page[i] = 0;
    }
    for (size_t i = 0; i < code_length; ++i) {
        code_page[i] = code[i];
    }

    process_t *process = 0;
    if (process_create_user(USER_CODE_BASE, USER_STACK_TOP, &process) != PROCESS_OK) {
        (void)pmm_free_frame(code_frame);
        (void)pmm_free_frame(stack_frame);
        return 0;
    }

    paging_address_space_t *space = process_address_space(process);
    if (!space ||
        paging_map_user_page(space, USER_CODE_BASE, code_frame, 0, 1) != PAGING_OK ||
        paging_map_user_page(space, USER_STACK_BASE, stack_frame, 1, 0) != PAGING_OK) {
        return 0;
    }

    *process_out = process;
    *code_frame_out = code_frame;
    *stack_frame_out = stack_frame;
    return 1;
}

static void release_user_test_process(
    process_t *process,
    uint64_t code_frame,
    uint64_t stack_frame
) {
    if (process) (void)process_destroy(process);
    if (code_frame != UINT64_MAX) (void)pmm_free_frame(code_frame);
    if (stack_frame != UINT64_MAX) (void)pmm_free_frame(stack_frame);
}

/* Both userspace tasks own distinct pages at identical VAs. They write
 * different stack values in CPL3; the first faults and the other exits.
 * Both are ready before either executes. This is not preemption. */
static const uint8_t isolated_fault_program[] = {
    0x48,0xc7,0x44,0x24,0xf8,0x2b,0,0,0, /* movq $0x2b,-8(%rsp) */
    0x0f,0x0b                              /* ud2 */
};
static const uint8_t isolated_exit_program[] = {
    0x48,0xc7,0x44,0x24,0xf8,0x37,0,0,0, /* movq $0x37,-8(%rsp) */
    0x48,0x8b,0x7c,0x24,0xf8,             /* mov -8(%rsp),%rdi */
    0x48,0xc7,0xc0,0x02,0,0,0,            /* mov $JOSH_SYS_EXIT,%rax */
    0xcd,0x80,0x0f,0x0b
};
static int isolated_pair_self_test(void) {
    process_t *a = 0, *b = 0;
    uint64_t ac = UINT64_MAX, as = UINT64_MAX;
    uint64_t bc = UINT64_MAX, bs = UINT64_MAX;
    process_info_t ai, bi;
    uint64_t ae = 0, be = 0;
    if (!create_user_test_process(isolated_fault_program,
            sizeof(isolated_fault_program), &a, &ac, &as) ||
        !create_user_test_process(isolated_exit_program,
            sizeof(isolated_exit_program), &b, &bc, &bs)) return 0;
    if (process_live_count() != 2 || process_get_info(a, &ai) != PROCESS_OK ||
        process_get_info(b, &bi) != PROCESS_OK ||
        ai.state != PROCESS_READY || bi.state != PROCESS_READY ||
        ai.pid == bi.pid || ai.address_space_root == bi.address_space_root ||
        ai.kernel_stack_top == bi.kernel_stack_top || as == bs || ac == bc)
        return 0;
    if (process_wait(a, &ae) != PROCESS_OK ||
        process_wait(b, &be) != PROCESS_OK ||
        process_get_info(a, &ai) != PROCESS_OK ||
        process_get_info(b, &bi) != PROCESS_OK ||
        ai.state != PROCESS_FAULTED || (ae >> 32) != 6u ||
        bi.state != PROCESS_EXITED || be != 0x37u) return 0;
    uint64_t *ap = paging_direct_pointer(as);
    uint64_t *bp = paging_direct_pointer(bs);
    if (!ap || !bp || ap[PMM_PAGE_SIZE/8u-1u] != 0x2bu ||
        bp[PMM_PAGE_SIZE/8u-1u] != 0x37u) return 0;
    if (process_destroy(a) != PROCESS_OK || process_destroy(b) != PROCESS_OK)
        return 0;
    if (pmm_free_frame(ac) != PMM_OK || pmm_free_frame(as) != PMM_OK ||
        pmm_free_frame(bc) != PMM_OK || pmm_free_frame(bs) != PMM_OK) return 0;
    if (process_live_count() != 0) return 0;
    serial_write("JOSHOS_TWO_USER_TASKS_ISOLATED_OK\n");
    return 1;
}

int process_lifecycle_self_test(void) {
    if (process_live_count() != 0) return 0;

    process_t *process = 0;
    uint64_t code_frame = UINT64_MAX;
    uint64_t stack_frame = UINT64_MAX;
    if (!create_user_test_process(
            process_exit_program, sizeof(process_exit_program),
            &process, &code_frame, &stack_frame)) {
        return 0;
    }

    uint64_t exit_status = 0;
    if (process_wait(process, &exit_status) != PROCESS_OK ||
        exit_status != 0x2au) {
        return 0;
    }
    process_info_t info;
    if (process_get_info(process, &info) != PROCESS_OK ||
        info.state != PROCESS_EXITED ||
        info.exit_status != 0x2au) {
        return 0;
    }
    if (process_destroy(process) != PROCESS_OK) return 0;
    (void)pmm_free_frame(code_frame);
    (void)pmm_free_frame(stack_frame);
    if (process_live_count() != 0) return 0;

    serial_write("JOSHOS_PROCESS_EXIT_TO_SCHEDULER_OK\n");
    serial_write("JOSHOS_PROCESS_WAIT_REAP_OK\n");

    code_frame = UINT64_MAX;
    stack_frame = UINT64_MAX;
    process = 0;
    if (!create_user_test_process(
            process_fault_program, sizeof(process_fault_program),
            &process, &code_frame, &stack_frame)) {
        return 0;
    }

    uint64_t fault_status = 0;
    if (process_wait(process, &fault_status) != PROCESS_OK ||
        process_get_info(process, &info) != PROCESS_OK ||
        info.state != PROCESS_FAULTED ||
        (fault_status >> 32) != 6u) {
        return 0;
    }
    release_user_test_process(process, code_frame, stack_frame);

    serial_write("JOSHOS_PROCESS_CPL3_FAULT_OK\n");
    if (!isolated_pair_self_test()) return 0;
    serial_write("JOSHOS_PROCESS_LIFECYCLE_SELFTEST_OK\n");
    return process_live_count() == 0;
}

/* The interrupt stub owns all user GPRs on the guarded task stack. With
 * IF clear, context_switch may suspend that frame; resuming unwinds through
 * the original stub and iretq restores the exact interrupted user state.
 * The timer lane is BSP-only and enabled only around the audited probe. */
void process_timer_preempt(void) {
    if (!user_preemption_lane || (scheduler_current_thread_id() >> 32) != 0)
        return;
    process_t *task = find_by_thread_id(scheduler_current_thread_id());
    if (!task || !task->user_mode || task->state != PROCESS_RUNNING) return;
    ++user_preemption_ticks;
    scheduler_yield();
}

/* No yield, syscall or voluntary wait while the kernel-controlled private
 * stack flag is zero. The only way back to bootstrap is a real timer IRQ. */
static const uint8_t preempt_hog_program[] = {
    0x48,0xc7,0x44,0x24,0xf8,0x51,0,0,0, /* movq $0x51,-8(%rsp) */
    0x48,0x83,0x7c,0x24,0xf0,0,          /* cmpq $0,-16(%rsp) */
    0x74,0xf8,                           /* je back to cmp */
    0x48,0x8b,0x7c,0x24,0xf8,            /* mov -8(%rsp),%rdi */
    0x48,0xc7,0xc0,0x02,0,0,0,           /* mov $2,%rax */
    0xcd,0x80,0x0f,0x0b
};

/* Native session runs audited integer-only programs with BSP timer
 * preemption. #NM is contained; full FPU/SIMD context is still a distinct gate. */
int process_session_preemption_begin(uint64_t *previous_cr0) {
    if (!previous_cr0 || user_preemption_lane || process_live_count() != 0 ||
        !timer_frequency_hz() || (scheduler_current_thread_id() >> 32)) return 0;
    __asm__ volatile ("mov %%cr0,%0" : "=r"(*previous_cr0));
    uint64_t restricted = *previous_cr0 | (UINT64_C(1) << 3);
    __asm__ volatile ("mov %0,%%cr0" :: "r"(restricted) : "memory");
    user_preemption_lane = 1;
    return 1;
}
void process_session_preemption_end(uint64_t previous_cr0) {
    user_preemption_lane = 0;
    __asm__ volatile ("mov %0,%%cr0" :: "r"(previous_cr0) : "memory");
}
int process_preemption_self_test(void) {
    if (process_live_count() != 0 || !timer_frequency_hz() ||
        (scheduler_current_thread_id() >> 32) != 0) return 0;
    uint64_t flags = interrupts_save_disable();
    uint64_t original_cr0;
    __asm__ volatile ("mov %%cr0,%0" : "=r"(original_cr0));
    /* Do not allow unsupported FPU/SIMD state sharing in this lane.
     * A user FPU instruction traps (#NM) and is contained like other faults.
     * Kernel builds use general registers only. */
    uint64_t restricted_cr0 = original_cr0 | (UINT64_C(1) << 3);
    __asm__ volatile ("mov %0,%%cr0" :: "r"(restricted_cr0) : "memory");
    user_preemption_ticks = 0;
    user_preemption_lane = 1;

    process_t *hog = 0, *peer = 0;
    uint64_t hc = UINT64_MAX, hs = UINT64_MAX;
    uint64_t pc = UINT64_MAX, ps = UINT64_MAX;
    uint64_t status = 0, before = timer_ticks();
    process_info_t info;
    int ok = 0;
    if (!create_user_test_process(preempt_hog_program,
            sizeof(preempt_hog_program), &hog, &hc, &hs)) goto done;
    scheduler_yield(); /* must return via a hardware timer preemption */
    volatile uint64_t *stack = paging_direct_pointer(hs);
    if (!stack || stack[PMM_PAGE_SIZE/8u-1u] != 0x51u ||
        user_preemption_ticks == 0 || timer_ticks() <= before ||
        process_get_info(hog, &info) != PROCESS_OK ||
        info.state != PROCESS_RUNNING) goto done;

    if (!create_user_test_process(process_exit_program,
            sizeof(process_exit_program), &peer, &pc, &ps) ||
        process_wait(peer, &status) != PROCESS_OK || status != 0x2au ||
        process_get_info(hog, &info) != PROCESS_OK ||
        info.state != PROCESS_RUNNING) goto done;
    serial_write("JOSHOS_USER_TIMER_PREEMPT_PEER_OK\n");

    /* Hog resumes its original instruction and exits only after release.
     * On this single CPU its private stack is not executing concurrently. */
    stack[PMM_PAGE_SIZE/8u-2u] = 1u;
    if (process_wait(hog, &status) != PROCESS_OK || status != 0x51u ||
        process_destroy(peer) != PROCESS_OK || process_destroy(hog) != PROCESS_OK ||
        pmm_free_frame(hc) != PMM_OK || pmm_free_frame(hs) != PMM_OK ||
        pmm_free_frame(pc) != PMM_OK || pmm_free_frame(ps) != PMM_OK ||
        process_live_count() != 0) goto done;
    ok = 1;
done:
    user_preemption_lane = 0;
    __asm__ volatile ("mov %0,%%cr0" :: "r"(original_cr0) : "memory");
    interrupts_restore(flags);
    /* Caller halts on failure; never continue a partial probe as success. */
    if (ok) serial_write("JOSHOS_BSP_USER_PREEMPT_OK\n");
    return ok;
}

extern const uint8_t owned_elf_start[], owned_elf_end[];

int process_elf_self_test(void) {
    size_t size = (size_t)(owned_elf_end - owned_elf_start);
    process_t *a = 0, *b = 0;
    uint64_t initial_frames = pmm_stats().allocated_frames;
    if (process_live_count() != 0 ||
        process_spawn_elf(owned_elf_start, size - 1u, 0, 0, &a) != PROCESS_BAD_IMAGE ||
        a || process_spawn_elf(owned_elf_start, size, HANDLE_READ, 0, &a) !=
        PROCESS_AUTHORITY_ERROR || a) return 0;
    /* Allocation-budget failure after a code page has already been mapped
     * exercises the real rollback path without exhausting system RAM. */
    if (spawn_elf_bounded(owned_elf_start, size, 0, 0, 0, 0, 0, 0, 1u, &a) !=
        PROCESS_NO_MEMORY || a || pmm_stats().allocated_frames != initial_frames ||
        process_live_count() != 0) return 0;
    serial_write("JOSHOS_ELF_ROLLBACK_OK\n");

    if (process_spawn_elf(owned_elf_start, size, 0, 0, &a) != PROCESS_OK ||
        process_spawn_elf_with_inventory(owned_elf_start, size, HANDLE_WRITE, 0,
                                         HANDLE_QUERY, &b) != PROCESS_OK ||
        process_live_count() != 2) return 0;
    paging_mapping_t ac, ad, abss, bc, bd, bbss, stack, guard;
    const uint64_t data = USER_CODE_BASE + 2u * PMM_PAGE_SIZE;
    if (!paging_query_address_space(&a->address_space, USER_CODE_BASE, &ac) ||
        !paging_query_address_space(&b->address_space, USER_CODE_BASE, &bc) ||
        !paging_query_address_space(&a->address_space, data, &ad) ||
        !paging_query_address_space(&b->address_space, data, &bd) ||
        !paging_query_address_space(&a->address_space, data + PMM_PAGE_SIZE, &abss) ||
        !paging_query_address_space(&b->address_space, data + PMM_PAGE_SIZE, &bbss) ||
        !paging_query_address_space(&a->address_space, USER_STACK_BASE, &stack) ||
        !paging_query_address_space(&a->address_space, USER_STACK_BASE-PMM_PAGE_SIZE, &guard))
        return 0;
    if (!ac.present || !ac.user || !ac.executable || ac.writable ||
        !bc.present || !bc.user || !bc.executable || bc.writable ||
        !ad.present || !ad.user || ad.executable || !ad.writable ||
        !bd.present || !bd.user || bd.executable || !bd.writable ||
        !abss.present || !abss.user || abss.executable || !abss.writable ||
        !bbss.present || !bbss.user || bbss.executable || !bbss.writable ||
        !stack.present || !stack.user || !stack.writable || stack.executable ||
        guard.present || ac.physical_address == bc.physical_address ||
        ad.physical_address == bd.physical_address ||
        abss.physical_address == bbss.physical_address) return 0;
    uint64_t sa = 0, sb = 0;
    if (process_wait(a, &sa) != PROCESS_OK || sa != 0x11u ||
        process_wait(b, &sb) != PROCESS_OK || sb != 0x22u) return 0;
    uint64_t *av = paging_direct_pointer(abss.physical_address);
    uint64_t *bv = paging_direct_pointer(bbss.physical_address);
    if (!av || !bv || *av != 0x5678u || *bv != 0x5678u) return 0;
    if (process_destroy(a) != PROCESS_OK || process_destroy(b) != PROCESS_OK ||
        pmm_stats().allocated_frames != initial_frames || process_live_count() != 0) return 0;
    serial_write("JOSHOS_OWNED_ELF_MULTISEGMENT_OK\n");
    serial_write("JOSHOS_PROCESS_AUTHORITY_OK\n");
    serial_write("JOSHOS_PCI_USER_AUTHORITY_OK\n");
    return 1;
}

const char *process_status_string(process_status_t status) {
    switch (status) {
        case PROCESS_OK: return "ok";
        case PROCESS_BAD_ARGUMENT: return "bad argument";
        case PROCESS_TABLE_FULL: return "process table full";
        case PROCESS_NO_MEMORY: return "out of memory";
        case PROCESS_PAGING_ERROR: return "address-space error";
        case PROCESS_SCHEDULER_ERROR: return "scheduler task error";
        case PROCESS_NOT_EXITED: return "process still live";
        case PROCESS_BAD_IMAGE: return "invalid executable";
        case PROCESS_IMAGE_LIMIT: return "executable page limit";
        case PROCESS_AUTHORITY_ERROR: return "invalid initial authority";
        default: return "unknown process error";
    }
}
