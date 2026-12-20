#include "syscall.h"
#include "cpu.h"
#include "paging.h"
#include "process.h"
#include "scheduler.h"
#include "serial.h"
#include <stdint.h>

#define MAX_SERIAL_WRITE UINT64_C(512)
#define CR3_ADDRESS_MASK UINT64_C(0x000ffffffffff000)

static __attribute__((noreturn)) void syscall_exit(uint64_t status) {
    serial_write("JOSHOS_USERSPACE_EXIT_STATUS=");
    serial_write_hex64(status);
    serial_write("\nJOSHOS_USERSPACE_EXIT_OK\n");
    __asm__ volatile ("cli" ::: "memory");
    for (;;) __asm__ volatile ("hlt");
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
            uint64_t root = cpu_read_cr3() & CR3_ADDRESS_MASK;
            if (frame->rsi == 0 || frame->rsi > MAX_SERIAL_WRITE ||
                !paging_user_range_accessible(root, frame->rdi, frame->rsi, 0)) {
                frame->rax = UINT64_MAX;
                return;
            }
            serial_write_n((const char *)(uintptr_t)frame->rdi, frame->rsi);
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
            syscall_exit(frame->rdi);

        case JOSH_SYS_GETPID:
            frame->rax = scheduler_current_thread_id();
            return;

        case JOSH_SYS_INPUT_READ: {
            if (frame->rsi > JOSH_INPUT_MAX_BATCH) {
                frame->rax = UINT64_MAX;
                return;
            }
            if (frame->rsi == 0) {
                frame->rax = 0;
                return;
            }
            uint64_t bytes = frame->rsi * (uint64_t)sizeof(input_event_t);
            uint64_t root = cpu_read_cr3() & CR3_ADDRESS_MASK;
            if (frame->rdi == 0 ||
                !paging_user_range_accessible(
                    root, frame->rdi, bytes, 1)) {
                frame->rax = UINT64_MAX;
                return;
            }
            frame->rax = input_pop_batch(
                (input_event_t *)(uintptr_t)frame->rdi, frame->rsi);
            return;
        }

        case JOSH_SYS_INPUT_DROPPED:
            frame->rax = input_dropped_events();
            return;

        default:
            frame->rax = UINT64_MAX;
            return;
    }
}
