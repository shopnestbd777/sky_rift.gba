.arm
.section .text
.global _start
_start:
    ldr sp, =0x03007F00
    bl main
.loop:
    b .loop
    
