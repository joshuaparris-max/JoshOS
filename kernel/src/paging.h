#ifndef JOSHOS_PAGING_H
#define JOSHOS_PAGING_H

#include "boot.h"
#include <stdint.h>

typedef enum {
    PAGING_OK = 0,
    PAGING_BAD_ARGUMENT,
    PAGING_NO_MEMORY,
    PAGING_UNSUPPORTED_LAYOUT,
    PAGING_MAPPING_CONFLICT,
    PAGING_WINDOW_EXHAUSTED
} paging_status_t;

typedef struct {
    uint64_t root_phys;
} paging_address_space_t;

typedef struct {
    uint64_t physical_address;
    uint8_t present;
    uint8_t writable;
    uint8_t executable;
    uint8_t huge;
    uint8_t cache_disabled;
    uint8_t user;
} paging_mapping_t;

paging_status_t paging_init(const boot_context_t *boot, uint64_t *root_phys_out);
__attribute__((noreturn))
void paging_activate(uint64_t root_phys, void (*continuation)(void));

const paging_address_space_t *paging_kernel_address_space(void);
uint64_t paging_current_root(void);
paging_status_t paging_activate_address_space(uint64_t root_phys);
int paging_query(uint64_t virtual_address, paging_mapping_t *mapping);
int paging_verify_kernel_layout(void);

/* Caller zero-initializes the handle; mapped leaf frames remain caller-owned.
 * Destroy only inactive spaces. Shared supervisor mappings are not reclaimed. */
paging_status_t paging_destroy_user_address_space(paging_address_space_t *space);
int paging_address_space_self_test(void);
paging_status_t paging_alloc_guarded_stack(uint32_t pages, uint64_t *base_out);
int paging_verify_guarded_stack(uint64_t base, uint32_t pages);
uint64_t paging_find_ap_bootstrap_page(void);
paging_status_t paging_ap_bootstrap_mapping(uint64_t phys, int executable);
void paging_release_ap_bootstrap_mapping(uint64_t phys);

paging_status_t paging_create_user_address_space(paging_address_space_t *space_out);
paging_status_t paging_map_user_page(const paging_address_space_t *space,
                                     uint64_t virtual_address,
                                     uint64_t physical_address,
                                     int writable,
                                     int executable);
int paging_query_address_space(const paging_address_space_t *space,
                               uint64_t virtual_address,
                               paging_mapping_t *mapping);
int paging_user_range_accessible(uint64_t root_phys,
                                 uint64_t address,
                                 uint64_t length,
                                 int writable);

void *paging_direct_pointer(uint64_t physical_address);
void *paging_map_mmio(uint64_t physical_address, uint64_t size);
void *paging_temp_map(uint64_t physical_address);
void paging_temp_unmap(void);

const char *paging_status_string(paging_status_t status);

#endif
