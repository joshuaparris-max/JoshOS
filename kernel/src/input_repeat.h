#ifndef JOSHOS_INPUT_REPEAT_H
#define JOSHOS_INPUT_REPEAT_H

#include "input.h"
#include <stdint.h>

typedef struct {
    uint64_t delay_ticks;
    uint64_t interval_ticks;
    uint64_t next_tick;
    uint16_t code;
    uint16_t modifiers;
    uint8_t active;
    char character;
} input_repeat_state_t;

void input_repeat_init(
    input_repeat_state_t *state,
    uint64_t ticks_per_second,
    uint32_t delay_ms,
    uint32_t interval_ms
);
void input_repeat_handle_key(
    input_repeat_state_t *state,
    const input_event_t *event,
    uint64_t now_tick
);
int input_repeat_advance(
    input_repeat_state_t *state,
    uint64_t now_tick,
    input_event_t *event_out
);

#endif
