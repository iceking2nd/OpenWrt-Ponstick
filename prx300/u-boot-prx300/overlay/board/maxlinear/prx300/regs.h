/* SPDX-License-Identifier: GPL-2.0+ */
/* MaxLinear / Intel PRX300 (PRX126) verified KSEG1 MMIO register map. */
#ifndef PRX300_REGS_H
#define PRX300_REGS_H

#include <linux/types.h>
#include <linux/bitops.h>

/* Memory & bus helpers:
 * On PRX300 in U-Boot (non-EVA), KSEG0 0x80000000..0x9fffffff and
 * KSEG1 0xa0000000..0xbfffffff map CPU DDR low 512M while DMA masters
 * access DDR at physical 0x20000000..0x3fffffff. */
#define PRX_DDR_DMA_ADDR(ptr)	((((ulong)(ptr)) & 0x1fffffffUL) | 0x20000000UL)
#define PRX_KSEG1(ptr)		((((ulong)(ptr)) & 0x1fffffffUL) | 0xa0000000UL)

/* Lantiq ASC0 UART (115200 8N1, already clocked by SPL) */
#define PRX_ASC0_BASE		0xb6380000UL
#define ASC_TBUF		0x20
#define ASC_RBUF		0x24
#define ASC_STATE		0x14
#define ASC_WHBSTATE		0x18
#define ASC_FSTAT		0x48
#define ASC_FSTAT_RXFFLMASK	0x003f
#define ASC_FSTAT_TXFFLMASK	0x3f00
#define ASC_FSTAT_TXFFLSHIFT	8

/* RCU (Reset Control Unit) */
#define PRX_RCU_BASE		0xb6100000UL
#define RCU_RST_REQ		0x10
#define RCU_RST_STAT		0x14
#define RCU_RST_REQ2		0x48
#define RCU_STAT_PLL0B		BIT(24)
#define RCU_STAT_SYSERR		BIT(25)
#define RCU_STAT_EJTAG		BIT(26)
#define RCU_STAT_POR		BIT(27)
#define RCU_STAT_GLOBAL_SW	BIT(30)
#define RCU_STAT_WDT		BIT(31)
#define RCU_RST_GLOBAL		BIT(30)
#define RCU_RST_GPHY		BIT(29)
#define RCU_RST_GSWIP		BIT(21)
#define RCU_RST_COMBOPHY	BIT(18)
#define RCU_RST_XPCS1		BIT(15)
#define RCU_RST_XPCS0		BIT(14)
#define RCU_RST_CBPHY1		BIT(13)
#define RCU_RST_CBPHY0		BIT(12)
#define RCU_RST2_GPHY_A		BIT(27)
#define RCU_RST2_GPHY_B		BIT(28)

/* Chiptop / Sysconf */
#define PRX_CHIPTOP_BASE	0xb6180000UL
#define CHIPTOP_IFMUX		0x120
#define CHIPTOP_UART_CFG	0x124

/* CGU (Clock Generation Unit) */
#define PRX_CGU_BASE		0xb6200000UL
#define CGU_PLL0A_CFG0		0x008
#define CGU_PLL0A_CFG1		0x00c
#define CGU_PLL1_CFG0		0x064
#define CGU_PLL1_CLK0		0x068
#define CGU_PLL1_CFG1		0x06c
#define CGU_PLL3_CFG0		0x084
#define CGU_PLL3_CFG1		0x088
#define CGU_PLL3_CFG2		0x08c
#define CGU_GATE0_SR		0x120
#define CGU_GATE0_CR		0x124
#define CGU_GATE1_SR		0x140
#define CGU_CBPHY_CLK		0x228

/* GPIO0 (32 GPIOs, bit 25 = SFP+ RX_LOS) */
#define PRX_GPIO0_BASE		0xb6300000UL
#define GPIO_OUT		0x00
#define GPIO_DIR		0x08
#define GPIO_OUTCLR		0x44
#define GPIO_DIRSET		0x48
#define PRX_GPIO_SFP_RX_LOS	25

/* MIPS GIC VPE-Local watchdog (CPU0: 0xb2328090 / 0xb2328094 / 0xb2328098) */
#define PRX_GIC_VL_BASE		0xb2328000UL
#define GIC_VL_WD_CONFIG0	0x090
#define GIC_VL_WD_COUNT0	0x094
#define GIC_VL_WD_INITIAL0	0x098

/* 4Kec Bootcore SRAM mailbox doorbell (matches vendor secboot) */
#define PRX_4KEC_MBX_BASE	0xbf200000UL
#define PRX_4KEC_MAGIC_REG	(PRX_4KEC_MBX_BASE + 0x03f0)
#define PRX_4KEC_ADDR_REG	(PRX_4KEC_MBX_BASE + 0x03f4)
#define PRX_4KEC_SIZE_REG	(PRX_4KEC_MBX_BASE + 0x03f8)
#define PRX_4KEC_HIGH_REG	(PRX_4KEC_MBX_BASE + 0x03fc)
#define PRX_4KEC_STATUS_REG	(PRX_4KEC_MBX_BASE + 0x13f8)
#define PRX_4KEC_MAGIC		0x344b6563U /* "4Kec" */
#define PRX_4KEC_READY		0x00000100U

/* DMA1 TX (0xb8200000) and DMA1 RX (0xb8300000) */
#define PRX_DMA1TX_BASE		0xb8200000UL
#define PRX_DMA1RX_BASE		0xb8300000UL
#define DMA_CTRL		0x10
#define DMA_CPOLL		0x14
#define DMA_CS			0x18
#define DMA_CCTRL		0x1c
#define DMA_CDBA		0x20
#define DMA_CDLEN		0x24
#define DMA_CIE			0x2c
#define DMA_PS			0x40
#define DMA_PCTRL		0x44
#define DMA_TX_CFG		0xf4
#define DMA_TX_EN		0xf8

/* GSWIP 3.1 XGMAC & Switch Core */
#define PRX_GSW_MAC_BASE	0xb8440000UL
#define PRX_GSW_CORE_BASE	0xb8450000UL

/* ComboPHY & XPCS (LAN0 = 0x1a342000, LAN1 SFP+ = 0x1a842000) */
#define PRX_COMBOPHY0_BASE	0xba300000UL
#define PRX_COMBOPHY1_BASE	0xba800000UL
#define PRX_XPCS0_BASE		0xba342000UL
#define PRX_XPCS1_BASE		0xba842000UL

static inline u32 prx_r32(ulong addr)
{
	return *(volatile u32 *)addr;
}

static inline void prx_w32(ulong addr, u32 val)
{
	*(volatile u32 *)addr = val;
}

static inline void prx_rmw32(ulong addr, u32 clr, u32 set)
{
	prx_w32(addr, (prx_r32(addr) & ~clr) | set);
}

#endif /* PRX300_REGS_H */
