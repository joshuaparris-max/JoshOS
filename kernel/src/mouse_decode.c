#include "mouse_decode.h"
#include <stddef.h>

static void emit_event(
    input_event_t *events,
    size_t capacity,
    size_t *count,
    const input_event_t *event
) {
    if (*count < capacity) events[(*count)++] = *event;
}

void mouse_decode_reset(mouse_decode_state_t *state) {
    if (!state) return;
    state->packet[0] = 0;
    state->packet[1] = 0;
    state->packet[2] = 0;
    state->index = 0;
    state->buttons = 0;
    state->packets = 0;
    state->overflows = 0;
}

int mouse_decode_byte(
    mouse_decode_state_t *state,
    uint8_t byte,
    input_event_t *events,
    size_t capacity,
    size_t *event_count_out
) {
    if (!state || !event_count_out) return 0;
    *event_count_out = 0;

    if (state->index == 0 && (byte & 0x08u) == 0) {
        return 0;
    }

    state->packet[state->index++] = byte;
    if (state->index < 3u) return 0;
    state->index = 0;

    uint8_t flags = state->packet[0];
    int32_t delta_x = (int8_t)state->packet[1];
    int32_t delta_y = (int8_t)state->packet[2];
    if ((flags & 0x40u) != 0) {
        ++state->overflows;
        delta_x = 0;
    }
    if ((flags & 0x80u) != 0) {
        ++state->overflows;
        delta_y = 0;
    }

    uint8_t buttons = flags & 0x07u;
    int32_t screen_y = -delta_y;

    if (delta_x != 0 || screen_y != 0) {
        input_event_t move;
        move.type = INPUT_EVENT_POINTER;
        move.code = INPUT_POINTER_MOVE;
        move.modifiers = 0;
        move.value_x = delta_x;
        move.value_y = screen_y;
        move.pressed = 0;
        move.repeat = 0;
        move.buttons = buttons;
        move.character = 0;
        emit_event(events, capacity, event_count_out, &move);
    }

    uint8_t changed = (uint8_t)(buttons ^ state->buttons);
    if ((changed & INPUT_BUTTON_LEFT) != 0) {
        input_event_t button;
        button.type = INPUT_EVENT_POINTER;
        button.code = INPUT_POINTER_BUTTON_LEFT;
        button.modifiers = 0;
        button.value_x = 0;
        button.value_y = 0;
        button.pressed = (buttons & INPUT_BUTTON_LEFT) != 0;
        button.repeat = 0;
        button.buttons = buttons;
        button.character = 0;
        emit_event(events, capacity, event_count_out, &button);
    }
    if ((changed & INPUT_BUTTON_RIGHT) != 0) {
        input_event_t button;
        button.type = INPUT_EVENT_POINTER;
        button.code = INPUT_POINTER_BUTTON_RIGHT;
        button.modifiers = 0;
        button.value_x = 0;
        button.value_y = 0;
        button.pressed = (buttons & INPUT_BUTTON_RIGHT) != 0;
        button.repeat = 0;
        button.buttons = buttons;
        button.character = 0;
        emit_event(events, capacity, event_count_out, &button);
    }
    if ((changed & INPUT_BUTTON_MIDDLE) != 0) {
        input_event_t button;
        button.type = INPUT_EVENT_POINTER;
        button.code = INPUT_POINTER_BUTTON_MIDDLE;
        button.modifiers = 0;
        button.value_x = 0;
        button.value_y = 0;
        button.pressed = (buttons & INPUT_BUTTON_MIDDLE) != 0;
        button.repeat = 0;
        button.buttons = buttons;
        button.character = 0;
        emit_event(events, capacity, event_count_out, &button);
    }

    state->buttons = buttons;
    ++state->packets;
    return 1;
}
