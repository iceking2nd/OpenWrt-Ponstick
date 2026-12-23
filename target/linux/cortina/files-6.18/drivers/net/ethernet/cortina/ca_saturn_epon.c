// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) 10G-EPON / 1G-EPON MAC & MPCP Backend
 *
 * Supports:
 *   - Mode 0: 1G-EPON      (1.25G / 1.25G)
 *   - Mode 1: 10G/1G-EPON  (10.3125G DS / 1.25G US)
 *   - Mode 2: 10G/10G-EPON (10.3125G / 10.3125G)
 *
 * Hardware block base: SATURN_PON_BASE + 0x0000..0x2fff (0xb4030000..0xb4032fff).
 * Verified register map & init sequence from Saturn SFU_E ca-ne.ko.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/kernel.h>

#include "ca_saturn_pon.h"

/* EPON MAC & MPCP register offsets from SATURN_PON_BASE (0xb4030000) */
#define EPON_TOP_INT_STATUS	0x0000
#define EPON_TOP_INT_ENABLE	0x0004
#define EPON_MAC_ADDR_HI	0x0018	/* bits 15:0 = mac[0..1] */
#define EPON_MAC_ADDR_LO	0x001c	/* mac[2..5] */

#define EPON_SUB1_INT_STATUS	0x01a0
#define EPON_SUB1_INT_ENABLE	0x01a4
#define EPON_SUB2_INT_STATUS	0x01c0
#define EPON_SUB2_INT_ENABLE	0x01c4

#define EPON_1G_TX_CFG		0x0834	/* bit 0 = 1G TX enable */
#define EPON_1G_RX_CFG		0x088c	/* bit 0 = 1G RX enable */

#define EPON_10G_TX_CFG		0x1004	/* bit 3 = 10G TX enable */
#define EPON_10G_RX_CFG		0x10b4	/* bit 7 = 10G RX enable */
#define EPON_10G_INT_STATUS	0x1370
#define EPON_10G_INT_ENABLE	0x1374

#define EPON_MPCP_INT_STATUS	0x2000
#define EPON_MPCP_INT_ENABLE	0x2004
#define EPON_MPCP_REG_STS_HI	0x2018	/* LLID 16..31 (2 bits each, 3=reg) */
#define EPON_MPCP_REG_STS_LO	0x201c	/* LLID 0..15  (2 bits each, 3=reg) */
#define EPON_MPCP_LLID_EN	0x2024	/* bitmask of enabled LLIDs */

static void epon_apply_identity(struct saturn_pon *p)
{
	u32 hi, lo;

	/* Exact byte packing from aal_mpcp_mac_addr_set */
	hi = (pon_rd(p, EPON_MAC_ADDR_HI) & ~0xffffU) |
	     ((u32)p->mac_addr[0] << 8) | p->mac_addr[1];
	lo = ((u32)p->mac_addr[2] << 24) | ((u32)p->mac_addr[3] << 16) |
	     ((u32)p->mac_addr[4] << 8) | p->mac_addr[5];

	pon_wr(p, EPON_MAC_ADDR_HI, hi);
	pon_wr(p, EPON_MAC_ADDR_LO, lo);
}

static void epon_refresh_state(struct saturn_pon *p)
{
	u32 lo = pon_rd(p, EPON_MPCP_REG_STS_LO);
	u32 hi = pon_rd(p, EPON_MPCP_REG_STS_HI);
	u32 mask = 0;
	int i;

	for (i = 0; i < 16; i++) {
		if (((lo >> (i * 2)) & 0x3U) == 0x3U)
			mask |= BIT(i);
		if (((hi >> (i * 2)) & 0x3U) == 0x3U)
			mask |= BIT(i + 16);
	}

	p->llid_reg_mask = mask;
	p->onu_state = mask ? 3 : 0; /* 3 = REGISTERED (maps to O5 equivalent) */
}

static int epon_set_llid(struct saturn_pon *p, u8 idx, bool enable)
{
	u32 reg;

	if (idx >= SATURN_MAX_LLIDS)
		return -EINVAL;

	reg = pon_rd(p, EPON_MPCP_LLID_EN);
	if (enable)
		reg |= BIT(idx);
	else
		reg &= ~BIT(idx);
	pon_wr(p, EPON_MPCP_LLID_EN, reg);

	/* Map LLID in PDC to Port 7 <-> Port 6 L2FE */
	if (enable)
		saturn_pdc_map_set(p, idx, 6, 7, 0, false);

	epon_refresh_state(p);
	return 0;
}

static int epon_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 r1g_tx, r1g_rx, r10g_tx, r10g_rx;

	/* 1. Mask EPON IRQs while configuring */
	pon_wr(p, EPON_TOP_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB1_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB2_INT_ENABLE, 0);
	pon_wr(p, EPON_10G_INT_ENABLE, 0);
	pon_wr(p, EPON_MPCP_INT_ENABLE, 0);

	/* 2. Program ONU MAC address for MPCP registration */
	epon_apply_identity(p);

	/* 3. Enable 1G / 10G EPON MAC TX & RX per speed mode (aal_pon_mac_enable_set) */
	r1g_tx = pon_rd(p, EPON_1G_TX_CFG) & ~BIT(0);
	r1g_rx = pon_rd(p, EPON_1G_RX_CFG) & ~BIT(0);
	r10g_tx = pon_rd(p, EPON_10G_TX_CFG) & ~BIT(3);
	r10g_rx = pon_rd(p, EPON_10G_RX_CFG) & ~BIT(7);

	if (mode == SATURN_PON_MODE_EPON_1G) {
		r1g_tx |= BIT(0);
		r1g_rx |= BIT(0);
	} else if (mode == SATURN_PON_MODE_EPON_D10G) {
		r10g_rx |= BIT(7);
		r1g_tx |= BIT(0);
	} else {
		/* SATURN_PON_MODE_EPON_BI10G */
		r10g_rx |= BIT(7);
		r10g_tx |= BIT(3);
	}

	pon_wr(p, EPON_1G_TX_CFG, r1g_tx);
	pon_wr(p, EPON_1G_RX_CFG, r1g_rx);
	pon_wr(p, EPON_10G_TX_CFG, r10g_tx);
	pon_wr(p, EPON_10G_RX_CFG, r10g_rx);

	/* 4. Enable LLID 0 registration in MPCP */
	epon_set_llid(p, 0, true);

	/* 5. Clear & enable EPON + MPCP IRQs (__epon_intr_src_enable) */
	pon_wr(p, EPON_SUB1_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_SUB2_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_10G_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_MPCP_INT_STATUS, 0xffffffffU);

	pon_wr(p, EPON_SUB1_INT_ENABLE, 0x00000040U);
	pon_wr(p, EPON_SUB2_INT_ENABLE, pon_rd(p, EPON_SUB2_INT_ENABLE) | BIT(9));
	pon_wr(p, EPON_10G_INT_ENABLE, BIT(17) | BIT(18));
	pon_wr(p, EPON_MPCP_INT_ENABLE, 0x0000004dU);
	pon_wr(p, EPON_TOP_INT_ENABLE, 0x0000000aU);

	/* 6. Enable laser burst TX */
	saturn_psds_burst_enable(p, true);

	epon_refresh_state(p);
	dev_info(p->parent_dev,
		 "saturn-pon: EPON mode=%d MAC/MPCP started (mac=%pM 1g=%x/%x 10g=%x/%x)\n",
		 mode, p->mac_addr, r1g_rx & 1, r1g_tx & 1,
		 !!(r10g_rx & BIT(7)), !!(r10g_tx & BIT(3)));
	return 0;
}

static void epon_stop(struct saturn_pon *p)
{
	pon_wr(p, EPON_TOP_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB1_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB2_INT_ENABLE, 0);
	pon_wr(p, EPON_10G_INT_ENABLE, 0);
	pon_wr(p, EPON_MPCP_INT_ENABLE, 0);
	pon_wr(p, EPON_1G_TX_CFG, pon_rd(p, EPON_1G_TX_CFG) & ~BIT(0));
	pon_wr(p, EPON_1G_RX_CFG, pon_rd(p, EPON_1G_RX_CFG) & ~BIT(0));
	pon_wr(p, EPON_10G_TX_CFG, pon_rd(p, EPON_10G_TX_CFG) & ~BIT(3));
	pon_wr(p, EPON_10G_RX_CFG, pon_rd(p, EPON_10G_RX_CFG) & ~BIT(7));
}

static void epon_irq(struct saturn_pon *p)
{
	u32 top_en = pon_rd(p, EPON_TOP_INT_ENABLE);
	u32 top_sts = pon_rd(p, EPON_TOP_INT_STATUS) & top_en;
	u32 mpcp_sts, sub1, sub2, sub10g;
	u32 prev_mask = p->llid_reg_mask;

	if (!top_sts)
		return;

	pon_wr(p, EPON_TOP_INT_ENABLE, 0);

	sub1 = pon_rd(p, EPON_SUB1_INT_STATUS) & pon_rd(p, EPON_SUB1_INT_ENABLE);
	if (sub1)
		pon_wr(p, EPON_SUB1_INT_STATUS, sub1);

	sub2 = pon_rd(p, EPON_SUB2_INT_STATUS) & pon_rd(p, EPON_SUB2_INT_ENABLE);
	if (sub2)
		pon_wr(p, EPON_SUB2_INT_STATUS, sub2);

	sub10g = pon_rd(p, EPON_10G_INT_STATUS) & pon_rd(p, EPON_10G_INT_ENABLE);
	if (sub10g)
		pon_wr(p, EPON_10G_INT_STATUS, sub10g);

	mpcp_sts = pon_rd(p, EPON_MPCP_INT_STATUS) & pon_rd(p, EPON_MPCP_INT_ENABLE);
	if (mpcp_sts)
		pon_wr(p, EPON_MPCP_INT_STATUS, mpcp_sts);

	epon_refresh_state(p);
	if (p->llid_reg_mask != prev_mask) {
		dev_info_ratelimited(p->parent_dev,
				     "saturn-pon: EPON LLID reg mask 0x%08x -> 0x%08x (mpcp=0x%08x)\n",
				     prev_mask, p->llid_reg_mask, mpcp_sts);
	}

	pon_wr(p, EPON_TOP_INT_ENABLE, top_en);
}

static int epon_dump_regs(struct saturn_pon *p, char *buf, size_t max_len)
{
	return scnprintf(buf, max_len,
		"EPON: top_sts=0x%08x top_en=0x%08x 1g_tx=0x%08x 1g_rx=0x%08x\n"
		"      10g_tx=0x%08x 10g_rx=0x%08x mpcp_sts=0x%08x reg_lo=0x%08x reg_hi=0x%08x\n",
		pon_rd(p, EPON_TOP_INT_STATUS),
		pon_rd(p, EPON_TOP_INT_ENABLE),
		pon_rd(p, EPON_1G_TX_CFG),
		pon_rd(p, EPON_1G_RX_CFG),
		pon_rd(p, EPON_10G_TX_CFG),
		pon_rd(p, EPON_10G_RX_CFG),
		pon_rd(p, EPON_MPCP_INT_STATUS),
		pon_rd(p, EPON_MPCP_REG_STS_LO),
		pon_rd(p, EPON_MPCP_REG_STS_HI));
}

const struct saturn_pon_ops saturn_epon_ops = {
	.name		= "epon",
	.init		= epon_init,
	.stop		= epon_stop,
	.irq		= epon_irq,
	.refresh_state	= epon_refresh_state,
	.apply_identity	= epon_apply_identity,
	.set_llid	= epon_set_llid,
	.dump_regs	= epon_dump_regs,
};
