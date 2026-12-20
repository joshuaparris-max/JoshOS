#ifndef JOSHOS_SYSCALL_H
#define JOSHOS_SYSCALL_H

#include <stdint.h>
#include "input.h"
#include "native_abi.h"

#define JOSH_SYSCALL_ABI_MAJOR 0u
#define JOSH_SYSCALL_ABI_MINOR 5u

#define JOSH_SYS_WRITE UINT64_C(1)
#define JOSH_SYS_EXIT  UINT64_C(2)
#define JOSH_SYS_GETPID UINT64_C(3)
#define JOSH_SYS_INPUT_READ UINT64_C(4)
#define JOSH_SYS_INPUT_DROPPED UINT64_C(5)
#define JOSH_SYS_PCI_COUNT UINT64_C(6)
#define JOSH_SYS_PCI_READ UINT64_C(7)

/* ABI 0.2 legacy failure sentinel. Do not silently change return values. */
#define JOSH_SYS_ERROR UINT64_MAX

#define JOSH_INPUT_MAX_BATCH ((uint64_t)INPUT_QUEUE_MAX_EVENTS)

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
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
} syscall_frame_t;

_Static_assert(__builtin_offsetof(syscall_frame_t, rax) == 0, "syscall rax offset");
_Static_assert(__builtin_offsetof(syscall_frame_t, r15) == 112, "syscall r15 offset");
_Static_assert(__builtin_offsetof(syscall_frame_t, rip) == 120, "syscall RIP offset");
_Static_assert(__builtin_offsetof(syscall_frame_t, cs) == 128, "syscall CS offset");
_Static_assert(__builtin_offsetof(syscall_frame_t, rsp) == 144, "syscall RSP offset");

/* Userspace input ABI: a fixed 20-byte record copied by JOSH_SYS_INPUT_READ. */
_Static_assert(sizeof(input_event_t) == 20, "input event ABI size");
_Static_assert(__builtin_offsetof(input_event_t, type) == 0, "input event type offset");
_Static_assert(__builtin_offsetof(input_event_t, code) == 4, "input event code offset");
_Static_assert(__builtin_offsetof(input_event_t, modifiers) == 6, "input event modifier offset");
_Static_assert(__builtin_offsetof(input_event_t, value_x) == 8, "input event X offset");
_Static_assert(__builtin_offsetof(input_event_t, value_y) == 12, "input event Y offset");
_Static_assert(__builtin_offsetof(input_event_t, pressed) == 16, "input event pressed offset");
_Static_assert(__builtin_offsetof(input_event_t, repeat) == 17, "input event repeat offset");
_Static_assert(__builtin_offsetof(input_event_t, buttons) == 18, "input event buttons offset");
_Static_assert(__builtin_offsetof(input_event_t, character) == 19, "input event character offset");

/* Trusted legacy standalone probe only; bound to exact root and thread. */
void syscall_enable_boot_probe(uint64_t root);
void syscall_dispatch(syscall_frame_t *frame);

#endif
