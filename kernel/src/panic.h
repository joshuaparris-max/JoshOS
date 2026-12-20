#ifndef JOSHOS_PANIC_H
#define JOSHOS_PANIC_H

#include "boot.h"
#include "interrupts.h"
#include <stdint.h>

#define PANIC_TRACE_MAX 12u

typedef enum {
    PANIC_TRACE_END = 0,
    PANIC_TRACE_UNAVAILABLE,
    PANIC_TRACE_BAD_FRAME,
    PANIC_TRACE_BAD_RETURN,
    PANIC_TRACE_LIMIT
} panic_trace_stop_t;

typedef struct {
    uint64_t addresses[PANIC_TRACE_MAX];
    uint32_t count;
    panic_trace_stop_t stop;
} panic_trace_t;

typedef int (*panic_read_frame_t)(void *context, uint64_t address,
                                  uint64_t *previous, uint64_t *return_address);

panic_trace_t panic_walk(uint64_t rbp, uint64_t rsp, uint64_t low, uint64_t high,
                        uint64_t text_low, uint64_t text_high,
                        panic_read_frame_t read_frame, void *context);
const char *panic_trace_stop_name(panic_trace_stop_t stop);
int panic_screen_valid(const boot_framebuffer_t *fb);
int panic_screen_draw(const boot_framebuffer_t *fb, const exception_frame_t *frame,
                      uint64_t cr2, const panic_trace_t *trace);
void panic_prepare(const boot_context_t *boot);
void panic_diagnostics(const exception_frame_t *frame, uint64_t cr2);

#endif
