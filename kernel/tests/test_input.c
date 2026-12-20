#include "input.h"
#include <stdio.h>

static int failures;

static void expect(const char *name, int ok) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

int main(void) {
    input_reset();

    input_event_t event = {
        .type = INPUT_EVENT_KEY,
        .code = 0x1e,
        .modifiers = INPUT_MOD_SHIFT,
        .pressed = 1,
        .character = 'A'
    };
    expect("push", input_push_isr(&event));

    input_event_t out;
    expect("pop", input_pop(&out));
    expect("payload",
           out.type == INPUT_EVENT_KEY &&
           out.code == 0x1e &&
           out.modifiers == INPUT_MOD_SHIFT &&
           out.pressed == 1 &&
           out.character == 'A');
    expect("empty", !input_pop(&out));

    input_reset();
    input_event_t pointer = {
        .type = INPUT_EVENT_POINTER,
        .code = INPUT_POINTER_MOVE,
        .value_x = 7,
        .value_y = -3,
        .buttons = INPUT_BUTTON_LEFT
    };
    expect("pointer push", input_push_isr(&pointer));
    expect("pointer pop", input_pop(&out));
    expect("pointer payload",
           out.type == INPUT_EVENT_POINTER &&
           out.code == INPUT_POINTER_MOVE &&
           out.value_x == 7 && out.value_y == -3 &&
           out.buttons == INPUT_BUTTON_LEFT);

    input_reset();
    for (unsigned i = 0; i < 127; ++i) {
        event.code = (uint16_t)i;
        expect("fill queue", input_push_isr(&event));
    }
    expect("full queue rejects", !input_push_isr(&event));
    expect("drop counted", input_dropped_events() == 1);

    for (unsigned i = 0; i < 127; ++i) {
        expect("drain queue", input_pop(&out));
        expect("FIFO order", out.code == i);
    }
    expect("drained", !input_pop(&out));

    input_reset();
    for (unsigned i = 0; i < 5; ++i) {
        event.code = (uint16_t)i;
        expect("fill batch queue", input_push_isr(&event));
    }
    input_event_t batch[2];
    expect("batch bounded read", input_pop_batch(batch, 2) == 2);
    expect("batch FIFO first", batch[0].code == 0 && batch[1].code == 1);
    expect("batch next read", input_pop_batch(batch, 2) == 2);
    expect("batch FIFO second", batch[0].code == 2 && batch[1].code == 3);
    expect("batch partial read", input_pop_batch(batch, 2) == 1);
    expect("batch final event", batch[0].code == 4);
    expect("batch empty", input_pop_batch(batch, 2) == 0);
    expect("batch null buffer", input_pop_batch(NULL, 2) == 0);

    if (failures) return 1;
    puts("input queue tests passed");
    return 0;
}
