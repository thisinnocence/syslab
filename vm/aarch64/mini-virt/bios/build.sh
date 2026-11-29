#!/usr/bin/env bash

# 构建 freestanding AArch64 BIOS
# 输出只包含 .text 的 flat binary，由 QEMU 直接加载到 0x0 的 firmware ROM
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "$0")" && pwd)
BUILD_DIR="${SCRIPT_DIR}/build"
source "${SCRIPT_DIR}/layout.sh"

CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
CC="${CROSS_COMPILE}gcc"
OBJCOPY="${CROSS_COMPILE}objcopy"

# BIOS 不依赖 libc，编译参数保持 freestanding
CFLAGS=(
    -O2
    -g
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -fno-pic
    -fno-pie
    -fno-asynchronous-unwind-tables
    -fno-unwind-tables
    -mgeneral-regs-only
    -Wall
    -Wextra
    -Werror
    -I"${BUILD_DIR}"
)

mkdir -p "${BUILD_DIR}"

# layout.sh 是 C 和 shell 共用的唯一地址来源
cat >"${BUILD_DIR}/layout.h" <<EOF
#ifndef MINI_VIRT_BIOS_LAYOUT_H
#define MINI_VIRT_BIOS_LAYOUT_H

#define ROM_ADDR         ${ROM_ADDR}
#define ROM_SIZE         ${ROM_SIZE}
#define DTB_ADDR         ${DTB_ADDR}
#define BOOTINFO_ADDR    ${BOOTINFO_ADDR}
#define STACK_TOP        ${STACK_TOP}
#define KERNEL_FINAL     ${KERNEL_FINAL}
#define KERNEL_STAGE     ${KERNEL_STAGE}
#define INITRD_FINAL     ${INITRD_FINAL}
#define INITRD_STAGE     ${INITRD_STAGE}
#define BOOTINFO_MAGIC   ${BOOTINFO_MAGIC}
#define BOOTARGS_MAX     ${BOOTARGS_MAX}

#endif
EOF

"${CC}" "${CFLAGS[@]}" -c "${SCRIPT_DIR}/start.S" \
    -o "${BUILD_DIR}/start.o"
"${CC}" "${CFLAGS[@]}" -c "${SCRIPT_DIR}/boot.c" \
    -o "${BUILD_DIR}/boot.o"

# 链接到 0x0，objcopy 生成 QEMU 直接加载的 flat binary
"${CC}" -nostdlib -static -no-pie \
    -Wl,-T,"${SCRIPT_DIR}/linker.ld" \
    -Wl,--build-id=none \
    -Wl,-Map,"${BUILD_DIR}/bios.map" \
    -o "${BUILD_DIR}/bios.elf" \
    "${BUILD_DIR}/start.o" "${BUILD_DIR}/boot.o"

"${OBJCOPY}" -O binary "${BUILD_DIR}/bios.elf" "${BUILD_DIR}/bios.bin"

# BIOS 必须能放进 QEMU 的 128 KiB ROM
BIOS_SIZE=$(stat -c%s "${BUILD_DIR}/bios.bin")
if ((BIOS_SIZE > ROM_SIZE)); then
    echo "ERROR: BIOS size ${BIOS_SIZE} exceeds ROM size ${ROM_SIZE}" >&2
    exit 1
fi

echo "BIOS ready: ${BUILD_DIR}/bios.bin (${BIOS_SIZE} bytes)"
