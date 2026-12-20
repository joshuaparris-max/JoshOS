.section .text.start,"ax",@progbits
.global _start
.type _start,@function
_start:
    cld
    call native_main
    movq %rax,%rdi
    movq $2,%rax
    int $0x80
    ud2
.size _start,.-_start
.section .note.GNU-stack,"",@progbits
