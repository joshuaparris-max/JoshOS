.section .text

.equ USER_DATA_SELECTOR, 0x2b
.equ USER_CODE_SELECTOR, 0x33

.global user_enter
.type user_enter, @function
user_enter:
    movq $0x2, %rcx
    jmp user_enter_common
.size user_enter, .-user_enter

.global user_enter_interruptible
.type user_enter_interruptible, @function
user_enter_interruptible:
    movq $0x202, %rcx
    jmp user_enter_common
.size user_enter_interruptible, .-user_enter_interruptible

.type user_enter_common, @function
user_enter_common:
    cli
    movq %rdi, %cr3
    movw $USER_DATA_SELECTOR, %ax
    movw %ax, %ds
    movw %ax, %es

    pushq $USER_DATA_SELECTOR
    pushq %rdx
    pushq %rcx
    pushq $USER_CODE_SELECTOR
    pushq %rsi
    /* Never expose stale kernel GP registers to a new user task. */
    xorq %rax, %rax
    xorq %rbx, %rbx
    xorq %rcx, %rcx
    xorq %rdx, %rdx
    xorq %rsi, %rsi
    xorq %rdi, %rdi
    xorq %rbp, %rbp
    xorq %r8, %r8
    xorq %r9, %r9
    xorq %r10, %r10
    xorq %r11, %r11
    xorq %r12, %r12
    xorq %r13, %r13
    xorq %r14, %r14
    xorq %r15, %r15
    iretq
.size user_enter_common, .-user_enter_common

.section .note.GNU-stack,"",@progbits
