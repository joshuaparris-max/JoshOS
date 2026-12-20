#include "mouse.h"
#include "apic.h"
#include "input.h"
#include "interrupts.h"
#include "io.h"
#include "mouse_decode.h"

#define PS2_DATA 0x60u
#define PS2_STATUS_COMMAND 0x64u
#define PS2_STATUS_OUTPUT_FULL 0x01u
#define PS2_STATUS_INPUT_FULL 0x02u
#define PS2_STATUS_AUX_DATA 0x20u
#define PS2_COMMAND_READ_CONFIG 0x20u
#define PS2_COMMAND_WRITE_CONFIG 0x60u
#define PS2_COMMAND_ENABLE_AUX 0xA8u
#define PS2_COMMAND_WRITE_AUX 0xD4u
#define PS2_CONFIG_IRQ1 0x01u
#define PS2_CONFIG_IRQ12 0x02u
#define PS2_CONFIG_DISABLE_MOUSE 0x20u
#define PS2_MOUSE_ACK 0xFAu
#define PS2_MOUSE_SET_DEFAULTS 0xF6u
#define PS2_MOUSE_ENABLE_REPORTING 0xF4u
#define MOUSE_VECTOR 44u
#define PS2_WAIT_LIMIT 100000u

static mouse_decode_state_t decode_state;
static uint64_t irq_count;

static int wait_input_empty(void) {
    for (uint32_t i = 0; i < PS2_WAIT_LIMIT; ++i) {
        if ((inb(PS2_STATUS_COMMAND) & PS2_STATUS_INPUT_FULL) == 0) {
            return 1;
        }
        __asm__ volatile ("pause");
    }
    return 0;
}

static int wait_output_full(void) {
    for (uint32_t i = 0; i < PS2_WAIT_LIMIT; ++i) {
        if ((inb(PS2_STATUS_COMMAND) & PS2_STATUS_OUTPUT_FULL) != 0) {
            return 1;
        }
        __asm__ volatile ("pause");
    }
    return 0;
}

static void drain_output(void) {
    for (uint32_t i = 0; i < 32u; ++i) {
        if ((inb(PS2_STATUS_COMMAND) & PS2_STATUS_OUTPUT_FULL) == 0) {
            return;
        }
        (void)inb(PS2_DATA);
    }
}

static int mouse_command(uint8_t command) {
    if (!wait_input_empty()) return 0;
    outb(PS2_STATUS_COMMAND, PS2_COMMAND_WRITE_AUX);
    if (!wait_input_empty()) return 0;
    outb(PS2_DATA, command);
    if (!wait_output_full()) return 0;
    return inb(PS2_DATA) == PS2_MOUSE_ACK;
}

static void mouse_interrupt(uint8_t vector, void *context) {
    (void)vector;
    (void)context;

    uint8_t status = inb(PS2_STATUS_COMMAND);
    if ((status & PS2_STATUS_OUTPUT_FULL) == 0) return;
    if ((status & PS2_STATUS_AUX_DATA) == 0) return;

    uint8_t byte = inb(PS2_DATA);
    input_event_t events[MOUSE_MAX_PACKET_EVENTS];
    size_t event_count = 0;
    if (mouse_decode_byte(
            &decode_state, byte, events,
            MOUSE_MAX_PACKET_EVENTS, &event_count)) {
        for (size_t i = 0; i < event_count; ++i) {
            (void)input_push_isr(&events[i]);
        }
    }
    __atomic_add_fetch(&irq_count, 1u, __ATOMIC_RELAXED);
}

mouse_status_t mouse_init(void) {
    mouse_decode_reset(&decode_state);
    __atomic_store_n(&irq_count, 0, __ATOMIC_RELAXED);
    drain_output();

    if (!wait_input_empty()) return MOUSE_CONTROLLER_TIMEOUT;
    outb(PS2_STATUS_COMMAND, PS2_COMMAND_ENABLE_AUX);

    if (!wait_input_empty()) return MOUSE_CONTROLLER_TIMEOUT;
    outb(PS2_STATUS_COMMAND, PS2_COMMAND_READ_CONFIG);
    if (!wait_output_full()) return MOUSE_CONTROLLER_TIMEOUT;

    uint8_t config = inb(PS2_DATA);
    config |= PS2_CONFIG_IRQ1 | PS2_CONFIG_IRQ12;
    config &= (uint8_t)~PS2_CONFIG_DISABLE_MOUSE;

    if (!wait_input_empty()) return MOUSE_CONTROLLER_TIMEOUT;
    outb(PS2_STATUS_COMMAND, PS2_COMMAND_WRITE_CONFIG);
    if (!wait_input_empty()) return MOUSE_CONTROLLER_TIMEOUT;
    outb(PS2_DATA, config);

    if (!mouse_command(PS2_MOUSE_SET_DEFAULTS)) {
        return MOUSE_NOT_PRESENT;
    }
    if (!mouse_command(PS2_MOUSE_ENABLE_REPORTING)) {
        return MOUSE_NOT_PRESENT;
    }

    if (!interrupts_register_handler(
            MOUSE_VECTOR, mouse_interrupt, 0)) {
        return MOUSE_INTERRUPT_SETUP_FAILED;
    }

    apic_status_t route =
        apic_route_isa_irq(12, MOUSE_VECTOR, 0);
    if (route != APIC_OK) return MOUSE_ROUTE_FAILED;

    return MOUSE_OK;
}

uint64_t mouse_interrupt_count(void) {
    return __atomic_load_n(&irq_count, __ATOMIC_RELAXED);
}

const char *mouse_status_string(mouse_status_t status) {
    switch (status) {
        case MOUSE_OK: return "ok";
        case MOUSE_CONTROLLER_TIMEOUT: return "PS2 controller timeout";
        case MOUSE_NOT_PRESENT: return "PS2 mouse not present";
        case MOUSE_INTERRUPT_SETUP_FAILED: return "mouse interrupt setup failed";
        case MOUSE_ROUTE_FAILED: return "mouse IOAPIC route failed";
        default: return "unknown mouse error";
    }
}
