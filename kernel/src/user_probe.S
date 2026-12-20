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

    movq $3, %rax
    int $0x80
    testq %rax, %rax
    jz 1f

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
user_probe_end:
user_elf_probe_end:

.section .note.GNU-stack,"",@progbits
