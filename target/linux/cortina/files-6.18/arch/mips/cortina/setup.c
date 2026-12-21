// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) machine setup and timer initialization.
 */

#include <linux/bitops.h>
#include <linux/export.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of_clk.h>
#include <linux/of_fdt.h>
#include <linux/of_platform.h>

#include <asm/bootinfo.h>
#include <asm/prom.h>
#include <asm/reboot.h>
#include <asm/time.h>
#include <asm/wbflush.h>

#include "saturn.h"

#define SATURN_WDT_BASE		((void __iomem *)0xb222401c)
#define SATURN_GLB_CONFIG	((void __iomem *)0xbc100048)

static void saturn_machine_restart(char *command)
{
	u32 glb;

	local_irq_disable();

	/* Configure Cortina WDT for 10ms full-chip reset */
	writel(0, SATURN_WDT_BASE + 0x00);		/* WDT_CTRL: stop */
	writel(125000, SATURN_WDT_BASE + 0x04);		/* WDT_PS: 125MHz/1000 */
	writel(1, SATURN_WDT_BASE + 0x08);		/* WDT_DIV: 1ms */
	writel(10, SATURN_WDT_BASE + 0x0c);		/* WDT_LD: 10ms */
	writel(BIT(0) | BIT(1), SATURN_WDT_BASE + 0x10);/* WDT_LOADE */

	glb = readl(SATURN_GLB_CONFIG);
	glb |= BIT(4) | BIT(6) | BIT(7) | BIT(8);	/* reset all blocks + remap */
	writel(glb, SATURN_GLB_CONFIG);

	/* Enable WDT + reset enable + clk_sel */
	writel(BIT(0) | BIT(1) | BIT(2), SATURN_WDT_BASE + 0x00);

	while (1)
		cpu_relax();
}

static void saturn_wbflush(void)
{
	__asm__ __volatile__(".set push\n\t.set mips2\n\tsync\n\t.set pop"
			     : : : "memory");
}

void (*__wbflush)(void) = saturn_wbflush;
EXPORT_SYMBOL(__wbflush);

void __init plat_mem_setup(void)
{
	const void *fdt = saturn_get_fdt();

	/* Disarm any boot-time rollback watchdog armed by U-Boot (300s WDT_LD=0x493e0) */
	writel(0, SATURN_WDT_BASE + 0x00);

	if (fdt)
		__dt_setup_arch((void *)fdt);

	strscpy(arcs_cmdline, boot_command_line, COMMAND_LINE_SIZE);
	_machine_restart = saturn_machine_restart;
}

void __init device_tree_init(void)
{
	unflatten_and_copy_device_tree();
}

void __init plat_time_init(void)
{
	of_clk_init(NULL);

	/* Saturn CA8271S Taroko CP0 Count runs at 500 MHz */
	mips_hpt_frequency = 500000000;
}

static int __init saturn_publish_devices(void)
{
	return of_platform_default_populate(NULL, NULL, NULL);
}
arch_initcall(saturn_publish_devices);
