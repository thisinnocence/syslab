#!/usr/bin/env bash

# 按依赖顺序构建各组件
# initrd 依赖 BusyBox 的安装结果和 Linux 提供的 host cpio generator，因此最后构建
# BIOS 只依赖交叉编译器和 layout.sh，放在 initrd 之后构建
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "$0")" && pwd)

"${SCRIPT_DIR}/build-qemu.sh"
"${SCRIPT_DIR}/build-linux.sh"
"${SCRIPT_DIR}/build-busybox.sh"
"${SCRIPT_DIR}/build-initrd.sh"
"${SCRIPT_DIR}/bios/build.sh"

echo "All mini-virt artifacts are ready. Run ${SCRIPT_DIR}/run.sh"
echo "BIOS boot: ${SCRIPT_DIR}/bios/run.sh"
