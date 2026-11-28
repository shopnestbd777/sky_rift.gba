.arm
.section .text
.global _start
_start:
    ldr sp, =0x03007F00

    ldr r0, =__data_load
    ldr r1, =__data_start
    ldr r2, =__data_end
copy_data:
    cmp r1, r2
    bge zero_bss
    ldr r3, [r0], #4
    str r3, [r1], #4
    b copy_data

zero_bss:
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
clear_bss:
    cmp r0, r1
    bge call_main
    str r2, [r0], #4
    b clear_bss

call_main:
    bl main

.loop:
    b .loop
