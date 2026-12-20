#ifndef JOSHOS_POWER_H
#define JOSHOS_POWER_H

#include "acpi.h"
#include <stdint.h>

#define POWER_SLP_TYP_SHIFT 10u
#define POWER_SLP_ENABLE (1u << 13)

typedef void (*power_io_write_fn)(
    void *context,
    uint16_t port,
    uint8_t width,
    uint16_t value
);

typedef struct {
    uint32_t pm1a_control_block;
    uint32_t pm1b_control_block;
    uint8_t pm1_control_length;
    uint8_t reset_supported;
    uint16_t reset_port;
    uint8_t reset_value;
    uint8_t s5_valid;
    uint8_t s5_sleep_type_a;
    uint8_t s5_sleep_type_b;
} power_platform_t;

typedef enum {
    POWER_OK = 0,
    POWER_BAD_ARGUMENT,
    POWER_NO_ACPI,
    POWER_NO_PM1,
    POWER_NO_RESET,
    POWER_RESET_UNSUPPORTED
} power_status_t;

int power_platform_from_acpi(
    const acpi_platform_info_t *info,
    power_platform_t *out
);
void power_init(const acpi_platform_info_t *info);
uint16_t power_sleep_control_value(uint8_t sleep_type);
power_status_t power_request_sleep(
    const power_platform_t *platform,
    power_io_write_fn write,
    void *context
);
power_status_t power_request_reset(
    const power_platform_t *platform,
    power_io_write_fn write,
    void *context
);
void power_off(void);
void power_reboot(void);
const char *power_status_string(power_status_t status);

#endif
