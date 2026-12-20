#ifndef JOSHOS_INTERRUPTS_H
#define JOSHOS_INTERRUPTS_H

#include <stdint.h>

/*
 * Canonical exception-entry frame built by exception_stubs.S.
 *
 * In 64-bit mode SS:RSP are pushed for every exception, including same-CPL
 * delivery. They are the actual interrupted stack, including IST switches.
 */
typedef struct {
    uint64_t rax;
    uint64_t rbx;
    uint64_t rcx;
    uint64_t rdx;
    uint64_t rsi;
    uint64_t rdi;
    uint64_t rbp;
    uint64_t r8;
    uint64_t r9;
    uint64_t r10;
    uint64_t r11;
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t stack_rsp;
    uint64_t stack_ss;
} exception_frame_t;

typedef void (*interrupt_handler_t)(uint8_t vector, void *context);

void interrupts_init(void);
void interrupts_load_current_cpu(void);
int interrupts_register_handler(
    uint8_t vector,
    interrupt_handler_t handler,
    void *context
);
void interrupts_enable(void);
void interrupts_disable(void);
uint64_t interrupts_save_disable(void);
void interrupts_restore(uint64_t flags);
int interrupts_are_enabled(void);
uint64_t interrupts_unhandled_count(void);

__attribute__((noreturn)) void exception_dispatch(exception_frame_t *frame);
void interrupt_dispatch(uint64_t vector, uint64_t interrupted_cs);

#ifdef JOSHOS_FAULT_TEST_DOUBLE_FAULT
void interrupts_arm_double_fault_test(void);
#endif

#endif
