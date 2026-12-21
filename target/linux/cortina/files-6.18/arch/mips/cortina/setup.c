// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) machine setup and timer initialization.
 */

#include <linux/export.h>
#include <linux/init.h>
#include <linux/of_clk.h>
#include <linux/of_fdt.h>
#include <linux/of_platform.h>

#include <asm/bootinfo.h>
#include <asm/prom.h>
#include <asm/time.h>
#include <asm/wbflush.h>

#include "saturn.h"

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

	if (fdt)
		__dt_setup_arch((void *)fdt);

	strscpy(arcs_cmdline, boot_command_line, COMMAND_LINE_SIZE);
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
