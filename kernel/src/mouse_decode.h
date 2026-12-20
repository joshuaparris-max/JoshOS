#ifndef JOSHOS_MOUSE_DECODE_H
#define JOSHOS_MOUSE_DECODE_H

#include "input.h"
#include <stddef.h>
#include <stdint.h>

#define MOUSE_MAX_PACKET_EVENTS 4u

typedef struct {
    uint8_t packet[3];
    uint8_t index;
    uint8_t buttons;
    uint32_t packets;
    uint32_t overflows;
} mouse_decode_state_t;

void mouse_decode_reset(mouse_decode_state_t *state);
int mouse_decode_byte(
    mouse_decode_state_t *state,
    uint8_t byte,
    input_event_t *events,
    size_t capacity,
    size_t *event_count_out
);

#endif
