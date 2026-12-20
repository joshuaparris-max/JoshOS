#include "build_identity.h"
#include "userspace.h"
#include "gdt.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "syscall.h"
#include "user_elf.h"
#include <stdint.h>

#define USER_CODE_BASE UINT64_C(0x0000400000400000)
#define USER_STACK_BASE UINT64_C(0x00007fffffffd000)
#define USER_STACK_TOP  (USER_STACK_BASE + PMM_PAGE_SIZE)
#define USER_KERNEL_STACK_SIZE 16384u

extern const uint8_t user_elf_probe_start[];
extern const uint8_t user_elf_probe_end[];
extern __attribute__((noreturn))
void user_enter(uint64_t root_phys, uint64_t entry, uint64_t stack_top);



static void zero_page(void *page) {
    uint64_t *words = (uint64_t *)page;
    for (uint32_t i = 0; i < PMM_PAGE_SIZE / sizeof(uint64_t); ++i) words[i] = 0;
}

/* The bootstrap currently supports one executable page and one stack page.
 * Validate the complete embedded ELF before preparing or mapping any bytes.
 * This deliberately does not claim a general multi-segment process loader. */
static int load_elf_probe(uint64_t physical, uint64_t *entry_out) {
    size_t size = (size_t)(user_elf_probe_end - user_elf_probe_start);
    user_elf_plan_t plan;
    if (user_elf_validate(user_elf_probe_start, size, &plan) != USER_ELF_OK ||
        plan.segment_count != 1 || plan.virtual_min != USER_CODE_BASE ||
        plan.virtual_max > USER_CODE_BASE + PMM_PAGE_SIZE) return 0;
    void *destination = paging_direct_pointer(physical);
    uint32_t flags = 0;
    if (!destination ||
        user_elf_prepare_page(user_elf_probe_start, size, USER_CODE_BASE,
                              destination, PMM_PAGE_SIZE, &flags) != USER_ELF_OK ||
        flags != (USER_ELF_PF_R | USER_ELF_PF_X)) return 0;
    *entry_out = plan.entry;
    return 1;
}

__attribute__((noreturn)) void userspace_ring3_self_test(void) {
    paging_address_space_t space = {0};
    if (paging_create_user_address_space(&space) != PAGING_OK) {
        serial_write("JOSHOS_ERROR_USER_ADDRESS_SPACE\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    uint64_t code_phys = pmm_alloc_frame();
    uint64_t stack_phys = pmm_alloc_frame();
    if (code_phys == UINT64_MAX || stack_phys == UINT64_MAX) {
        serial_write("JOSHOS_ERROR_USER_FRAMES\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    uint64_t entry = 0;
    if (!load_elf_probe(code_phys, &entry)) {
        serial_write("JOSHOS_ERROR_USER_IMAGE_COPY\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    serial_write("JOSHOS_USER_ELF_LOADED\n");
    serial_write("JOSHOS_USERSPACE_SOURCE=" JOSH_SOURCE_REVISION ":embedded-elf-probe-v1\n");
    void *stack_page = paging_direct_pointer(stack_phys);
    if (!stack_page) {
        serial_write("JOSHOS_ERROR_USER_STACK_ACCESS\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    zero_page(stack_page);

    if (paging_map_user_page(&space, USER_CODE_BASE, code_phys, 0, 1) != PAGING_OK ||
        paging_map_user_page(&space, USER_STACK_BASE, stack_phys, 1, 0) != PAGING_OK) {
        serial_write("JOSHOS_ERROR_USER_PAGE_MAP\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    paging_mapping_t code_mapping;
    paging_mapping_t stack_mapping;
    if (!paging_query_address_space(&space, USER_CODE_BASE, &code_mapping) ||
        !paging_query_address_space(&space, USER_STACK_BASE, &stack_mapping) ||
        !code_mapping.present || !code_mapping.user ||
        code_mapping.writable || !code_mapping.executable ||
        !stack_mapping.present || !stack_mapping.user ||
        !stack_mapping.writable || stack_mapping.executable) {
        serial_write("JOSHOS_ERROR_USER_PERMISSIONS\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("JOSHOS_USER_PAGING_OK\n");

    uint64_t kernel_stack_base;
    if (paging_alloc_guarded_stack(USER_KERNEL_STACK_SIZE / 4096u, &kernel_stack_base) != PAGING_OK ||
        !paging_verify_guarded_stack(kernel_stack_base, USER_KERNEL_STACK_SIZE / 4096u)) {
        serial_write("JOSHOS_ERROR_USER_KERNEL_STACK\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("JOSHOS_GUARDED_USER_KERNEL_STACK_OK\n");
    uintptr_t kernel_stack_top = (uintptr_t)(kernel_stack_base + USER_KERNEL_STACK_SIZE);
    kernel_stack_top &= ~(uintptr_t)0x0fu;
    gdt_set_kernel_stack((uint64_t)kernel_stack_top);

    serial_write("JOSHOS_RING3_ENTER\n");
    syscall_enable_boot_probe(space.root_phys);
    user_enter(space.root_phys, entry, USER_STACK_TOP);
}
