#ifndef JOSHOS_SCHEDULER_H
#define JOSHOS_SCHEDULER_H

#include <stdint.h>

#define SCHEDULER_MAX_THREADS 16u

typedef void (*thread_entry_t)(void *argument);

typedef enum {
    THREAD_UNUSED = 0,
    THREAD_READY,
    THREAD_RUNNING,
    THREAD_DEAD,
    THREAD_BLOCKED
} thread_state_t;

typedef struct {
    uint64_t id;
    thread_state_t state;
    uint64_t switches;
    uint64_t address_space_root;
    uint64_t kernel_stack_base;
    uint64_t kernel_stack_top;
} thread_info_t;

void scheduler_init(void);
int scheduler_create_kernel_thread(thread_entry_t entry, void *argument, uint64_t *thread_id_out);
int scheduler_create_task_thread(
    thread_entry_t entry,
    void *argument,
    uint64_t address_space_root,
    uint64_t *thread_id_out
);
void scheduler_yield(void);
/* BSP-only event wait. Predicate is tested with IRQs disabled, then the
 * caller leaves the run queue until notification or absolute PIT deadline.
 * Returns 1 ready, 0 timed out, -1 invalid. IRQ notification never switches. */
typedef int (*scheduler_predicate_t)(void *context);
int scheduler_wait_event(scheduler_predicate_t ready, void *context, uint64_t deadline);
int scheduler_wait_input(uint64_t deadline);
/* Local IRQs must be disabled. Notify never schedules. */
void scheduler_notify_events(void);
int scheduler_cancel_thread(uint64_t id);
/* Current CPU only; block until target exits. Reject invalid or cyclic waits. */
int scheduler_wait_thread(uint64_t target_id);
__attribute__((noreturn)) void scheduler_exit_current(void);
uint64_t scheduler_current_thread_id(void);
uint32_t scheduler_live_thread_count(void);
int scheduler_thread_info(uint64_t thread_id, thread_info_t *info_out);
int scheduler_self_test(void);

#endif
