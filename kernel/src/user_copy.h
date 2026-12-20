#ifndef JOSHOS_USER_COPY_H
#define JOSHOS_USER_COPY_H
#include <stdint.h>

/* Current address space only. Zero-byte copies are no-ops. The entire range
 * must be validated before any copy. No user pointer escapes the boundary.
 * Requires the current single-owner, non-preemptible address-space contract;
 * future concurrent unmapping or SMAP requires pinning / architecture hooks. */
int user_copy_range(uint64_t user_address, uint64_t length, int writable);
int user_copy_from(void *kernel_buffer, uint64_t user_address, uint64_t length);
int user_copy_to(uint64_t user_address, const void *kernel_buffer, uint64_t length);
#endif
