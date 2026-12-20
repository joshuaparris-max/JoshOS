#ifndef JOSHOS_BOOT_INTERNAL_H
#define JOSHOS_BOOT_INTERNAL_H

#include "boot.h"
#include "josh_boot_protocol.h"

/* ABI 0.1 compatibility policy: bits 0–15 are optional extensions
 * except the baseline mandatory flags; bits 16–31 are required capabilities.
 * No extended required capabilities are implemented by this consumer. */
#define JOSH_BOOT_REQUIRED_EXTENSION_MASK UINT32_C(0xffff0000)
#define JOSH_BOOT_PHYSICAL_LIMIT UINT64_C(0x100000000)


boot_status_t boot_limine_context_init(boot_context_t *context);
boot_status_t boot_josh_context_init(boot_context_t *context, const JoshBootInfo *info, uint64_t accessible_limit);

#endif
