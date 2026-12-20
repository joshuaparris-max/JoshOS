#include "input_repeat.h"
#include <stddef.h>

static uint64_t ticks_for_ms(
    uint64_t ticks_per_second,
    uint32_t milliseconds
) {
    uint64_t ticks = ticks_per_second * (uint64_t)milliseconds / 1000u;
    return ticks != 0 ? ticks : 1u;
}

static int is_modifier_key(uint16_t code) {
    uint16_t base = (uint16_t)(code & 0xffu);
    return base == 0x1du || base == 0x2au || base == 0x38u;
}

void input_repeat_init(
    input_repeat_state_t *state,
    uint64_t ticks_per_second,
    uint32_t delay_ms,
    uint32_t interval_ms
) {
    if (!state) return;
    state->delay_ticks = ticks_for_ms(ticks_per_second, delay_ms);
    state->interval_ticks = ticks_for_ms(ticks_per_second, interval_ms);
    state->next_tick = 0;
    state->code = 0;
    state->modifiers = 0;
    state->active = 0;
    state->character = 0;
}

void input_repeat_handle_key(
    input_repeat_state_t *state,
    const input_event_t *event,
    uint64_t now_tick
) {
    if (!state || !event || event->type != INPUT_EVENT_KEY) return;
    if (event->repeat) return;

    state->modifiers = event->modifiers;

    if (event->pressed) {
        if (event->character != 0) {
            state->active = 1;
            state->code = event->code;
            state->character = event->character;
            state->modifiers = event->modifiers;
            state->next_tick = now_tick + state->delay_ticks;
        } else if (!is_modifier_key(event->code)) {
            state->active = 0;
        }
        return;
    }

    if (state->active && state->code == event->code) {
        state->active = 0;
    }
}

int input_repeat_advance(
    input_repeat_state_t *state,
    uint64_t now_tick,
    input_event_t *event_out
) {
    if (!state || !event_out || !state->active) return 0;
    if (now_tick < state->next_tick) return 0;

    input_event_t repeat;
    repeat.type = INPUT_EVENT_KEY;
    repeat.code = state->code;
    repeat.modifiers = state->modifiers;
    repeat.value_x = 0;
    repeat.value_y = 0;
    repeat.pressed = 1;
    repeat.repeat = 1;
    repeat.buttons = 0;
    repeat.character = state->character;
    *event_out = repeat;

    state->next_tick = now_tick + state->interval_ticks;
    return 1;
}
