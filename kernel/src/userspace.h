#ifndef JOSHOS_USERSPACE_H
#define JOSHOS_USERSPACE_H

#include <stdint.h>

__attribute__((noreturn)) void userspace_ring3_self_test(void);
__attribute__((noreturn)) void user_enter(
    uint64_t root_phys,
    uint64_t entry,
    uint64_t stack_top
);

/* Only for BSP tasks under the explicitly enabled timer-preemption lane. */
__attribute__((noreturn)) void user_enter_interruptible(
    uint64_t root_phys, uint64_t entry, uint64_t stack_top);
#endif
