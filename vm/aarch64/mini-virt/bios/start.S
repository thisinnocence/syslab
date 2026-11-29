#include "layout.h"

.section .text.boot, "ax"
.global _start

// QEMU 将 -bios 镜像放在 0x0，CPU0 从 reset vector 进入 EL2
_start:
    // 屏蔽中断，BIOS 阶段只做 polling
    msr daifset, #0xf
    // 设置 BIOS 栈，并把 DTB 地址作为第一个参数
    ldr x0, =STACK_TOP
    mov sp, x0
    ldr x0, =DTB_ADDR
    bl bios_main

halt:
    wfe
    b halt

// x0 = kernel entry, x1 = DTB address
// 按 arm64 boot protocol 清零 x1-x3 后跳转
.global boot_jump
boot_jump:
    mov x9, x0
    mov x0, x1
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    dsb sy
    isb
    br x9
