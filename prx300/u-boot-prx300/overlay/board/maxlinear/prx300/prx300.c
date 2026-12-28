// SPDX-License-Identifier: GPL-2.0+
/* MaxLinear PRX300 / PRX126 board support, ASC0 DM serial, RCU reset, GIC WDT. */
#include <config.h>
#include <dm.h>
#include <env.h>
#include <init.h>
#include <mtd.h>
#include <serial.h>
#include <stdio.h>
#include <vsprintf.h>
#include <asm/global_data.h>
#include <asm/mipsregs.h>
#include <asm/reboot.h>
#include <linux/delay.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/spinand.h>
#include "regs.h"

DECLARE_GLOBAL_DATA_PTR;

static u32 prx_cgu_div(u32 idx)
{
	if (idx < 6)
		return idx + 1;
	if (idx < 9)
		return idx * 2 - 4;
	if (idx < 12)
		return idx * 4 - 20;
	if (idx < 15)
		return idx * 8 - 64;
	return 64;
}

static u32 prx300_get_cpu_clk(void)
{
	u32 cfg0 = prx_r32(PRX_CGU_BASE + CGU_PLL0A_CFG0);
	u32 cfg1 = prx_r32(PRX_CGU_BASE + CGU_PLL0A_CFG1);
	u32 mult = cfg1 & 0xfffU;
	u32 div = (cfg1 >> 18) & 0x3fU;
	u32 post = prx_cgu_div(cfg0 & 0xfU);

	if (!div)
		div = 1;
	return ((mult / div) * 40000000U) / post;
}

static u32 prx300_get_ddr_clk(void)
{
	u32 cfg0 = prx_r32(PRX_CGU_BASE + CGU_PLL1_CFG0);
	u32 clk0 = prx_r32(PRX_CGU_BASE + CGU_PLL1_CLK0);
	u32 cfg1 = prx_r32(PRX_CGU_BASE + CGU_PLL1_CFG1);
	u32 frac = (cfg0 >> 2) & 0xffffffU;
	u32 mult = cfg1 & 0xfffU;
	u32 div = (cfg1 >> 18) & 0x3fU;
	u32 post = prx_cgu_div(clk0 & 0xfU);
	u32 n100;

	if (!div)
		div = 1;
	n100 = mult * 100U + ((frac * 100U + 0xffffffU) >> 24);
	return (((n100 * 40U) / (div * 100U)) * 1000000U) / post;
}

void prx300_wdt_stop(void)
{
	prx_w32(PRX_GIC_VL_BASE + GIC_VL_WD_CONFIG0, 0);
}

void prx300_wdt_start(u32 seconds)
{
	u32 ticks;

	if (!seconds) {
		prx300_wdt_stop();
		return;
	}
	/* GIC local WDT counts CPU clock (400 MHz); cap to ~10s max per 32-bit countdown */
	if (seconds > 10)
		seconds = 10;
	ticks = seconds * 400000000U;
	prx_w32(PRX_GIC_VL_BASE + GIC_VL_WD_CONFIG0, 0);
	prx_w32(PRX_GIC_VL_BASE + GIC_VL_WD_INITIAL0, ticks);
	/* TYPE=0 (one-trip), RESET=BIT(7), START=BIT(0) */
	prx_w32(PRX_GIC_VL_BASE + GIC_VL_WD_CONFIG0, BIT(7) | BIT(0));
}

static void prx300_sfp_rxlos_low(void)
{
	/* Drive SFP+ Pin 8 (RX_LOS, GPIO 25) low so strict 10G SFP+ hosts
	 * such as Intel X710 (i40e) bring up the link even inside U-Boot. */
	prx_w32(PRX_GPIO0_BASE + GPIO_OUTCLR, BIT(PRX_GPIO_SFP_RX_LOS));
	prx_w32(PRX_GPIO0_BASE + GPIO_DIRSET, BIT(PRX_GPIO_SFP_RX_LOS));
}

int dram_init(void)
{
	/* PRX126 has 1 GiB DDR, with low 512 MiB mapped in U-Boot KSEG0/KSEG1
	 * (keeping 0x3e000000..0x3fffffff for 4Kec bootcore). Expose 256 MiB
	 * to U-Boot allocator so relocation stays cleanly below 0x90000000. */
	gd->ram_size = 0x10000000;
	return 0;
}

static void prx300_setup_qspi_tlb(void)
{
	/* PRX300 Cadence QSPI AHB window sits in TOP IO physical space 0xb0000000
	 * (above KSEG1's 0x00000000..0x1fffffff physical window). Map KSEG2 virtual
	 * 0xd0000000 -> physical 0xb0000000 uncached/dirty/valid/global (64 KiB) via
	 * a wired-safe TLB entry (matching stock U-Boot's index 16), using tlbp first
	 * so warm re-entry never creates a duplicate TLB entry. */
	u32 pagemask = 0x0001e000U; /* 64 KiB pages */
	u32 entryhi  = 0xd0000000U;
	u32 entrylo0 = ((0xb0000000U >> 6) & ~0x3fU) | 0x17U; /* C=2(UC), D=1, V=1, G=1 */
	u32 entrylo1 = ((0xb0010000U >> 6) & ~0x3fU) | 0x17U;
	s32 idx;

	__asm__ volatile (
		".set push\n"
		".set noreorder\n"
		".set mips32r2\n"
		"mtc0	%1, $10, 0\n"	/* EntryHi = 0xd0000000 */
		"ehb\n"
		"tlbp\n"
		"ehb\n"
		"mfc0	%0, $0, 0\n"	/* Index (bit 31 set if not found) */
		".set pop\n"
		: "=r" (idx)
		: "r" (entryhi)
	);
	if (idx < 0)
		idx = 16;

	__asm__ volatile (
		".set push\n"
		".set noreorder\n"
		".set mips32r2\n"
		"mtc0	%0, $0, 0\n"	/* Index */
		"mtc0	%1, $5, 0\n"	/* PageMask */
		"mtc0	%2, $10, 0\n"	/* EntryHi */
		"mtc0	%3, $2, 0\n"	/* EntryLo0 */
		"mtc0	%4, $3, 0\n"	/* EntryLo1 */
		"ehb\n"
		"tlbwi\n"
		"ehb\n"
		".set pop\n"
		:
		: "r" (idx), "r" (pagemask), "r" (entryhi),
		  "r" (entrylo0), "r" (entrylo1)
	);
}

int checkboard(void)
{
	u32 prid = (read_c0_prid() >> 8) & 0xffU;

	if (prid == 0xa1U) {
		puts("interAptiv\n");
		printf("cps cpu/ddr run in %u/%u Mhz\n",
		       prx300_get_cpu_clk() / 1000000U,
		       prx300_get_ddr_clk() / 1000000U);
	} else {
		puts("4Kec\n");
	}
	prx300_wdt_stop();
	puts("       Watchdog disabled\n");
	return 0;
}

static void prx300_print_nand_info(void)
{
	struct mtd_info *mtd;

	mtd_probe_devices();
	mtd = get_mtd_device_nm("spi-nand0");
	if (IS_ERR_OR_NULL(mtd)) {
		puts("NAND:  not found\n");
		return;
	}
	{
		struct nand_device *nand = mtd_to_nanddev(mtd);
		struct spinand_device *spinand = nand ? nand_to_spinand(nand) : NULL;

		if (spinand && spinand->id.len >= 2) {
			printf("NAND:  device found, Manufacturer ID: 0x%02x, Chip ID: 0x%02x\n",
			       spinand->id.data[0], spinand->id.data[1]);
		} else {
			puts("NAND:  device found\n");
		}
		printf("%llu MiB\n", (unsigned long long)(mtd->size >> 20));
	}
	put_mtd_device(mtd);
}

static void prx300_print_reset_cause(void)
{
	u32 stat = prx_r32(PRX_RCU_BASE + RCU_RST_STAT);
	const char *env_val = NULL;
	char clk_buf[16];

	puts("Reset cause: ");
	if (stat & RCU_STAT_PLL0B) {
		puts("PLL0B RESET ");
		env_val = "PLL0B_RESET";
	}
	if (stat & RCU_STAT_SYSERR) {
		puts("SYSTEM ERROR RESET ");
		env_val = "SYSTEM_ERROR_RESET";
	}
	if (stat & RCU_STAT_EJTAG) {
		puts("EJTAG RESET ");
		env_val = "EJTAG_RESET";
	}
	if (stat & RCU_STAT_POR) {
		puts("POR RESET ");
		env_val = "POR_RESET";
	}
	if (stat & RCU_STAT_GLOBAL_SW) {
		puts("GLOBAL SW RESET ");
		env_val = "GLOBAL_SW_RESET";
	}
	if (stat & RCU_STAT_WDT) {
		puts("WDT RESET ");
		env_val = "WDT_RESET";
	}
	if (!env_val) {
		printf("0x%08x", stat);
		env_val = "UNKNOWN";
	}
	putc('\n');

	env_set("rst_cause", env_val);
	snprintf(clk_buf, sizeof(clk_buf), "%u", prx300_get_cpu_clk());
	env_set("cpuclk", clk_buf);
}

int board_early_init_r(void)
{
	/* Match vendor preboot: map QSPI TOP-IO AHB, clear UART mux quirk, stop WDT, lower RX_LOS */
	prx300_setup_qspi_tlb();
	prx_w32(PRX_CHIPTOP_BASE + CHIPTOP_UART_CFG, 0);
	prx300_wdt_stop();
	prx300_sfp_rxlos_low();
	prx300_print_nand_info();
	return 0;
}

int board_late_init(void)
{
	prx300_wdt_stop();
	prx300_sfp_rxlos_low();
	prx300_print_reset_cause();
	return 0;
}

void _machine_restart(void)
{
	/* PRX300 errata: put GPHY in reset/power-down before global SW reset */
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, 0, RCU_RST_GPHY);
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ2, 0, RCU_RST2_GPHY_A | RCU_RST2_GPHY_B);
	udelay(100);
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, 0, RCU_RST_GLOBAL | RCU_RST_GPHY);
	for (;;)
		udelay(1000);
}

/* ---- Lantiq ASC0 DM serial driver (SPL already configured 115200 8N1) ---- */

static int prx300_asc_putc(struct udevice *dev, const char ch)
{
	u32 tx_cnt = (prx_r32(PRX_ASC0_BASE + ASC_FSTAT) & ASC_FSTAT_TXFFLMASK)
		     >> ASC_FSTAT_TXFFLSHIFT;

	if (tx_cnt >= 16)
		return -EAGAIN;
	prx_w32(PRX_ASC0_BASE + ASC_TBUF, (u8)ch);
	return 0;
}

static int prx300_asc_getc(struct udevice *dev)
{
	if (!(prx_r32(PRX_ASC0_BASE + ASC_FSTAT) & ASC_FSTAT_RXFFLMASK))
		return -EAGAIN;
	return prx_r32(PRX_ASC0_BASE + ASC_RBUF) & 0xff;
}

static int prx300_asc_pending(struct udevice *dev, bool input)
{
	u32 fstat = prx_r32(PRX_ASC0_BASE + ASC_FSTAT);

	if (input)
		return (fstat & ASC_FSTAT_RXFFLMASK) ? 1 : 0;
	return ((fstat & ASC_FSTAT_TXFFLMASK) >> ASC_FSTAT_TXFFLSHIFT) ? 1 : 0;
}

static int prx300_asc_setbrg(struct udevice *dev, int baudrate)
{
	/* Keep SPL's calibrated 115200 baud untouched */
	return 0;
}

static const struct dm_serial_ops prx300_asc_ops = {
	.putc = prx300_asc_putc,
	.getc = prx300_asc_getc,
	.pending = prx300_asc_pending,
	.setbrg = prx300_asc_setbrg,
};

static const struct udevice_id prx300_asc_ids[] = {
	{ .compatible = "lantiq,asc" },
	{ }
};

U_BOOT_DRIVER(prx300_asc) = {
	.name = "prx300_asc",
	.id = UCLASS_SERIAL,
	.of_match = prx300_asc_ids,
	.ops = &prx300_asc_ops,
	.flags = DM_FLAG_PRE_RELOC,
};
