#include "input_repeat.h"
#include <stdio.h>
#include <string.h>

static int failures;

static void expect(const char *name, int ok) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static input_event_t key_event(
    uint16_t code,
    char character,
    int pressed,
    uint16_t modifiers
) {
    input_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = INPUT_EVENT_KEY;
    event.code = code;
    event.character = character;
    event.pressed = pressed ? 1u : 0u;
    event.modifiers = modifiers;
    return event;
}

int main(void) {
    input_repeat_state_t state;
    input_event_t out;
    input_repeat_init(&state, 100u, 500u, 50u);

    input_event_t a_down = key_event(0x1eu, 'a', 1, 0);
    input_event_t a_up = key_event(0x1eu, 0, 0, 0);
    input_repeat_handle_key(&state, &a_down, 100u);
    expect("before delay", !input_repeat_advance(&state, 149u, &out));
    expect("first repeat", input_repeat_advance(&state, 150u, &out));
    expect("repeat payload",
           out.type == INPUT_EVENT_KEY &&
           out.code == 0x1eu && out.character == 'a' &&
           out.pressed == 1 && out.repeat == 1);
    expect("before next interval",
           !input_repeat_advance(&state, 154u, &out));
    expect("second repeat", input_repeat_advance(&state, 155u, &out));
    input_repeat_handle_key(&state, &a_up, 160u);
    expect("release stops repeat",
           !input_repeat_advance(&state, 300u, &out));

    input_repeat_init(&state, 100u, 500u, 50u);
    input_repeat_handle_key(&state, &a_down, 0u);
    input_event_t shift_down =
        key_event(0x2au, 0, 1, INPUT_MOD_SHIFT);
    input_repeat_handle_key(&state, &shift_down, 10u);
    expect("repeat uses live modifiers",
           input_repeat_advance(&state, 50u, &out) &&
           out.modifiers == INPUT_MOD_SHIFT);

    input_repeat_init(&state, 100u, 500u, 50u);
    input_repeat_handle_key(&state, &a_down, 0u);
    input_event_t arrow_down = key_event(0x148u, 0, 1, 0);
    input_repeat_handle_key(&state, &arrow_down, 10u);
    expect("non-character key cancels repeat",
           !input_repeat_advance(&state, 60u, &out));

    input_repeat_init(&state, 100u, 500u, 50u);
    input_repeat_handle_key(&state, &a_down, 0u);
    input_event_t generated = a_down;
    generated.repeat = 1;
    input_repeat_handle_key(&state, &generated, 5u);
    expect("generated repeat does not reset timer",
           input_repeat_advance(&state, 50u, &out));

    expect("null init safe",
           (input_repeat_init(NULL, 100u, 500u, 50u), 1));
    expect("null advance",
           !input_repeat_advance(NULL, 10u, &out) &&
           !input_repeat_advance(&state, 10u, NULL));

    if (failures) return 1;
    puts("input repeat tests passed");
    return 0;
}
