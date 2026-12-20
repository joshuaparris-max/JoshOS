#ifndef JOSHOS_PROCESS_H
#define JOSHOS_PROCESS_H

#include "paging.h"
#include "scheduler.h"
#include <stdint.h>

#define PROCESS_MAX 8u

typedef enum {
    PROCESS_UNUSED = 0,
    PROCESS_READY,
    PROCESS_RUNNING,
    PROCESS_EXITED,
    PROCESS_FAULTED
} process_state_t;

typedef enum {
    PROCESS_OK = 0,
    PROCESS_BAD_ARGUMENT,
    PROCESS_TABLE_FULL,
    PROCESS_NO_MEMORY,
    PROCESS_PAGING_ERROR,
    PROCESS_SCHEDULER_ERROR,
    PROCESS_NOT_EXITED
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
