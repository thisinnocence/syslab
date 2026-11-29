#!/usr/bin/env bash

# 通过 -bios 启动 mini-virt
# mini-virt 没有磁盘和 fw_cfg，因此用 -device loader 把 kernel、initrd 和
# bootinfo 预载到 RAM，再由 BIOS 搬到最终地址并跳转
set -euo pipefail
SCRIPT_DIR=$(cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(git -C "${SCRIPT_DIR}" rev-parse --show-toplevel)
source "${SCRIPT_DIR}/layout.sh"

QEMU_BIN="${REPO_ROOT}/qemu/build/qemu-system-aarch64"
BIOS_BIN="${SCRIPT_DIR}/build/bios.bin"
BOOTINFO_FILE="${SCRIPT_DIR}/build/bootinfo.bin"
KERNEL_IMAGE="${REPO_ROOT}/linux/build/arch/arm64/boot/Image"
DTB="${REPO_ROOT}/linux/build/arch/arm64/boot/dts/demo/mini-virt.dtb"
INITRD="${REPO_ROOT}/busybox/build/initramfs.cpio.gz"

# 确认 build output 属于当前 profile
for build_dir in qemu linux busybox; do
    "${REPO_ROOT}/vm/build-profile.sh" require aarch64/mini-virt \
        "${REPO_ROOT}/${build_dir}/build"
done

if [[ ! -f "${BIOS_BIN}" ]]; then
    echo "ERROR: missing ${BIOS_BIN}" >&2
    echo "HINT: run ${SCRIPT_DIR}/build.sh or ${SCRIPT_DIR}/../build-all.sh" >&2
    exit 1
fi

for file in "${KERNEL_IMAGE}" "${DTB}" "${INITRD}"; do
    if [[ ! -f "${file}" ]]; then
        echo "ERROR: missing ${file}" >&2
        echo "HINT: run ${SCRIPT_DIR}/../build-all.sh" >&2
        exit 1
    fi
done

# QEMU 不允许 firmware boot 使用 -append，因此 bootargs 也通过 manifest 传递
BOOTARGS="console=ttyAMA0 earlycon=pl011,0x09000000 rdinit=/init panic=-1 sec.fault_test=${SEC_FAULT_TEST:-0}"
if (( ${#BOOTARGS} + 1 > BOOTARGS_MAX )); then
    echo "ERROR: bootargs must be at most $((BOOTARGS_MAX - 1)) bytes" >&2
    exit 1
fi

# bootinfo 使用小端 64-bit 字段
# 字段顺序：magic、kernel staging、kernel size、initrd staging、initrd size
# 最后是固定长度的 NUL-padded bootargs
le64()
{
    local value=$1
    local hex
    local i

    printf -v hex '%016x' "${value}"
    for ((i = 14; i >= 0; i -= 2)); do
        printf '%b' "\\x${hex:i:2}"
    done
}

# 生成 BIOS 读取的 manifest
mkdir -p "${SCRIPT_DIR}/build"
{
    le64 "${BOOTINFO_MAGIC}"
    le64 "${KERNEL_STAGE}"
    le64 "$(stat -c%s "${KERNEL_IMAGE}")"
    le64 "${INITRD_STAGE}"
    le64 "$(stat -c%s "${INITRD}")"
    printf '%s' "${BOOTARGS}"
    for ((i = ${#BOOTARGS}; i < BOOTARGS_MAX; i++)); do
        printf '\0'
    done
} >"${BOOTINFO_FILE}"

# PSCI_TRACE 指定 host trace 文件，记录 SMC 分发及 CPU 电源控制 API
trace_args=()
if [[ -n "${PSCI_TRACE:-}" ]]; then
    trace_args=(-trace 'enable=arm_psci_*'
                -trace 'enable=arm_powerctl_*'
                -trace enable=arm_cpu_reset
                -trace enable=arm_emulate_firmware_reset
                -trace "file=${PSCI_TRACE}")
fi

# BIOS 通过 -bios 启动，kernel/initrd/bootinfo 由 loader 预载
exec "${QEMU_BIN}" \
    "${trace_args[@]}" \
    -machine mini-virt \
    -smp 2 \
    -m 4G \
    -nographic \
    -bios "${BIOS_BIN}" \
    -dtb "${DTB}" \
    -device loader,file="${KERNEL_IMAGE}",addr="${KERNEL_STAGE}",force-raw=on \
    -device loader,file="${INITRD}",addr="${INITRD_STAGE}",force-raw=on \
    -device loader,file="${BOOTINFO_FILE}",addr="${BOOTINFO_ADDR}",force-raw=on
