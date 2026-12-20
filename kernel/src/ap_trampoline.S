.section .rodata.ap_trampoline,"a",@progbits
.balign 16
.global ap_trampoline_start,ap_trampoline_end,ap_trampoline_gdtr,ap_trampoline_gdt
.global ap_trampoline_far32,ap_trampoline_far64,ap_trampoline_pm,ap_trampoline_lm
.global ap_trampoline_cr3,ap_trampoline_stack,ap_trampoline_entry,ap_trampoline_index
.code16
ap_trampoline_start:
    cli
    cld
    movw %cs, %ax
    movw %ax, %ds
    movzwl %ax, %ebx
    shll $4, %ebx
    lgdtl (ap_trampoline_gdtr-ap_trampoline_start)
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmpl *(ap_trampoline_far32-ap_trampoline_start)
.code32
ap_trampoline_pm:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movl %cr4, %eax
    orl $0x20, %eax
    movl %eax, %cr4
    movl (ap_trampoline_cr3-ap_trampoline_start)(%ebx), %eax
    movl %eax, %cr3
    movl $0xc0000080, %ecx
    rdmsr
    orl $0x900, %eax
    wrmsr
    movl %cr0, %eax
    andl $0x9fffffff, %eax
    orl $0x80010000, %eax
    movl %eax, %cr0
    ljmpl *(ap_trampoline_far64-ap_trampoline_start)(%ebx)
.code64
ap_trampoline_lm:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    movq ap_trampoline_stack(%rip), %rsp
    andq $-16, %rsp
    xorq %rbp, %rbp
    movl ap_trampoline_index(%rip), %edi
    movq ap_trampoline_entry(%rip), %rax
    call *%rax
1:  cli
    hlt
    jmp 1b
.balign 8
ap_trampoline_gdt:
    /* Accessed bits preset: the bootstrap page is RX when paging enables. */
    .quad 0, 0x00209b0000000000, 0x0000930000000000, 0x00cf9b000000ffff
ap_trampoline_gdtr:
    .word 31
    .long 0
ap_trampoline_far32:
    .long 0
    .word 0x18
ap_trampoline_far64:
    .long 0
    .word 0x08
.balign 8
ap_trampoline_cr3: .long 0
ap_trampoline_index: .long 0
ap_trampoline_stack: .quad 0
ap_trampoline_entry: .quad 0
ap_trampoline_end:
.code64
.section .note.GNU-stack,"",@progbits
