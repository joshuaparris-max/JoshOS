#ifndef JOSHOS_GDT_H
#define JOSHOS_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CODE_SELECTOR 0x08u
#define GDT_KERNEL_DATA_SELECTOR 0x10u
#define GDT_TSS_SELECTOR 0x18u
#define GDT_USER_DATA_SELECTOR 0x2Bu
#define GDT_USER_CODE_SELECTOR 0x33u
#define GDT_DOUBLE_FAULT_IST_INDEX 1u

int gdt_init(void);
int gdt_init_ap(uint32_t index, uint64_t stack_top, uint64_t fault_top);
int gdt_guard_exception_stack(void);
void gdt_set_kernel_stack(uint64_t rsp0);
uint64_t gdt_get_kernel_stack(void);

#endif
