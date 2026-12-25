// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) GPON (2.5G/1.25G) MAC Backend
 *
 * Hardware block base: SATURN_PON_BASE + 0x6000 (0xb4036000..0xb4036fff).
 * Verified register map & init sequence from Saturn SFU_E ca-ne.ko.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/kernel.h>

#include "ca_saturn_pon.h"

/* GPON MAC register offsets from SATURN_PON_BASE (0xb4030000) */
#define GPON_VENDOR_ID		0x6014
#define GPON_VSSN		0x6018
#define GPON_PASSWD_HI		0x601c	/* bytes 0..1 */
#define GPON_PASSWD_MID		0x6020	/* bytes 2..5 */
#define GPON_PASSWD_LO		0x6024	/* bytes 6..9 */
#define GPON_TOP_INT_STATUS	0x6084
#define GPON_TOP_INT_ENABLE	0x6088
#define GPON_SUB0_INT_STATUS	0x608c
#define GPON_SUB0_INT_ENABLE	0x6090
#define GPON_ONU_STATE_REG	0x60bc	/* bits 18:16 = O1..O7, bits 7:0 = ONU-ID */
#define GPON_EQD_REG		0x60c0
#define GPON_MAC_CTRL		0x6114	/* bit 1 = active (aal_gpon_active_set) */
#define GPON_TCONT_ACCESS	0x612c	/* idx << 16, bit 31 busy, bit 30 write */
#define GPON_TCONT_DATA		0x6130
#define GPON_DS_GEM_ACCESS	0x6134	/* idx << 16 */
#define GPON_DS_GEM_DATA	0x6138
#define GPON_US_GEM_ACCESS	0x616c
#define GPON_US_GEM_DATA	0x6170

static int gpon_poll_indirect(struct saturn_pon *p, u32 acc_reg)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if (!(pon_rd(p, acc_reg) & BIT(31)))
			return 0;
		udelay(1);
	}
	return -ETIMEDOUT;
}

static void gpon_apply_identity(struct saturn_pon *p)
{
	u32 vid, vssn, pw_hi, pw_mid, pw_lo;
	const u8 *pw = p->reg_id; /* First 10 bytes = GPON PLOAM password */

	vid = ((u32)p->serial[0] << 24) | ((u32)p->serial[1] << 16) |
	      ((u32)p->serial[2] << 8) | p->serial[3];
	vssn = ((u32)p->serial[4] << 24) | ((u32)p->serial[5] << 16) |
	       ((u32)p->serial[6] << 8) | p->serial[7];

	pon_wr(p, GPON_VENDOR_ID, vid);
	pon_wr(p, GPON_VSSN, vssn);

	/* Exact byte packing from aal_gpon_passwd_set */
	pw_hi = ((u32)pw[0] << 8) | pw[1];
	pw_mid = ((u32)pw[2] << 24) | ((u32)pw[3] << 16) |
		 ((u32)pw[4] << 8) | pw[5];
	pw_lo = ((u32)pw[6] << 24) | ((u32)pw[7] << 16) |
		((u32)pw[8] << 8) | pw[9];

	pon_wr(p, GPON_PASSWD_HI, pw_hi & 0xffffU);
	pon_wr(p, GPON_PASSWD_MID, pw_mid);
	pon_wr(p, GPON_PASSWD_LO, pw_lo);
}

static int gpon_set_tcont(struct saturn_pon *p, u8 idx, u16 alloc_id,
			  bool valid, bool omci)
{
	u32 val;

	if (idx >= 16)
		return -EINVAL;

	/* GPON T-CONT table indexed by alloc_id (bits 11:0) or slot<<16 */
	pon_wr(p, GPON_TCONT_ACCESS, BIT(31) | ((u32)(alloc_id & 0xfffU) << 16));
	if (gpon_poll_indirect(p, GPON_TCONT_ACCESS))
		return -ETIMEDOUT;

	val = pon_rd(p, GPON_TCONT_DATA);
	val &= ~0x3fU;
	val |= ((idx & 0xfU) << 2) | (omci ? BIT(1) : 0) | (valid ? BIT(0) : 0);

	pon_wr(p, GPON_TCONT_DATA, val);
	pon_wr(p, GPON_TCONT_ACCESS,
	       BIT(31) | BIT(30) | ((u32)(alloc_id & 0xfffU) << 16));
	if (gpon_poll_indirect(p, GPON_TCONT_ACCESS))
		return -ETIMEDOUT;

	p->tconts[idx].valid = valid;
	p->tconts[idx].alloc_id = valid ? alloc_id : 0xffff;
	p->tconts[idx].omci = valid && omci;
	return 0;
}

static int gpon_set_gem(struct saturn_pon *p, u8 idx, u16 gem_id,
			u8 tcont_idx, bool valid, bool mc, bool aes)
{
	u32 val;

	if (idx >= 64)
		return -EINVAL;
	/* Slots 6 & 7 are reserved for PUC upstream OMCI / HP-OMCI */
	if (idx == SATURN_OMCI_US_GEM_IDX || idx == SATURN_OMCI_HP_GEM_IDX)
		return -EBUSY;

	/* 1. Downstream GEM port table (0xb4036134/6138, indexed by gem_id << 16) */
	pon_wr(p, GPON_DS_GEM_ACCESS, BIT(31) | ((u32)(gem_id & 0xfffU) << 16));
	if (gpon_poll_indirect(p, GPON_DS_GEM_ACCESS))
		return -ETIMEDOUT;

	val = pon_rd(p, GPON_DS_GEM_DATA);
	val &= ~0x1ffU;
	val |= ((idx & 0x3fU) << 3) | (aes ? BIT(2) : 0) |
	       (valid ? BIT(1) : 0) | (mc ? BIT(0) : 0);

	pon_wr(p, GPON_DS_GEM_DATA, val);
	pon_wr(p, GPON_DS_GEM_ACCESS,
	       BIT(31) | BIT(30) | ((u32)(gem_id & 0xfffU) << 16));
	if (gpon_poll_indirect(p, GPON_DS_GEM_ACCESS))
		return -ETIMEDOUT;

	/* 2. Upstream GEM port table (0xb403616c/6170, indexed by idx) */
	if (!mc) {
		pon_wr(p, GPON_US_GEM_ACCESS, BIT(31) | idx);
		if (gpon_poll_indirect(p, GPON_US_GEM_ACCESS))
			return -ETIMEDOUT;

		val = (gem_id & 0xfffU) | ((tcont_idx & 0xfU) << 12) |
		      (valid ? BIT(16) : 0);
		pon_wr(p, GPON_US_GEM_DATA, val);
		pon_wr(p, GPON_US_GEM_ACCESS, BIT(31) | BIT(30) | idx);
		if (gpon_poll_indirect(p, GPON_US_GEM_ACCESS))
			return -ETIMEDOUT;
	}

	if (valid) {
		if (idx == 0)
			saturn_pdc_map_set(p, idx, 0x10, 7, 7, true);
		else if (idx != p->wan_slot)
			saturn_pdc_map_set(p, idx, 6, 7, 0, false);
	}

	p->gems[idx].valid = valid;
	p->gems[idx].gem_id = valid ? gem_id : 0xffff;
	p->gems[idx].tcont_idx = tcont_idx;
	p->gems[idx].mc = mc;
	p->gems[idx].aes = aes;
	return 0;
}

static void gpon_refresh_state(struct saturn_pon *p)
{
	u32 reg = pon_rd(p, GPON_ONU_STATE_REG);
	u8 st = (reg >> 16) & 0x7U;
	u16 id = reg & 0xffU;

	p->onu_state = st;
	p->onu_id = (id < 0xfeU) ? id : 0xffff;
	p->eqd = pon_rd(p, GPON_EQD_REG);
}

static int gpon_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	/* 1. Release GPON PHY/MAC resets (aal_gpon_glb_ctrl_init) */
	pon_glb_wr(p, GLB_PHY_CTRL, 0x0000030eU);
	pon_glb_wr(p, GLB_GPON_CNTL, 0x00000003U);
	mdelay(100);

	/* 2. Disable interrupts & apply ONU identity */
	pon_wr(p, GPON_TOP_INT_ENABLE, 0);
	pon_wr(p, GPON_SUB0_INT_ENABLE, 0);
	gpon_apply_identity(p);

	/* 3. Clear & enable GPON interrupts (aal_gpon_intr_init) */
	pon_wr(p, GPON_SUB0_INT_STATUS, 0xffffffffU);
	pon_wr(p, GPON_SUB0_INT_ENABLE, 0xc00a1fffU);
	pon_wr(p, GPON_TOP_INT_ENABLE, 0x0000000fU);

	/* 4. Activate GPON MAC (aal_gpon_active_set(1)) & laser burst */
	pon_wr(p, GPON_MAC_CTRL, pon_rd(p, GPON_MAC_CTRL) | BIT(1));
	saturn_psds_burst_enable(p, true);

	gpon_refresh_state(p);
	dev_info(p->parent_dev,
		 "saturn-pon: GPON (2.5G/1.25G) MAC activated (ctrl=0x%08x sn=%c%c%c%c%02x%02x%02x%02x)\n",
		 pon_rd(p, GPON_MAC_CTRL),
		 p->serial[0], p->serial[1], p->serial[2], p->serial[3],
		 p->serial[4], p->serial[5], p->serial[6], p->serial[7]);
	return 0;
}

static void gpon_stop(struct saturn_pon *p)
{
	pon_wr(p, GPON_TOP_INT_ENABLE, 0);
	pon_wr(p, GPON_SUB0_INT_ENABLE, 0);
	pon_wr(p, GPON_MAC_CTRL, pon_rd(p, GPON_MAC_CTRL) & ~BIT(1));
}

static void gpon_irq(struct saturn_pon *p)
{
	u32 top_en = pon_rd(p, GPON_TOP_INT_ENABLE);
	u32 top_sts = pon_rd(p, GPON_TOP_INT_STATUS) & top_en;
	u32 sub0;
	u8 prev_state = p->onu_state;

	if (!top_sts)
		return;

	pon_wr(p, GPON_TOP_INT_ENABLE, 0);

	sub0 = pon_rd(p, GPON_SUB0_INT_STATUS) & pon_rd(p, GPON_SUB0_INT_ENABLE);
	if (sub0)
		pon_wr(p, GPON_SUB0_INT_STATUS, sub0);

	gpon_refresh_state(p);
	if (p->onu_state != prev_state) {
		dev_info_ratelimited(p->parent_dev,
				     "saturn-pon: GPON state %u -> %u (onu_id=%u eqd=%u sub0=0x%08x)\n",
				     prev_state, p->onu_state, p->onu_id, p->eqd, sub0);
	}

	pon_wr(p, GPON_TOP_INT_ENABLE, top_en);
}

static int gpon_dump_regs(struct saturn_pon *p, char *buf, size_t max_len)
{
	return scnprintf(buf, max_len,
		"GPON: ctrl=0x%08x top_sts=0x%08x top_en=0x%08x sub0_sts=0x%08x\n"
		"      state_reg=0x%08x eqd=0x%08x vid=0x%08x vssn=0x%08x\n",
		pon_rd(p, GPON_MAC_CTRL),
		pon_rd(p, GPON_TOP_INT_STATUS),
		pon_rd(p, GPON_TOP_INT_ENABLE),
		pon_rd(p, GPON_SUB0_INT_STATUS),
		pon_rd(p, GPON_ONU_STATE_REG),
		pon_rd(p, GPON_EQD_REG),
		pon_rd(p, GPON_VENDOR_ID),
		pon_rd(p, GPON_VSSN));
}

const struct saturn_pon_ops saturn_gpon_ops = {
	.name		= "gpon",
	.init		= gpon_init,
	.stop		= gpon_stop,
	.irq		= gpon_irq,
	.refresh_state	= gpon_refresh_state,
	.apply_identity	= gpon_apply_identity,
	.set_tcont	= gpon_set_tcont,
	.set_gem	= gpon_set_gem,
	.dump_regs	= gpon_dump_regs,
};
