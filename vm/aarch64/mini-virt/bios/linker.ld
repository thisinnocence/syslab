OUTPUT_ARCH(aarch64)
ENTRY(_start)

SECTIONS
{
    /* firmware ROM 从 0x0 开始，_start 必须是第一条指令 */
    . = 0x0;
    .text : {
        *(.text.boot)
        *(.text*)
        *(.rodata*)
        *(.data*)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.ARM.attributes)
    }

    /* BIOS 不使用可写全局变量；出现 .bss 时链接失败 */
    ASSERT(SIZEOF(.bss) == 0, "BIOS must not use .bss")
}
