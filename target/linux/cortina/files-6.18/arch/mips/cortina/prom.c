// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S / Taroko) early boot and console support.
 */

#include <linux/init.h>
#include <linux/io.h>
#include <linux/libfdt.h>
#include <linux/of_fdt.h>
#include <linux/string.h>

#include <asm/bootinfo.h>
#include <asm/fw/fw.h>
#include <asm/processor.h>
#include <asm/prom.h>
#include <asm/setup.h>

#include "saturn.h"

#define SATURN_UART0_BASE	((void __iomem *)0xb2224148)
#define UART_UTX_DATA		0x10
#define UART_UINFO		0x18
#define UART_UINFO_TX_EMPTY	BIT(3)

static const void *saturn_fdt __initdata;

const char *get_system_type(void)
{
	return "Cortina Access CA8271S (MIPS Taroko)";
}

void prom_putchar(char c)
{
	unsigned int timeout = 100000;

	while (!(readl(SATURN_UART0_BASE + UART_UINFO) & UART_UINFO_TX_EMPTY) &&
	       --timeout)
		cpu_relax();

	writel((u32)(unsigned char)c, SATURN_UART0_BASE + UART_UTX_DATA);
}

const void * __init saturn_get_fdt(void)
{
	return saturn_fdt;
}

void __init prom_init(void)
{
	const char *msg = "\r\n[SATURN 6.18 prom_init]\r\n";

	while (*msg)
		prom_putchar(*msg++);

	/* U-Boot bootm <kernel> - <fdt> uses MIPS UHI: a0 == -2, a1 == fdt */
	if (fw_arg0 == -2 && fw_arg1) {
		const void *fdt = (const void *)fw_arg1;

		if (fdt_check_header(fdt) == 0)
			saturn_fdt = fdt;
	}
}
