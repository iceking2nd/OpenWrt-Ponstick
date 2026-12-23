// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) machine setup and timer initialization.
 */

#include <linux/bitops.h>
#include <linux/export.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/libfdt.h>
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

/*
 * The stock loader selects the kernel and DTB independently of more_args.
 * The image builder stamps only sysupgrade kernels. Leave the generic
 * recovery uImage (and its bootloader-selected root) unchanged.
 */
static volatile char saturn_root[] __initdata = "SATURN_MTDROOT=?";

static volatile char saturn_fs[] __initdata = "SATURN_ROOTFS=?";

static void __init saturn_fix_root(void *fdt)
{
	char slot = saturn_root[sizeof(saturn_root) - 2];
	char fs = saturn_fs[sizeof(saturn_fs) - 2];
	char *args, *p;
	int chosen, len;

	if (slot == '?')
		return;
	if (slot != '4' && slot != '7')
		panic("Saturn: invalid kernel slot");

	/* MIPS scans /chosen again after plat_mem_setup(). The external
	 * U-Boot FDT is in RAM. Keep the FDT size unchanged.
	 */
	chosen = fdt_path_offset(fdt, "/chosen");
	args = fdt_getprop_w(fdt, chosen, "bootargs", &len);
	if (!args || len <= 0 || args[len - 1])
		panic("Saturn: missing bootargs");
	p = strstr(args, "root=/dev/mtdblock");
	if (!p || (p != args && p[-1] != ' ') || strstr(p + 1, " root="))
		panic("Saturn: expected one MTD root");
	p += strlen("root=/dev/mtdblock");
	if ((*p != '4' && *p != '7') || (p[1] && p[1] != ' '))
		panic("Saturn: unexpected MTD root");
	*p = slot;

	/* The factory loader forces squashfs, but direct boot commands may
	 * specify erofs. Do not grow the bootargs property. If "squashfs"
	 * cannot fit, remove the filter and let VFS probe the built-in types.
	 */
	p = strstr(args, "rootfstype=");
	if (!p)
		return;
	if ((p != args && p[-1] != ' ') || strstr(p + 1, " rootfstype="))
		panic("Saturn: invalid rootfstype");
	len = strcspn(p, " ");
	memset(p, ' ', len);
	if (fs == 'E' && len >= strlen("rootfstype=erofs"))
		memcpy(p, "rootfstype=erofs", strlen("rootfstype=erofs"));
	else if (fs == 'S' && len >= strlen("rootfstype=squashfs"))
		memcpy(p, "rootfstype=squashfs", strlen("rootfstype=squashfs"));
}

void __init plat_mem_setup(void)
{
	const void *fdt = saturn_get_fdt();

	/* Disarm any boot-time rollback watchdog armed by U-Boot (300s WDT_LD=0x493e0) */
	writel(0, SATURN_WDT_BASE + 0x00);

	if (fdt) {
		saturn_fix_root((void *)fdt);
		__dt_setup_arch((void *)fdt);
	}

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
