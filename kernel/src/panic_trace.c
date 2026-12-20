#include "panic.h"

panic_trace_t panic_walk(uint64_t rbp, uint64_t rsp, uint64_t low, uint64_t high,
                        uint64_t text_low, uint64_t text_high,
                        panic_read_frame_t read_frame, void *context) {
    panic_trace_t result = {0};
    if (!read_frame || high <= low || high - low < 16 ||
        rsp < low || rsp >= high || text_low >= text_high) {
        result.stop = PANIC_TRACE_UNAVAILABLE;
        return result;
    }
    if (rsp > low) low = rsp;
    while (rbp != 0) {
        if (result.count == PANIC_TRACE_MAX) {
            result.stop = PANIC_TRACE_LIMIT;
            return result;
        }
        if ((rbp & 7u) || rbp < low || rbp >= high || high - rbp < 16) {
            result.stop = PANIC_TRACE_BAD_FRAME;
            return result;
        }
        uint64_t next, address;
        if (!read_frame(context, rbp, &next, &address)) {
            result.stop = PANIC_TRACE_BAD_FRAME;
            return result;
        }
        /* The owned bootstrap stack ends in a synthetic null return. */
        if (!next && !address) {
            result.stop = PANIC_TRACE_END;
            return result;
        }
        if (address < text_low || address >= text_high) {
            result.stop = PANIC_TRACE_BAD_RETURN;
            return result;
        }
        result.addresses[result.count++] = address;
        if (next && next <= rbp) {
            result.stop = PANIC_TRACE_BAD_FRAME;
            return result;
        }
        rbp = next;
    }
    result.stop = PANIC_TRACE_END;
    return result;
}

const char *panic_trace_stop_name(panic_trace_stop_t stop) {
    switch (stop) {
        case PANIC_TRACE_END: return "END";
        case PANIC_TRACE_UNAVAILABLE: return "UNAVAILABLE";
        case PANIC_TRACE_BAD_FRAME: return "BAD_FRAME";
        case PANIC_TRACE_BAD_RETURN: return "BAD_RETURN";
        case PANIC_TRACE_LIMIT: return "LIMIT";
        default: return "UNKNOWN";
    }
}
