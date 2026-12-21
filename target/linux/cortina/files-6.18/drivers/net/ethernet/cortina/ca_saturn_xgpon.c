// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) XG-PON1 / XGS-PON MAC & ACTP/PLOAM Backend
 *
 * Hardware block base: SATURN_PON_BASE + 0x4000 (0xb4034000..0xb4034fff).
 * Verified register map & init sequence from Saturn SFU_E ca-ne.ko.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/kernel.h>

#include "ca_saturn_pon.h"

/* XG-PON1 / XGS-PON register offsets from SATURN_PON_BASE (0xb4030000) */
#define XGPN_GLB_CTRL		0x4004
#define XGPN_TOP_INT_STATUS	0x4008
#define XGPN_TOP_INT_ENABLE	0x400c

#define XGPN_DSFP_XGTC_CTRL	0x4108
#define XGPN_DSFP_RXMAC_CTRL0	0x4110
#define XGPN_DSFP_RXMAC_CTRL1	0x4114
#define XGPN_DSFP_INT_STATUS	0x4118
#define XGPN_DSFP_INT_ENABLE	0x411c
#define XGPN_DSFP_XGEM_BASE	0x412c	/* 128 x 32-bit entries */

#define XGPN_USBG_GLB_CTRL	0x4400
#define XGPN_USBG_XGEM_ACCESS	0x4418
#define XGPN_USBG_XGEM_DATA	0x441c
#define XGPN_USBG_PLOAMU_Q_CFG	0x4428
#define XGPN_USBG_INT_STATUS	0x4440
#define XGPN_USBG_INT_ENABLE	0x4444

#define XGPN_BWMP_RSP_TM	0x4604
#define XGPN_BWMP_BST_MG	0x4608
#define XGPN_BWMP_SEQ_TM	0x460c
#define XGPN_BWMP_INT_STATUS	0x462c
#define XGPN_BWMP_INT_ENABLE	0x4630
#define XGPN_BWMP_TCONT_ACCESS	0x4638
#define XGPN_BWMP_TCONT_DATA	0x463c

#define XGPN_PLOAM_GLB_CTRL	0x4800
#define XGPN_PLOAM_DS_CTRL	0x4804
#define XGPN_PLOAM_ONU_ID	0x4808
#define XGPN_PLOAM_VENDOR_ID	0x4810
#define XGPN_PLOAM_VSSN		0x4814
#define XGPN_PLOAM_RGST_ID_TOP	0x4850	/* 9 words down to 0x4830 (BE) */
#define XGPN_PLOAM_EQD		0x485c
#define XGPN_PLOAM_INT_STATUS	0x48a0
#define XGPN_PLOAM_INT_ENABLE	0x48a4

#define XGPN_ACTP_CTRL		0x4b00
#define XGPN_ACTP_SYNC_HUNT	0x4b04
#define XGPN_ACTP_TOZ		0x4b08
#define XGPN_ACTP_TO1		0x4b0c
#define XGPN_ACTP_TO23		0x4b10
#define XGPN_ACTP_TO4		0x4b14
#define XGPN_ACTP_TO5		0x4b18
#define XGPN_ACTP_INT_STATUS	0x4b1c
#define XGPN_ACTP_INT_ENABLE	0x4b20
#define XGPN_ACTP_STS_CHG_INT	0x4b28
#define XGPN_ACTP_STS_CHG_EN	0x4b2c
#define XGPN_ACTP_STATUS	0x4b30
#define XGPN_ACTP_STATUS2	0x4b34

#define XGPN_AES_PLMP_GLB_CTRL	0x4c00
#define XGPN_AES_PLMP_SUBKEY	0x4c04

static int xgpon_poll_indirect(struct saturn_pon *p, u32 acc_reg)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if (!(pon_rd(p, acc_reg) & BIT(31)))
			return 0;
		udelay(1);
	}
	return -ETIMEDOUT;
}

static void xgpon_apply_identity(struct saturn_pon *p)
{
	u32 vid, vssn;
	int i;

	/* Vendor ID (4 ASCII chars, BE) & VSSN (4 bytes, BE) */
	vid = ((u32)p->serial[0] << 24) | ((u32)p->serial[1] << 16) |
	      ((u32)p->serial[2] << 8) | p->serial[3];
	vssn = ((u32)p->serial[4] << 24) | ((u32)p->serial[5] << 16) |
	       ((u32)p->serial[6] << 8) | p->serial[7];

	pon_wr(p, XGPN_PLOAM_VENDOR_ID, vid);
	pon_wr(p, XGPN_PLOAM_VSSN, vssn);

	/*
	 * Registration ID: 36 bytes written in reverse word order from
	 * 0xb4034850 down to 0xb4034830 (9 words, big-endian per word),
	 * exact match to aal_ploam_rgst_id_cfg_set.
	 */
	for (i = 0; i < 9; i++) {
		const u8 *b = &p->reg_id[i * 4];
		u32 w = ((u32)b[0] << 24) | ((u32)b[1] << 16) |
			((u32)b[2] << 8) | b[3];

		pon_wr(p, XGPN_PLOAM_RGST_ID_TOP - i * 4, w);
	}
}

static int xgpon_set_tcont(struct saturn_pon *p, u8 idx, u16 alloc_id,
			   bool valid, bool omci)
{
	u32 data;

	if (idx >= SATURN_MAX_TCONTS)
		return -EINVAL;

	/* Read-modify-write BWMP T-CONT table (0xb4034638/463c) */
	pon_wr(p, XGPN_BWMP_TCONT_ACCESS, BIT(31) | idx);
	if (xgpon_poll_indirect(p, XGPN_BWMP_TCONT_ACCESS))
		return -ETIMEDOUT;

	data = pon_rd(p, XGPN_BWMP_TCONT_DATA);
	data &= ~(0x3fffU | BIT(24) | BIT(28));
	if (valid) {
		data |= (alloc_id & 0x3fffU);
		if (omci)
			data |= BIT(24);
		data |= BIT(28);
	} else {
		data |= 0x3fffU;
	}

	pon_wr(p, XGPN_BWMP_TCONT_DATA, data);
	pon_wr(p, XGPN_BWMP_TCONT_ACCESS, BIT(31) | BIT(30) | idx);
	if (xgpon_poll_indirect(p, XGPN_BWMP_TCONT_ACCESS))
		return -ETIMEDOUT;

	p->tconts[idx].valid = valid;
	p->tconts[idx].alloc_id = valid ? alloc_id : 0xffff;
	p->tconts[idx].omci = valid && omci;
	return 0;
}

static int xgpon_set_gem(struct saturn_pon *p, u8 idx, u16 gem_id,
			 u8 tcont_idx, bool valid, bool mc, bool aes)
{
	u32 ds_val, us_val;

	if (idx >= SATURN_MAX_GEMS)
		return -EINVAL;

	/* 1. Downstream XGEM table: direct 32-bit array at 0xb403412c + idx*4 */
	ds_val = (gem_id & 0xffffU) | (valid ? BIT(16) : 0) | (mc ? BIT(17) : 0);
	pon_wr(p, XGPN_DSFP_XGEM_BASE + idx * 4, ds_val);

	/* 2. Upstream USBG XGEM table (0xb4034418/441c) for unicast ports */
	if (!mc) {
		pon_wr(p, XGPN_USBG_XGEM_ACCESS, BIT(31) | idx);
		if (xgpon_poll_indirect(p, XGPN_USBG_XGEM_ACCESS))
			return -ETIMEDOUT;

		us_val = pon_rd(p, XGPN_USBG_XGEM_DATA);
		us_val &= ~(0xffffU | BIT(16) | BIT(17) | BIT(18));
		us_val |= (gem_id & 0xffffU);
		if (aes)
			us_val |= BIT(16);
		if (valid)
			us_val |= BIT(17);

		pon_wr(p, XGPN_USBG_XGEM_DATA, us_val);
		pon_wr(p, XGPN_USBG_XGEM_ACCESS, BIT(31) | BIT(30) | idx);
		if (xgpon_poll_indirect(p, XGPN_USBG_XGEM_ACCESS))
			return -ETIMEDOUT;
	}

	/* 3. PDC mapping: idx 0 (OMCI) -> CPU0 (0x10) fe_bypass=1; data -> Port 7 */
	if (valid) {
		if (idx == 0)
			saturn_pdc_map_set(p, idx, 0x10, 7, 7, true);
		else
			saturn_pdc_map_set(p, idx, 6, 7, 0, false);
	}

	p->gems[idx].valid = valid;
	p->gems[idx].gem_id = valid ? gem_id : 0xffff;
	p->gems[idx].tcont_idx = tcont_idx;
	p->gems[idx].mc = mc;
	p->gems[idx].aes = aes;
	return 0;
}

static void xgpon_refresh_state(struct saturn_pon *p)
{
	u32 actp_sts = pon_rd(p, XGPN_ACTP_STATUS);
	u32 onu_reg = pon_rd(p, XGPN_PLOAM_ONU_ID);
	u32 eqd_reg = pon_rd(p, XGPN_PLOAM_EQD);
	u8 new_state = actp_sts & 0x7U;
	u16 new_onu_id = onu_reg & 0x3ffU;

	p->onu_state = new_state;
	p->onu_id = (new_onu_id < 0x3ffU) ? new_onu_id : 0xffff;
	p->eqd = eqd_reg & 0xffffffU;
}

static int xgpon_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 glb_ctrl;

	/* Disable top & sub-block IRQs before re-configuring */
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_CTRL, 0);

	/* 1. XGPN_GLB_CTRL: mode (1=XG-PON1, 2=XGS-PON) + TX/RX enable */
	if (mode == SATURN_PON_MODE_XGSPON)
		glb_ctrl = 0x000000a2U; /* mode=2, bits 5:4=2, bits 7:6=2 */
	else
		glb_ctrl = 0x00000061U; /* mode=1, bits 5:4=2, bits 7:6=1 */
	pon_wr(p, XGPN_GLB_CTRL, glb_ctrl);

	/* 2. DSFP init (__xgpon_dsfp_init): XGTC ctrl + min=14, max=12000, omci=1980 */
	pon_wr(p, XGPN_DSFP_XGTC_CTRL, 0x0000001fU);
	pon_wr(p, XGPN_DSFP_RXMAC_CTRL0, (12000U << 16) | (14U << 4) | 1U);
	pon_wr(p, XGPN_DSFP_RXMAC_CTRL1, 1980U << 16);

	/* 3. AES & PLOAM init (__xgpon_ploam_init) */
	pon_wr(p, XGPN_AES_PLMP_GLB_CTRL, 0x00000050U);
	pon_wr(p, XGPN_AES_PLMP_SUBKEY, 0x00000000U);
	xgpon_apply_identity(p);
	pon_wr(p, XGPN_PLOAM_DS_CTRL, 0x06000000U | BIT(3) | BIT(5) | BIT(6));
	pon_wr(p, XGPN_PLOAM_GLB_CTRL, 0x0000007eU);
	pon_wr(p, XGPN_PLOAM_ONU_ID, 0xffffffffU);
	pon_wr(p, XGPN_PLOAM_EQD, 0x00ffffffU);

	/* 4. BWMP init (__xgpon_bwmp_init): rsp_tm=0x1543, bst_mg=64, seq_tm=1024 */
	pon_wr(p, XGPN_BWMP_RSP_TM, 0x00001543U);
	pon_wr(p, XGPN_BWMP_BST_MG, 64U);
	pon_wr(p, XGPN_BWMP_SEQ_TM, 1024U);

	/* 5. USBG init (__xgpon_usbg_init): laser_align=3, tx_en */
	pon_wr(p, XGPN_USBG_GLB_CTRL,
	       (pon_rd(p, XGPN_USBG_GLB_CTRL) & ~0xff30U) | (3U << 8) | (1U << 4));
	pon_wr(p, XGPN_USBG_PLOAMU_Q_CFG, 0);

	/* 6. ACTP timers & hardware activation processor (aal_xgpon_actp_init) */
	pon_wr(p, XGPN_ACTP_SYNC_HUNT, 0x00013888U);
	pon_wr(p, XGPN_ACTP_TOZ, 80000U);
	pon_wr(p, XGPN_ACTP_TO1, 80000U);
	pon_wr(p, XGPN_ACTP_TO23, 1000U);
	pon_wr(p, XGPN_ACTP_TO4, 1000U);
	pon_wr(p, XGPN_ACTP_TO5, 1000U);
	pon_wr(p, XGPN_ACTP_STATUS, 0);
	pon_wr(p, XGPN_ACTP_STS_CHG_INT, 0x0fffffffU);
	pon_wr(p, XGPN_ACTP_STS_CHG_EN, 0x0fa3dfffU);

	/* 7. Clear & enable sub-block + top-level IRQs (aal_xgpon_intr_init) */
	pon_wr(p, XGPN_ACTP_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_PLOAM_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_USBG_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_DSFP_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_ACTP_INT_ENABLE, 0x0000000fU);
	pon_wr(p, XGPN_PLOAM_INT_ENABLE, 0xc00000e0U);
	pon_wr(p, XGPN_USBG_INT_ENABLE, 0x00000001U);
	pon_wr(p, XGPN_DSFP_INT_ENABLE, 0x0000000fU);
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0x00000016U);

	/* 8. Enable hardware ACTP state machine (to1_max=10, actp_en=1) */
	pon_wr(p, XGPN_ACTP_CTRL, (10U << 4) | BIT(0));

	/* 9. Enable laser burst TX for ranging/activation */
	saturn_psds_burst_enable(p, true);

	xgpon_refresh_state(p);
	dev_info(p->parent_dev,
		 "saturn-pon: %s MAC/ACTP started (glb=0x%02x actp=0x%04x sn=%c%c%c%c%02x%02x%02x%02x)\n",
		 (mode == SATURN_PON_MODE_XGSPON) ? "XGS-PON" : "XG-PON1",
		 glb_ctrl, pon_rd(p, XGPN_ACTP_CTRL),
		 p->serial[0], p->serial[1], p->serial[2], p->serial[3],
		 p->serial[4], p->serial[5], p->serial[6], p->serial[7]);
	return 0;
}

static void xgpon_stop(struct saturn_pon *p)
{
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_STS_CHG_EN, 0);
	pon_wr(p, XGPN_ACTP_INT_ENABLE, 0);
	pon_wr(p, XGPN_PLOAM_INT_ENABLE, 0);
	pon_wr(p, XGPN_USBG_INT_ENABLE, 0);
	pon_wr(p, XGPN_DSFP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_CTRL, 0);
	pon_wr(p, XGPN_GLB_CTRL, 0);
}

static void xgpon_irq(struct saturn_pon *p)
{
	u32 top_en = pon_rd(p, XGPN_TOP_INT_ENABLE);
	u32 top_sts = pon_rd(p, XGPN_TOP_INT_STATUS) & top_en;
	u32 actp_sts, actp_chg, ploam_sts, dsfp_sts, usbg_sts;
	u8 prev_state = p->onu_state;

	if (!top_sts)
		return;

	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);

	/* ACTP state change & sub-interrupts */
	actp_chg = pon_rd(p, XGPN_ACTP_STS_CHG_INT) & pon_rd(p, XGPN_ACTP_STS_CHG_EN);
	if (actp_chg)
		pon_wr(p, XGPN_ACTP_STS_CHG_INT, actp_chg);

	actp_sts = pon_rd(p, XGPN_ACTP_INT_STATUS) & pon_rd(p, XGPN_ACTP_INT_ENABLE);
	if (actp_sts)
		pon_wr(p, XGPN_ACTP_INT_STATUS, actp_sts);

	/* PLOAM / DSFP / USBG W1C acks */
	ploam_sts = pon_rd(p, XGPN_PLOAM_INT_STATUS) & pon_rd(p, XGPN_PLOAM_INT_ENABLE);
	if (ploam_sts)
		pon_wr(p, XGPN_PLOAM_INT_STATUS, ploam_sts);

	dsfp_sts = pon_rd(p, XGPN_DSFP_INT_STATUS) & pon_rd(p, XGPN_DSFP_INT_ENABLE);
	if (dsfp_sts)
		pon_wr(p, XGPN_DSFP_INT_STATUS, dsfp_sts);

	usbg_sts = pon_rd(p, XGPN_USBG_INT_STATUS) & pon_rd(p, XGPN_USBG_INT_ENABLE);
	if (usbg_sts)
		pon_wr(p, XGPN_USBG_INT_STATUS, usbg_sts);

	xgpon_refresh_state(p);

	if (p->onu_state != prev_state) {
		dev_info_ratelimited(p->parent_dev,
				     "saturn-pon: XG-PON state %u -> %u (onu_id=%u eqd=%u actp_chg=0x%08x)\n",
				     prev_state, p->onu_state, p->onu_id, p->eqd, actp_chg);

		/* Auto-bind OMCI default T-CONT 0 & XGEM 0 == ONU-ID on O5 entry */
		if (p->onu_state == 3 && p->onu_id < 0x3ffU) {
			xgpon_set_tcont(p, 0, p->onu_id, true, true);
			xgpon_set_gem(p, 0, p->onu_id, 0, true, false, false);
		}
	}

	pon_wr(p, XGPN_TOP_INT_ENABLE, top_en);
}

static int xgpon_dump_regs(struct saturn_pon *p, char *buf, size_t max_len)
{
	return scnprintf(buf, max_len,
		"XGPN: glb=0x%08x top_sts=0x%08x top_en=0x%08x actp_ctrl=0x%08x actp_sts=0x%08x\n"
		"      onu_id=0x%08x eqd=0x%08x vid=0x%08x vssn=0x%08x ploam_sts=0x%08x\n",
		pon_rd(p, XGPN_GLB_CTRL),
		pon_rd(p, XGPN_TOP_INT_STATUS),
		pon_rd(p, XGPN_TOP_INT_ENABLE),
		pon_rd(p, XGPN_ACTP_CTRL),
		pon_rd(p, XGPN_ACTP_STATUS),
		pon_rd(p, XGPN_PLOAM_ONU_ID),
		pon_rd(p, XGPN_PLOAM_EQD),
		pon_rd(p, XGPN_PLOAM_VENDOR_ID),
		pon_rd(p, XGPN_PLOAM_VSSN),
		pon_rd(p, XGPN_PLOAM_INT_STATUS));
}

const struct saturn_pon_ops saturn_xgpon_ops = {
	.name		= "xgpon",
	.init		= xgpon_init,
	.stop		= xgpon_stop,
	.irq		= xgpon_irq,
	.refresh_state	= xgpon_refresh_state,
	.apply_identity	= xgpon_apply_identity,
	.set_tcont	= xgpon_set_tcont,
	.set_gem	= xgpon_set_gem,
	.dump_regs	= xgpon_dump_regs,
};
