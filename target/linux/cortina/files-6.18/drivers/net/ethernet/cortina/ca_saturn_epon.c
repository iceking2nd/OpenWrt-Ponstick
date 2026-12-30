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
 * Register map & init sequence verified against Saturn SFU_E ca-ne.ko
 * (aal_epon_init / aal_epon_mac_init / aal_epon_fec_init / aal_pdc_init /
 *  aal_mpcp_init / aal_epon_crypto_init / aal_epon_intr_init).
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/workqueue.h>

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
#define EPON_MPCP_REG_START	0x2008
#define EPON_MPCP_REG_CTRL	0x200c	/* bit 0 = registration in progress */
#define EPON_MPCP_REG_STS_HI	0x2018	/* LLID 16..31 (2 bits each, 3=reg) */
#define EPON_MPCP_REG_STS_LO	0x201c	/* LLID 0..15  (2 bits each, 3=reg) */
#define EPON_MPCP_LLID_EN	0x2024	/* bitmask of enabled LLIDs + bit31 */
#define EPON_MPCP_REG_WAIT	0x20e0	/* bit per LLID: 1 = registration held */

/* MPCP LLID table & indirect write command (aal_mpcp_llid_entry_set) */
#define EPON_MPCP_LLID_TABLE	0x0064
#define EPON_MPCP_LLID_TABLE_ENTRIES	64
#define EPON_MPCP_LLID_DATA	0x0164
#define EPON_MPCP_LLID_CTRL	0x0168
#define EPON_MPCP_LLID_STS	0x016c
#define EPON_BC_LLID_INDEX	0x1f	/* cfg_pon_bc_7fff_to_llid_index */

static void epon_set_bc_llid_index(struct saturn_pon *p)
{
	u32 v = pon_rd(p, 0x0170);

	/* aal_mpcp_init: both 6-bit LLID index fields are fixed to 0x1f */
	v &= ~(0x3fU | (0x3fU << 16));
	v |= EPON_BC_LLID_INDEX | (EPON_BC_LLID_INDEX << 16);
	pon_wr(p, 0x0170, v);
}

static bool epon_mc_llid_present(struct saturn_pon *p, u16 llid)
{
	int i;

	for (i = 0; i < EPON_MPCP_LLID_TABLE_ENTRIES; i++) {
		u32 e = pon_rd(p, EPON_MPCP_LLID_TABLE + i * 4);

		if ((e & BIT(23)) && (e & 0xffffU) == llid)
			return true;
	}
	return false;
}

static int epon_mpcp_add_mc_llid(struct saturn_pon *p, u16 llid)
{
	u32 sts;
	int i;

	if (epon_mc_llid_present(p, llid))
		return 0;

	/*
	 * aal_mpcp_mc_llid_add(): broadcast/multicast LLID entry, byte0 =
	 * byte1 = cfg_pon_bc_7fff_to_llid_index (0x1f), bit23 = valid.
	 */
	pon_wr(p, EPON_MPCP_LLID_DATA, 0x1f9f0000U | llid);
	pon_wr(p, EPON_MPCP_LLID_CTRL,
	       pon_rd(p, EPON_MPCP_LLID_CTRL) | BIT(0));
	for (i = 0; i < 1000 && (pon_rd(p, EPON_MPCP_LLID_CTRL) & BIT(0)); i++)
		udelay(1);
	if (i == 1000)
		return -ETIMEDOUT;
	sts = pon_rd(p, EPON_MPCP_LLID_STS) & 0x7U;
	if (sts != 6 && sts != 7)
		return -EIO;
	return 0;
}

static void epon_add_bc_llids(struct saturn_pon *p)
{
	static const u16 llids[] = { 0x7fff, 0x7ffe, 0xffff, 0xfffe };
	int i;

	for (i = 0; i < ARRAY_SIZE(llids); i++) {
		int ret = epon_mpcp_add_mc_llid(p, llids[i]);

		if (ret)
			dev_warn(p->parent_dev,
				 "saturn-pon: EPON mc LLID 0x%04x add failed (%d)\n",
				 llids[i], ret);
	}
}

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

static void epon_pdc_map_llid(struct saturn_pon *p, u8 idx)
{
	u32 j = (u32)idx & 0x3fU;
	u32 d0, d1;

	if (j == 0) {
		/* LLID 0: L3FE/L2FE path (ldpid=6, lspid=0x18, fe_bypass=0);
		 * L3FE special-packet detection punts OAM to CPU0 while data
		 * frames continue to L2FE.
		 */
		d0 = 0;
		d1 = (6U << 3) | (0x18U << 9);
	} else {
		/* aal_pdc_init (mode 2) LLID entry mapping */
		d0 = 4U + (j << 4);
		d1 = (j < 32) ? ((j + 0x20U) << 9) : 0x00004000U;
	}
	saturn_pdc_map_set_raw(p, idx, d0, d1);
	if (idx < 32)
		saturn_pdc_map_set_raw(p, idx + 64, d0, d1);
}

static void epon_pdc_map_all_llids(struct saturn_pon *p)
{
	int i;

	for (i = 0; i < 32; i++)
		epon_pdc_map_llid(p, i);
}

static void epon_reg_start_llid(struct saturn_pon *p, u8 idx)
{
	u32 start = pon_rd(p, EPON_MPCP_REG_START);

	/* aal_mpcp_reg_start_set(): index in bits[13:8] and value in bits[4:0]. */
	start &= ~(0x3f00U | 0x1fU);
	start |= ((u32)(idx & 0x3fU) << 8) | (idx & 0x1fU);
	pon_wr(p, EPON_MPCP_REG_START, start);
	pon_wr(p, EPON_MPCP_REG_WAIT,
	       pon_rd(p, EPON_MPCP_REG_WAIT) & ~BIT(idx));
	pon_wr(p, EPON_MPCP_REG_CTRL,
	       pon_rd(p, EPON_MPCP_REG_CTRL) | BIT(0));
}

static int epon_set_llid(struct saturn_pon *p, u8 idx, bool enable)
{
	u32 reg;

	if (idx >= SATURN_MAX_LLIDS)
		return -EINVAL;

	if (enable) {
		p->llid_en_mask |= BIT(idx);
		epon_pdc_map_llid(p, idx);
	} else {
		p->llid_en_mask &= ~BIT(idx);
	}

	/*
	 * Bit 0 of EPON_MPCP_LLID_EN gates the registered LLID 0 data path.
	 * Other LLID indices are selected by epon_reg_start_llid() through
	 * EPON_MPCP_REG_START; 0x2024 bits 13..18,30,31 are MPCP control bits.
	 */
	if (idx == 0) {
		reg = pon_rd(p, EPON_MPCP_LLID_EN);
		if (enable)
			reg |= BIT(0);
		else
			reg &= ~BIT(0);
		pon_wr(p, EPON_MPCP_LLID_EN, reg);
	}

	epon_refresh_state(p);
	return 0;
}

/*
 * Vendor aal_puc_epon_init() (single LLID / voq_mode 2) PUC part.
 * Applied on top of the generic PUC init done by saturn_pdc_puc_init().
 */
static void epon_puc_epon_init_10g(struct saturn_pon *p)
{
	u32 v;
	int i;

	pon_wr(p, 0x80cc, (pon_rd(p, 0x80cc) & 0xffff8000U) | 0x00002400U);
	pon_wr(p, 0x80c8, (pon_rd(p, 0x80c8) & 0xefff8fffU) | 0x10002000U);
	pon_wr(p, 0x8054, (pon_rd(p, 0x8054) & 0x2efefffcU) | 0x01000001U);
	pon_wr(p, 0x8078, 0x80008000U);
	pon_wr(p, 0x807c, 0x80008000U);

	/* PVTBL port 0: SP queues 0..7 -> VOQ 0..7 (LLID 0) */
	pon_wr(p, PUC_PVTBL_DATA4, 0x83828180U);
	pon_wr(p, PUC_PVTBL_DATA3, 0x87868584U);
	pon_wr(p, PUC_PVTBL_DATA2, 0x00000010U);
	pon_wr(p, PUC_PVTBL_DATA1, 0x00000000U);
	pon_wr(p, PUC_PVTBL_DATA0, 0x00000000U);
	pon_wr(p, PUC_PVTBL_ACCESS, BIT(31) | BIT(30));
	for (i = 0; i < 1000 && (pon_rd(p, PUC_PVTBL_ACCESS) & BIT(31)); i++)
		udelay(1);

	v = pon_rd(p, 0x8050);
	pon_wr(p, 0x8050, (v & 0x07ffeec0U) | 0x00000114U);
}

/*
 * Vendor aal_epon_init() register sequence for 10G/10G-EPON (mode 2).
 * Starts from the state left by saturn_psds_init() / saturn_pon_mac_reset_release()
 * and saturn_pdc_puc_init().
 */
static void epon_hw_init_10g(struct saturn_pon *p)
{
	u32 v;

	/* aal_epon_datapath_csr_reset: release datapath resets in GLB_PHY_CTRL */
	v = pon_glb_rd(p, GLB_PHY_CTRL) | 0x0000030fU;
	pon_glb_wr(p, GLB_PHY_CTRL, v);
	mdelay(100);

	/* aal_epon_mac_init */
	pon_wr(p, 0x0604, 0x00000000U);
	pon_wr(p, 0x13cc, pon_rd(p, 0x13cc) | 0x00003f00U);
	pon_wr(p, 0x137c, 0x00005000U);
	pon_wr(p, 0x130c, 0x03000000U);
	pon_wr(p, 0x0f08, 0x00590048U);
	pon_wr(p, 0x0f0c, 0x00180016U);
	pon_wr(p, 0x10bc, (pon_rd(p, 0x10bc) & ~0x00010000U) | 0x00010006U);
	/* aal_epon_laser_cfg_set (inside mac_init): 0x180 bit1 = burst hold */
	pon_wr(p, 0x0180, (pon_rd(p, 0x0180) &
			   ~(BIT(0) | BIT(1) | BIT(4) | BIT(5) | BIT(16) | BIT(17))) |
			  BIT(1));
	pon_wr(p, 0x0014, pon_rd(p, 0x0014) & ~0x3U);
	pon_wr(p, 0x130c, 0x03020000U);
	pon_wr(p, 0x1250, 0x2c0fe000U);
	pon_wr(p, 0x10b4, 0x5ffe1290U);
	pon_wr(p, 0x1004, 0x1c40c038U);
	pon_wr(p, 0x088c, 0x0c002100U);
	pon_wr(p, 0x0834, 0x0001c000U);
	pon_wr(p, 0x0838, 0x00002fffU);
	pon_wr(p, 0x0604, 0x00000002U);
	pon_wr(p, 0x0604, 0x00000000U);
	pon_wr(p, 0x1288, pon_rd(p, 0x1288) | 0x00020000U);
	pon_wr(p, 0x12a0, pon_rd(p, 0x12a0) | 0x00020000U);

	/* aal_epon_fec_init (10G FEC) */
	pon_wr(p, 0x0024, pon_rd(p, 0x0024) | 0x00000020U);
	pon_wr(p, 0x0024, pon_rd(p, 0x0024) | 0x00000020U);

	/* aal_psds_burst_enable */
	saturn_psds_burst_enable(p, true);

	/* aal_puc_init -> aal_puc_epon_init */
	epon_puc_epon_init_10g(p);

	/* aal_pdc_init (mode 2): clear EPON control bit 20 of 0x14 */
	pon_wr(p, 0x0014, pon_rd(p, 0x0014) & ~BIT(20));

	/* aal_mpcp_init */
	epon_set_bc_llid_index(p);
	pon_wr(p, 0x20d0, 0x0000f800U);
	pon_wr(p, 0x2020, pon_rd(p, 0x2020) | BIT(2));
	pon_wr(p, 0x2028, pon_rd(p, 0x2028) | 0x00000f2aU);
	v = (pon_rd(p, 0x204c) & ~0xffffU) | 0x1388U;
	pon_wr(p, 0x204c, v);
	pon_wr(p, 0x204c, v | 0x01f40000U);
	pon_wr(p, 0x2050, pon_rd(p, 0x2050) | 0x0000f000U);
	pon_wr(p, 0x203c, 0x00200020U);
	pon_wr(p, EPON_MPCP_LLID_EN,
	       pon_rd(p, EPON_MPCP_LLID_EN) | BIT(31) | BIT(0));
	/* LLID 0 registration enabled: 0x20e0 bit0 = 0 (llid_cfg_set enable=1) */
	pon_wr(p, EPON_MPCP_REG_WAIT,
	       pon_rd(p, EPON_MPCP_REG_WAIT) & ~BIT(0));
	pon_wr(p, EPON_MPCP_REG_START, 0x00000000U);
	pon_wr(p, EPON_MPCP_REG_CTRL, 0x00000000U);

	/* aal_epon_crypto_init (mode 2) */
	v = pon_rd(p, 0x0020);
	pon_wr(p, 0x0020, (v & ~(BIT(0) | BIT(2))) | BIT(1) | BIT(3));
	pon_wr(p, 0x1250, 0x3c0fe000U);
	pon_wr(p, 0x1610, 0x00000002U);
	pon_wr(p, 0x14d0, 0x00000002U);
	pon_wr(p, 0x1018, 0x00000006U);

	/* aal_pon_mac_enable_set(0,0,1,1) + aal_epon_laser_enable_set(0,0,1) */
	pon_wr(p, 0x10b4, 0x5ffe1290U);
	pon_wr(p, 0x1004, 0x1c40c038U);
	pon_wr(p, 0x088c, 0x0c002100U);
	pon_wr(p, 0x0834, 0x0001c000U);
	pon_wr(p, 0x0180, pon_rd(p, 0x0180) & ~BIT(1));

	/* aal_epon_intr_init */
	pon_wr(p, 0x000c, 0);
	pon_wr(p, 0x0008, 0xffffffffU);
	pon_wr(p, EPON_SUB1_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB1_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_SUB2_INT_ENABLE, 0);
	pon_wr(p, EPON_SUB2_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_10G_INT_ENABLE, 0);
	pon_wr(p, EPON_10G_INT_STATUS, 0xffffffffU);
	pon_wr(p, 0x0c04, 0);
	pon_wr(p, 0x0c00, 0xffffffffU);
	pon_wr(p, 0x0d00, 0);
	pon_wr(p, 0x0d04, 0xffffffffU);
	pon_wr(p, EPON_MPCP_INT_ENABLE, 0);
	pon_wr(p, EPON_MPCP_INT_STATUS, 0xffffffffU);
	pon_wr(p, EPON_SUB1_INT_ENABLE, 0x00000040U);
	pon_wr(p, EPON_10G_INT_ENABLE, 0x00060000U);
	pon_wr(p, EPON_SUB2_INT_ENABLE, 0x00000200U);
	pon_wr(p, EPON_MPCP_INT_ENABLE, 0x0000004dU);
	pon_wr(p, EPON_TOP_INT_ENABLE, 0x0000000aU);
}


static int epon_nandi_cmd(struct saturn_pon *p, u8 dir, u8 idx, bool write)
{
	u32 off = dir ? 0x1578 : 0x1438;
	u32 v = (((u32)idx & 0x3ffU) << 2) | ((write ? 1U : 0U) << 1) | 1U;
	int i;

	pon_wr(p, off, v);
	for (i = 0; i < 1000 && (pon_rd(p, off) & BIT(0)); i++)
		udelay(1);
	return i == 1000 ? -ETIMEDOUT : 0;
}

static int epon_mpcp_reg_llid_get(struct saturn_pon *p, u8 llid, u16 *value)
{
	int i;

	for (i = 0; i < EPON_MPCP_LLID_TABLE_ENTRIES; i++) {
		u32 e = pon_rd(p, EPON_MPCP_LLID_TABLE + i * 4);

		if ((e & BIT(23)) && !(e & BIT(22)) &&
		    (((e >> 24) & 0x1fU) == llid)) {
			*value = e & 0xffffU;
			return 0;
		}
	}
	return -ENOENT;
}

static int epon_rx_said_cmd_wait(struct saturn_pon *p)
{
	int i;

	for (i = 0; i < 10000 && (pon_rd(p, 0x14ec) & BIT(31)); i++)
		udelay(1);
	return i == 10000 ? -ETIMEDOUT : 0;
}

static int epon_1g_cmd_wait(struct saturn_pon *p)
{
	int i;

	for (i = 0; i < 10000 && (pon_rd(p, 0x097c) & BIT(31)); i++)
		udelay(1);
	return i == 10000 ? -ETIMEDOUT : 0;
}

/*
 * Vendor aal_epon_crypto_xg_llid_set() direction 0 /
 * aal_epon_crypto_macsec_said_set(): enable the RX SA for the registered
 * LLID. The TX direction remains disabled as in the vendor churning path.
 */
static int epon_rx_said_set(struct saturn_pon *p, u8 llid, bool enable)
{
	u16 said;
	u32 data;
	int ret;

	ret = epon_mpcp_reg_llid_get(p, llid, &said);
	if (ret)
		return ret;
	pon_wr(p, 0x14ec, BIT(31) | llid);
	ret = epon_rx_said_cmd_wait(p);
	if (ret)
		return ret;
	data = (u32)said | (((u32)llid & 0x3fU) << 17);
	if (enable)
		data |= BIT(16);
	pon_wr(p, 0x14f0, data);
	pon_wr(p, 0x14ec, 0xc0000000U | llid);
	return epon_rx_said_cmd_wait(p);
}

static u32 epon_key_le32(const u8 *key)
{
	return (u32)key[0] | ((u32)key[1] << 8) |
	       ((u32)key[2] << 16) | ((u32)key[3] << 24);
}

/*
 * Vendor aal_epon_crypto_1g_cfg_set(): apply 1G encryption mode.
 * Mode cfg16 values: 5 leaves 0x08b4 unchanged and clears 0x093c bit0;
 * 0/4 program 0x08b4 bits[31:29]. Bit 0x08a8 bit2 is always set.
 */
static int epon_1g_crypto_mode_apply(struct saturn_pon *p, u8 mode)
{
	u32 cfg16, cfg20, r8b4, r93c, r8a8, r940;

	switch (mode) {
	case 0:
		cfg16 = 5;
		cfg20 = 0;
		break;
	case 2:
		cfg16 = 4;
		cfg20 = 0;
		break;
	case 4:
		cfg16 = 0;
		cfg20 = 0;
		break;
	case 5:
		cfg16 = 0;
		cfg20 = 1;
		break;
	default:
		return -EINVAL;
	}
	r8b4 = pon_rd(p, 0x08b4);
	r93c = pon_rd(p, 0x093c);
	r8a8 = pon_rd(p, 0x08a8);
	r940 = pon_rd(p, 0x0940);
	if (cfg16 == 5) {
		r93c &= ~BIT(0);
	} else {
		r8b4 = (r8b4 & 0x1fffffffU) | ((cfg16 & 0x7U) << 29);
		r93c |= BIT(0);
	}
	r8a8 |= BIT(2);
	r93c = (r93c & ~BIT(7)) | ((cfg20 & 1U) << 7);
	r940 = (r940 & ~BIT(3)) | ((cfg20 ? 0U : 1U) << 3);
	pon_wr(p, 0x08b4, r8b4);
	pon_wr(p, 0x093c, r93c);
	pon_wr(p, 0x08a8, r8a8);
	pon_wr(p, 0x0940, r940);
	return 0;
}

/*
 * Vendor aal_epon_crypto_1g_key_set(): mode 4 uses the indirect key
 * command at 0x097c/0x0980..; other modes write direct slots at
 * 0x08b8 (slot 0) and 0x08c8 (slot 1).
 */
static int epon_1g_key_set(struct saturn_pon *p, u8 llid, u8 key_idx,
			   const u8 key[16])
{
	u32 mode = (pon_rd(p, 0x08b4) >> 29) & 0x7U;

	if (mode == 4) {
		u32 idx = (((u32)llid & 0x3fU) << 1) | (key_idx & 1U);
		int ret;

		pon_wr(p, 0x097c, BIT(31) | idx);
		ret = epon_1g_cmd_wait(p);
		if (ret)
			return ret;
		pon_wr(p, 0x0980, epon_key_le32(key + 12));
		pon_wr(p, 0x0984, epon_key_le32(key + 8));
		pon_wr(p, 0x0988, epon_key_le32(key + 4));
		pon_wr(p, 0x098c, epon_key_le32(key));
		pon_wr(p, 0x097c, 0xc0000000U | idx);
		return epon_1g_cmd_wait(p);
	}
	if (mode != 0)
		return -EOPNOTSUPP;
	{
		u32 base = key_idx ? 0x08c8U : 0x08b8U;
		u32 w = ((u32)key[0] << 8) | ((u32)key[1] << 16) |
			((u32)key[2] << 24);

		pon_wr(p, base, w);
		pon_wr(p, base + 4, 0);
		pon_wr(p, base + 8, 0);
		pon_wr(p, base + 12, 0);
	}
	return 0;
}

/* Vendor aal_epon_crypto_1g_llid_set(): per-LLID RX enable at 0x0f5c. */
static int epon_1g_llid_enable_set(struct saturn_pon *p, u8 llid, bool enable)
{
	u16 said;
	u32 v;
	int ret;

	ret = epon_mpcp_reg_llid_get(p, llid, &said);
	if (ret)
		return ret;
	v = (u32)said | (((u32)llid & 0x7U) << 16);
	if (enable)
		v |= BIT(19);
	pon_wr(p, 0x0f5c + (u32)llid * 4, v);
	return 0;
}

static int epon_xg_key_set(struct saturn_pon *p, u8 llid, u8 key_idx,
			   const u8 key[16])
{
	u32 v0 = ((u32)key[5] << 24) | ((u32)key[0] << 16) |
		 ((u32)key[2]) | ((u32)key[1] << 8);
	u32 v1 = ((u32)key[7] << 24) | ((u32)key[8] << 16) |
		 ((u32)key[4]) | ((u32)key[3] << 8);
	u32 v2 = key[6];
	u32 v3 = 0;
	u8 dir;

	for (dir = 0; dir < 2; dir++) {
		u32 base = (dir ? 0x1588U : 0x1448U) +
			   (key_idx ? 0x20U : 0U);
		u32 meta_off = dir ? 0x15c4U : 0x1484U;
		u32 mask_off = dir ? 0x15c8U : 0x1488U;
		u32 meta, mask;
		int ret;

		ret = epon_nandi_cmd(p, dir, llid, false);
		if (ret)
			return ret;
		mask = pon_rd(p, mask_off);
		meta = pon_rd(p, meta_off);
		pon_wr(p, base, v0);
		pon_wr(p, base - 4, v1);
		pon_wr(p, base - 8, v2);
		pon_wr(p, base - 12, v3);
		pon_wr(p, meta_off, meta);
		mask |= key_idx ? 0x4U : 0x1U;
		pon_wr(p, mask_off, mask);
		ret = epon_nandi_cmd(p, dir, llid, true);
		if (ret)
			return ret;
	}
	return 0;
}

static int epon_xg_active_key_set(struct saturn_pon *p, u8 llid, u8 key_idx)
{
	u8 dir;

	for (dir = 0; dir < 2; dir++) {
		u32 meta_off = dir ? 0x15c4U : 0x1484U;
		u32 mask_off = dir ? 0x15c8U : 0x1488U;
		u32 meta, mask;
		int ret;

		ret = epon_nandi_cmd(p, dir, llid, false);
		if (ret)
			return ret;
		mask = pon_rd(p, mask_off);
		meta = pon_rd(p, meta_off);
		meta = (meta & ~0x3U) | ((u32)key_idx & 0x3U);
		mask |= 0x80U;
		pon_wr(p, meta_off, meta);
		pon_wr(p, mask_off, mask);
		ret = epon_nandi_cmd(p, dir, llid, true);
		if (ret)
			return ret;
	}
	return 0;
}

static int epon_crypto_mode_apply(struct saturn_pon *p, u8 mode)
{
	u32 out1, out2;

	if (p->mode == SATURN_PON_MODE_EPON_1G)
		return epon_1g_crypto_mode_apply(p, mode);
	if (p->mode != SATURN_PON_MODE_EPON_BI10G &&
	    p->mode != SATURN_PON_MODE_EPON_D10G)
		return 0;
	switch (mode) {
	case 0:
		out1 = 3;
		out2 = 0;
		break;
	case 1:
		out1 = 1;
		out2 = 0;
		break;
	case 3:
		out1 = 0;
		out2 = 0;
		break;
	case 4:
		out1 = 2;
		out2 = 0;
		break;
	case 5:
		out1 = 2;
		out2 = 1;
		break;
	default:
		return -EINVAL;
	}
	pon_wr(p, 0x0020, (pon_rd(p, 0x0020) & ~0x0fU) |
			   ((out1 & 0x3U) << 2) | (out1 & 0x3U));
	if (out2) {
		pon_wr(p, 0x1250, pon_rd(p, 0x1250) | BIT(28));
		pon_wr(p, 0x1610, pon_rd(p, 0x1610) | BIT(1));
		pon_wr(p, 0x14d0, pon_rd(p, 0x14d0) | BIT(1));
	} else {
		pon_wr(p, 0x1250, pon_rd(p, 0x1250) & ~BIT(28));
		pon_wr(p, 0x1610, pon_rd(p, 0x1610) & ~BIT(1));
		pon_wr(p, 0x14d0, pon_rd(p, 0x14d0) & ~BIT(1));
	}
	return 0;
}

static int epon_set_enc_mode(struct saturn_pon *p, u8 mode)
{
	if (mode > 5)
		return -EINVAL;
	p->epon_enc_mode = mode;
	return epon_crypto_mode_apply(p, mode);
}

static int epon_set_enc_key(struct saturn_pon *p, u8 llid, u8 key_idx,
			    const u8 key[16])
{
	int ret;

	if (llid >= SATURN_MAX_LLIDS || key_idx > 1)
		return -EINVAL;
	memcpy(p->epon_key[key_idx], key, 16);
	p->epon_key_valid[key_idx] = 0;
	if (p->mode == SATURN_PON_MODE_EPON_1G)
		ret = epon_1g_key_set(p, llid, key_idx, key);
	else if (p->mode == SATURN_PON_MODE_EPON_BI10G ||
		 p->mode == SATURN_PON_MODE_EPON_D10G)
		ret = epon_xg_key_set(p, llid, key_idx, key);
	else
		return -EOPNOTSUPP;
	if (!ret)
		p->epon_key_valid[key_idx] = 1;
	return ret;
}

static int epon_set_enc_enable(struct saturn_pon *p, u8 llid, u8 key_idx,
			       bool enable)
{
	bool other;
	int ret;

	if (llid >= SATURN_MAX_LLIDS || key_idx > 1)
		return -EINVAL;
	if (!enable) {
		other = p->epon_enc_on[key_idx ^ 1];
		p->epon_enc_on[key_idx] = 0;
		if (!other) {
			if (p->mode == SATURN_PON_MODE_EPON_1G)
				epon_1g_llid_enable_set(p, llid, false);
			else if (p->mode == SATURN_PON_MODE_EPON_BI10G ||
				 p->mode == SATURN_PON_MODE_EPON_D10G)
				epon_rx_said_set(p, llid, false);
		}
		return 0;
	}
	if (!p->epon_key_valid[key_idx])
		return -ENOKEY;
	if (p->mode == SATURN_PON_MODE_EPON_1G) {
		ret = epon_1g_llid_enable_set(p, llid, true);
		if (ret)
			return ret;
		p->epon_enc_on[key_idx] = 1;
		return 0;
	}
	if (p->mode != SATURN_PON_MODE_EPON_BI10G &&
	    p->mode != SATURN_PON_MODE_EPON_D10G)
		return -EOPNOTSUPP;
	ret = epon_xg_active_key_set(p, llid, key_idx);
	if (ret)
		return ret;
	ret = epon_rx_said_set(p, llid, true);
	if (ret)
		return ret;
	p->epon_enc_on[key_idx] = 1;
	return 0;
}

/*
 * Vendor ca_epon_mpcp_timer_set/get(): timeout is stored in 0x204c
 * bits[13:0] (valid 500..16383); timer id is 0x2024 bit16.
 */
static int epon_set_mpcp_timer(struct saturn_pon *p, u16 timeout, u8 id)
{
	if (id > 1 || timeout < 500 || timeout > 16383)
		return -EINVAL;
	pon_wr(p, 0x204c, (pon_rd(p, 0x204c) & ~0x3fffU) |
			   ((u32)timeout & 0x3fffU));
	pon_wr(p, EPON_MPCP_LLID_EN,
	       (pon_rd(p, EPON_MPCP_LLID_EN) & ~BIT(16)) |
	       ((u32)(id & 1U) << 16));
	return 0;
}

static int epon_get_mpcp_timer(struct saturn_pon *p, u16 *timeout, u8 *id)
{
	*timeout = pon_rd(p, 0x204c) & 0x3fffU;
	*id = (pon_rd(p, EPON_MPCP_LLID_EN) >> 16) & 1U;
	return 0;
}

/*
 * Vendor aal_puc_epon_queue_thrshld{12,34}_set/get(): each register
 * holds two 16-bit queue thresholds (low word first).
 */
static int epon_set_queue_thresholds(struct saturn_pon *p, const u16 t[4])
{
	pon_wr(p, 0x8078, (u32)t[0] | ((u32)t[1] << 16));
	pon_wr(p, 0x807c, (u32)t[2] | ((u32)t[3] << 16));
	return 0;
}

static int epon_get_queue_thresholds(struct saturn_pon *p, u16 t[4])
{
	u32 r12 = pon_rd(p, 0x8078);
	u32 r34 = pon_rd(p, 0x807c);

	t[0] = r12 & 0xffffU;
	t[1] = r12 >> 16;
	t[2] = r34 & 0xffffU;
	t[3] = r34 >> 16;
	return 0;
}

static int epon_get_mpcp_status(struct saturn_pon *p,
				struct saturn_epon_mpcp_status *st)
{
	u32 lo, hi, r;
	int i;

	memset(st, 0, sizeof(*st));
	st->llid_mode = (pon_rd(p, 0x2020) >> 29) & 1U;
	st->sync_time = pon_rd(p, 0x20c8) & 0xffffU;
	st->retry_times = (pon_rd(p, 0x20f0) >> 16) & 0xffffU;
	st->reg_flag = (pon_rd(p, 0x20d8) >> 16) & 0xffU;
	r = pon_rd(p, 0x20a0);
	st->olt_mac[0] = (r >> 16) & 0xffU;
	st->olt_mac[1] = (r >> 8) & 0xffU;
	st->olt_mac[2] = r & 0xffU;
	r = pon_rd(p, 0x20a4);
	st->olt_mac[3] = (r >> 16) & 0xffU;
	st->olt_mac[4] = (r >> 8) & 0xffU;
	st->olt_mac[5] = r & 0xffU;

	lo = pon_rd(p, EPON_MPCP_REG_STS_LO);
	hi = pon_rd(p, EPON_MPCP_REG_STS_HI);
	for (i = 0; i < 16; i++) {
		if (((lo >> (i * 2)) & 0x3U) == 0x3U)
			st->reg_mask |= BIT(i);
		if (((hi >> (i * 2)) & 0x3U) == 0x3U)
			st->reg_mask |= BIT(i + 16);
	}
	st->llid_en_mask = p->llid_en_mask;
	for (i = 0; i < SATURN_MAX_LLIDS; i++) {
		u16 val;

		if (!epon_mpcp_reg_llid_get(p, (u8)i, &val))
			st->llid_val[i] = val;
		else
			st->llid_val[i] = 0xffff;
	}
	return 0;
}

static int epon_mib_read(struct saturn_pon *p, u32 cmd_off, u32 data_off,
			 u32 cmd, u32 *val)
{
	int i;

	pon_wr(p, cmd_off, cmd);
	for (i = 0; i < 10000 && (pon_rd(p, cmd_off) & BIT(31)); i++)
		udelay(1);
	if (i == 10000)
		return -ETIMEDOUT;
	*val = pon_rd(p, data_off);
	return 0;
}

static int epon_get_fec(struct saturn_pon *p, struct saturn_epon_fec_status *st)
{
	u32 mode;

	memset(st, 0, sizeof(*st));
	if (p->mode == SATURN_PON_MODE_EPON_BI10G ||
	    p->mode == SATURN_PON_MODE_EPON_D10G) {
		mode = (pon_rd(p, 0x0024) >> 4) & 0x3U;
		st->mode = mode;
		st->enabled = mode != 1;
		st->stats[0] = pon_rd(p, 0x1384);
		st->stats[1] = pon_rd(p, 0x1388);
		st->stats[2] = pon_rd(p, 0x1398);
		st->stats[3] = pon_rd(p, 0x139c);
		st->stats[4] = pon_rd(p, 0x138c);
		st->stats[5] = pon_rd(p, 0x1390);
		st->stats[6] = pon_rd(p, 0x13d4);
		st->stats[7] = pon_rd(p, 0x13d8);
		st->stats[8] = pon_rd(p, 0x13bc);
		return 0;
	}
	if (p->mode == SATURN_PON_MODE_EPON_1G) {
		u32 r808 = pon_rd(p, 0x0808);
		u32 r810 = pon_rd(p, 0x0810);

		st->mode = (r810 >> 14) & 0x7U;
		st->enabled = !!(r808 & BIT(8));
		st->stats[0] = r808;
		st->stats[1] = r810;
		st->stats[2] = pon_rd(p, 0x081c);
		st->stats[3] = pon_rd(p, 0x0820);
		st->stats[4] = pon_rd(p, 0x0824);
		st->stats[5] = pon_rd(p, 0x0828);
		st->stats[6] = pon_rd(p, 0x082c);
		st->stats[7] = pon_rd(p, 0x0830);
		st->stats[8] = 0;
		return 0;
	}
	return -EOPNOTSUPP;
}

static int epon_set_fec(struct saturn_pon *p, bool enable, u8 mode)
{
	u32 r;

	if (p->mode == SATURN_PON_MODE_EPON_1G)
		return -EOPNOTSUPP;
	if (p->mode != SATURN_PON_MODE_EPON_BI10G &&
	    p->mode != SATURN_PON_MODE_EPON_D10G)
		return -EOPNOTSUPP;
	if (mode > 2)
		mode = enable ? 2 : 1;
	r = pon_rd(p, 0x0024);
	r = (r & ~0x30U) | (((u32)mode & 0x3U) << 4);
	r &= ~BIT(0);
	if (enable) {
		r |= BIT(0);
		pon_wr(p, 0x0034, 0x1b1a27d5U);
		pon_wr(p, 0x0030, 0xd61f1b48U);
		pon_wr(p, 0x002c, 0x00000001U);
	}
	pon_wr(p, 0x0024, r);
	r = pon_rd(p, 0x13bc);
	if (enable)
		r |= BIT(19);
	else
		r &= ~BIT(19);
	pon_wr(p, 0x13bc, r);
	return 0;
}

static const u16 epon_llid_eth_idx[SATURN_EPON_LLID_ETH_STATS] = {
	0x2, 0x3, 0x4, 0x5, 0x6, 0x7, 0x0, 0x1, 0x2, 0x3,
	0x4, 0x5, 0x6, 0x7, 0x8, 0x9, 0xa, 0x10, 0x11, 0x12,
	0x13, 0x2, 0x3, 0x4, 0x5, 0x0, 0x1, 0x2, 0x3, 0x4,
	0x5, 0x6, 0x7, 0x8, 0x9, 0xa,
};

static int epon_get_stats(struct saturn_pon *p, u8 llid,
			  struct saturn_epon_stats *st)
{
	static const u32 port_mpcp_cmd[SATURN_EPON_PORT_MPCP_STATS] = {
		0x80000401U, 0x80000403U, 0x80000404U,
		0x80000405U, 0x80000400U,
	};
	u32 base, cmd0, cmd1, v, r;
	int i, ret;

	if (llid >= SATURN_MAX_LLIDS)
		return -EINVAL;
	memset(st, 0, sizeof(*st));
	st->mpcp_mib[0] = pon_rd(p, 0x2104);
	st->mpcp_mib[1] = pon_rd(p, 0x2100);
	st->mpcp_mib[2] = pon_rd(p, 0x20bc);
	st->mpcp_mib[3] = pon_rd(p, 0x20c0);
	st->mpcp_mib[4] = pon_rd(p, 0x20d8);
	st->mpcp_mib[5] = pon_rd(p, 0x20f0);
	st->mpcp_mib[6] = pon_rd(p, 0x20c8);
	st->mpcp_mib[7] = pon_rd(p, 0x2020);
	st->mpcp_mib[8] = pon_rd(p, 0x2024);
	st->mpcp_mib[9] = pon_rd(p, 0x201c);

	for (i = 0; i < 21; i++) {
		ret = epon_mib_read(p, 0x0618, 0x061c,
				    0x80000000U | (u32)i, &v);
		if (ret)
			return ret;
		st->port_eth[i] = v;
		ret = epon_mib_read(p, 0x0630, 0x0634,
				    0x80000000U | (u32)i, &v);
		if (ret)
			return ret;
		st->port_eth[21 + i] = v;
	}
	for (i = 0; i < SATURN_EPON_PORT_MPCP_STATS; i++) {
		ret = epon_mib_read(p, 0x0608, 0x060c, port_mpcp_cmd[i], &v);
		if (ret)
			return ret;
		st->port_mpcp[i] = v;
	}
	base = ((u32)llid << 5) & 0xffffU;
	for (i = 0; i < SATURN_EPON_LLID_ETH_STATS; i++) {
		u32 cmd_off, data_off;

		if (i >= 25)
			cmd_off = 0x0628, data_off = 0x062c;
		else if (i >= 21)
			cmd_off = 0x0620, data_off = 0x0624;
		else if (i >= 17)
			cmd_off = 0x0608, data_off = 0x060c;
		else if (i >= 6)
			cmd_off = 0x0610, data_off = 0x0614;
		else
			cmd_off = 0x0608, data_off = 0x060c;
		ret = epon_mib_read(p, cmd_off, data_off,
				    0x80000000U | base | epon_llid_eth_idx[i],
				    &v);
		if (ret)
			return ret;
		st->llid_eth[i] = v;
	}
	cmd0 = 0x80000000U | base;
	cmd1 = 0x80000000U | base | 1U;
	ret = epon_mib_read(p, 0x0608, 0x060c, cmd0, &r);
	if (ret)
		return ret;
	st->llid_mpcp[0] = (r >> 16) & 0xffU;
	st->llid_mpcp[1] = r & 0xffffU;
	ret = epon_mib_read(p, 0x0608, 0x060c, cmd1, &r);
	if (ret)
		return ret;
	st->llid_mpcp[2] = (r >> 16) & 0xffffU;
	st->llid_mpcp[3] = r & 0xffffU;
	ret = epon_mib_read(p, 0x0620, 0x0624, cmd0, &r);
	if (ret)
		return ret;
	st->llid_mpcp[4] = (r >> 24) & 0xffU;
	st->llid_mpcp[5] = (r >> 16) & 0xffU;
	st->llid_mpcp[6] = r & 0xffffU;
	ret = epon_mib_read(p, 0x0620, 0x0624, cmd1, &r);
	if (ret)
		return ret;
	st->llid_mpcp[7] = (r >> 16) & 0xffffU;
	st->llid_mpcp[8] = r & 0xffffU;
	return 0;
}

static int epon_set_mib_clear(struct saturn_pon *p, bool clear)
{
	u32 r = pon_rd(p, 0x0604);

	if (clear)
		r |= BIT(0);
	else
		r &= ~BIT(0);
	pon_wr(p, 0x0604, r);
	return 0;
}

/*
 * Mode 0 = normal data path, mode 1 = loopback enabled. The 10G MAC
 * loopback control bit is 0x1004 bit4 with mode in 0x1258[26:20].
 */
static int epon_set_llid_loopback(struct saturn_pon *p, u8 llid, bool enable,
				  u8 mode)
{
	u32 v;

	if (llid >= SATURN_MAX_LLIDS || mode > 2)
		return -EINVAL;
	if (enable)
		p->epon_loopback_mask |= BIT(llid);
	else
		p->epon_loopback_mask &= ~BIT(llid);
	p->epon_loopback_mode = mode;
	if (p->mode == SATURN_PON_MODE_EPON_BI10G ||
	    p->mode == SATURN_PON_MODE_EPON_D10G) {
		v = pon_rd(p, 0x1004);
		if (p->epon_loopback_mask)
			v |= BIT(4);
		else
			v &= ~BIT(4);
		pon_wr(p, 0x1004, v);
		v = pon_rd(p, 0x1258);
		v = (v & ~(0x7fU << 20)) | (((u32)mode & 0x7fU) << 20);
		pon_wr(p, 0x1258, v);
	}
	return 0;
}

static int epon_set_llid_traffic(struct saturn_pon *p, u8 llid, bool enable)
{
	if (llid >= SATURN_MAX_LLIDS)
		return -EINVAL;
	if (enable) {
		p->epon_traffic_mask |= BIT(llid);
		epon_pdc_map_llid(p, llid);
		if (llid == 0)
			pon_wr(p, EPON_MPCP_LLID_EN,
			       pon_rd(p, EPON_MPCP_LLID_EN) | BIT(0));
	} else {
		p->epon_traffic_mask &= ~BIT(llid);
		saturn_pdc_map_set_raw(p, llid, 0, 0);
		if (llid < 32)
			saturn_pdc_map_set_raw(p, llid + 64, 0, 0);
		if (llid == 0)
			pon_wr(p, EPON_MPCP_LLID_EN,
			       pon_rd(p, EPON_MPCP_LLID_EN) & ~BIT(0));
	}
	return 0;
}

/*
 * Vendor ca_epon_port_laser_mode_set/get(): mode 0/1 enable burst
 * transmission, mode 2 disables it; mode 1 also sets PSDS A218 bit15.
 */
static int epon_set_laser_mode(struct saturn_pon *p, u8 mode)
{
	u32 v;

	if (mode > 2)
		return -EINVAL;
	v = pon_rd(p, SATURN_PSDS_OFF + 0x0218);
	v &= ~BIT(15);
	if (mode == 1)
		v |= BIT(15);
	pon_wr(p, SATURN_PSDS_OFF + 0x0218, v);
	saturn_psds_burst_enable(p, mode != 2);
	p->laser_mode = mode;
	return 0;
}

static int epon_get_laser_mode(struct saturn_pon *p, u8 *mode)
{
	*mode = p->laser_mode;
	return 0;
}

static int epon_init_legacy(struct saturn_pon *p, enum saturn_pon_mode mode)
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
	epon_set_bc_llid_index(p);
	if (!p->llid_en_mask)
		p->llid_en_mask = BIT(0);
	epon_set_llid(p, 0, true);
	epon_add_bc_llids(p);
	epon_pdc_map_all_llids(p);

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
	epon_crypto_mode_apply(p, p->epon_enc_mode);

	epon_refresh_state(p);
	schedule_delayed_work(&p->epon_reg_work, HZ);
	dev_info(p->parent_dev,
		 "saturn-pon: EPON mode=%d MAC/MPCP started (mac=%pM 1g=%x/%x 10g=%x/%x)\n",
		 mode, p->mac_addr, r1g_rx & 1, r1g_tx & 1,
		 !!(r10g_rx & BIT(7)), !!(r10g_tx & BIT(3)));
	return 0;
}

static int epon_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	if (mode != SATURN_PON_MODE_EPON_BI10G)
		return epon_init_legacy(p, mode);

	epon_apply_identity(p);
	epon_hw_init_10g(p);
	epon_crypto_mode_apply(p, p->epon_enc_mode);
	if (!p->llid_en_mask)
		p->llid_en_mask = BIT(0);
	epon_pdc_map_all_llids(p);
	epon_add_bc_llids(p);
	epon_refresh_state(p);
	schedule_delayed_work(&p->epon_reg_work, HZ);
	dev_info(p->parent_dev,
		 "saturn-pon: EPON 10G/10G MAC/MPCP initialized (mac=%pM)\n",
		 p->mac_addr);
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

/*
 * Periodic MPCP registration poll, equivalent to vendor ca_mpcp timer
 * (aal_mpcp_reg_handler, 1 s circle timer): while an enabled LLID is not
 * registered and the link is up, start registration via 0x2008 / 0x200c.
 */
static void epon_registration_poll(struct saturn_pon *p)
{
	u32 status = pon_rd(p, 0x0010);
	u32 pending, ctrl;
	int idx;

	/* aal_mpcp_reg_handler link status gate */
	if (status & BIT(1)) {
		if (!(status & BIT(2)) && ((status >> 4) & 0x3U) < 2)
			return;
	} else {
		if (((status >> 4) & 0x3U) >= 2 || !(status & BIT(2)))
			return;
	}

	epon_refresh_state(p);
	pending = p->llid_en_mask & ~p->llid_reg_mask;
	if (!pending)
		return;
	idx = ffs(pending) - 1;
	if (idx < 0 || idx >= SATURN_MAX_LLIDS)
		return;

	ctrl = pon_rd(p, EPON_MPCP_REG_CTRL);
	if (ctrl & BIT(0))
		return;

	epon_reg_start_llid(p, (u8)idx);
	dev_info(p->parent_dev,
		 "saturn-pon: EPON MPCP registration started for LLID %d\n",
		 idx);
}

void saturn_epon_reg_work(struct work_struct *work)
{
	struct saturn_pon *p =
		container_of(work, struct saturn_pon, epon_reg_work.work);

	mutex_lock(&p->lock);
	if (p->ops == &saturn_epon_ops &&
	    p->mode >= SATURN_PON_MODE_EPON_1G &&
	    p->mode <= SATURN_PON_MODE_EPON_BI10G) {
		epon_registration_poll(p);
		schedule_delayed_work(&p->epon_reg_work, HZ);
	}
	mutex_unlock(&p->lock);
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
	.set_enc_mode	= epon_set_enc_mode,
	.set_enc_key	= epon_set_enc_key,
	.set_enc_enable	= epon_set_enc_enable,
	.set_mpcp_timer	= epon_set_mpcp_timer,
	.get_mpcp_timer	= epon_get_mpcp_timer,
	.set_queue_thresholds = epon_set_queue_thresholds,
	.get_queue_thresholds = epon_get_queue_thresholds,
	.get_mpcp_status = epon_get_mpcp_status,
	.set_laser_mode = epon_set_laser_mode,
	.get_laser_mode = epon_get_laser_mode,
	.get_fec	= epon_get_fec,
	.set_fec	= epon_set_fec,
	.get_stats	= epon_get_stats,
	.set_mib_clear	= epon_set_mib_clear,
	.set_llid_loopback = epon_set_llid_loopback,
	.set_llid_traffic = epon_set_llid_traffic,
	.dump_regs	= epon_dump_regs,
};
