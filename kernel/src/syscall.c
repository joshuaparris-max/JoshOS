#include "syscall.h"
#include "cpu.h"
#include "paging.h"
#include "user_copy.h"
#include "process.h"
#include "scheduler.h"
#include "serial.h"
#include <stdint.h>

#define MAX_SERIAL_WRITE UINT64_C(512)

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
            char buffer[MAX_SERIAL_WRITE];
            if (frame->rsi == 0 || frame->rsi > sizeof(buffer) ||
                !user_copy_from(buffer, frame->rdi, frame->rsi)) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            serial_write_n(buffer, frame->rsi);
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
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            if (frame->rsi == 0) {
                frame->rax = 0;
                return;
            }
            uint64_t bytes = frame->rsi * (uint64_t)sizeof(input_event_t);
            /* Validate before consuming input. The queue is currently single
             * consumer on the owning CPU; the user mapping is immutable while
             * this non-preemptible syscall runs. No user pointer reaches it. */
            if (!user_copy_range(frame->rdi, bytes, 1)) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            input_event_t batch[INPUT_QUEUE_MAX_EVENTS];
            uint64_t count = input_pop_batch(batch, frame->rsi);
            if (count && !user_copy_to(frame->rdi, batch, count * sizeof(batch[0]))) {
                frame->rax = JOSH_SYS_ERROR;
                return;
            }
            frame->rax = count;
            return;
        }

        case JOSH_SYS_INPUT_DROPPED:
            frame->rax = input_dropped_events();
            return;

        default:
            frame->rax = JOSH_SYS_ERROR;
            return;
    }
}
