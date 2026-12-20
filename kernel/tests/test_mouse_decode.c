#include "mouse_decode.h"
#include <stdio.h>

static int failures;

static void expect(const char *name, int ok) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static int feed_packet(
    mouse_decode_state_t *state,
    uint8_t first,
    int8_t x,
    int8_t y,
    input_event_t *events,
    size_t *count
) {
    expect("packet byte 0", !mouse_decode_byte(
        state, first, events, MOUSE_MAX_PACKET_EVENTS, count));
    expect("packet byte 1", !mouse_decode_byte(
        state, (uint8_t)x, events, MOUSE_MAX_PACKET_EVENTS, count));
    return mouse_decode_byte(
        state, (uint8_t)y, events, MOUSE_MAX_PACKET_EVENTS, count);
}

int main(void) {
    mouse_decode_state_t state;
    input_event_t events[MOUSE_MAX_PACKET_EVENTS];
    size_t count = 99;
    mouse_decode_reset(&state);

    expect("bad sync rejected", !mouse_decode_byte(
        &state, 0x00, events, MOUSE_MAX_PACKET_EVENTS, &count));
    expect("bad sync produces no events", count == 0);

    expect("left-button packet completes",
           feed_packet(&state, 0x09u, 5, 2, events, &count));
    expect("left-button packet events", count == 2);
    expect("move event",
           events[0].type == INPUT_EVENT_POINTER &&
           events[0].code == INPUT_POINTER_MOVE &&
           events[0].value_x == 5 &&
           events[0].value_y == -2 &&
           events[0].buttons == INPUT_BUTTON_LEFT);
    expect("left press event",
           events[1].type == INPUT_EVENT_POINTER &&
           events[1].code == INPUT_POINTER_BUTTON_LEFT &&
           events[1].pressed == 1 &&
           events[1].buttons == INPUT_BUTTON_LEFT);

    expect("right-button packet completes",
           feed_packet(&state, 0x3bu, -3, -4, events, &count));
    expect("right-button packet events", count == 2);
    expect("negative deltas and screen Y",
           events[0].value_x == -3 && events[0].value_y == 4);
    expect("right press event",
           events[1].code == INPUT_POINTER_BUTTON_RIGHT &&
           events[1].pressed == 1 &&
           events[1].buttons ==
               (INPUT_BUTTON_LEFT | INPUT_BUTTON_RIGHT));

    expect("button release packet completes",
           feed_packet(&state, 0x08u, 0, 0, events, &count));
    expect("two release events", count == 2);
    expect("left release event",
           events[0].code == INPUT_POINTER_BUTTON_LEFT &&
           events[0].pressed == 0 && events[0].buttons == 0);
    expect("right release event",
           events[1].code == INPUT_POINTER_BUTTON_RIGHT &&
           events[1].pressed == 0 && events[1].buttons == 0);

    expect("idle packet completes",
           feed_packet(&state, 0x08u, 0, 0, events, &count));
    expect("idle packet has no events", count == 0);
    expect("packet count", state.packets == 4);

    expect("overflow packet completes",
           feed_packet(&state, 0xc8u, 12, 34, events, &count));
    expect("overflow suppresses movement", count == 0);
    expect("overflow count", state.overflows == 2);
    expect("overflow packet count", state.packets == 5);

    expect("mid-packet malformed first byte rejected",
           !mouse_decode_byte(
               &state, 0x00u, events,
               MOUSE_MAX_PACKET_EVENTS, &count));

    if (failures) return 1;
    puts("PS/2 mouse decoder tests passed");
    return 0;
}
