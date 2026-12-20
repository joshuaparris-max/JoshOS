#include "panic.h"
#include "cpu.h"
#include "paging.h"
#include "serial.h"

extern char __paging_stack_start[], __paging_stack_end[];
extern char __text_start[], __text_end[];

static boot_framebuffer_t screen;
static uint64_t prepared_root;
static int stack_ready, screen_ready;

static uint64_t current_root(void) {
    return cpu_read_cr3() & UINT64_C(0x000ffffffffff000);
}

/* Run while healthy. Never walk page tables or allocate inside a panic. */
static int mapped(uint64_t address, uint64_t length, uint64_t physical, int exact) {
    if (!length || address > UINT64_MAX - length) return 0;
    uint64_t end = address + length;
    for (uint64_t pos = address; pos < end;) {
        paging_mapping_t mapping;
        if (!paging_query(pos, &mapping) || !mapping.present ||
            !mapping.writable || mapping.user ||
            (exact && mapping.physical_address != physical + (pos - address))) return 0;
        uint64_t advance = 4096 - (pos & 4095u);
        if (end - pos <= advance) break;
        pos += advance;
    }
    return 1;
}

void panic_prepare(const boot_context_t *boot) {
    prepared_root = current_root();
    stack_ready = 0;
    screen_ready = 0;
    if (!prepared_root || prepared_root != paging_current_root()) return;
    uint64_t low = (uintptr_t)__paging_stack_start;
    uint64_t high = (uintptr_t)__paging_stack_end;
    stack_ready = high > low && mapped(low, high - low, 0, 0);
    if (boot && panic_screen_valid(&boot->framebuffer)) {
        uint64_t bytes = boot->framebuffer.pitch * boot->framebuffer.height;
        if (boot->framebuffer_phys_end >= boot->framebuffer_phys_start &&
            bytes <= boot->framebuffer_phys_end - boot->framebuffer_phys_start &&
            mapped((uintptr_t)boot->framebuffer.address, bytes, boot->framebuffer_phys_start, 1)) {
            screen = boot->framebuffer;
            screen_ready = 1;
        }
    }
    if (screen_ready) serial_write("JOSHOS_PANIC_SCREEN_READY\n");
}

static int read_frame(void *context, uint64_t address, uint64_t *previous, uint64_t *ret) {
    (void)context;
    const volatile uint64_t *words = (const volatile uint64_t *)(uintptr_t)address;
    *previous = words[0];
    *ret = words[1];
    return 1;
}

void panic_diagnostics(const exception_frame_t *frame, uint64_t cr2) {
    panic_trace_t trace = {0};
    trace.stop = PANIC_TRACE_UNAVAILABLE;
    int owned_root = prepared_root && prepared_root == current_root();
    /* The double-fault IST, user stacks, loader stacks and unregistered
     * thread stacks deliberately have no unwinder. No arbitrary reads. */
    if (owned_root && stack_ready && frame->vector != 8 && !(frame->cs & 3u)) {
        trace = panic_walk(frame->rbp, frame->stack_rsp,
                           (uintptr_t)__paging_stack_start, (uintptr_t)__paging_stack_end,
                           (uintptr_t)__text_start, (uintptr_t)__text_end,
                           read_frame, 0);
    }
    serial_write("JOSHOS_PANIC_TRACE_BEGIN\n");
    for (uint32_t i = 0; i < trace.count; ++i) {
        serial_write("TRACE_RETURN=");
        serial_write_hex64(trace.addresses[i]);
        serial_write("\n");
    }
    serial_write("TRACE_COUNT=");
    serial_write_hex64(trace.count);
    serial_write("\nTRACE_STOP=");
    serial_write(panic_trace_stop_name(trace.stop));
    serial_write("\nJOSHOS_PANIC_TRACE_END\n");
    if (owned_root && screen_ready && panic_screen_draw(&screen, frame, cr2, &trace))
        serial_write("JOSHOS_PANIC_GRAPHICAL_OK\n");
    else
        serial_write("JOSHOS_PANIC_GRAPHICAL_SKIPPED\n");
}
