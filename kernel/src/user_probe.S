.section .rodata.user_probe,"a",@progbits
.global user_elf_probe_start
.global user_elf_probe_end
.balign 8
user_elf_probe_start:
    # A complete ELF64 ET_EXEC image. The program header points to the
    # existing position-independent syscall probe, with a zero-filled BSS.
    .byte 0x7f, 0x45, 0x4c, 0x46, 2, 1, 1, 0
    .zero 8
    .short 2, 62
    .long 1
    .quad 0x0000400000400000
    .quad user_elf_probe_phdr-user_elf_probe_start
    .quad 0
    .long 0
    .short 64, 56, 1, 0, 0, 0
user_elf_probe_phdr:
    .long 1, 5
    .quad user_probe_start-user_elf_probe_start
    .quad 0x0000400000400000, 0
    .quad user_probe_end-user_probe_start
    .quad user_probe_end-user_probe_start+32
    .quad 1
user_probe_start:
    movq $1, %rax
    leaq user_probe_message(%rip), %rdi
    movq $(user_probe_message_end-user_probe_message), %rsi
    int $0x80

    cmpq $(user_probe_message_end-user_probe_message), %rax
    jne 1f

    # Whole-range rejection: null, supervisor/unmapped, wrap, and crossing
    # from the last mapped stack byte into an unmapped page.
    xorq %rdi, %rdi
    movq $1, %rsi
    movq $1, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movabsq $0x00007fffffffdfff, %rdi
    movq $2, %rsi
    movq $1, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movq $-1, %rdi
    movq $2, %rsi
    movq $1, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movq $-1, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movq $1, %rax
    leaq user_probe_copy_message(%rip), %rdi
    movq $(user_probe_copy_message_end-user_probe_copy_message), %rsi
    int $0x80
    cmpq $(user_probe_copy_message_end-user_probe_copy_message), %rax
    jne 1f

    movq $3, %rax
    int $0x80
    testq %rax, %rax
    jz 1f

#ifdef JOSHOS_RING3_INPUT_TEST
    subq $64, %rsp
    movq %rsp, %rdi
    movq $2, %rsi
    movq $4, %rax
    int $0x80
    cmpq $2, %rax
    jne 1f

    movq %rsp, %rdi
    cmpl $1, 0(%rdi)
    jne 1f
    cmpl $2, 20(%rdi)
    jne 1f

    movq $5, %rax
    int $0x80
    cmpq $2, %rax
    jne 1f

    movq %rsp, %rdi
    xorq %rsi, %rsi
    movq $4, %rax
    int $0x80
    testq %rax, %rax
    jne 1f

    movq $0x1000, %rdi
    movq $1, %rsi
    movq $4, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    # Copy-out must reject a read-only RX page and an incomplete range,
    # without consuming any queued input.
    leaq user_probe_message(%rip), %rdi
    movq $1, %rsi
    movq $4, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movabsq $0x00007fffffffdfff, %rdi
    movq $1, %rsi
    movq $4, %rax
    int $0x80
    cmpq $-1, %rax
    jne 1f

    movq %rsp, %rdi
    movq $1, %rsi
    movq $4, %rax
    int $0x80
    cmpq $1, %rax
    jne 1f

    leaq user_probe_input_message(%rip), %rdi
    movq $(user_probe_input_message_end-user_probe_input_message), %rsi
    movq $1, %rax
    int $0x80
    cmpq $(user_probe_input_message_end-user_probe_input_message), %rax
    jne 1f
#endif

    movq $2, %rax
    xorq %rdi, %rdi
    int $0x80
    ud2

1:
    movq $2, %rax
    movq $1, %rdi
    int $0x80
    ud2

user_probe_message:
    .ascii "JOSHOS_USERSPACE_HELLO\n"
user_probe_message_end:
user_probe_copy_message:
    .ascii "JOSHOS_USER_COPY_NEGATIVE_OK\n"
user_probe_copy_message_end:
#ifdef JOSHOS_RING3_INPUT_TEST
user_probe_input_message:
    .ascii "JOSHOS_USERSPACE_INPUT_OK\n"
user_probe_input_message_end:
#endif
user_probe_end:
user_elf_probe_end:

.section .note.GNU-stack,"",@progbits
