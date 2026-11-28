ENTRY(_start)

MEMORY {
    ewram (wwx) : ORIGIN = 0x02000000, LENGTH = 256K
    iwram (wwx) : ORIGIN = 0x03000000, LENGTH = 32K
    rom   (rx)  : ORIGIN = 0x08000000, LENGTH = 32M
}

SECTIONS {
    .text : {
        *(.text*)
        *(.rodata*)
    } > rom

    .data : {
        __data_start = .;
        *(.data*)
        __data_end = .;
    } > iwram AT > rom
    __data_load = LOADADDR(.data);

    .bss : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    } > iwram
}
