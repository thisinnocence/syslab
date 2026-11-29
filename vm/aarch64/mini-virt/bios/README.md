# mini-virt BIOS

本目录实现一个极小的 AArch64 firmware，用 QEMU `-bios` 从 `mini-virt` 的
`0x0` reset vector 启动 Linux。

## 构建与启动

```sh
cd vm/aarch64/mini-virt
./build-all.sh        # 同时构建 qemu、linux、busybox、initrd 和 BIOS
./bios/run.sh         # 通过 -bios 启动
```

只需要重建 BIOS 时：

```sh
./bios/build.sh
```

BIOS 构建产物：

- `bios/build/bios.elf`：带符号的 ELF，便于 `gdb`/`objdump`
- `bios/build/bios.bin`：加载到 firmware ROM 的 flat binary
- `bios/build/bios.map`：链接 map

## 为什么需要 BIOS

`mini-virt` 没有磁盘、PCIe 或 fw_cfg。QEMU 的 firmware boot 路径不会加载
`-kernel`/`-initrd`，因此 `bios/run.sh` 用 QEMU `-device loader` 把镜像预载
到 RAM，BIOS 再负责最后一段搬移和启动。BIOS 本身不包含 kernel/initrd。

## 地址布局

`layout.sh` 是唯一地址来源，`build.sh` 生成 `layout.h`，`run.sh` 使用 shell
变量。

| 地址 | 用途 |
|---|---|
| `0x00000000` | 128 KiB firmware ROM，BIOS |
| `0x40000000` | QEMU 加载的 DTB |
| `0x40100000` | bootinfo manifest |
| `0x401f0000` | BIOS stack top |
| `0x40200000` | kernel 最终地址，2 MiB 对齐 |
| `0x44000000` | kernel staging |
| `0x48000000` | initrd 最终地址 |
| `0x50000000` | initrd staging |

## 启动流程

1. `run.sh` 生成 `bootinfo.bin`，包含 magic、kernel/initrd staging 地址和大小，
   以及固定 81-byte 的 NUL-padded bootargs。
2. QEMU 把 BIOS 加载到 `0x0`，把 kernel、initrd、bootinfo 加载到 staging 地址。
3. CPU0 以 EL2 进入 `_start`，设置栈后调用 `bios_main`。
4. BIOS 校验 bootinfo magic、arm64 `Image` magic 和 staging 地址。
5. BIOS 按 `Image` header 的 `text_offset` 计算最终地址，搬移 kernel 和 initrd。
6. BIOS 修改 DTB 的 `/chosen/bootargs`、`linux,initrd-start` 和
   `linux,initrd-end`。
7. BIOS 按 arm64 boot protocol 跳转：`x0 = DTB`，`x1 = x2 = x3 = 0`。

DTB 中的 `bootargs` 和两个 initrd 属性在 `mini-virt.dts` 中已有占位，
BIOS 只覆盖已有属性值，不扩展 FDT。

## bootinfo 格式

manifest 使用小端序：

```text
u64 magic          0x4d565342
u64 kernel_src
u64 kernel_size
u64 initrd_src
u64 initrd_size
u8  bootargs[81]   NUL padded
```

## 限制

- BIOS 只支持当前 profile 的未压缩 arm64 `Image`
- `Image` 的 `text_offset` 必须小于 2 MiB
- bootargs 字符串最长 80 bytes，受 `mini-virt.dts` 中 `bootargs` 属性长度限制
- EL2 是当前 machine 的启动约定；`mini-virt` 已禁用 EL3
- 不实现磁盘、网络、PSCI 服务或 secondary CPU 启动；CPU1 由 QEMU TCG PSCI
  的 `CPU_ON` 启动
