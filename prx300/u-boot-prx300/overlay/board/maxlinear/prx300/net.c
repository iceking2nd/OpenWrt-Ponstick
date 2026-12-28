// SPDX-License-Identifier: GPL-2.0+
/* MaxLinear PRX300 / PRX126 DM_ETH driver (GSWIP 3.1 + XGMAC + DMA1TX/DMA1RX).
 * Matches vendor U-Boot 2016.07 prx300-eth register sequence directly without
 * requiring PPV4/CQM/BM firmware. */
#include <config.h>
#include <cpu_func.h>
#include <dm.h>
#include <env.h>
#include <errno.h>
#include <net.h>
#include <stdio.h>
#include <linux/delay.h>
#include <linux/string.h>
#include "regs.h"
#include "pce_mc.h"
#include "xpcs.h"

#define NUM_RX_DESCS	4
#define NUM_TX_DESCS	8
#define PKT_BUF_SIZE	1536

struct prx_dma_desc {
	u32 dw0;
	u32 dw1;
	u32 data_ptr;
	u32 status;
} __aligned(16);

#define DESC_OWN	BIT(31)
#define DESC_C		BIT(30)
#define DESC_SOP	BIT(29)
#define DESC_EOP	BIT(28)

static struct prx_dma_desc rx_descs[NUM_RX_DESCS] __aligned(32);
static struct prx_dma_desc tx_descs[NUM_TX_DESCS] __aligned(32);
static u8 rx_bufs[NUM_RX_DESCS][2048] __aligned(32);
static u8 tx_bufs[NUM_TX_DESCS][2048] __aligned(32);
static int rx_idx;
static int tx_idx;
static bool hw_inited;

/* ---- GSWIP 3.1 Core & XGMAC indirect register helpers ---- */

static inline u32 gsw_r32(u32 reg_word)
{
	return prx_r32(PRX_GSW_CORE_BASE + ((u32)reg_word << 2));
}

static inline void gsw_w32(u32 reg_word, u32 val)
{
	prx_w32(PRX_GSW_CORE_BASE + ((u32)reg_word << 2), val);
}

static void gsw_rmw(u32 reg_word, u32 shift, u32 size, u32 val)
{
	u32 mask = ((1U << size) - 1U) << shift;
	u32 cur = gsw_r32(reg_word);

	gsw_w32(reg_word, (cur & ~mask) | ((val << shift) & mask));
}

static void gsw_load_pce_microcode(u32 num_ports)
{
	u32 i;

	for (i = 0; i < num_ports; i++) {
		gsw_rmw(0x0a80 + i * 6, 0, 1, 0);
		gsw_rmw(0x0bc0 + i * 6, 0, 1, 0);
	}
	/* Disable parser during microcode load */
	gsw_rmw(0x0456, 3, 1, 0);

	for (i = 0; i < 256; i++) {
		while (prx_r32(PRX_GSW_CORE_BASE + 0x113c) & 0x8000)
			;
		prx_w32(PRX_GSW_CORE_BASE + 0x1138, i);
		/* Stock order (0xa0434b74 + 0xa044dc5c):
		 * 0x1128 = val3 (1st u16), 0x112c = val2, 0x1130 = val1, 0x1134 = val0 (4th u16). */
		prx_w32(PRX_GSW_CORE_BASE + 0x1128, prx300_pce_mc[i].val3);
		prx_w32(PRX_GSW_CORE_BASE + 0x112c, prx300_pce_mc[i].val2);
		prx_w32(PRX_GSW_CORE_BASE + 0x1130, prx300_pce_mc[i].val1);
		prx_w32(PRX_GSW_CORE_BASE + 0x1134, prx300_pce_mc[i].val0);
		/* Table 0 (microcode), write (0x20), busy (0x8000) */
		prx_w32(PRX_GSW_CORE_BASE + 0x113c, 0x8020);
		while (prx_r32(PRX_GSW_CORE_BASE + 0x113c) & 0x8000)
			;
		prx_w32(PRX_GSW_CORE_BASE + 0x113c, 0);
	}

	/* Enable parser and ports */
	gsw_rmw(0x0456, 3, 1, 1);
	for (i = 0; i < num_ports; i++)
		gsw_rmw(0x0080 + i * 2, 0, 1, 1);
	gsw_rmw(0x004a, 10, 2, 0);
}

/* Indirect XGMAC access for mac idx 0..2 (ctrl at 0xb8441298 + idx*0x100) */
static inline ulong xgmac_ctrl(int idx) { return PRX_GSW_MAC_BASE + 0x1298 + (u32)idx * 0x100; }
static inline ulong xgmac_lo(int idx)   { return PRX_GSW_MAC_BASE + 0x1290 + (u32)idx * 0x100; }
static inline ulong xgmac_hi(int idx)   { return PRX_GSW_MAC_BASE + 0x1294 + (u32)idx * 0x100; }

static u32 xgmac_rd(int idx, u16 reg)
{
	ulong c = xgmac_ctrl(idx);

	prx_w32(c, 0x8000U | (reg & 0x3fffU));
	while (prx_r32(c) & 0x8000U)
		;
	return (prx_r32(xgmac_hi(idx)) << 16) | (prx_r32(xgmac_lo(idx)) & 0xffffU);
}

static void xgmac_wr(int idx, u16 reg, u32 val)
{
	ulong c = xgmac_ctrl(idx);

	prx_w32(xgmac_hi(idx), val >> 16);
	prx_w32(xgmac_lo(idx), val & 0xffffU);
	prx_w32(c, 0xc000U | (reg & 0x3fffU));
	while (prx_r32(c) & 0x8000U)
		;
}

static void xgmac_init_port(int idx, enum prx_xpcs_mode mode)
{
	ulong mac_en = PRX_GSW_MAC_BASE + 0x1200 + ((u32)idx << 8);
	ulong mac_op = PRX_GSW_MAC_BASE + 0x1270 + ((u32)idx << 8);
	ulong lmac_ctrl = PRX_GSW_MAC_BASE + 0x240c + (u32)idx * 48;
	u32 v;

	/* Match vendor U-Boot (0xa0435610..0xa04362c0, mode=11 AUTO):
	 * 1. Set MTU = 10000 (0x2710) */
	prx_w32(PRX_GSW_MAC_BASE + 0x1208 + ((u32)idx << 8), 0x2710);

	/* 2. Clear TX bit 16 and RX bits 8:6 (ACS/CRC strip) */
	v = xgmac_rd(idx, 0x0000);
	xgmac_wr(idx, 0x0000, v & ~BIT(16));
	v = xgmac_rd(idx, 0x0004);
	xgmac_wr(idx, 0x0004, v & ~0x01c0U);

	/* 3. Enable XGMAC reg 0x0140 bit 8 (vendor 0xa04347b8) */
	v = xgmac_rd(idx, 0x0140);
	xgmac_wr(idx, 0x0140, v | BIT(8));

	/* 4. Packet filter (0x0008): PR=1, PM=1, RA=1, VTFE=0 */
	v = xgmac_rd(idx, 0x0008);
	xgmac_wr(idx, 0x0008, (v & ~BIT(16)) | BIT(31) | BIT(4) | BIT(0));

	/* 5. MAC_OP_CFG (0xb8441270): speed=7 (bit15=1, bits12:11=3 -> AUTO XGMII),
	 *    duplex bits[14:13]=0 (AUTO), link bits[10:9]=0 (AUTO from XPCS),
	 *    and LMAC link bits[3:2]=0 (AUTO). */
	v = prx_r32(mac_op) & 0x67ffU;
	v |= BIT(15) | (3U << 11);
	v &= ~0x6600U;
	prx_w32(mac_op, v);
	prx_rmw32(lmac_ctrl, 0x0cU, 0);

	if (mode == PRX_XPCS_2P5G_SGMII) {
		prx_rmw32(mac_en, 0, BIT(2) | BIT(1));
		prx_w32(PRX_GSW_MAC_BASE + 0x1278 + ((u32)idx << 8), 3);
	}

	/* 6. Enable RXQ0 / TXQ0 (reg 0x00d0 bits 20:19) */
	v = xgmac_rd(idx, 0x00d0);
	xgmac_wr(idx, 0x00d0, v | BIT(20) | BIT(19));

	/* 7. Enable TX (0x0000 bit 0) and RX (0x0004 bit 0) */
	v = xgmac_rd(idx, 0x0000);
	xgmac_wr(idx, 0x0000, v | BIT(0));
	v = xgmac_rd(idx, 0x0004);
	xgmac_wr(idx, 0x0004, v | BIT(0));
}

static void prx300_dma_halt(void)
{
	int i;

	prx_w32(PRX_DMA1RX_BASE + DMA_CS, 0);
	prx_rmw32(PRX_DMA1RX_BASE + DMA_CCTRL, BIT(0), 0);
	for (i = 0; i < 10000; i++)
		if (!(prx_r32(PRX_DMA1RX_BASE + DMA_CCTRL) & BIT(0)))
			break;

	prx_w32(PRX_DMA1TX_BASE + DMA_CS, 0);
	prx_rmw32(PRX_DMA1TX_BASE + DMA_CCTRL, BIT(0), 0);
	for (i = 0; i < 10000; i++)
		if (!(prx_r32(PRX_DMA1TX_BASE + DMA_CCTRL) & BIT(0)))
			break;
}

static void prx300_dma_init(void)
{
	int i;
	volatile struct prx_dma_desc *rd = (volatile struct prx_dma_desc *)PRX_KSEG1(rx_descs);
	volatile struct prx_dma_desc *td = (volatile struct prx_dma_desc *)PRX_KSEG1(tx_descs);

	rx_idx = 0;
	tx_idx = 0;

	/* Flush & invalidate cached KSEG0 lines for descriptors before uncached KSEG1 writes */
	flush_dcache_range((ulong)rx_descs, (ulong)rx_descs + sizeof(rx_descs));
	invalidate_dcache_range((ulong)rx_descs, (ulong)rx_descs + sizeof(rx_descs));
	flush_dcache_range((ulong)tx_descs, (ulong)tx_descs + sizeof(tx_descs));
	invalidate_dcache_range((ulong)tx_descs, (ulong)tx_descs + sizeof(tx_descs));

	/* DMA1 RX channel 0 (matches vendor 0xa0434194..0xa0434224) */
	prx_rmw32(PRX_DMA1RX_BASE + DMA_CTRL, 0, BIT(0));
	prx_w32(PRX_DMA1RX_BASE + DMA_PS, 0);
	prx_w32(PRX_DMA1RX_BASE + DMA_PCTRL, 0x1528);
	prx_w32(PRX_DMA1RX_BASE + DMA_CS, 0);
	prx_w32(PRX_DMA1RX_BASE + DMA_CCTRL, BIT(1));
	while (prx_r32(PRX_DMA1RX_BASE + DMA_CCTRL) & BIT(1))
		;
	prx_w32(PRX_DMA1RX_BASE + DMA_CPOLL, 0x80000180U);
	prx_w32(PRX_DMA1RX_BASE + DMA_CDBA, PRX_DDR_DMA_ADDR(rx_descs));
	prx_w32(PRX_DMA1RX_BASE + DMA_CDLEN, NUM_RX_DESCS);
	prx_w32(PRX_DMA1RX_BASE + DMA_CIE, 0);
	prx_w32(PRX_DMA1RX_BASE + 0x28, 0x3fU); /* clear stale CIS */
	prx_w32(PRX_DMA1RX_BASE + DMA_CCTRL, 0x00010000U);
	prx_rmw32(PRX_DMA1RX_BASE + DMA_TX_CFG, BIT(0), 0);
	prx_rmw32(PRX_DMA1RX_BASE + DMA_TX_EN, 0, BIT(0));

	/* DMA1 TX channel 0 (matches vendor 0xa0434228..0xa04342b4) */
	prx_rmw32(PRX_DMA1TX_BASE + DMA_TX_CFG, BIT(0), 0);
	prx_w32(PRX_DMA1TX_BASE + DMA_PS, 0);
	prx_w32(PRX_DMA1TX_BASE + DMA_PCTRL, 0x1528);
	prx_w32(PRX_DMA1TX_BASE + DMA_CS, 0);
	prx_w32(PRX_DMA1TX_BASE + DMA_CCTRL, BIT(1));
	while (prx_r32(PRX_DMA1TX_BASE + DMA_CCTRL) & BIT(1))
		;
	prx_w32(PRX_DMA1TX_BASE + DMA_CPOLL, 0x80000180U);
	prx_w32(PRX_DMA1TX_BASE + DMA_CDBA, PRX_DDR_DMA_ADDR(tx_descs));
	prx_w32(PRX_DMA1TX_BASE + DMA_CDLEN, NUM_TX_DESCS);
	prx_w32(PRX_DMA1TX_BASE + DMA_CIE, 0);
	prx_w32(PRX_DMA1TX_BASE + 0x28, 0x3fU); /* clear stale CIS */
	prx_w32(PRX_DMA1TX_BASE + DMA_CCTRL, 0x00010100U);
	prx_w32(PRX_DMA1TX_BASE + DMA_CTRL, 0x80040200U);
	prx_rmw32(PRX_DMA1TX_BASE + DMA_TX_CFG, BIT(0), 0);
	prx_rmw32(PRX_DMA1TX_BASE + DMA_TX_EN, 0, BIT(0));

	for (i = 0; i < NUM_TX_DESCS; i++) {
		td[i].dw0 = 0;
		td[i].dw1 = 0;
		td[i].data_ptr = 0;
		td[i].status = 0;
	}
	for (i = 0; i < NUM_RX_DESCS; i++) {
		flush_dcache_range((ulong)rx_bufs[i], (ulong)rx_bufs[i] + PKT_BUF_SIZE);
		invalidate_dcache_range((ulong)rx_bufs[i], (ulong)rx_bufs[i] + PKT_BUF_SIZE);
		rd[i].dw0 = 0;
		rd[i].dw1 = 0;
		rd[i].data_ptr = PRX_DDR_DMA_ADDR(rx_bufs[i]) & ~7U;
		rd[i].status = DESC_OWN | PKT_BUF_SIZE;
	}
	for (i = 0; i < NUM_TX_DESCS; i++) {
		flush_dcache_range((ulong)tx_bufs[i], (ulong)tx_bufs[i] + PKT_BUF_SIZE);
		invalidate_dcache_range((ulong)tx_bufs[i], (ulong)tx_bufs[i] + PKT_BUF_SIZE);
	}
	__asm__ volatile ("sync" ::: "memory");

	/* Enable RX channel 0 */
	prx_w32(PRX_DMA1RX_BASE + DMA_CS, 0);
	prx_rmw32(PRX_DMA1RX_BASE + DMA_CCTRL, 0, BIT(0));
}

static void prx300_sw_init(void)
{
	enum prx_xpcs_mode lan0_mode, lan1_mode;
	u32 pinfo, num_ports, total_ports, i;

	lan0_mode = prx300_xpcs_parse_mode(env_get("lan0-xpcs-mode"));
	lan1_mode = prx300_xpcs_parse_mode(env_get("lan1-xpcs-mode"));

	/* Match vendor 0xa0435518..0xa04355a8 RCU reset sequence exactly */
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, 0, 0x0005f000U);
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, BIT(18), 0);
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, BIT(13) | BIT(12), 0);
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, BIT(15) | BIT(14), 0);
	prx_rmw32(PRX_CHIPTOP_BASE + CHIPTOP_IFMUX, 0x1fU, 0x0fU);

	prx300_xpcs_init_all(lan0_mode, lan1_mode);

	/* Release GSWIP reset */
	prx_rmw32(PRX_RCU_BASE + RCU_RST_REQ, RCU_RST_GSWIP, 0);
	udelay(100);

	pinfo = prx_r32(PRX_GSW_CORE_BASE + 0x1c);
	num_ports = pinfo & 0xfU;
	total_ports = ((pinfo & 0xf0U) >> 4) + num_ports;
	if (!num_ports || num_ports > 16)
		num_ports = 7;
	if (!total_ports || total_ports > 16)
		total_ports = 7;

	gsw_load_pce_microcode(num_ports);

	/* Initialize XGMAC 0..2 (MAC2 = LAN1 SFP+ host port) */
	xgmac_init_port(0, PRX_XPCS_1G_XAUI);
	xgmac_init_port(1, lan0_mode);
	xgmac_init_port(2, lan1_mode);

	/* Enable GSWIP ports, PCE port ctrl, global switch enable & CGU gate (0xa04362d4..0xa0436350) */
	for (i = 0; i < total_ports; i++) {
		prx_rmw32(PRX_GSW_CORE_BASE + 0x2a00 + i * 24, 0, BIT(0));
		prx_rmw32(PRX_GSW_CORE_BASE + 0x2f00 + i * 24, 0, BIT(0));
		prx_w32(PRX_GSW_CORE_BASE + 0x0200 + i * 8, 1);
	}
	prx_rmw32(PRX_GSW_MAC_BASE, 0, BIT(15));
	prx_w32(PRX_CGU_BASE + CGU_GATE0_CR,
		prx_r32(PRX_CGU_BASE + CGU_GATE0_SR) | BIT(28));

	/* Initial DMA1RX / DMA1TX global enable (matches vendor 0xa04363a8..0xa0436420) */
	prx_rmw32(PRX_DMA1RX_BASE + DMA_TX_CFG, BIT(0), 0);
	prx_rmw32(PRX_DMA1RX_BASE + DMA_TX_EN, 0, BIT(0));
	prx_rmw32(PRX_DMA1TX_BASE + DMA_CTRL, 0, BIT(0));
	prx_rmw32(PRX_DMA1TX_BASE + DMA_TX_CFG, BIT(0), 0);
	prx_rmw32(PRX_DMA1TX_BASE + DMA_TX_EN, 0, BIT(0));

	/* Allow peer switch brief SerDes lock window after XPCS bringup */
	for (i = 0; i < 50; i++) {
		if (prx300_xpcs_lan1_link_up())
			break;
		udelay(10000);
	}
	printf("PRX300: lan1 link %s\n", prx300_xpcs_lan1_link_up() ? "UP" : "DOWN");
}

void prx300_eth_reinit_xpcs(void)
{
	hw_inited = false;
	prx300_sw_init();
	prx300_dma_init();
	hw_inited = true;
}

static int prx300_eth_start(struct udevice *dev)
{
	if (!hw_inited) {
		prx300_sw_init();
		hw_inited = true;
	}
	prx300_dma_init();
	return 0;
}

static void prx300_eth_stop(struct udevice *dev)
{
	prx300_dma_halt();
}

static int prx300_eth_send(struct udevice *dev, void *packet, int length)
{
	volatile struct prx_dma_desc *td =
		(volatile struct prx_dma_desc *)PRX_KSEG1(&tx_descs[tx_idx]);
	u8 *buf = tx_bufs[tx_idx];
	int i, send_len;

	if (length <= 0 || length > PKT_BUF_SIZE)
		return -EINVAL;

	for (i = 0; i < 1000; i++) {
		if (!(td->status & DESC_OWN))
			break;
		udelay(10);
	}
	if (td->status & DESC_OWN)
		return -ETIMEDOUT;

	send_len = length < 60 ? 60 : length;
	/* Write directly to uncached KSEG1 so DMA1TX sees packet immediately */
	{
		u8 *ubuf = (u8 *)PRX_KSEG1(buf);

		memcpy(ubuf, packet, length);
		if (send_len > length)
			memset(ubuf + length, 0, send_len - length);
	}
	__asm__ volatile ("sync" ::: "memory");

	td->dw0 = 0;
	td->dw1 = 0;
	td->data_ptr = PRX_DDR_DMA_ADDR(buf) & ~7U;
	td->status = DESC_OWN | DESC_SOP | DESC_EOP | (u32)send_len;
	__asm__ volatile ("sync" ::: "memory");

	tx_idx = (tx_idx + 1) % NUM_TX_DESCS;
	prx_w32(PRX_DMA1TX_BASE + DMA_CS, 0);
	prx_rmw32(PRX_DMA1TX_BASE + DMA_CCTRL, 0, BIT(0));
	return 0;
}

static int prx300_eth_recv(struct udevice *dev, int flags, uchar **packetp)
{
	volatile struct prx_dma_desc *rd =
		(volatile struct prx_dma_desc *)PRX_KSEG1(&rx_descs[rx_idx]);
	u32 st = rd->status;
	int len;

	if ((st & DESC_OWN) || !(st & DESC_C))
		return -EAGAIN;

	len = st & 0xffffU;
	if (len <= 0 || len > PKT_BUF_SIZE) {
		rd->status = DESC_OWN | PKT_BUF_SIZE;
		rx_idx = (rx_idx + 1) % NUM_RX_DESCS;
		return -EAGAIN;
	}

	invalidate_dcache_range((ulong)rx_bufs[rx_idx], (ulong)rx_bufs[rx_idx] + len);
	*packetp = (uchar *)PRX_KSEG1(rx_bufs[rx_idx]);
	return len;
}

static int prx300_eth_free_pkt(struct udevice *dev, uchar *packet, int length)
{
	volatile struct prx_dma_desc *rd =
		(volatile struct prx_dma_desc *)PRX_KSEG1(&rx_descs[rx_idx]);

	rd->dw0 = 0;
	rd->dw1 = 0;
	rd->data_ptr = PRX_DDR_DMA_ADDR(rx_bufs[rx_idx]) & ~7U;
	rd->status = DESC_OWN | PKT_BUF_SIZE;
	__asm__ volatile ("sync" ::: "memory");

	rx_idx = (rx_idx + 1) % NUM_RX_DESCS;
	return 0;
}

static int prx300_eth_probe(struct udevice *dev)
{
	const char *lan0 = env_get("lan0-xpcs-mode") ?: "1G_XAUI_MODE";
	const char *lan1 = env_get("lan1-xpcs-mode") ?: "10G_KR_MODE";

	printf("lan-0 config to %s, lan-1 config to %s, ", lan0, lan1);
	return 0;
}

static const struct eth_ops prx300_eth_ops = {
	.start = prx300_eth_start,
	.send = prx300_eth_send,
	.recv = prx300_eth_recv,
	.free_pkt = prx300_eth_free_pkt,
	.stop = prx300_eth_stop,
};

static const struct udevice_id prx300_eth_ids[] = {
	{ .compatible = "maxlinear,prx300-eth" },
	{ }
};

U_BOOT_DRIVER(prx300_eth) = {
	.name = "prx300-eth",
	.id = UCLASS_ETH,
	.of_match = prx300_eth_ids,
	.probe = prx300_eth_probe,
	.ops = &prx300_eth_ops,
	.plat_auto = sizeof(struct eth_pdata),
};
