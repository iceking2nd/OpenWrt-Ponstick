// SPDX-License-Identifier: GPL-2.0+
#include <common.h>
#include <command.h>
#include <asm/unaligned.h>
#include <u-boot/crc.h>
#include <init.h>
#include <serial.h>
#include <asm/global_data.h>
DECLARE_GLOBAL_DATA_PTR;

/* Reuse the UART and DRAM set up by the first bootloader. */
#define UART(off) (*(volatile unsigned int *)(0xb6380000UL + (off)))
static int start(void) { return 0; }
static void baud(void) {}
static int ready(void) { return UART(0x48) & 0x3f; }
static int receive(void)
{
	while (!ready())
		;
	return UART(0x24) & 255;
}
static void send_char(const char c)
{
	if (c == '\n')
		send_char('\r');
	while (UART(0x48) & 0x3f00)
		;
	UART(0x20) = (unsigned char)c;
}
static void send_str(const char *s)
{
	while (*s)
		send_char(*s++);
}
static struct serial_device uart = {
	.name = "prx126", .start = start, .setbrg = baud, .getc = receive,
	.tstc = ready, .putc = send_char, .puts = send_str,
};
struct serial_device *default_serial_console(void) { return &uart; }
void prx126_serial_initialize(void) { serial_register(&uart); }

int dram_init(void)
{
	gd->ram_size = 0x400000;
	return 0;
}
int arch_initr_trap(void) { return 0; }
void flush_cache(unsigned long addr, unsigned long len) {}
void flush_dcache_range(unsigned long start, unsigned long end) {}

/* Only inspect a copy in the scratch area. Never touch the live loader,
 * the 4Kec execution window, or the parent bootloader environment. */
static int bcinfo(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	const u8 *p = (const u8 *)CONFIG_SYS_LOAD_ADDR;
	u8 header[64];
	u32 length = get_unaligned_be32(p + 12);

	memcpy(header, p, sizeof(header));
	memset(header + 4, 0, 4);
	if (get_unaligned_be32(p) != 0x27051956 ||
	    get_unaligned_be32(p + 28) != 0x05050200 ||
	    get_unaligned_be32(p + 16) != 0x88000000 ||
	    get_unaligned_be32(p + 20) != 0x88000000 ||
	    !length || length > 0x800000 - sizeof(header) ||
	    crc32(0, header, sizeof(header)) != get_unaligned_be32(p + 4) ||
	    crc32(0, p + sizeof(header), length) != get_unaligned_be32(p + 24)) {
		puts("Invalid uncompressed Bootcore uImage\n");
		return CMD_RET_FAILURE;
	}
	printf("Bootcore CRC OK: %u bytes, load=entry=88000000\n", length);
	return 0;
}

extern void prx126_return(void) __attribute__((noreturn));

static bool parent_address(u32 addr)
{
	return addr >= 0x80000000 && addr < 0xc0000000 &&
	       ((addr & 0x1fffffff) < 0x03000000 ||
		(addr & 0x1fffffff) >= 0x03400000);
}

static int back(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	const volatile u32 *ctx = (const volatile u32 *)(CONFIG_TEXT_BASE - 64);
	u32 sp = ctx[11], ra = ctx[13];

	if (!parent_address(ra) || (ra & 3) || !parent_address(sp) || (sp & 7)) {
		puts("Invalid parent context\n");
		return CMD_RET_FAILURE;
	}
	prx126_return();
}

U_BOOT_CMD(bcinfo, 1, 0, bcinfo, "verify staged Bootcore at 0xa2800000", "");
U_BOOT_CMD(back, 1, 0, back, "return to original go caller", "");

/* ROPLL2 in drivers/clk/x86/clk-prx300.c. Read snapshots only on request.
 * Neither the DDR rate nor the EVA suffix identifies the board by itself. */
#define CGU(off) (*(volatile const u32 *)(0xb6200000UL + (off)))
static int ddrinfo(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	static const u8 divs[] = {0, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32, 40, 48, 64};
	u32 cfg = CGU(0x64), out = CGU(0x68), ref = CGU(0x6c);
	u32 mult = ref & 0xfff, pre = (ref >> 18) & 63;
	u32 post = divs[out & 15], frac = (cfg >> 2) & 0xffffff;
	u32 khz;

	printf("PLL2 CFG0=%08x CFG1=%08x CFG2=%08x\n", cfg, out, ref);
	if (!mult || !pre || !post || frac || !(cfg & 1)) {
		puts("DDR rate unknown (disabled, fractional or invalid PLL)\n");
		return CMD_RET_FAILURE;
	}
	khz = (40000 * mult + pre * post / 2) / (pre * post);
	printf("DDR nominal %u.%03u MHz (40 MHz ref, x%u /%u /%u)\n",
	       khz / 1000, khz % 1000, mult, pre, post);
	if (khz != 466667) {
		puts("DDR differs from SFP target 466.667 MHz, clock unchanged\n");
		return CMD_RET_FAILURE;
	}
	puts("DDR matches SFP target 466.667 MHz\n");
	return 0;
}

U_BOOT_CMD(ddrinfo, 1, 0, ddrinfo, "read PRX300 PLL2 DDR settings", "");
