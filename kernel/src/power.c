#include "power.h"
#include "io.h"
#include "keyboard.h"
#include "serial.h"
#include <stddef.h>
#include <stdint.h>

static power_platform_t platform;

static void halt_forever(void) {
    for (;;) __asm__ volatile ("hlt");
}

static void io_write(
    void *context,
    uint16_t port,
    uint8_t width,
    uint16_t value
) {
    (void)context;
    if (width == 1u) {
        outb(port, (uint8_t)value);
    } else {
        outw(port, value);
    }
}

uint16_t power_sleep_control_value(uint8_t sleep_type) {
    return (uint16_t)(((uint16_t)(sleep_type & 7u)) << POWER_SLP_TYP_SHIFT);
}

int power_platform_from_acpi(
    const acpi_platform_info_t *info,
    power_platform_t *out
) {
    if (!out) return 0;
    for (size_t i = 0; i < sizeof(*out); ++i) {
        ((unsigned char *)out)[i] = 0;
    }
    if (!info || !info->power.found) return 0;

    if (info->power.pm1_control_length >= 2u &&
        info->power.pm1a_control_block >= 1u &&
        info->power.pm1a_control_block <= 0xffffu) {
        out->pm1a_control_block = info->power.pm1a_control_block;
        out->pm1_control_length = info->power.pm1_control_length;
        if (info->power.pm1b_control_block >= 1u &&
            info->power.pm1b_control_block <= 0xffffu) {
            out->pm1b_control_block = info->power.pm1b_control_block;
        }
    }
    if (info->power.s5_valid) {
        out->s5_valid = 1;
        out->s5_sleep_type_a = info->power.s5_sleep_type_a;
        out->s5_sleep_type_b = info->power.s5_sleep_type_b;
    }
    if (info->power.reset_supported &&
        info->power.reset_register_address >= 1u &&
        info->power.reset_register_address <= 0xffffu &&
        info->power.reset_value != 0) {
        out->reset_supported = 1;
        out->reset_port = (uint16_t)info->power.reset_register_address;
        out->reset_value = info->power.reset_value;
    }
    return 1;
}

void power_init(const acpi_platform_info_t *info) {
    (void)power_platform_from_acpi(info, &platform);
}

power_status_t power_request_sleep(
    const power_platform_t *candidate,
    power_io_write_fn write,
    void *context
) {
    if (!candidate || !write) return POWER_BAD_ARGUMENT;
    if (!candidate->s5_valid) return POWER_NO_ACPI;
    if (candidate->pm1a_control_block == 0 ||
        candidate->pm1_control_length < 2u) {
        return POWER_NO_PM1;
    }

    uint16_t a_value = power_sleep_control_value(candidate->s5_sleep_type_a);
    uint16_t b_value = power_sleep_control_value(candidate->s5_sleep_type_b);

    write(context, (uint16_t)candidate->pm1a_control_block, 2u, a_value);
    if (candidate->pm1b_control_block != 0) {
        write(context, (uint16_t)candidate->pm1b_control_block, 2u, b_value);
    }

    write(context, (uint16_t)candidate->pm1a_control_block, 2u,
          (uint16_t)(a_value | POWER_SLP_ENABLE));
    if (candidate->pm1b_control_block != 0) {
        write(context, (uint16_t)candidate->pm1b_control_block, 2u,
              (uint16_t)(b_value | POWER_SLP_ENABLE));
    }
    return POWER_OK;
}

power_status_t power_request_reset(
    const power_platform_t *candidate,
    power_io_write_fn write,
    void *context
) {
    if (!candidate || !write) return POWER_BAD_ARGUMENT;
    if (!candidate->reset_supported) return POWER_RESET_UNSUPPORTED;
    write(context, candidate->reset_port, 1u, candidate->reset_value);
    return POWER_OK;
}

void power_off(void) {
    serial_write("JOSHOS_POWEROFF_REQUEST\n");
    power_status_t status =
        power_request_sleep(&platform, io_write, 0);
    if (status != POWER_OK) {
        serial_write("JOSHOS_ERROR_POWEROFF\n");
        serial_write(power_status_string(status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_POWEROFF_SENT\n");
    halt_forever();
}

void power_reboot(void) {
    serial_write("JOSHOS_REBOOT_REQUEST\n");
    if (platform.reset_supported) {
        serial_write("JOSHOS_REBOOT_ACPI\n");
        if (power_request_reset(&platform, io_write, 0) == POWER_OK) {
            serial_write("JOSHOS_REBOOT_ACPI_SENT\n");
        }
    }

    serial_write("JOSHOS_REBOOT_FALLBACK\n");
    serial_write("JOSHOS_REBOOT_FALLBACK_SENT\n");
    keyboard_reboot();
}

const char *power_status_string(power_status_t status) {
    switch (status) {
        case POWER_OK: return "ok";
        case POWER_BAD_ARGUMENT: return "bad argument";
        case POWER_NO_ACPI: return "no ACPI S5 sleep type";
        case POWER_NO_PM1: return "no usable PM1 control block";
        case POWER_NO_RESET: return "no usable ACPI reset register";
        case POWER_RESET_UNSUPPORTED: return "ACPI reset register unavailable";
        default: return "unknown power error";
    }
}
