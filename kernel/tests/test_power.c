#include "power.h"
#include <stdio.h>
#include <string.h>

/* power.c also contains the kernel-only wrappers; satisfy their links. */
void serial_write(const char *text) { (void)text; }
void keyboard_reboot(void) {}

static int failures;

static void expect(const char *name, int ok) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

typedef struct {
    uint16_t port;
    uint8_t width;
    uint16_t value;
} write_record_t;

typedef struct {
    write_record_t records[8];
    unsigned count;
} write_log_t;

static void record_write(
    void *context,
    uint16_t port,
    uint8_t width,
    uint16_t value
) {
    write_log_t *log = context;
    if (log->count < 8u) {
        log->records[log->count].port = port;
        log->records[log->count].width = width;
        log->records[log->count].value = value;
    }
    ++log->count;
}

static acpi_platform_info_t acpi_fixture(void) {
    acpi_platform_info_t info;
    memset(&info, 0, sizeof(info));
    info.power.found = 1;
    info.power.pm1a_control_block = 0x604u;
    info.power.pm1_control_length = 2;
    info.power.s5_valid = 1;
    info.power.s5_sleep_type_a = 0;
    info.power.s5_sleep_type_b = 0;
    info.power.reset_supported = 1;
    info.power.reset_register_address = 0xcf9u;
    info.power.reset_value = 0x06u;
    return info;
}

static void test_platform_mapping(void) {
    acpi_platform_info_t info = acpi_fixture();
    power_platform_t platform;

    expect("map FADT power fields",
           power_platform_from_acpi(&info, &platform));
    expect("PM1a block", platform.pm1a_control_block == 0x604u);
    expect("PM1 length", platform.pm1_control_length == 2);
    expect("S5 marked valid", platform.s5_valid == 1);
    expect("ACPI reset mapped",
           platform.reset_supported == 1 &&
           platform.reset_port == 0xcf9u &&
           platform.reset_value == 0x06u);

    expect("missing ACPI rejected",
           !power_platform_from_acpi(NULL, &platform));
    expect("missing output rejected",
           !power_platform_from_acpi(&info, NULL));

    info.power.reset_register_address = 0x10000u;
    expect("wide reset address ignored",
           power_platform_from_acpi(&info, &platform) &&
           !platform.reset_supported);
}

static void test_s5_sequence(void) {
    acpi_platform_info_t info = acpi_fixture();
    power_platform_t platform;
    write_log_t log = {0};

    expect("fixture mapping", power_platform_from_acpi(&info, &platform));
    expect("S5 zero value", power_sleep_control_value(0) == 0);
    expect("S5 type five value",
           power_sleep_control_value(5) == (5u << 10));

    expect("sleep request",
           power_request_sleep(&platform, record_write, &log) == POWER_OK);
    expect("two writes without PM1b", log.count == 2);
    expect("prepare value", log.records[0].value == 0);
    expect("enable value", log.records[1].value == POWER_SLP_ENABLE);
    expect("write ports and width",
           log.records[0].port == 0x604u &&
           log.records[1].port == 0x604u &&
           log.records[0].width == 2u &&
           log.records[1].width == 2u);

    info.power.pm1b_control_block = 0x605u;
    info.power.s5_sleep_type_a = 5;
    info.power.s5_sleep_type_b = 7;
    memset(&log, 0, sizeof(log));
    expect("fixture mapping with PM1b",
           power_platform_from_acpi(&info, &platform));
    expect("sleep request with PM1b",
           power_request_sleep(&platform, record_write, &log) == POWER_OK);
    expect("four writes with PM1b", log.count == 4);
    expect("PM1b prepare", log.records[1].port == 0x605u &&
           log.records[1].value == (7u << 10));
    expect("PM1a enable", log.records[2].port == 0x604u &&
           log.records[2].value == (5u << 10) + POWER_SLP_ENABLE);
    expect("PM1b enable", log.records[3].port == 0x605u &&
           log.records[3].value == (7u << 10) + POWER_SLP_ENABLE);
}

static void test_reset_sequence(void) {
    acpi_platform_info_t info = acpi_fixture();
    power_platform_t platform;
    write_log_t log = {0};

    expect("fixture mapping", power_platform_from_acpi(&info, &platform));
    expect("reset request",
           power_request_reset(&platform, record_write, &log) == POWER_OK);
    expect("one reset write", log.count == 1);
    expect("reset port and value",
           log.records[0].port == 0xcf9u &&
           log.records[0].width == 1u &&
           log.records[0].value == 0x06u);

    platform.reset_supported = 0;
    memset(&log, 0, sizeof(log));
    expect("unsupported reset status",
           power_request_reset(&platform, record_write, &log) ==
               POWER_RESET_UNSUPPORTED);
    expect("unsupported reset writes nothing", log.count == 0);
}

static void test_negative_cases(void) {
    power_platform_t platform;
    write_log_t log = {0};
    memset(&platform, 0, sizeof(platform));

    expect("sleep without S5",
           power_request_sleep(&platform, record_write, &log) ==
               POWER_NO_ACPI);
    platform.s5_valid = 1;
    expect("sleep without PM1",
           power_request_sleep(&platform, record_write, &log) ==
               POWER_NO_PM1);
    expect("sleep bad argument",
           power_request_sleep(NULL, record_write, &log) ==
               POWER_BAD_ARGUMENT);
    expect("reset bad argument",
           power_request_reset(NULL, record_write, &log) ==
               POWER_BAD_ARGUMENT);
    expect("no reset writes", log.count == 0);
}

int main(void) {
    test_platform_mapping();
    test_s5_sequence();
    test_reset_sequence();
    test_negative_cases();

    for (int status = POWER_OK; status <= POWER_RESET_UNSUPPORTED; ++status) {
        expect("power status string",
               power_status_string((power_status_t)status) != NULL);
    }
    expect("unknown power status string",
           power_status_string((power_status_t)999) != NULL);

    if (failures) return 1;
    puts("ACPI power manager tests passed");
    return 0;
}
