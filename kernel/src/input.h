#ifndef JOSHOS_INPUT_H
#define JOSHOS_INPUT_H

#include <stdint.h>

#define INPUT_QUEUE_CAPACITY 128u
#define INPUT_QUEUE_MAX_EVENTS (INPUT_QUEUE_CAPACITY - 1u)

typedef enum {
    INPUT_EVENT_NONE = 0,
    INPUT_EVENT_KEY = 1,
    INPUT_EVENT_POINTER = 2
} input_event_type_t;

#define INPUT_MOD_SHIFT (1u << 0)
#define INPUT_MOD_CTRL  (1u << 1)
#define INPUT_MOD_ALT   (1u << 2)

#define INPUT_BUTTON_LEFT   (1u << 0)
#define INPUT_BUTTON_RIGHT  (1u << 1)
#define INPUT_BUTTON_MIDDLE (1u << 2)

typedef enum {
    INPUT_POINTER_MOVE = 0,
    INPUT_POINTER_BUTTON_LEFT = 1,
    INPUT_POINTER_BUTTON_RIGHT = 2,
    INPUT_POINTER_BUTTON_MIDDLE = 3
} input_pointer_code_t;

typedef struct {
    input_event_type_t type;
    uint16_t code;
    uint16_t modifiers;
    int32_t value_x;
    int32_t value_y;
    uint8_t pressed;
    uint8_t repeat;
    uint8_t buttons;
    char character;
} input_event_t;

void input_reset(void);
int input_push_isr(const input_event_t *event);
int input_pop(input_event_t *event);
int input_pending(void);
uint64_t input_pop_batch(input_event_t *events, uint64_t capacity);
uint64_t input_dropped_events(void);

#endif
