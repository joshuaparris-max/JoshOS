#include "user_copy.h"
#include "paging.h"
#include "cpu.h"
#define CR3_ADDRESS_MASK UINT64_C(0x000ffffffffff000)

int user_copy_range(uint64_t address, uint64_t length, int writable) {
    if (length == 0) return 1;
    return paging_user_range_accessible(cpu_read_cr3() & CR3_ADDRESS_MASK,
                                       address, length, writable);
}

int user_copy_from(void *buffer, uint64_t address, uint64_t length) {
    if (length == 0) return 1;
    if (!buffer || !user_copy_range(address, length, 0)) return 0;
    uint8_t *out = buffer;
    const uint8_t *in = (const uint8_t *)(uintptr_t)address;
    for (uint64_t i = 0; i < length; ++i) out[i] = in[i];
    return 1;
}

int user_copy_to(uint64_t address, const void *buffer, uint64_t length) {
    if (length == 0) return 1;
    if (!buffer || !user_copy_range(address, length, 1)) return 0;
    uint8_t *out = (uint8_t *)(uintptr_t)address;
    const uint8_t *in = buffer;
    for (uint64_t i = 0; i < length; ++i) out[i] = in[i];
    return 1;
}
