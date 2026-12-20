#ifndef JOSHOS_MOUSE_H
#define JOSHOS_MOUSE_H

#include <stdint.h>

typedef enum {
    MOUSE_OK = 0,
    MOUSE_CONTROLLER_TIMEOUT,
    MOUSE_NOT_PRESENT,
    MOUSE_INTERRUPT_SETUP_FAILED,
    MOUSE_ROUTE_FAILED
} mouse_status_t;

mouse_status_t mouse_init(void);
uint64_t mouse_interrupt_count(void);
const char *mouse_status_string(mouse_status_t status);

#endif
