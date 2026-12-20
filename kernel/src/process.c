#include "process.h"
#include "cpu.h"
#include "gdt.h"
#include "paging.h"
#include "scheduler.h"
#include "serial.h"
#include <stddef.h>
#include <stdint.h>

#define CR3_ADDRESS_MASK UINT64_C(0x000ffffffffff000)

struct process {
    uint64_t pid;
    process_state_t state;
    uint64_t exit_status;
    paging_address_space_t address_space;
    uint64_t kernel_stack_base;
    uint64_t kernel_stack_top;
    uint64_t thread_id;
    thread_entry_t entry;
    void *argument;
};

static process_t processes[PROCESS_MAX];

static void clear_process(process_t *process) {
    process->pid = 0;
    process->state = PROCESS_UNUSED;
    process->exit_status = 0;
    process->address_space.root_phys = 0;
    process->kernel_stack_base = 0;
    process->kernel_stack_top = 0;
    process->thread_id = 0;
    process->entry = 0;
    process->argument = 0;
}

static void process_thread_entry(void *argument) {
    process_t *process = (process_t *)argument;
    if (!process || process->state != PROCESS_READY) {
        return;
    }

    process->state = PROCESS_RUNNING;
    process->entry(process->argument);
    process->state = PROCESS_EXITED;
    process->exit_status = 0;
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

    uint64_t thread_id = 0;
    if (!scheduler_create_task_thread(
            process_thread_entry, process,
            process->address_space.root_phys, &thread_id)) {
        (void)paging_destroy_user_address_space(&process->address_space);
        clear_process(process);
        return PROCESS_SCHEDULER_ERROR;
    }

    thread_info_t thread_info;
    if (!scheduler_thread_info(thread_id, &thread_info)) {
        (void)paging_destroy_user_address_space(&process->address_space);
        clear_process(process);
        return PROCESS_SCHEDULER_ERROR;
    }

    process->pid = thread_id;
    process->thread_id = thread_id;
    process->kernel_stack_base = thread_info.kernel_stack_base;
    process->kernel_stack_top = thread_info.kernel_stack_top;
    *process_out = process;
    return PROCESS_OK;
}

paging_address_space_t *process_address_space(process_t *process) {
    if (!process || process->state == PROCESS_UNUSED) return 0;
    return &process->address_space;
}

process_status_t process_destroy(process_t *process) {
    if (!process || process->state == PROCESS_UNUSED) {
        return PROCESS_BAD_ARGUMENT;
    }
    if (process->state != PROCESS_EXITED) {
        return PROCESS_NOT_EXITED;
    }

    thread_info_t thread_info;
    if (scheduler_thread_info(process->thread_id, &thread_info) &&
        thread_info.state != THREAD_DEAD) {
        return PROCESS_NOT_EXITED;
    }

    if (process->address_space.root_phys != 0) {
        if (paging_destroy_user_address_space(&process->address_space) != PAGING_OK) {
            return PROCESS_PAGING_ERROR;
        }
    }

    clear_process(process);
    return PROCESS_OK;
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

const char *process_status_string(process_status_t status) {
    switch (status) {
        case PROCESS_OK: return "ok";
        case PROCESS_BAD_ARGUMENT: return "bad argument";
        case PROCESS_TABLE_FULL: return "process table full";
        case PROCESS_NO_MEMORY: return "out of memory";
        case PROCESS_PAGING_ERROR: return "address-space error";
        case PROCESS_SCHEDULER_ERROR: return "scheduler task error";
        case PROCESS_NOT_EXITED: return "process still live";
        default: return "unknown process error";
    }
}
