// SPDX-License-Identifier: GPL-2.0+
#include <config.h>
#include <command.h>
#include <init.h>
#include <serial.h>
#include <stdio.h>
#include <asm/global_data.h>
#include <asm/reboot.h>
#include <linux/bitops.h>
#include "boot.h"
DECLARE_GLOBAL_DATA_PTR;

/* Reuse the UART and DRAM set up by the first bootloader. */
#define UART(off) (*(volatile unsigned int *)(0xb2224148UL + (off)))
static int start(void) { return 0; }
static void baud(void) {}
static int ready(void) { return !(UART(0x18) & 2); }
static int receive(void)
{
	while (!ready())
		;
	return UART(0x14) & 255;
}
static void send_char(const char c)
{
	if (c == '\n')
		send_char('\r');
	while (!(UART(0x18) & 8))
		;
	UART(0x10) = (unsigned char)c;
}
static void send_str(const char *s)
{
	while (*s)
		send_char(*s++);
}
static struct serial_device uart = {
	.name = "saturn", .start = start, .setbrg = baud, .getc = receive,
	.tstc = ready, .putc = send_char, .puts = send_str,
};
struct serial_device *default_serial_console(void) { return &uart; }
void saturn_serial_initialize(void) { serial_register(&uart); }

int dram_init(void)
{
	gd->ram_size = 0x400000;
	return 0;
}
int arch_initr_trap(void) { return 0; }
void flush_cache(unsigned long addr, unsigned long len)
{
#ifdef CONFIG_SATURN_BL33
	/* relocate_code() has just patched its KSEG0 destination. */
	saturn_cctl(0x200);
	saturn_cctl(2);
#endif
}
void flush_dcache_range(unsigned long start, unsigned long end) {}

void _machine_restart(void)
{
	volatile u32 *wdt = (volatile u32 *)0xb222401cUL;
	volatile u32 *glb = (volatile u32 *)0xbc100048UL;

	saturn_quiesce();
	wdt[0] = 0;			/* WDT_CTRL: stop */
	wdt[1] = 125000;		/* WDT_PS: 125MHz / 1000 */
	wdt[2] = 1;			/* WDT_DIV: 1ms */
	wdt[3] = 10;			/* WDT_LD: 10ms */
	wdt[4] = BIT(0) | BIT(1);	/* WDT_LOADE */
	*glb |= BIT(4) | BIT(6) | BIT(7) | BIT(8); /* reset all blocks + remap */
	wdt[0] = BIT(0) | BIT(1) | BIT(2); /* enable WDT + reset + clk_sel */
	for (;;)
		;
}

/* Explicit diagnostic only. The caller must ensure the NE is clocked. */
static int do_xfi(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	volatile u32 *pcs = (volatile u32 *)0xb4005800UL;
	u32 mode = pcs[0x5c / 4];
	bool sgmii = mode & 1;
	volatile u32 *status = pcs + (sgmii ? 0x404 : 0x280) / 4;
	u32 sample;

	(void)*status; /* clear latched status */
	sample = *status;
	printf("XFI1 port 6 %s mode=%08x status=%08x link=%s\n",
	       sgmii ? "SGMII/HSGMII" : "10GBASE-R", mode, sample,
	       (sample & (sgmii ? BIT(2) : BIT(12))) ? "up" : "down");
	return 0;
}

U_BOOT_CMD(xfi, 1, 0, do_xfi, "sample powered XFI1 PCS link", "");
