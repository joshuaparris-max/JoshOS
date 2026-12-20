.section .rodata.owned_elf,"a",@progbits
.global owned_elf_start
.global owned_elf_end
.balign 8
owned_elf_start:
    .byte 0x7f,0x45,0x4c,0x46,2,1,1,0
    .zero 8
    .short 2,62
    .long 1
    .quad 0x0000400000400000
    .quad owned_phdr-owned_elf_start
    .quad 0
    .long 0
    .short 64,56,2,0,0,0
owned_phdr:
    .long 1,5
    .quad owned_code-owned_elf_start
    .quad 0x0000400000400000,0
    .quad owned_code_end-owned_code,owned_code_end-owned_code
    .quad 1
    .long 1,6
    .quad owned_data-owned_elf_start
    .quad 0x0000400000402000,0
    .quad 8,4104
    .quad 1
owned_code:
    movabsq $0x0000400000402000,%r12
    cmpq $0x1234,(%r12)
    jne 9f
    cmpq $0,4096(%r12)
    jne 9f
    movq $0x5678,4096(%r12)
    /* No input grant in either process; even metadata is denied. */
    movq $5,%rax
    int $0x80
    cmpq $-1,%rax
    jne 9f
    /* A must be denied and B explicitly granted. The result is also
       cross-checked against the console grant below. */
    xorq %r13,%r13
    movq $6,%rax
    int $0x80
    cmpq $-1,%rax
    je 3f
    testq %rax,%rax
    jz 9f
    movq %rax,%r14
    movq $1,%r13
    xorq %rdi,%rdi
    leaq 16(%r12),%rsi
    movq $7,%rax
    int $0x80
    cmpq $24,%rax
    jne 9f
    cmpw $0xffff,16(%r12)
    je 9f
    cmpb $0,31(%r12)
    jne 9f
    movq %r14,%rdi
    leaq 16(%r12),%rsi
    movq $7,%rax
    int $0x80
    cmpq $-1,%rax
    jne 9f
    xorq %rdi,%rdi
    leaq owned_message(%rip),%rsi
    movq $7,%rax
    int $0x80
    cmpq $-1,%rax
    jne 9f
    xorq %rdi,%rdi
    movabsq $0x00007fffffffdfff,%rsi
    movq $7,%rax
    int $0x80
    cmpq $-1,%rax
    jne 9f
    jmp 4f
3:  xorq %rdi,%rdi
    leaq 16(%r12),%rsi
    movq $7,%rax
    int $0x80
    cmpq $-1,%rax
    jne 9f
4:  movq $1,%rax
    leaq owned_message(%rip),%rdi
    movq $(owned_message_end-owned_message),%rsi
    int $0x80
    cmpq $-1,%rax
    je 1f
    cmpq $(owned_message_end-owned_message),%rax
    jne 9f
    cmpq $1,%r13
    jne 9f
    movq $0x22,%rdi
    jmp 2f
1:  testq %r13,%r13
    jnz 9f
    movq $0x11,%rdi
    jmp 2f
9:  movq $0xee,%rdi
2:  movq $2,%rax
    int $0x80
    ud2
owned_message:
    .ascii "JOSHOS_GRANTED_CONSOLE_WRITE_OK\n"
owned_message_end:
owned_code_end:
owned_data:
    .quad 0x1234
owned_elf_end:
.section .note.GNU-stack,"",@progbits
