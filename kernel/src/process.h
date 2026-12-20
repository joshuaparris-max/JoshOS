#ifndef JOSHOS_PROCESS_H
#define JOSHOS_PROCESS_H

#include "paging.h"
#include "handle.h"
#include "native_abi.h"
#include <stddef.h>
#include "scheduler.h"
#include <stdint.h>

#define PROCESS_MAX 8u

typedef enum {
    PROCESS_UNUSED = 0,
    PROCESS_READY,
    PROCESS_RUNNING,
    PROCESS_EXITED,
    PROCESS_FAULTED,
    PROCESS_BUILDING
} process_state_t;

typedef enum {
    PROCESS_OK = 0,
    PROCESS_BAD_ARGUMENT,
    PROCESS_TABLE_FULL,
    PROCESS_NO_MEMORY,
    PROCESS_PAGING_ERROR,
    PROCESS_SCHEDULER_ERROR,
    PROCESS_NOT_EXITED,
    PROCESS_BAD_IMAGE,
    PROCESS_IMAGE_LIMIT,
    PROCESS_AUTHORITY_ERROR
} process_status_t;

typedef struct process process_t;

typedef struct {
    uint64_t pid;
    uint64_t thread_id;
    process_state_t state;
    uint64_t exit_status;
    uint64_t address_space_root;
    uint64_t kernel_stack_base;
    uint64_t kernel_stack_top;
} process_info_t;

void process_init(void);
process_status_t process_create(
    thread_entry_t entry,
    void *argument,
    process_t **process_out
);
process_status_t process_create_user(
    uint64_t entry,
    uint64_t user_stack_top,
    process_t **process_out
);
/* BSP-only, static ET_EXEC ELF64. Caller owns immutable input during load.
 * Process owns all allocated leaf frames; no task is runnable until complete. */
process_status_t process_spawn_elf(const void *image, size_t size,
    uint32_t console_rights, uint32_t input_rights, process_t **process_out);
/* Explicit opt-in; existing spawn APIs never grant PCI inventory access. */
process_status_t process_spawn_elf_with_inventory(const void *image, size_t size,
    uint32_t console_rights, uint32_t input_rights, uint32_t inventory_rights,
    process_t **process_out);
int process_current_has_right(handle_kind_t kind, uint32_t rights);
process_status_t process_spawn_session_elf(const void *image, size_t size,
    uint32_t console, uint32_t input, uint32_t workspace, int launch, process_t **out);
uint64_t process_current_handle(handle_kind_t kind, uint32_t rights);
uint64_t process_current_duplicate(uint64_t token, uint32_t rights);
int process_current_lookup(uint64_t token, handle_entry_t *entry);
int process_current_close(uint64_t token);
int process_grant_display(process_t *process);
uint64_t process_current_parent(void);
int64_t process_current_ipc_send(uint64_t target, const void *bytes, uint32_t length);
int64_t process_current_ipc_receive(josh_ipc_packet_t *packet, uint64_t deadline);
int process_session_preemption_begin(uint64_t *previous_cr0);
void process_session_preemption_end(uint64_t previous_cr0);
uint64_t process_current_attach_file(uint32_t vfs_handle, uint32_t rights);
process_status_t process_wait_child(uint64_t pid, uint64_t *status);
int process_elf_self_test(void);
paging_address_space_t *process_address_space(process_t *process);
process_status_t process_destroy(process_t *process);
process_status_t process_wait(process_t *process, uint64_t *status_out);
int process_mark_exit_current(uint64_t status);
int process_mark_fault_current(uint64_t vector, uint64_t error_code);
process_status_t process_get_info(
    const process_t *process,
    process_info_t *info_out
);
uint32_t process_live_count(void);
int process_self_test(void);
int process_lifecycle_self_test(void);
/* BSP timer IRQ, CPL3 only, after EOI. No cross-CPU or kernel preemption. */
void process_timer_preempt(void);
int process_preemption_self_test(void);
const char *process_status_string(process_status_t status);

#endif
