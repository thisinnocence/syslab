#include <stdint.h>

/* mini-virt firmware: 校验 manifest，搬移 kernel/initrd，补 DTB 后跳转 */
#include "layout.h"

/* PL011 UART，BIOS 阶段只用 polling 输出调试信息 */
#define PL011_BASE      0x09000000UL
#define PL011_DR        ((volatile uint32_t *)(PL011_BASE + 0x00))
#define PL011_FR        ((volatile uint32_t *)(PL011_BASE + 0x18))
#define PL011_CR        ((volatile uint32_t *)(PL011_BASE + 0x30))
#define PL011_FR_TXFF   (1U << 5)
#define PL011_CR_UARTEN (1U << 0)
#define PL011_CR_TXE    (1U << 8)
#define PL011_CR_RXE    (1U << 9)

/* FDT structure block 的 token 定义 */
#define FDT_MAGIC       0xd00dfeedU
#define FDT_BEGIN_NODE  1U
#define FDT_END_NODE    2U
#define FDT_PROP        3U
#define FDT_NOP         4U
#define FDT_END         9U

/* 防止异常 manifest 导致越界搬移 */
#define MAX_KERNEL_SIZE (16UL * 1024 * 1024)
#define MAX_INITRD_SIZE (64UL * 1024 * 1024)

/* run.sh 生成的 manifest，字段均为小端 */
struct bootinfo {
    uint64_t magic;
    uint64_t kernel_src;
    uint64_t kernel_size;
    uint64_t initrd_src;
    uint64_t initrd_size;
    char bootargs[BOOTARGS_MAX];
};

extern void boot_jump(uint64_t entry, uint64_t dtb) __attribute__((noreturn));

static void halt(void) __attribute__((noreturn));
static void fail(const char *msg, uint64_t value) __attribute__((noreturn));

/* 出错或跳转失败时停在 WFE，保留串口现场 */
static void halt(void)
{
    for (;;) {
        __asm__ volatile("wfe");
    }
}

/* 使能 PL011 的 UARTEN/TXE/RXE */
static void uart_init(void)
{
    *PL011_CR = PL011_CR_UARTEN | PL011_CR_TXE | PL011_CR_RXE;
}

static void uart_putc(char c)
{
    while (*PL011_FR & PL011_FR_TXFF) {
    }
    *PL011_DR = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') {
            uart_putc('\r');
        }
        uart_putc(*s++);
    }
}

static void uart_puthex(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    int shift;

    for (shift = 60; shift >= 0; shift -= 4) {
        uart_putc(digits[(value >> shift) & 0xf]);
    }
}

/* 打印错误和数值后停机 */
static void fail(const char *msg, uint64_t value)
{
    uart_puts("mini-virt bios: ERROR: ");
    uart_puts(msg);
    uart_puts(" 0x");
    uart_puthex(value);
    uart_puts("\n");
    halt();
}

static uint64_t str_len(const char *s)
{
    uint64_t len = 0;

    while (s[len]) {
        len++;
    }
    return len;
}

static int str_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int bootargs_valid(const char *s)
{
    int i;

    for (i = 0; i < BOOTARGS_MAX; i++) {
        if (s[i] == '\0') {
            return 1;
        }
    }
    return 0;
}

static uint32_t align4(uint32_t value)
{
    return (value + 3U) & ~3U;
}

static uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t rd64le(const uint8_t *p)
{
    return (uint64_t)rd32le(p) | ((uint64_t)rd32le(p + 4) << 32);
}

static uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void wr64be(uint8_t *p, uint64_t value)
{
    int shift;

    for (shift = 56; shift >= 0; shift -= 8) {
        *p++ = (uint8_t)(value >> shift);
    }
}

/* 不链接 libc，提供 BIOS 使用的最小 memcpy */
__attribute__((used))
void *memcpy(void *dst, const void *src, unsigned long size)
{
    uint8_t *d = dst;
    const uint8_t *s = src;

    while (size--) {
        *d++ = *s++;
    }
    return dst;
}

/*
 * 在已有 /chosen 属性上原地写入值
 * 不扩展 FDT，因此 DTS 中必须预留 bootargs 和 initrd 属性
 */
static void patch_dtb(uint64_t dtb, uint64_t start, uint64_t end,
                      const char *bootargs)
{
    uint8_t *fdt = (uint8_t *)dtb;
    uint8_t *p;
    uint8_t *fdt_end;
    uint32_t total;
    uint32_t off_struct;
    uint32_t off_strings;
    int depth = 0;
    int in_chosen = 0;
    int found_bootargs = 0;
    int found_start = 0;
    int found_end = 0;

    /* 校验 FDT header 的基本偏移 */
    if (rd32be(fdt) != FDT_MAGIC) {
        fail("bad DTB magic", rd32be(fdt));
    }

    total = rd32be(fdt + 4);
    off_struct = rd32be(fdt + 8);
    off_strings = rd32be(fdt + 12);
    if (total < 16 || off_struct >= total || off_strings >= total) {
        fail("bad DTB header", total);
    }

    p = fdt + off_struct;
    fdt_end = fdt + total;
    while (p + 4 <= fdt_end) {
        uint32_t token = rd32be(p);

        p += 4;
        if (token == FDT_BEGIN_NODE) {
            const char *name = (const char *)p;
            uint32_t len = (uint32_t)str_len(name) + 1;

            if (depth == 1 && str_equal(name, "chosen")) {
                in_chosen = 1;
            }
            depth++;
            p += align4(len);
        } else if (token == FDT_END_NODE) {
            depth--;
            if (in_chosen && depth == 1) {
                in_chosen = 0;
            }
        } else if (token == FDT_PROP) {
            uint32_t len;
            uint32_t nameoff;
            const char *name;

            if (p + 8 > fdt_end) {
                fail("truncated FDT property", 0);
            }
            len = rd32be(p);
            nameoff = rd32be(p + 4);
            p += 8;
            if (p + len > fdt_end) {
                fail("truncated FDT value", len);
            }

            name = (const char *)(fdt + off_strings + nameoff);
            /* 只覆盖已有属性，不做 FDT 扩容 */
            if (in_chosen && str_equal(name, "bootargs")) {
                uint32_t args_len = (uint32_t)str_len(bootargs) + 1;

                if (len < args_len) {
                    fail("DTB bootargs is too small", len);
                }
                memcpy(p, bootargs, args_len);
                found_bootargs = 1;
            } else if (in_chosen && str_equal(name, "linux,initrd-start")) {
                if (len != 8) {
                    fail("initrd-start is not 64-bit", len);
                }
                wr64be(p, start);
                found_start = 1;
            } else if (in_chosen && str_equal(name, "linux,initrd-end")) {
                if (len != 8) {
                    fail("initrd-end is not 64-bit", len);
                }
                wr64be(p, end);
                found_end = 1;
            }
            p += align4(len);
        } else if (token == FDT_NOP) {
            /* skip */
        } else if (token == FDT_END) {
            break;
        } else {
            fail("unknown FDT token", token);
        }
    }

    if (!found_bootargs || !found_start || !found_end) {
        fail("DTB /chosen property is missing", 0);
    }
}

void bios_main(uint64_t dtb)
{
    const struct bootinfo *info = (const struct bootinfo *)BOOTINFO_ADDR;
    const uint8_t *image;
    uint64_t current_el;
    uint64_t text_offset;
    uint64_t kernel_dst;
    uint64_t initrd_end;

    /* mini-virt BIOS 约定从 EL2 进入 */
    uart_init();
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(current_el));
    uart_puts("\nmini-virt bios: firmware boot\n");
    if (((current_el >> 2) & 3) != 2) {
        fail("BIOS must run at EL2", current_el);
    }

    /* 校验 manifest 和 staging 地址 */
    if (info->magic != BOOTINFO_MAGIC) {
        fail("bad bootinfo magic", info->magic);
    }
    if (info->kernel_src != KERNEL_STAGE ||
        info->initrd_src != INITRD_STAGE) {
        fail("unexpected staging address", info->kernel_src);
    }
    if (info->kernel_size < 64 || info->kernel_size > MAX_KERNEL_SIZE) {
        fail("bad kernel size", info->kernel_size);
    }
    if (info->initrd_size == 0 || info->initrd_size > MAX_INITRD_SIZE) {
        fail("bad initrd size", info->initrd_size);
    }
    if (!bootargs_valid(info->bootargs)) {
        fail("bootargs is not NUL-terminated", 0);
    }

    /* 校验 arm64 Image header */
    image = (const uint8_t *)info->kernel_src;
    if (image[56] != 'A' || image[57] != 'R' ||
        image[58] != 'M' || image[59] != 'd') {
        fail("bad arm64 Image magic", rd32le(image + 56));
    }

    /* Image 放在 2 MiB 对齐 base + text_offset */
    text_offset = rd64le(image + 8);
    if (text_offset >= 2UL * 1024 * 1024) {
        fail("bad arm64 Image text_offset", text_offset);
    }
    kernel_dst = KERNEL_FINAL + text_offset;

    initrd_end = INITRD_FINAL + info->initrd_size;
    if (kernel_dst + info->kernel_size > INITRD_FINAL) {
        fail("kernel overlaps initrd", kernel_dst);
    }

    uart_puts("  dtb      = 0x");
    uart_puthex(dtb);
    uart_puts("\n");
    uart_puts("  kernel   = 0x");
    uart_puthex(info->kernel_src);
    uart_puts(" -> 0x");
    uart_puthex(kernel_dst);
    uart_puts(" size 0x");
    uart_puthex(info->kernel_size);
    uart_puts("\n");
    uart_puts("  initrd   = 0x");
    uart_puthex(info->initrd_src);
    uart_puts(" -> 0x");
    uart_puthex(INITRD_FINAL);
    uart_puts(" size 0x");
    uart_puthex(info->initrd_size);
    uart_puts("\n");
    uart_puts("  bootargs = ");
    uart_puts(info->bootargs);
    uart_puts("\n");

    /* 搬到最终物理地址 */
    memcpy((void *)kernel_dst, (const void *)info->kernel_src,
           info->kernel_size);
    memcpy((void *)INITRD_FINAL, (const void *)info->initrd_src,
           info->initrd_size);

    /* 写入 initrd 地址和 bootargs */
    patch_dtb(dtb, INITRD_FINAL, initrd_end, info->bootargs);

    /* x0=DTB，x1-x3=0，进入 Linux */
    uart_puts("  DTB patched, jumping to kernel\n");
    boot_jump(kernel_dst, dtb);
    halt();
}
