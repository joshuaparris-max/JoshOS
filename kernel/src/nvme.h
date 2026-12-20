#ifndef JOSHOS_NVME_H
#define JOSHOS_NVME_H

#include "block.h"
#include "boot.h"
#include <stdint.h>

#define NVME_MAX_DISKS 1u

typedef enum {
    NVME_OK = 0,
    NVME_BAD_ARGUMENT,
    NVME_NO_CONTROLLER,
    NVME_NO_NAMESPACE,
    NVME_NO_MEMORY,
    NVME_MMIO_ERROR,
    NVME_TIMEOUT,
    NVME_IO_ERROR,
    NVME_UNSUPPORTED
} nvme_status_t;

nvme_status_t nvme_probe(const boot_context_t *boot);
uint32_t nvme_disk_count(void);
const block_device_t *nvme_disk(uint32_t index);
const char *nvme_status_string(nvme_status_t status);

#endif
