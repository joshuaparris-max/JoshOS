#include "panic.h"
#include "gfx.h"

static int mask(uint8_t size, uint8_t shift, uint64_t *out) {
    if (!size || size > 32 || shift > 31 || size + shift > 32) return 0;
    *out = ((UINT64_C(1) << size) - 1) << shift;
    return 1;
}

int panic_screen_valid(const boot_framebuffer_t *fb) {
    if (!fb || !fb->address || ((uintptr_t)fb->address & 3u) || fb->bpp != 32 ||
        fb->width < 320 || fb->height < 200 || fb->width > 8192 || fb->height > 8192 ||
        fb->pitch < fb->width * 4 || (fb->pitch & 3u) ||
        fb->pitch > UINT64_C(64) * 1024 * 1024 / fb->height ||
        (uint64_t)(uintptr_t)fb->address > UINT64_MAX - fb->pitch * fb->height)
        return 0;
    uint64_t red, green, blue;
    return mask(fb->red_mask_size, fb->red_mask_shift, &red) &&
           mask(fb->green_mask_size, fb->green_mask_shift, &green) &&
           mask(fb->blue_mask_size, fb->blue_mask_shift, &blue) &&
           !(red & green) && !(red & blue) && !(green & blue);
}

static void hex_line(int y, const char *name, uint64_t value, uint32_t colour) {
    char line[32];
    unsigned n = 0;
    while (*name && n < 10) line[n++] = *name++;
    line[n++] = ':';
    line[n++] = ' ';
    for (int i = 60; i >= 0; i -= 4)
        line[n++] = "0123456789ABCDEF"[(value >> i) & 15u];
    line[n] = 0;
    gfx_text(12, y, line, 2, colour);
}

int panic_screen_draw(const boot_framebuffer_t *fb, const exception_frame_t *frame,
                      uint64_t cr2, const panic_trace_t *trace) {
    if (!frame || !trace || !panic_screen_valid(fb)) return 0;
    gfx_init(fb);
    int width = (int)(fb->width > 1920 ? 1920 : fb->width);
    int height = (int)(fb->height > 1080 ? 1080 : fb->height);
    uint32_t bg = gfx_rgb(72, 16, 28);
    uint32_t fg = gfx_rgb(255, 255, 255);
    gfx_rect(0, 0, width, height, bg);
    gfx_text(12, 12, "JOSHOS KERNEL PANIC", 2, fg);
    gfx_text(12, 34, "SYSTEM HALTED - SEE SERIAL LOG", 1, fg);
    hex_line(52, "VECTOR", frame->vector, fg);
    hex_line(72, "ERROR", frame->error_code, fg);
    hex_line(92, "RIP", frame->rip, fg);
    if (frame->vector == 14) hex_line(112, "CR2", cr2, fg);
    gfx_text(12, 136, "STACK TRACE", 1, fg);
    int y = 150;
    for (unsigned i = 0; i < trace->count && i < PANIC_TRACE_MAX && y + 16 <= height - 18; ++i, y += 18)
        hex_line(y, "RETURN", trace->addresses[i], fg);
    gfx_text(12, height - 16, panic_trace_stop_name(trace->stop), 1, fg);
    return 1;
}
