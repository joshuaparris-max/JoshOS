#include "native_session.h"
#include "native_abi.h"
#include "process.h"
#include "serial.h"
#include "timer.h"
#include "input.h"
#include "interrupts.h"
#include <stddef.h>
extern const uint8_t native_init_start[], native_init_end[];
extern const uint8_t native_shell_start[], native_shell_end[];
extern const uint8_t native_hello_start[], native_hello_end[];
extern const uint8_t native_fail_start[], native_fail_end[];
extern const uint8_t native_compositor_start[], native_compositor_end[];
extern const uint8_t native_tile_a_start[], native_tile_a_end[];
extern const uint8_t native_tile_b_start[], native_tile_b_end[];

uint64_t native_session_spawn(uint64_t program) {
    const uint8_t *start, *end;
    uint32_t input = 0, workspace = 0;
    int launch = 0;
    switch (program) {
        case JOSH_PROGRAM_SHELL:
            start = native_shell_start; end = native_shell_end;
            input = HANDLE_READ; workspace = HANDLE_READ | HANDLE_WRITE; launch = 1; break;
        case JOSH_PROGRAM_HELLO:
            start = native_hello_start; end = native_hello_end; break;
        case JOSH_PROGRAM_FAIL:
            start = native_fail_start; end = native_fail_end; break;
        case JOSH_PROGRAM_TILE_A:
            start = native_tile_a_start; end = native_tile_a_end; break;
        case JOSH_PROGRAM_TILE_B:
            start = native_tile_b_start; end = native_tile_b_end; break;
        default: return (uint64_t)JOSH_ERR_NOT_FOUND;
    }
    process_t *p = 0;
    process_status_t status = process_spawn_session_elf(start, (size_t)(end-start),
        HANDLE_WRITE, input, workspace, launch, &p);
    if (status == PROCESS_AUTHORITY_ERROR) return (uint64_t)JOSH_ERR_DENIED;
    if (status != PROCESS_OK) return (uint64_t)JOSH_ERR_RESOURCE;
    process_info_t info;
    if (process_get_info(p, &info) != PROCESS_OK) return (uint64_t)JOSH_ERR_IO;
    return info.pid;
}

static int run_root(const uint8_t *start, const uint8_t *end, int display) {
    process_t *root = 0;
    uint64_t status = 0, cr0 = 0;
    if (!timer_frequency_hz() || process_live_count() != 0) return 0;
    uint64_t flags = interrupts_save_disable();
    input_reset();
    if (!process_session_preemption_begin(&cr0)) {
        interrupts_restore(flags);
        return 0;
    }
    process_status_t result = process_spawn_session_elf(start, (size_t)(end-start),
        HANDLE_WRITE, HANDLE_READ, display ? 0 : HANDLE_READ | HANDLE_WRITE, 1, &root);
    int ok = result == PROCESS_OK && (!display || process_grant_display(root)) &&
        process_wait(root, &status) == PROCESS_OK && process_destroy(root) == PROCESS_OK &&
        status == 0 && process_live_count() == 0;
    process_session_preemption_end(cr0);
    interrupts_restore(flags);
    return ok;
}
int native_session_run(void) {
    int ok = run_root(native_init_start, native_init_end, 0);
    if (ok) serial_write("JOSHOS_NATIVE_SESSION_EXIT_OK\n");
    return ok;
}
int native_desktop_run(void) {
    int ok = run_root(native_compositor_start, native_compositor_end, 1);
    if (ok) serial_write("JOSHOS_NATIVE_DESKTOP_EXIT_OK\n");
    return ok;
}
