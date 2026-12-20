#include "panic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint64_t frames[64];
static unsigned reads;
static int reader(void *context, uint64_t address, uint64_t *next, uint64_t *ret) {
    (void)context;
    assert(address >= 0x1000 && address <= 0x11f0 && !(address & 7));
    ++reads;
    *next = frames[(address - 0x1000) / 8];
    *ret = frames[(address - 0x1000) / 8 + 1];
    return 1;
}
static panic_trace_t walk(uint64_t rbp, uint64_t rsp) {
    reads = 0;
    return panic_walk(rbp, rsp, 0x1000, 0x1200, 0x8000, 0x9000, reader, 0);
}

#define WIDTH 320
#define HEIGHT 200
#define STRIDE 324
static uint32_t pixels[STRIDE * HEIGHT + 2];

int main(void) {
    frames[0] = 0x1010; frames[1] = 0x8100;
    frames[2] = 0; frames[3] = 0x8200;
    panic_trace_t t = walk(0x1000, 0x1000);
    assert(t.count == 2 && t.stop == PANIC_TRACE_END && reads == 2 && t.addresses[1] == 0x8200);
    frames[2] = 0x1000;
    t = walk(0x1000, 0x1000);
    assert(t.count == 2 && t.stop == PANIC_TRACE_BAD_FRAME && reads == 2);
    t = walk(0x1001, 0x1000); assert(t.stop == PANIC_TRACE_BAD_FRAME && reads == 0);
    t = walk(0x11f8, 0x1000); assert(t.stop == PANIC_TRACE_BAD_FRAME && reads == 0);
    t = walk(UINT64_MAX - 7, 0x1000); assert(t.stop == PANIC_TRACE_BAD_FRAME && reads == 0);
    t = walk(0x1000, 0x1008); assert(t.stop == PANIC_TRACE_BAD_FRAME && reads == 0);
    t = walk(0x1000, 0x999); assert(t.stop == PANIC_TRACE_UNAVAILABLE && reads == 0);
    frames[1] = 0x9000;
    t = walk(0x1000, 0x1000); assert(t.stop == PANIC_TRACE_BAD_RETURN && reads == 1 && t.count == 0);
    for (unsigned i = 0; i <= PANIC_TRACE_MAX; ++i) {
        frames[2*i] = 0x1000 + 16*(i+1);
        frames[2*i+1] = 0x8100;
    }
    t = walk(0x1000, 0x1000);
    assert(t.stop == PANIC_TRACE_LIMIT && reads == PANIC_TRACE_MAX && t.count == PANIC_TRACE_MAX);

    for (unsigned i = 0; i < sizeof(pixels)/sizeof(pixels[0]); ++i) pixels[i] = 0xdeadbeef;
    boot_framebuffer_t fb = {
        .address = &pixels[1], .width = WIDTH, .height = HEIGHT, .pitch = STRIDE * 4,
        .bpp = 32, .red_mask_size = 8, .red_mask_shift = 16,
        .green_mask_size = 8, .green_mask_shift = 8, .blue_mask_size = 8, .blue_mask_shift = 0
    };
    exception_frame_t frame = { .vector = 14, .rip = 0x8100 };
    assert(panic_screen_draw(&fb, &frame, 0x7000, &t));
    assert(pixels[1] == 0x48101c);
    unsigned white = 0;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) white += pixels[1+y*STRIDE+x] == 0xffffff;
        for (unsigned x = WIDTH; x < STRIDE; ++x) assert(pixels[1+y*STRIDE+x] == 0xdeadbeef);
    }
    assert(white > 100 && pixels[0] == 0xdeadbeef && pixels[STRIDE*HEIGHT+1] == 0xdeadbeef);
    fb.red_mask_shift = 8; assert(!panic_screen_draw(&fb, &frame, 0, &t));
    fb.red_mask_shift = 16; fb.pitch = UINT64_MAX; assert(!panic_screen_valid(&fb));
    fb.pitch = STRIDE * 4; fb.address = 0; assert(!panic_screen_valid(&fb));
    puts("Panic trace bounds, corrupt frame, depth and framebuffer canary tests passed");
    return 0;
}
