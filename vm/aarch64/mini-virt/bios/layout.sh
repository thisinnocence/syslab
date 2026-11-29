#!/usr/bin/env bash

# mini-virt BIOS 启动约定的 guest physical address 布局
# build.sh 和 run.sh 共用这些值，避免 C 代码与 QEMU 命令行出现两份地址

# firmware ROM、QEMU 加载的 DTB 和 bootinfo 地址
ROM_ADDR=0x0
ROM_SIZE=0x20000
DTB_ADDR=0x40000000
BOOTINFO_ADDR=0x40100000

# BIOS 栈以及 kernel/initrd 最终地址
STACK_TOP=0x401f0000
KERNEL_FINAL=0x40200000
INITRD_FINAL=0x48000000

# QEMU -device loader 的 staging 地址
KERNEL_STAGE=0x44000000
INITRD_STAGE=0x50000000
BOOTINFO_MAGIC=0x4d565342
# mini-virt.dts 中 /chosen/bootargs 占位为 80 字节字符串 + NUL
BOOTARGS_MAX=81
