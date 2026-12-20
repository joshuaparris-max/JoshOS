.section .rodata.native_apps,"a",@progbits
.balign 8
.global native_init_start
.global native_init_end
native_init_start:
.incbin "obj-user/init.elf"
native_init_end:
.balign 8
.global native_shell_start
.global native_shell_end
native_shell_start:
.incbin "obj-user/shell.elf"
native_shell_end:
.balign 8
.global native_hello_start
.global native_hello_end
native_hello_start:
.incbin "obj-user/hello.elf"
native_hello_end:
.balign 8
.global native_fail_start
.global native_fail_end
native_fail_start:
.incbin "obj-user/fail.elf"
native_fail_end:
.balign 8
.global native_compositor_start
.global native_compositor_end
native_compositor_start:
.incbin "obj-user/compositor.elf"
native_compositor_end:
.balign 8
.global native_tile_a_start
.global native_tile_a_end
native_tile_a_start:
.incbin "obj-user/tile_a.elf"
native_tile_a_end:
.balign 8
.global native_tile_b_start
.global native_tile_b_end
native_tile_b_start:
.incbin "obj-user/tile_b.elf"
native_tile_b_end:
.section .note.GNU-stack,"",@progbits
