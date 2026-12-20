#include "scheduler.h"
#include "gdt.h"
#include "paging.h"
#include "smp.h"
#include "serial.h"
#include "interrupts.h"
#include "timer.h"
#include "input.h"
#include <stddef.h>
#include <stdint.h>

#define KERNEL_THREAD_STACK_SIZE 16384u


typedef struct thread {
    uint64_t saved_rsp;
    uint64_t id;
    thread_state_t state;
    uint64_t switches;
    uint64_t waiting_on;
    uint64_t event_deadline;
    uint8_t waiting_event;
    scheduler_predicate_t event_ready;
    void *event_context;
    thread_entry_t entry;
    void *argument;
    uint64_t stack_base;
    uint64_t address_space_root;
    uint64_t kernel_stack_top;
} thread_t;

extern void context_switch(uint64_t *old_rsp, uint64_t new_rsp);

typedef struct {
    thread_t pool[SCHEDULER_MAX_THREADS];
    thread_t bootstrap;
    thread_t *running;
    uint64_t id_counter;
    uint32_t cursor;
} scheduler_cpu_t;
static scheduler_cpu_t schedulers[SMP_MAX_CPUS + 1u];
static scheduler_cpu_t *scheduler_local(void) {
    const smp_cpu_info_t *cpu = smp_current_cpu();
    if (!cpu || __atomic_load_n(&cpu->state, __ATOMIC_RELAXED) == SMP_CPU_BSP_ONLINE) return &schedulers[0];
    return &schedulers[cpu->logical_index + 1u];
}
static uint64_t scheduler_bootstrap_id(void) {
    return ((uint64_t)(scheduler_local() - schedulers) << 32) | 1u;
}
#define SCHEDULER_BOOTSTRAP_ID (scheduler_bootstrap_id())
#define threads (scheduler_local()->pool)
#define bootstrap_thread (scheduler_local()->bootstrap)
#define current (scheduler_local()->running)
#define next_id (scheduler_local()->id_counter)
#define scan_cursor (scheduler_local()->cursor)

static __attribute__((noreturn)) void thread_trampoline(void) {
    thread_t *thread = current;
    if (!thread || !thread->entry) {
        serial_write("JOSHOS_ERROR_THREAD_TRAMPOLINE\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    thread->entry(thread->argument);
    scheduler_exit_current();
}

static uint64_t prepare_initial_stack(thread_t *thread) {
    uintptr_t top = (uintptr_t)(thread->stack_base + KERNEL_THREAD_STACK_SIZE);
    top &= ~(uintptr_t)0x0fu;
    top -= sizeof(uint64_t); /* SysV function-entry RSP is 8 mod 16. */

    uint64_t *stack = (uint64_t *)top;

    /*
     * context_switch restores r15,r14,r13,r12,rbp,rbx and then returns.
     * Build exactly that synthetic callee-saved frame, followed by the
     * trampoline return address.
     */
    *--stack = (uint64_t)(uintptr_t)thread_trampoline; /* ret */
    *--stack = 0; /* rbx */
    *--stack = 0; /* rbp */
    *--stack = 0; /* r12 */
    *--stack = 0; /* r13 */
    *--stack = 0; /* r14 */
    *--stack = 0; /* r15 */
    return (uint64_t)(uintptr_t)stack;
}

static thread_t *find_thread_by_id(uint64_t id) {
    if (id == SCHEDULER_BOOTSTRAP_ID) return &bootstrap_thread;
    for (uint32_t i = 0; i < SCHEDULER_MAX_THREADS; ++i) {
        if (threads[i].state != THREAD_UNUSED && threads[i].id == id) {
            return &threads[i];
        }
    }
    return 0;
}

static thread_t *thread_for_slot(uint32_t slot) {
    if (slot == 0) return &bootstrap_thread;
    if (slot <= SCHEDULER_MAX_THREADS) return &threads[slot - 1u];
    return 0;
}

static thread_t *next_runnable(void) {
    const uint32_t slot_count = SCHEDULER_MAX_THREADS + 1u;

    for (uint32_t offset = 0; offset < slot_count; ++offset) {
        uint32_t slot = (scan_cursor + offset) % slot_count;
        thread_t *candidate = thread_for_slot(slot);
        if (candidate && candidate->state == THREAD_READY) {
            scan_cursor = (slot + 1u) % slot_count;
            return candidate;
        }
    }

    return 0;
}

/* Only the owning CPU mutates its pool. IRQ handlers do not schedule. */
void scheduler_init(void) {
    for (uint32_t i = 0; i < SCHEDULER_MAX_THREADS; ++i) {
        threads[i].state = THREAD_UNUSED;
        threads[i].id = 0;
        threads[i].saved_rsp = 0;
        threads[i].switches = 0;
        threads[i].waiting_on = 0;
        threads[i].event_deadline = 0;
        threads[i].waiting_event = 0;
        threads[i].event_ready = 0;
        threads[i].event_context = 0;
        threads[i].entry = 0;
        threads[i].argument = 0;
        threads[i].address_space_root = 0;
        threads[i].kernel_stack_top = 0;
    }

    bootstrap_thread.saved_rsp = 0;
    bootstrap_thread.id = SCHEDULER_BOOTSTRAP_ID;
    bootstrap_thread.state = THREAD_RUNNING;
    bootstrap_thread.switches = 0;
    bootstrap_thread.waiting_on = 0;
    bootstrap_thread.event_deadline = 0;
    bootstrap_thread.waiting_event = 0;
    bootstrap_thread.event_ready = 0;
    bootstrap_thread.event_context = 0;
    bootstrap_thread.entry = 0;
    bootstrap_thread.argument = 0;
    const paging_address_space_t *kernel_space =
        paging_kernel_address_space();
    bootstrap_thread.address_space_root =
        kernel_space ? kernel_space->root_phys : 0;
    bootstrap_thread.kernel_stack_top = gdt_get_kernel_stack();

    current = &bootstrap_thread;
    next_id = SCHEDULER_BOOTSTRAP_ID + 1u;
    scan_cursor = 1; /* slot 0 is the currently running bootstrap thread */
}

static int scheduler_create_thread(
    thread_entry_t entry,
    void *argument,
    uint64_t address_space_root,
    uint64_t *thread_id_out
) {
    if (!entry) return 0;

    if (address_space_root == 0) {
        const paging_address_space_t *kernel_space =
            paging_kernel_address_space();
        if (!kernel_space) return 0;
        address_space_root = kernel_space->root_phys;
    }

    for (uint32_t i = 0; i < SCHEDULER_MAX_THREADS; ++i) {
        if (threads[i].state != THREAD_UNUSED && threads[i].state != THREAD_DEAD) continue;

        thread_t *thread = &threads[i];
        if (!thread->stack_base &&
            paging_alloc_guarded_stack(KERNEL_THREAD_STACK_SIZE / 4096u,
                                       &thread->stack_base) != PAGING_OK) return 0;
        if (!paging_verify_guarded_stack(thread->stack_base,
                                         KERNEL_THREAD_STACK_SIZE / 4096u)) return 0;
        thread->id = next_id++;
        thread->state = THREAD_READY;
        thread->switches = 0;
        thread->waiting_on = 0;
        thread->event_deadline = 0;
        thread->waiting_event = 0;
        thread->event_ready = 0;
        thread->event_context = 0;
        thread->entry = entry;
        thread->argument = argument;
        thread->address_space_root = address_space_root;
        thread->kernel_stack_top = thread->stack_base + KERNEL_THREAD_STACK_SIZE;
        thread->saved_rsp = prepare_initial_stack(thread);

        if (thread_id_out) *thread_id_out = thread->id;
        return 1;
    }

    return 0;
}

int scheduler_create_kernel_thread(thread_entry_t entry, void *argument, uint64_t *thread_id_out) {
    return scheduler_create_thread(entry, argument, 0, thread_id_out);
}

int scheduler_create_task_thread(
    thread_entry_t entry,
    void *argument,
    uint64_t address_space_root,
    uint64_t *thread_id_out
) {
    if (address_space_root == 0) return 0;
    return scheduler_create_thread(
        entry, argument, address_space_root, thread_id_out);
}

/* All scheduling transitions run with local IRQs disabled. A blocked BSP
 * may idle on its own kernel stack: IRQ delivery only makes waiters READY,
 * and does not preempt CPL0. STI;HLT closes the empty-runqueue race. */
static thread_t *next_or_idle(void) {
    thread_t *next;
    for (;;) {
        next = next_runnable();
        if (next) return next;
        if (scheduler_local() != &schedulers[0] || !timer_frequency_hz())
            return 0;
        int can_wake = 0;
        for (uint32_t slot = 0; slot <= SCHEDULER_MAX_THREADS; ++slot) {
            thread_t *t = thread_for_slot(slot);
            if (t && t->state == THREAD_BLOCKED && t->waiting_event) can_wake = 1;
        }
        if (!can_wake) return 0;
        __asm__ volatile ("sti; hlt; cli" ::: "memory");
    }
}

static int switch_to(thread_t *previous, thread_t *next) {
    if (!next) return 0;
    if (next != previous) {
        if (paging_activate_address_space(next->address_space_root) != PAGING_OK)
            return 0;
        gdt_set_kernel_stack(next->kernel_stack_top);
    }
    next->state = THREAD_RUNNING;
    if (next != previous) {
        next->switches++;
        current = next;
        context_switch(&previous->saved_rsp, next->saved_rsp);
    }
    return 1;
}

void scheduler_yield(void) {
    uint64_t flags = interrupts_save_disable();
    if (current && current->state == THREAD_RUNNING) {
        thread_t *previous = current;
        previous->state = THREAD_READY;
        if (!switch_to(previous, next_runnable())) previous->state = THREAD_RUNNING;
    }
    interrupts_restore(flags);
}

/* Process waits are CPU-local; an input-blocked target may wake through IRQ. */
int scheduler_wait_thread(uint64_t target_id) {
    uint64_t flags = interrupts_save_disable();
    thread_t *previous = current;
    thread_t *target = find_thread_by_id(target_id);
    int ok = 0;
    if (!previous || previous->state != THREAD_RUNNING || !target ||
        target == previous || target->state == THREAD_UNUSED) goto done;
    if (target->state == THREAD_DEAD) { ok = 1; goto done; }
    thread_t *cursor = target;
    for (uint32_t i = 0; cursor->state == THREAD_BLOCKED && !cursor->waiting_event; ++i) {
        if (i >= SCHEDULER_MAX_THREADS + 1u) goto done;
        cursor = find_thread_by_id(cursor->waiting_on);
        if (!cursor || cursor == previous) goto done;
    }
    previous->waiting_on = target_id;
    previous->state = THREAD_BLOCKED;
    if (!switch_to(previous, next_or_idle())) {
        previous->waiting_on = 0;
        previous->state = THREAD_RUNNING;
        goto done;
    }
    ok = previous->state == THREAD_RUNNING && previous->waiting_on == 0;
done:
    interrupts_restore(flags);
    return ok;
}

int scheduler_wait_event(scheduler_predicate_t ready, void *context, uint64_t deadline) {
    uint64_t flags = interrupts_save_disable();
    int result = -1;
    if (!ready || scheduler_local() != &schedulers[0] || !current ||
        current->state != THREAD_RUNNING || !timer_frequency_hz()) goto done;
    thread_t *previous = current;
    while (!ready(context)) {
        if (timer_ticks() >= deadline) { result = 0; goto done; }
        previous->waiting_event = 1;
        previous->event_ready = ready;
        previous->event_context = context;
        previous->event_deadline = deadline;
        previous->state = THREAD_BLOCKED;
        if (!switch_to(previous, next_or_idle())) {
            previous->waiting_event = 0;
            previous->event_ready = 0;
            previous->event_context = 0;
            previous->state = THREAD_RUNNING;
            goto done;
        }
    }
    result = 1;
done:
    interrupts_restore(flags);
    return result;
}

static int input_ready(void *context) { (void)context; return input_pending(); }
int scheduler_wait_input(uint64_t deadline) { return scheduler_wait_event(input_ready, 0, deadline); }

void scheduler_notify_events(void) {
    if (scheduler_local() != &schedulers[0] || !current) return;
    uint64_t now = timer_ticks();
    for (uint32_t slot = 0; slot <= SCHEDULER_MAX_THREADS; ++slot) {
        thread_t *t = thread_for_slot(slot);
        if (t && t->state == THREAD_BLOCKED && t->waiting_event &&
            (now >= t->event_deadline || (t->event_ready && t->event_ready(t->event_context)))) {
            t->waiting_event = 0;
            t->event_ready = 0;
            t->event_context = 0;
            t->event_deadline = 0;
            t->state = THREAD_READY;
        }
    }
}

static void wake_exit_waiters(uint64_t id) {
    for (uint32_t slot = 0; slot <= SCHEDULER_MAX_THREADS; ++slot) {
        thread_t *waiter = thread_for_slot(slot);
        if (waiter && waiter->state == THREAD_BLOCKED && waiter->waiting_on == id) {
            waiter->waiting_on = 0;
            waiter->state = THREAD_READY;
        }
    }
}

/* Cancel only a suspended local thread; the audited userspace wait paths
 * own no locks while blocked. Caller reclaims the inactive address space. */
int scheduler_cancel_thread(uint64_t id) {
    uint64_t flags = interrupts_save_disable();
    thread_t *t = find_thread_by_id(id);
    int ok = 0;
    if (t && t != current && t != &bootstrap_thread &&
        (t->state == THREAD_READY || t->state == THREAD_BLOCKED)) {
        t->waiting_on = 0;
        t->waiting_event = 0;
        t->event_ready = 0;
        t->event_context = 0;
        t->event_deadline = 0;
        t->state = THREAD_DEAD;
        wake_exit_waiters(id);
        ok = 1;
    }
    interrupts_restore(flags);
    return ok;
}

__attribute__((noreturn)) void scheduler_exit_current(void) {
    interrupts_disable();
    if (!current) {
        serial_write("JOSHOS_ERROR_SCHEDULER_NO_CURRENT\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    thread_t *previous = current;
    previous->state = THREAD_DEAD;
    wake_exit_waiters(previous->id);

    thread_t *next = next_or_idle();
    if (!next) {
        serial_write("JOSHOS_ERROR_SCHEDULER_NO_TASK\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    if (paging_activate_address_space(next->address_space_root) != PAGING_OK) {
        serial_write("JOSHOS_ERROR_SCHEDULER_ADDRESS_SPACE\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    gdt_set_kernel_stack(next->kernel_stack_top);

    next->state = THREAD_RUNNING;
    next->switches++;
    current = next;
    context_switch(&previous->saved_rsp, next->saved_rsp);
    for (;;) __asm__ volatile ("cli; hlt");
}

uint64_t scheduler_current_thread_id(void) {
    return current ? current->id : 0;
}

uint32_t scheduler_live_thread_count(void) {
    uint32_t count = bootstrap_thread.state != THREAD_DEAD ? 1u : 0u;
    for (uint32_t i = 0; i < SCHEDULER_MAX_THREADS; ++i) {
        if (threads[i].state == THREAD_READY || threads[i].state == THREAD_RUNNING ||
            threads[i].state == THREAD_BLOCKED) {
            count++;
        }
    }
    return count;
}

int scheduler_thread_info(uint64_t thread_id, thread_info_t *info_out) {
    if (!info_out) return 0;
    thread_t *thread = find_thread_by_id(thread_id);
    if (!thread) return 0;

    info_out->id = thread->id;
    info_out->state = thread->state;
    info_out->switches = thread->switches;
    info_out->address_space_root = thread->address_space_root;
    info_out->kernel_stack_base = thread->stack_base;
    info_out->kernel_stack_top = thread->kernel_stack_top;
    return 1;
}

typedef struct {
    uint32_t marker;
    uint32_t iterations;
    uint32_t observed[8];
} scheduler_test_worker_t;

static void scheduler_test_worker(void *argument) {
    scheduler_test_worker_t *worker = (scheduler_test_worker_t *)argument;
    for (uint32_t i = 0; i < worker->iterations; ++i) {
        worker->observed[i] = worker->marker + i;
        scheduler_yield();
    }
}

typedef struct {
    uint64_t waiter;
    int observed;
} wait_test_t;

static void wait_test_worker(void *argument) {
    wait_test_t *test = argument;
    thread_info_t info;
    if (!scheduler_thread_info(test->waiter, &info) ||
        info.state != THREAD_BLOCKED) return;
    /* A -> B -> A and B -> B must fail instead of hanging. */
    if (scheduler_wait_thread(test->waiter) ||
        scheduler_wait_thread(scheduler_current_thread_id())) return;
    test->observed = 1;
}

int scheduler_self_test(void) {
    scheduler_test_worker_t a = { .marker = 0x100u, .iterations = 4u, .observed = {0} };
    scheduler_test_worker_t b = { .marker = 0x200u, .iterations = 4u, .observed = {0} };
    uint64_t a_id = 0;
    uint64_t b_id = 0;

    if (!scheduler_create_kernel_thread(scheduler_test_worker, &a, &a_id)) return 0;
    if (!scheduler_create_kernel_thread(scheduler_test_worker, &b, &b_id)) return 0;

    /*
     * One bootstrap yield must eventually return even though both workers are
     * still runnable. This proves bootstrap participates in round-robin rather
     * than waiting for all workers to die.
     */
    scheduler_yield();
    thread_info_t fairness_a;
    thread_info_t fairness_b;
    if (!scheduler_thread_info(a_id, &fairness_a) ||
        !scheduler_thread_info(b_id, &fairness_b)) return 0;
    if (fairness_a.state == THREAD_DEAD && fairness_b.state == THREAD_DEAD) return 0;
    if (scheduler_current_thread_id() != SCHEDULER_BOOTSTRAP_ID) return 0;
    if (fairness_a.address_space_root != paging_current_root() ||
        fairness_b.address_space_root != paging_current_root()) return 0;
    if (fairness_a.kernel_stack_top == 0 ||
        fairness_b.kernel_stack_top == 0 ||
        fairness_a.kernel_stack_top == fairness_b.kernel_stack_top) return 0;

    for (uint32_t guard = 0; guard < 32u; ++guard) {
        thread_info_t a_info;
        thread_info_t b_info;
        if (!scheduler_thread_info(a_id, &a_info) || !scheduler_thread_info(b_id, &b_info)) return 0;

        if (a_info.state == THREAD_DEAD && b_info.state == THREAD_DEAD) break;
        scheduler_yield();
    }

    thread_info_t a_info;
    thread_info_t b_info;
    if (!scheduler_thread_info(a_id, &a_info) || !scheduler_thread_info(b_id, &b_info)) return 0;
    if (a_info.state != THREAD_DEAD || b_info.state != THREAD_DEAD) return 0;
    if (a_info.switches < a.iterations || b_info.switches < b.iterations) return 0;
    if (scheduler_current_thread_id() != SCHEDULER_BOOTSTRAP_ID) return 0;

    for (uint32_t i = 0; i < 4u; ++i) {
        if (a.observed[i] != 0x100u + i) return 0;
        if (b.observed[i] != 0x200u + i) return 0;
    }

    wait_test_t wait = { .waiter = scheduler_current_thread_id(), .observed = 0 };
    uint64_t child = 0;
    if (!scheduler_create_kernel_thread(wait_test_worker, &wait, &child) ||
        !scheduler_wait_thread(child) || !wait.observed ||
        !scheduler_wait_thread(child) || scheduler_wait_thread(0)) return 0;
    thread_info_t child_info;
    if (!scheduler_thread_info(child, &child_info) ||
        child_info.state != THREAD_DEAD) return 0;
    serial_write("JOSHOS_SCHEDULER_BLOCK_WAKE_OK\n");
    return 1;
}
