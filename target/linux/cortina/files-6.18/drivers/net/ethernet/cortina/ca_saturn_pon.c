// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) Multi-Mode PON Core, PSDS SerDes & OMCI/OAM Channel
 *
 * Unified open-source Linux 6.18 PON driver supporting:
 *   - Mode 0: 1G-EPON      (1.25G / 1.25G)       -> ca_saturn_epon.c
 *   - Mode 1: 10G/1G-EPON  (10.3125G / 1.25G)    -> ca_saturn_epon.c
 *   - Mode 2: 10G/10G-EPON (10.3125G / 10.3125G) -> ca_saturn_epon.c
 *   - Mode 3: GPON         (2.48832G / 1.24416G) -> ca_saturn_gpon.c
 *   - Mode 4: XG-PON1      (9.95328G / 2.48832G) -> ca_saturn_xgpon.c
 *   - Mode 5: XGS-PON      (9.95328G / 9.95328G) -> ca_saturn_xgpon.c
 *
 * Userspace interfaces:
 *   - /sys/class/saturn-pon/pon0/  (mode, psds_status, onu_state, serial, reg_id,
 *                                   tcont, gem, llid, laser_enable, bridge_enable, regs)
 *   - /dev/saturn_omci             (raw OMCI / EPON OAM packet RX/TX char device)
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/etherdevice.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "ca_saturn_pon.h"
#include "ca_saturn_psds_tbl.h"

/* PSDS offsets (from SATURN_PON_BASE + SATURN_PSDS_OFF = 0xb403a000) */
#define PSDS_REG_A090		0x0090	/* bits 5:4 burst polarity */
#define PSDS_REG_A100		0x0100	/* VCO / DFE calibration target */
#define PSDS_REG_A128		0x0128
#define PSDS_REG_A12C		0x012c
#define PSDS_REG_A130		0x0130
#define PSDS_REG_A134		0x0134
#define PSDS_REG_A138		0x0138	/* calibration latch */
#define PSDS_REG_A14C		0x014c
#define PSDS_REG_A1B0		0x01b0	/* calibration readback selector */
#define PSDS_REG_A200		0x0200
#define PSDS_REG_A208		0x0208	/* PSDS digital reset ctrl */
#define PSDS_REG_A20C		0x020c	/* PSDS mode / clock reset */
#define PSDS_REG_A214		0x0214	/* PSDS status */
#define PSDS_REG_A218		0x0218	/* PSDS GBOX ctrl (rx/tx bit order) */
#define PSDS_REG_A22C		0x022c	/* CDR counter low */
#define PSDS_REG_A230		0x0230	/* CDR counter high */
#define PSDS_REG_A260		0x0260	/* calibration readback data */

/* PSDS_REG_A214 status bits (decoded from aal_psds_status_get & __psds_sync) */
#define PSDS_STS_RX_LOS		BIT(0)
#define PSDS_STS_CKRDY_MPCP	BIT(10)
#define PSDS_STS_CKRDY_RX	BIT(11)
#define PSDS_STS_CKRDY_TX	BIT(12)
#define PSDS_STS_RX_IDLE	BIT(13)
#define PSDS_STS_TX_IDLE	BIT(14)
#define PSDS_STS_BER_NOTIFY	BIT(15)
#define PSDS_SYNC_MASK		(PSDS_STS_RX_LOS | PSDS_STS_CKRDY_MPCP | \
				 PSDS_STS_CKRDY_RX | PSDS_STS_CKRDY_TX | \
				 PSDS_STS_BER_NOTIFY)
#define PSDS_SYNC_EXPECT	(PSDS_STS_CKRDY_MPCP | PSDS_STS_CKRDY_RX | \
				 PSDS_STS_CKRDY_TX | PSDS_STS_BER_NOTIFY)

static const char * const saturn_pon_mode_names[SATURN_PON_MODE_MAX] = {
	[SATURN_PON_MODE_EPON_1G]	= "1g-epon",
	[SATURN_PON_MODE_EPON_D10G]	= "10g1g-epon",
	[SATURN_PON_MODE_EPON_BI10G]	= "10g-epon",
	[SATURN_PON_MODE_GPON]		= "gpon",
	[SATURN_PON_MODE_XGPON1]	= "xgpon1",
	[SATURN_PON_MODE_XGSPON]	= "xgspon",
};

static const char * const saturn_onu_state_names[] = {
	"O1", "O2-3", "O4", "O5", "O6", "O7",
};

static struct class *saturn_pon_class;
static struct saturn_pon *g_saturn_pon;

static inline u32 psds_rd(struct saturn_pon *p, u32 off)
{
	return readl(p->pon + SATURN_PSDS_OFF + off);
}

static inline void psds_wr(struct saturn_pon *p, u32 off, u32 val)
{
	writel(val, p->pon + SATURN_PSDS_OFF + off);
}

void saturn_psds_burst_enable(struct saturn_pon *p, bool enable)
{
	u32 val = pon_glb_rd(p, GLB_DPHY_RST);

	val &= ~BIT(4);
	if (enable)
		val |= BIT(4);
	pon_glb_wr(p, GLB_DPHY_RST, val);
	p->laser_enabled = enable;
}

/*
 * Program PDC_MAP_MEM entry (0xb4039020/9024/9028): maps downstream GEM/XGEM/LLID
 * index to L2FE/CPU destination (ldpid, lspid, cos, fe_bypass).
 * Verified against aal_pdc_map_mem_set & live XG-PON1 hardware:
 *   DATA0 (0x9024) = 0 (BIT 17 MUST be 0 so PDC keeps the 16-byte Ethernet
 *                    encap 00:13:25:00:00:01 00:13:25:00:00:00 ff f1 00 00;
 *                    setting BIT 17 strips the 12B MAC header and puts OMCI
 *                    bytes 8..9 at offset 12..13, causing HW 802.3 length
 *                    rewrite to 0x002a whenever attr_mask <= 0x05dc!)
 *   DATA1 (0x9028) = cos[2:0] | ldpid[8:3] | lspid[14:9] | fe_bypass[15]
 */
void saturn_pdc_map_set(struct saturn_pon *p, u8 idx, u8 ldpid, u8 lspid,
			u8 cos, bool fe_bypass)
{
	u32 d0 = 0;
	u32 d1;
	int i;

	d1 = (cos & 0x7U) | ((ldpid & 0x3fU) << 3) | ((lspid & 0x3fU) << 9) |
	     (fe_bypass ? BIT(15) : 0);

	pon_wr(p, PDC_MAP_MEM_DATA0, d0);
	pon_wr(p, PDC_MAP_MEM_DATA1, d1);
	pon_wr(p, PDC_MAP_MEM_ACCESS, BIT(31) | BIT(30) | (idx & 0x7fU));
	for (i = 0; i < 1000 && (pon_rd(p, PDC_MAP_MEM_ACCESS) & BIT(31)); i++)
		udelay(1);
}

static void saturn_puc_pvtbl_set(struct saturn_pon *p, u8 port, u8 voq_base)
{
	u32 d3, d4;
	int i;

	/* 8 SP queues mapped to voq_base..voq_base+7, valid=BIT(7), PVTBL enable=BIT(4) in DATA2 */
	d4 = ((u32)(0x80U | (voq_base + 0))) |
	     ((u32)(0x80U | (voq_base + 1)) << 8) |
	     ((u32)(0x80U | (voq_base + 2)) << 16) |
	     ((u32)(0x80U | (voq_base + 3)) << 24);
	d3 = ((u32)(0x80U | (voq_base + 4))) |
	     ((u32)(0x80U | (voq_base + 5)) << 8) |
	     ((u32)(0x80U | (voq_base + 6)) << 16) |
	     ((u32)(0x80U | (voq_base + 7)) << 24);

	pon_wr(p, PUC_PVTBL_DATA4, d4);
	pon_wr(p, PUC_PVTBL_DATA3, d3);
	pon_wr(p, PUC_PVTBL_DATA2, 0x00000010U); /* enable=1, SP mode */
	pon_wr(p, PUC_PVTBL_DATA1, 0x00000000U);
	pon_wr(p, PUC_PVTBL_DATA0, 0x00000000U);
	pon_wr(p, PUC_PVTBL_ACCESS, BIT(31) | BIT(30) | (port & 0x1fU));
	for (i = 0; i < 1000 && (pon_rd(p, PUC_PVTBL_ACCESS) & BIT(31)); i++)
		udelay(1);
}

static void saturn_pdc_puc_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	bool is_epon = (mode <= SATURN_PON_MODE_EPON_BI10G);
	u32 val;
	int i, j;

	/* PDC_CNTCFG & PDC_CTRL (0xb4039014): bit 0 = EPON(1)/GPON(0), bit 1 = map_en */
	pon_wr(p, PDC_CNTCFG, (pon_rd(p, PDC_CNTCFG) & ~0x7U) | 0x2U);
	pon_wr(p, PDC_CTRL, is_epon ? 0x00000003U : 0x00000002U);

	/*
	 * Default PDC mapping:
	 *  - GPON/XG-PON/XGS-PON: GEM index 0 (OMCI) -> CPU0 (0x10, cos=0, fe_bypass=1);
	 *    GEM 1..127 -> L3FE pass-through -> L2FE (lspid=0x18, ldpid=6, fe_bypass=0).
	 *  - EPON: LLID 0..31 -> L3FE pass-through -> L2FE (lspid=0x18, ldpid=6, fe_bypass=0).
	 */
	for (i = 0; i < 128; i++) {
		if (!is_epon && i == 0)
			saturn_pdc_map_set(p, i, 0x10, 7, 0, true);
		else
			saturn_pdc_map_set(p, i, 6, 0x18, 0, false);
	}

	/* PUC initialization (verified from aal_puc_init & aal_puc_gpon_init) */
	pon_wr(p, PUC_VOQFLUSH, 0x00000000U);
	val = pon_rd(p, PUC_CFG);
	val = (val & ~0x00070003U) | 0x00020002U;
	pon_wr(p, PUC_CFG, val);

	/* VOQ map mode 0: 8 queues per T-CONT (T-CONT 0 -> VOQ 120..127, 1..15 -> 0..119) */
	pon_wr(p, PUC_VOQMAP, 0x00000000U);
	saturn_puc_pvtbl_set(p, 0, 120);
	for (i = 1; i < 16; i++)
		saturn_puc_pvtbl_set(p, i, (i - 1) * 8);

	/* Backpressure VOQ remap (0..63 -> i & 7) */
	for (i = 0; i < 64; i++) {
		pon_wr(p, PUC_VOQBP_DATA, i & 0x7U);
		pon_wr(p, PUC_VOQBP_ACCESS, BIT(31) | BIT(30) | i);
		for (j = 0; j < 1000 && (pon_rd(p, PUC_VOQBP_ACCESS) & BIT(31)); j++)
			udelay(1);
	}

	if (!is_epon) {
		/* PUC US OMCI HEADER_A override: en=1, tcont_grp=15 (VOQ 120..127), cos=7, gemid=6 */
		pon_wr(p, PUC_US_OMCI_HDR_A_CFG, BIT(31) | (15U << 16) | (7U << 8) | 6U);
		pon_wr(p, PUC_US_OMCI_HP_HDR_A, (15U << 16) | (7U << 8) | 7U);

		val = pon_rd(p, PUC_BTC_CFG) & ~0xf800113fU;
		if (mode == SATURN_PON_MODE_GPON)
			val |= (5U << 27) | 5U;
		else
			val |= (15U << 27) | BIT(12) | 8U;
		pon_wr(p, PUC_BTC_CFG, val);

		if (mode == SATURN_PON_MODE_XGPON1 || mode == SATURN_PON_MODE_XGSPON)
			pon_wr(p, 0x4e00, 0x5040a100U);
	}

	/* Release PUC reset/pause (clear BIT 4) and enable PUC (set BIT 0) */
	val = pon_rd(p, PUC_CTRL) & ~BIT(4);
	pon_wr(p, PUC_CTRL, val);
	pon_wr(p, PUC_CTRL, val | BIT(0));
}

static u32 saturn_psds_cal_read(struct saturn_pon *p, u32 sel)
{
	u32 v = psds_rd(p, PSDS_REG_A1B0);

	v = (v & ~0x3fU) | (sel & 0x3fU);
	psds_wr(p, PSDS_REG_A1B0, v);
	mdelay(1);

	if (sel == 0x0d)
		v = (psds_rd(p, PSDS_REG_A1B0) >> 8) & 0x3fU;
	else
		v = (psds_rd(p, PSDS_REG_A260) >> 5) & 0xffU;
	mdelay(1);
	return v;
}

static void saturn_psds_calibrate(struct saturn_pon *p)
{
	u32 v, cal;

	cal = saturn_psds_cal_read(p, 0x0d) & 0x0fU;
	v = (psds_rd(p, PSDS_REG_A100) & ~0x0f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A100, v);
	mdelay(1);

	v = (psds_rd(p, PSDS_REG_A100) & ~0x0030U) | 0x0010U;
	psds_wr(p, PSDS_REG_A100, v);
	mdelay(1);

	psds_wr(p, PSDS_REG_A14C, psds_rd(p, PSDS_REG_A14C) | 0x8000U);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x0e) & 0xffU;
	v = (psds_rd(p, PSDS_REG_A128) & ~0x00ffU) | cal;
	psds_wr(p, PSDS_REG_A128, v);
	mdelay(1);

	psds_wr(p, PSDS_REG_A100, psds_rd(p, PSDS_REG_A100) | 0x0030U);
	mdelay(1);

	psds_wr(p, PSDS_REG_A138, psds_rd(p, PSDS_REG_A138) | 0x4000U);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x22) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A12C) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A12C, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x23) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A12C) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A12C, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x24) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A130) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A130, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x25) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A130) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A130, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x26) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A134) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A134, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x27) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A134) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A134, v);
	mdelay(1);

	for (v = BIT(8); v <= BIT(13); v <<= 1) {
		psds_wr(p, PSDS_REG_A138, psds_rd(p, PSDS_REG_A138) | v);
		mdelay(1);
	}
}

static int saturn_psds_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 val, sts = 0;
	int i, timeout;
	bool is_epon = (mode <= SATURN_PON_MODE_EPON_BI10G);

	if (mode < 0 || mode >= SATURN_PON_MODE_MAX)
		return -EINVAL;

	val = pon_glb_rd(p, GLB_PHY_CTRL);
	if (is_epon)
		val |= BIT(0);
	else
		val &= ~BIT(0);
	pon_glb_wr(p, GLB_PHY_CTRL, val);

	if (is_epon) {
		u32 rate_bits;

		if (mode == SATURN_PON_MODE_EPON_1G)
			rate_bits = 1U << 16;
		else if (mode == SATURN_PON_MODE_EPON_D10G)
			rate_bits = 2U << 16;
		else
			rate_bits = 3U << 16;

		val = (pon_glb_rd(p, GLB_EPON_CNTL) & ~(3U << 16)) | rate_bits;
		pon_glb_wr(p, GLB_EPON_CNTL, val);
	}

	val = pon_glb_rd(p, GLB_PHY_CTRL) & ~BIT(2);
	pon_glb_wr(p, GLB_PHY_CTRL, val);
	mdelay(1);
	pon_glb_wr(p, GLB_PHY_CTRL, val | BIT(2));
	mdelay(100);

	for (i = 0; i < SATURN_PSDS_NUM_REGS; i++) {
		u16 off = saturn_psds_tbl[i].off;
		u32 rval = saturn_psds_tbl[i].val[mode];

		if (off == PSDS_REG_A090)
			rval = (rval & ~0x30U) | ((p->burst_polarity & 1U) << 5);
		psds_wr(p, off, rval);

		if (off >= PSDS_REG_A200 && off <= PSDS_REG_A218 &&
		    off != PSDS_REG_A214)
			mdelay(100);
		else
			udelay(10);
	}

	pon_glb_wr(p, GLB_DPHY_RST, 0x00000001);
	mdelay(1);
	psds_wr(p, PSDS_REG_A20C, 0x00000000);
	mdelay(1);
	psds_wr(p, PSDS_REG_A208, 0x00005754);
	mdelay(1);
	pon_glb_wr(p, GLB_DPHY_RST, 0x00000021);
	mdelay(50);
	psds_wr(p, PSDS_REG_A20C,
		(mode == SATURN_PON_MODE_GPON) ? 0x00000007 : 0x00000006);
	mdelay(1);
	psds_wr(p, PSDS_REG_A208, 0x0000d754);
	mdelay(1);

	pon_glb_wr(p, GLB_DPHY_RST, pon_glb_rd(p, GLB_DPHY_RST) | BIT(5));
	mdelay(100);

	p->psds_synced = false;
	for (timeout = 0; timeout < 1000; timeout++) {
		sts = psds_rd(p, PSDS_REG_A214);
		if ((sts & PSDS_SYNC_MASK) == PSDS_SYNC_EXPECT) {
			p->psds_synced = true;
			break;
		}
		mdelay(1);
	}

	val = pon_glb_rd(p, GLB_PHY_CTRL) & ~BIT(1);
	pon_glb_wr(p, GLB_PHY_CTRL, val);
	mdelay(1);
	pon_glb_wr(p, GLB_PHY_CTRL, val | BIT(1));
	mdelay(100);

	saturn_psds_calibrate(p);

	val = psds_rd(p, PSDS_REG_A218);
	val &= ~(0x30U | 0xc0U);
	if (mode == SATURN_PON_MODE_EPON_D10G)
		val |= 0x10U;
	else if (mode != SATURN_PON_MODE_EPON_1G)
		val |= 0x10U | 0x40U;
	psds_wr(p, PSDS_REG_A218, val);
	mdelay(1);

	dev_info(p->parent_dev,
		 "saturn-pon: PSDS init mode=%s (%d) %s (a214=0x%04x, gbox=0x%04x)\n",
		 saturn_pon_mode_names[mode], mode,
		 p->psds_synced ? "SYNCED" : "NO-SYNC",
		 psds_rd(p, PSDS_REG_A214) & 0xffff,
		 psds_rd(p, PSDS_REG_A218) & 0xffff);
	return 0;
}

static void saturn_pon_mac_reset_release(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 val;

	switch (mode) {
	case SATURN_PON_MODE_XGPON1:
	case SATURN_PON_MODE_XGSPON:
		pon_glb_wr(p, GLB_PHY_CTRL, 0x0000000e);
		pon_glb_wr(p, GLB_GPON_CNTL, 0x00000300);
		mdelay(100);
		pon_glb_wr(p, GLB_PHY_CTRL, 0x0000030e);
		pon_glb_wr(p, GLB_GPON_CNTL, 0x00000307);
		mdelay(100);
		pon_glb_wr(p, GLB_GPON_CNTL,
			   (mode == SATURN_PON_MODE_XGPON1) ? 0x00000205 : 0x00000305);
		mdelay(100);
		break;

	case SATURN_PON_MODE_GPON:
		/* Handled inside gpon_init (aal_gpon_glb_ctrl_init) */
		break;

	case SATURN_PON_MODE_EPON_1G:
	case SATURN_PON_MODE_EPON_D10G:
	case SATURN_PON_MODE_EPON_BI10G:
		val = pon_glb_rd(p, GLB_EPON_CNTL);
		val &= ~0x0f6fU;
		pon_glb_wr(p, GLB_EPON_CNTL, val);
		mdelay(100);
		val |= 0x0f6fU;
		val &= ~BIT(18);
		pon_glb_wr(p, GLB_EPON_CNTL, val);
		mdelay(100);
		break;

	default:
		break;
	}
}

static const struct saturn_pon_ops *saturn_mode_ops(enum saturn_pon_mode mode)
{
	switch (mode) {
	case SATURN_PON_MODE_XGPON1:
	case SATURN_PON_MODE_XGSPON:
		return &saturn_xgpon_ops;
	case SATURN_PON_MODE_GPON:
		return &saturn_gpon_ops;
	case SATURN_PON_MODE_EPON_1G:
	case SATURN_PON_MODE_EPON_D10G:
	case SATURN_PON_MODE_EPON_BI10G:
		return &saturn_epon_ops;
	default:
		return NULL;
	}
}

static int saturn_pon_set_mode(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	const struct saturn_pon_ops *ops;
	int ret;

	mutex_lock(&p->lock);

	/* Mask global PON IRQ gate & stop previous mode cleanly */
	pon_glb_wr(p, GLB_PON_INTE, 0);
	if (p->irq_enabled && p->pon_irq > 0) {
		disable_irq(p->pon_irq);
		p->irq_enabled = false;
	}
	if (p->ops && p->ops->stop)
		p->ops->stop(p);
	saturn_psds_burst_enable(p, false);

	p->ops = NULL;
	p->mode = SATURN_PON_MODE_OFF;
	p->onu_state = 0;
	p->onu_id = 0xffff;
	p->eqd = 0;
	p->llid_reg_mask = 0;
	memset(p->tconts, 0, sizeof(p->tconts));
	memset(p->gems, 0, sizeof(p->gems));
	memset(p->svc_rules, 0, sizeof(p->svc_rules));
	if (p->ndev)
		ca_saturn_eth_clear_svc_rules(p->ndev);

	if (mode == SATURN_PON_MODE_OFF) {
		p->psds_synced = false;
		mutex_unlock(&p->lock);
		dev_info(p->parent_dev, "saturn-pon: mode set to off\n");
		return 0;
	}

	ops = saturn_mode_ops(mode);
	if (!ops) {
		mutex_unlock(&p->lock);
		return -EINVAL;
	}

	if (mode == SATURN_PON_MODE_GPON) {
		pon_glb_wr(p, GLB_DPHY_RST, 0x00000001);
		pon_glb_wr(p, GLB_EPON_CNTL, 0x00030000);
		pon_glb_wr(p, GLB_PHY_CTRL, 0x00000000);
		pon_glb_wr(p, GLB_GPON_CNTL, 0x00000000);
		pon_glb_wr(p, GLB_PHY_CTRL, 0x00000004);
	}

	ret = saturn_psds_init(p, mode);
	if (ret) {
		mutex_unlock(&p->lock);
		return ret;
	}

	saturn_pon_mac_reset_release(p, mode);
	saturn_pdc_puc_init(p, mode);

	p->mode = mode;
	p->ops = ops;
	ret = ops->init(p, mode);
	if (ret) {
		p->ops = NULL;
		p->mode = SATURN_PON_MODE_OFF;
		mutex_unlock(&p->lock);
		return ret;
	}

	/* Unmask global PON IRQ gate (GLB_PON_INTE BIT(8)) and vecintc[2] */
	if (p->pon_irq > 0) {
		pon_glb_wr(p, GLB_PON_INTE, pon_glb_rd(p, GLB_PON_INTE) | BIT(8));
		enable_irq(p->pon_irq);
		p->irq_enabled = true;
	}

	mutex_unlock(&p->lock);
	return 0;
}

static irqreturn_t saturn_pon_irq_handler(int irq, void *dev_id)
{
	struct saturn_pon *p = dev_id;

	p->irq_count++;

	/* Gate off global PON IRQ while servicing (matching __pon_isr) */
	pon_glb_wr(p, GLB_PON_INTE, 0);

	if (p->ops && p->ops->irq)
		p->ops->irq(p);

	pon_glb_wr(p, GLB_PON_INTE, pon_glb_rd(p, GLB_PON_INTE) | BIT(8));
	return IRQ_HANDLED;
}

/* ==================== OMCI / EPON OAM Packet Channel (/dev/saturn_omci) ==================== */

bool ca_saturn_pon_rx_pkt(const u8 *data, u32 len, u8 lspid, u8 cos)
{
	struct saturn_pon *p = g_saturn_pon;
	unsigned long flags;
	u16 hdr_len;

	if (!p || !data || len == 0 || len > SATURN_PKT_MAX_LEN)
		return false;

	/* Intercept PON-originated OMCI (lspid==7) or EPON OAM (EtherType 0x8809) */
	if (lspid != 7) {
		if (len < 14 || data[12] != 0x88 || data[13] != 0x09)
			return false;
	} else if (len >= 30 && data[12] == 0xff && (data[13] == 0xf1 || data[13] == 0xf0)) {
		/* Strip 16-byte Saturn PDC OMCI header (00:13:25:... ff f1/f0 xx xx) */
		data += 16;
		len -= 16;
		if (data[3] == 0x0a && len > 48) {
			len = 48;
		} else if (data[3] == 0x0b && len >= 14) {
			u32 ext_len = 10U + (((u32)data[8] << 8) | data[9]) + 4U;

			if (ext_len <= len)
				len = ext_len;
		}
	} else if (len >= 52 && data[0] == 0xff && (data[1] == 0xf1 || data[1] == 0xf0)) {
		/* Fallback: 4-byte PDC tag (ff f1/f0 xx xx) */
		data += 4;
		len -= 4;
		if (data[3] == 0x0a && len > 48) {
			len = 48;
		} else if (data[3] == 0x0b && len >= 14) {
			u32 ext_len = 10U + (((u32)data[8] << 8) | data[9]) + 4U;

			if (ext_len <= len)
				len = ext_len;
		}
	}

	hdr_len = (u16)len;
	spin_lock_irqsave(&p->rx_lock, flags);
	if (kfifo_avail(&p->rx_fifo) >= len + sizeof(hdr_len)) {
		kfifo_in(&p->rx_fifo, (const u8 *)&hdr_len, sizeof(hdr_len));
		kfifo_in(&p->rx_fifo, data, len);
		p->omci_rx_pkts++;
		wake_up_interruptible(&p->rx_wait);
	}
	spin_unlock_irqrestore(&p->rx_lock, flags);
	return (lspid == 7);
}

static ssize_t saturn_omci_read(struct file *filp, char __user *ubuf,
				size_t count, loff_t *ppos)
{
	struct saturn_pon *p = g_saturn_pon;
	unsigned long flags;
	u16 pkt_len = 0;
	u8 *kbuf;
	int ret;

	if (!p)
		return -ENODEV;

	if (filp->f_flags & O_NONBLOCK) {
		if (kfifo_is_empty(&p->rx_fifo))
			return -EAGAIN;
	} else {
		ret = wait_event_interruptible(p->rx_wait,
					       !kfifo_is_empty(&p->rx_fifo));
		if (ret)
			return ret;
	}

	kbuf = kmalloc(SATURN_PKT_MAX_LEN, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	spin_lock_irqsave(&p->rx_lock, flags);
	if (kfifo_len(&p->rx_fifo) < sizeof(pkt_len)) {
		spin_unlock_irqrestore(&p->rx_lock, flags);
		kfree(kbuf);
		return -EAGAIN;
	}
	ret = kfifo_out(&p->rx_fifo, (u8 *)&pkt_len, sizeof(pkt_len));
	if (pkt_len > SATURN_PKT_MAX_LEN || kfifo_len(&p->rx_fifo) < pkt_len) {
		kfifo_reset(&p->rx_fifo);
		spin_unlock_irqrestore(&p->rx_lock, flags);
		kfree(kbuf);
		return -EIO;
	}
	ret = kfifo_out(&p->rx_fifo, kbuf, pkt_len);
	spin_unlock_irqrestore(&p->rx_lock, flags);

	if (count < pkt_len) {
		kfree(kbuf);
		return -EMSGSIZE;
	}
	if (copy_to_user(ubuf, kbuf, pkt_len)) {
		kfree(kbuf);
		return -EFAULT;
	}
	kfree(kbuf);
	return pkt_len;
}

static ssize_t saturn_omci_write(struct file *filp, const char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	/* Saturn PUC 16-byte OMCI TX header (verified from ca_ni_tx_encap_pon_control_packet) */
	static const u8 omci_tx_hdr[16] = {
		0x00, 0x13, 0x25, 0x00, 0x00, 0x00,
		0x00, 0x13, 0x25, 0x00, 0x00, 0x01,
		0xff, 0xf1, 0x00, 0x00,
	};
	struct saturn_pon *p = g_saturn_pon;
	bool is_gpon_omci;
	u8 *kbuf;
	u32 tx_len;
	int ret;

	if (!p || !p->ndev)
		return -ENODEV;
	if (count == 0 || count > SATURN_PKT_MAX_LEN - 16)
		return -EINVAL;

	is_gpon_omci = (p->mode >= SATURN_PON_MODE_GPON);
	tx_len = is_gpon_omci ? (u32)count + 16U : (u32)count;
	kbuf = kmalloc(tx_len, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	if (is_gpon_omci) {
		memcpy(kbuf, omci_tx_hdr, 16);
		if (copy_from_user(kbuf + 16, ubuf, count)) {
			kfree(kbuf);
			return -EFAULT;
		}
		if (p->ops && p->ops->sign_omci_tx)
			p->ops->sign_omci_tx(p, kbuf + 16, (u32)count);
	} else {
		if (copy_from_user(kbuf, ubuf, count)) {
			kfree(kbuf);
			return -EFAULT;
		}
	}

	/* Transmit OMCI/OAM packet via DMA-LSO to PON Port 7, cos=7, pol_id=0 */
	ret = ca_saturn_eth_tx_pon(p->ndev, kbuf, tx_len, 7, 0);
	kfree(kbuf);
	if (ret)
		return ret;
	p->omci_tx_pkts++;
	return count;
}

static __poll_t saturn_omci_poll(struct file *filp, poll_table *wait)
{
	struct saturn_pon *p = g_saturn_pon;
	__poll_t mask = EPOLLOUT | EPOLLWRNORM;

	if (!p)
		return EPOLLERR;
	poll_wait(filp, &p->rx_wait, wait);
	if (!kfifo_is_empty(&p->rx_fifo))
		mask |= EPOLLIN | EPOLLRDNORM;
	return mask;
}

static const struct file_operations saturn_omci_fops = {
	.owner	= THIS_MODULE,
	.read	= saturn_omci_read,
	.write	= saturn_omci_write,
	.poll	= saturn_omci_poll,
};

/* ==================== sysfs interface (/sys/class/saturn-pon/pon0/) ==================== */

static ssize_t mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	if (p->mode < 0 || p->mode >= SATURN_PON_MODE_MAX)
		return sysfs_emit(buf, "off (-1)\n");
	return sysfs_emit(buf, "%s (%d)\n", saturn_pon_mode_names[p->mode], p->mode);
}

static ssize_t mode_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char name[32];
	enum saturn_pon_mode mode = SATURN_PON_MODE_OFF;
	int val, i, ret;

	strscpy(name, buf, sizeof(name));
	strim(name);

	if (!strcmp(name, "off") || !strcmp(name, "-1")) {
		mode = SATURN_PON_MODE_OFF;
	} else if (!kstrtoint(name, 0, &val) && val >= 0 && val < SATURN_PON_MODE_MAX) {
		mode = val;
	} else {
		for (i = 0; i < SATURN_PON_MODE_MAX; i++) {
			if (!strcasecmp(name, saturn_pon_mode_names[i])) {
				mode = i;
				break;
			}
		}
		if (i == SATURN_PON_MODE_MAX)
			return -EINVAL;
	}

	ret = saturn_pon_set_mode(p, mode);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(mode);

static ssize_t psds_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	u32 a214 = psds_rd(p, PSDS_REG_A214);
	u32 a22c = psds_rd(p, PSDS_REG_A22C) & 0xffff;
	u32 a230 = psds_rd(p, PSDS_REG_A230) & 0xffff;
	u32 opt = pon_glb_rd(p, GLB_OPT_MOD_CNTL);
	u32 dphy = pon_glb_rd(p, GLB_DPHY_RST);

	return sysfs_emit(buf,
		"raw=0x%04x rx_los=%u ckrdy_mpcp=%u ckrdy_rx=%u ckrdy_tx=%u "
		"rx_idle=%u tx_idle=%u ber_notify=%u cdr=0x%08x "
		"burst_en=%u opt_absent=%u synced=%u\n",
		a214 & 0xffff,
		!!(a214 & PSDS_STS_RX_LOS),
		!!(a214 & PSDS_STS_CKRDY_MPCP),
		!!(a214 & PSDS_STS_CKRDY_RX),
		!!(a214 & PSDS_STS_CKRDY_TX),
		!!(a214 & PSDS_STS_RX_IDLE),
		!!(a214 & PSDS_STS_TX_IDLE),
		!!(a214 & PSDS_STS_BER_NOTIFY),
		(a230 << 16) | a22c,
		!!(dphy & BIT(4)),
		!!(opt & BIT(2)),
		p->psds_synced ? 1 : 0);
}
static DEVICE_ATTR_RO(psds_status);

static ssize_t laser_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", !!(pon_glb_rd(p, GLB_DPHY_RST) & BIT(4)));
}

static ssize_t laser_enable_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	bool en;

	if (kstrtobool(buf, &en))
		return -EINVAL;

	mutex_lock(&p->lock);
	saturn_psds_burst_enable(p, en);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(laser_enable);

static ssize_t burst_polarity_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", p->burst_polarity);
}

static ssize_t burst_polarity_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	bool pol;
	u32 v;

	if (kstrtobool(buf, &pol))
		return -EINVAL;

	mutex_lock(&p->lock);
	p->burst_polarity = pol ? 1 : 0;
	v = (psds_rd(p, PSDS_REG_A090) & ~0x30U) | ((u32)p->burst_polarity << 5);
	psds_wr(p, PSDS_REG_A090, v);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(burst_polarity);

static ssize_t serial_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%c%c%c%c%02X%02X%02X%02X\n",
			  p->serial[0], p->serial[1], p->serial[2], p->serial[3],
			  p->serial[4], p->serial[5], p->serial[6], p->serial[7]);
}

static ssize_t serial_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char s[24];
	u8 vssn[4];

	strscpy(s, buf, sizeof(s));
	strim(s);
	if (strlen(s) != 12)
		return -EINVAL;
	if (hex2bin(vssn, s + 4, 4))
		return -EINVAL;

	mutex_lock(&p->lock);
	memcpy(p->serial, s, 4);
	memcpy(p->serial + 4, vssn, 4);
	if (p->ops && p->ops->apply_identity)
		p->ops->apply_identity(p);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(serial);

static ssize_t reg_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	int i, len = 0;

	for (i = 0; i < sizeof(p->reg_id); i++)
		len += sysfs_emit_at(buf, len, "%02x", p->reg_id[i]);
	len += sysfs_emit_at(buf, len, "\n");
	return len;
}

static ssize_t reg_id_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char s[80];
	u8 tmp[36];
	size_t slen;

	strscpy(s, buf, sizeof(s));
	strim(s);
	slen = strlen(s);

	memset(tmp, 0, sizeof(tmp));
	if (slen == 72) {
		if (hex2bin(tmp, s, 36))
			return -EINVAL;
	} else if (slen <= 36) {
		memcpy(tmp, s, slen);
	} else {
		return -EINVAL;
	}

	mutex_lock(&p->lock);
	memcpy(p->reg_id, tmp, sizeof(p->reg_id));
	if (p->ops && p->ops->apply_identity)
		p->ops->apply_identity(p);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(reg_id);

static ssize_t onu_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const u8 sdk_state_map[] = { 1, 2, 3, 5, 6, 7 };
	struct saturn_pon *p = dev_get_drvdata(dev);
	const char *st_str;
	u8 st_num;

	mutex_lock(&p->lock);
	if (p->ops && p->ops->refresh_state)
		p->ops->refresh_state(p);
	mutex_unlock(&p->lock);

	if (p->mode <= SATURN_PON_MODE_EPON_BI10G && p->mode >= 0) {
		st_str = p->llid_reg_mask ? "REGISTERED" : "UNREGISTERED";
		st_num = p->llid_reg_mask ? 5 : 1;
	} else if (p->onu_state < ARRAY_SIZE(saturn_onu_state_names)) {
		st_str = saturn_onu_state_names[p->onu_state];
		st_num = sdk_state_map[p->onu_state];
	} else {
		st_str = "UNKNOWN";
		st_num = 1;
	}

	return sysfs_emit(buf,
		"state=%s (%u) onu_id=%u eqd=%u llid_mask=0x%08x irq=%d irq_cnt=%lu omci_rx=%lu omci_tx=%lu\n",
		st_str, st_num, p->onu_id, p->eqd, p->llid_reg_mask,
		p->pon_irq, p->irq_count, p->omci_rx_pkts, p->omci_tx_pkts);
}
static DEVICE_ATTR_RO(onu_state);

static ssize_t tcont_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	int i, len = 0;

	for (i = 0; i < SATURN_MAX_TCONTS; i++) {
		if (p->tconts[i].valid)
			len += sysfs_emit_at(buf, len, "tcont[%d]: alloc_id=%u%s\n",
					     i, p->tconts[i].alloc_id,
					     p->tconts[i].omci ? " (omci)" : "");
	}
	if (!len)
		len = sysfs_emit(buf, "none\n");
	return len;
}

static ssize_t tcont_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char cmd[16];
	unsigned int idx = 0, alloc_id = 0, omci = 0;
	int n, ret = -EOPNOTSUPP;

	n = sscanf(buf, "%15s %u %u %u", cmd, &idx, &alloc_id, &omci);
	if (n < 2)
		return -EINVAL;

	mutex_lock(&p->lock);
	if (p->ops && p->ops->set_tcont) {
		if (!strcmp(cmd, "add") && n >= 3)
			ret = p->ops->set_tcont(p, idx, alloc_id, true, !!omci);
		else if (!strcmp(cmd, "del"))
			ret = p->ops->set_tcont(p, idx, 0xffff, false, false);
		else
			ret = -EINVAL;
	}
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(tcont);

static ssize_t gem_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	int i, len = 0;

	for (i = 0; i < SATURN_MAX_GEMS; i++) {
		if (p->gems[i].valid)
			len += sysfs_emit_at(buf, len,
					     "gem[%d]: id=%u tcont=%u mc=%u aes=%u\n",
					     i, p->gems[i].gem_id, p->gems[i].tcont_idx,
					     p->gems[i].mc, p->gems[i].aes);
	}
	if (!len)
		len = sysfs_emit(buf, "none\n");
	return len;
}

static ssize_t gem_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char cmd[16];
	unsigned int idx = 0, gem_id = 0, tcont_idx = 0, mc = 0, aes = 0;
	int n, ret = -EOPNOTSUPP;

	n = sscanf(buf, "%15s %u %u %u %u %u", cmd, &idx, &gem_id, &tcont_idx, &mc, &aes);
	if (n < 2)
		return -EINVAL;

	mutex_lock(&p->lock);
	if (p->ops && p->ops->set_gem) {
		if (!strcmp(cmd, "add") && n >= 3)
			ret = p->ops->set_gem(p, idx, gem_id, tcont_idx, true, !!mc, !!aes);
		else if (!strcmp(cmd, "del"))
			ret = p->ops->set_gem(p, idx, 0xffff, 0, false, false, false);
		else
			ret = -EINVAL;
	}
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(gem);

static ssize_t llid_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	mutex_lock(&p->lock);
	if (p->ops && p->ops->refresh_state)
		p->ops->refresh_state(p);
	mutex_unlock(&p->lock);
	return sysfs_emit(buf, "reg_mask=0x%08x\n", p->llid_reg_mask);
}

static ssize_t llid_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	unsigned int idx = 0, en = 0;
	int ret = -EOPNOTSUPP;

	if (sscanf(buf, "%u %u", &idx, &en) != 2)
		return -EINVAL;

	mutex_lock(&p->lock);
	if (p->ops && p->ops->set_llid)
		ret = p->ops->set_llid(p, idx, !!en);
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(llid);

static ssize_t bridge_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", p->bridge_enabled ? 1 : 0);
}

static ssize_t bridge_enable_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	bool en;

	if (kstrtobool(buf, &en))
		return -EINVAL;

	mutex_lock(&p->lock);
	p->bridge_enabled = en;
	if (p->ndev)
		ca_saturn_eth_set_pon_bridge(p->ndev, en);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(bridge_enable);

static ssize_t svc_rule_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	int i, len = 0;

	mutex_lock(&p->lock);
	for (i = 0; i < SATURN_MAX_SVC_RULES; i++) {
		const struct saturn_pon_svc_rule *r = &p->svc_rules[i];

		if (!r->valid)
			continue;
		len += sysfs_emit_at(buf, len,
				     "rule[%d]: %s gem=%u tcont=%u rvid=%u ovid=%u\n",
				     i, r->mc ? "mc" : "uc",
				     r->gem_idx, r->tcont_idx,
				     r->router_vid, r->olt_vid);
	}
	mutex_unlock(&p->lock);
	return len;
}

static ssize_t svc_rule_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	unsigned int gem_idx = 0, tcont_idx = 1, rvid = 0, ovid = 0, mc = 0;
	int i, slot = -1, ret = 0, n;

	if (!strncmp(buf, "clear", 5)) {
		mutex_lock(&p->lock);
		memset(p->svc_rules, 0, sizeof(p->svc_rules));
		if (p->ndev)
			ca_saturn_eth_clear_svc_rules(p->ndev);
		mutex_unlock(&p->lock);
		return count;
	}

	n = sscanf(buf, "add %u %u %u %u %u", &gem_idx, &tcont_idx, &rvid, &ovid, &mc);
	if (n < 4)
		return -EINVAL;

	mutex_lock(&p->lock);
	for (i = 0; i < SATURN_MAX_SVC_RULES; i++) {
		if (!p->svc_rules[i].valid) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		mutex_unlock(&p->lock);
		return -ENOSPC;
	}
	if (p->ndev)
		ret = ca_saturn_eth_set_svc_rule(p->ndev, slot, gem_idx,
						 tcont_idx, rvid, ovid, !!mc);
	if (!ret) {
		p->svc_rules[slot].valid = true;
		p->svc_rules[slot].mc = !!mc;
		p->svc_rules[slot].gem_idx = gem_idx;
		p->svc_rules[slot].tcont_idx = tcont_idx;
		p->svc_rules[slot].router_vid = rvid;
		p->svc_rules[slot].olt_vid = ovid;
	}
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(svc_rule);

static ssize_t regs_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	int len;

	len = sysfs_emit(buf,
		"GLB: jtag=0x%08x epon=0x%08x gpon=0x%08x pon=0x%08x opt=0x%08x phy=0x%08x rst=0x%08x dphy=0x%08x inte=0x%08x\n"
		"PSDS: a090=0x%04x a100=0x%04x a138=0x%04x a208=0x%04x a20c=0x%04x a214=0x%04x a218=0x%04x\n"
		"PDC/PUC: pdc_ctrl=0x%08x puc_ctrl=0x%08x puc_omci=0x%08x puc_omci_cnt=%u\n",
		pon_glb_rd(p, GLB_JTAG_ID),
		pon_glb_rd(p, GLB_EPON_CNTL),
		pon_glb_rd(p, GLB_GPON_CNTL),
		pon_glb_rd(p, GLB_PON_CNTL),
		pon_glb_rd(p, GLB_OPT_MOD_CNTL),
		pon_glb_rd(p, GLB_PHY_CTRL),
		pon_glb_rd(p, GLB_BLK_RST),
		pon_glb_rd(p, GLB_DPHY_RST),
		pon_glb_rd(p, GLB_PON_INTE),
		psds_rd(p, PSDS_REG_A090) & 0xffff,
		psds_rd(p, PSDS_REG_A100) & 0xffff,
		psds_rd(p, PSDS_REG_A138) & 0xffff,
		psds_rd(p, PSDS_REG_A208) & 0xffff,
		psds_rd(p, PSDS_REG_A20C) & 0xffff,
		psds_rd(p, PSDS_REG_A214) & 0xffff,
		psds_rd(p, PSDS_REG_A218) & 0xffff,
		pon_rd(p, PDC_CTRL),
		pon_rd(p, PUC_CTRL),
		pon_rd(p, PUC_US_OMCI_HDR_A_CFG),
		pon_rd(p, PUC_BMC_OMCI_PKT_CNT));

	if (p->ops && p->ops->dump_regs && len < PAGE_SIZE - 64)
		len += p->ops->dump_regs(p, buf + len, PAGE_SIZE - len);

	return len;
}
static DEVICE_ATTR_RO(regs);

static ssize_t reg_rw_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct saturn_pon *p = dev_get_drvdata(dev);
	char op;
	u32 addr, val = 0;
	int n;

	n = sscanf(buf, " %c %x %x", &op, &addr, &val);
	if (n < 2 || (addr & 3))
		return -EINVAL;

	if (!((addr >= 0xbc100000U && addr <= 0xbc1090fcU) ||
	      (addr >= 0xb4000000U && addr <= 0xb403affcU)))
		return -EACCES;

	if (op == 'r' || op == 'R') {
		val = readl((void __iomem *)(uintptr_t)addr);
		dev_info(p->parent_dev, "saturn-pon: R 0x%08x = 0x%08x\n", addr, val);
	} else if ((op == 'w' || op == 'W') && n == 3) {
		writel(val, (void __iomem *)(uintptr_t)addr);
		dev_info(p->parent_dev, "saturn-pon: W 0x%08x = 0x%08x (rd=0x%08x)\n",
			 addr, val, readl((void __iomem *)(uintptr_t)addr));
	} else {
		return -EINVAL;
	}
	return count;
}
static DEVICE_ATTR_WO(reg_rw);

static struct attribute *saturn_pon_attrs[] = {
	&dev_attr_mode.attr,
	&dev_attr_psds_status.attr,
	&dev_attr_laser_enable.attr,
	&dev_attr_burst_polarity.attr,
	&dev_attr_serial.attr,
	&dev_attr_reg_id.attr,
	&dev_attr_onu_state.attr,
	&dev_attr_tcont.attr,
	&dev_attr_gem.attr,
	&dev_attr_llid.attr,
	&dev_attr_bridge_enable.attr,
	&dev_attr_svc_rule.attr,
	&dev_attr_regs.attr,
	&dev_attr_reg_rw.attr,
	NULL,
};
ATTRIBUTE_GROUPS(saturn_pon);

int ca_saturn_pon_probe(struct platform_device *pdev, struct net_device *ndev)
{
	struct device_node *pon_np;
	struct saturn_pon *p;
	int ret;

	p = devm_kzalloc(&pdev->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;

	p->parent_dev = &pdev->dev;
	p->ndev = ndev;
	p->glb = (void __iomem *)SATURN_GLB_BASE;
	p->pon = (void __iomem *)SATURN_PON_BASE;
	p->mode = SATURN_PON_MODE_OFF;
	p->burst_polarity = 1;
	p->onu_id = 0xffff;
	memcpy(p->serial, "ALCL\x00\x00\x00\x01", 8);
	if (ndev)
		memcpy(p->mac_addr, ndev->dev_addr, ETH_ALEN);
	mutex_init(&p->lock);
	spin_lock_init(&p->rx_lock);
	INIT_KFIFO(p->rx_fifo);
	init_waitqueue_head(&p->rx_wait);

	/* Ensure global PON IRQ gate is masked until a mode is activated */
	pon_glb_wr(p, GLB_PON_INTE, 0);

	pon_np = of_get_child_by_name(pdev->dev.of_node, "pon_ictl");
	if (pon_np) {
		p->pon_irq = irq_of_parse_and_map(pon_np, 0);
		of_node_put(pon_np);
	}

	if (p->pon_irq > 0) {
		ret = devm_request_irq(&pdev->dev, p->pon_irq,
				       saturn_pon_irq_handler, IRQF_NO_AUTOEN,
				       "saturn-pon", p);
		if (ret) {
			dev_warn(&pdev->dev,
				 "saturn-pon: failed to request pon_ictl IRQ %d (%d)\n",
				 p->pon_irq, ret);
			p->pon_irq = 0;
		}
	}

	p->pkt_misc.minor = MISC_DYNAMIC_MINOR;
	p->pkt_misc.name = "saturn_omci";
	p->pkt_misc.fops = &saturn_omci_fops;
	if (!misc_register(&p->pkt_misc))
		p->pkt_misc_reg = true;

	saturn_pon_class = class_create("saturn-pon");
	if (IS_ERR(saturn_pon_class)) {
		ret = PTR_ERR(saturn_pon_class);
		saturn_pon_class = NULL;
		if (p->pkt_misc_reg)
			misc_deregister(&p->pkt_misc);
		return ret;
	}

	p->sysfs_dev = device_create_with_groups(saturn_pon_class, &pdev->dev,
						 MKDEV(0, 0), p,
						 saturn_pon_groups, "pon0");
	if (IS_ERR(p->sysfs_dev)) {
		ret = PTR_ERR(p->sysfs_dev);
		p->sysfs_dev = NULL;
		class_destroy(saturn_pon_class);
		saturn_pon_class = NULL;
		if (p->pkt_misc_reg)
			misc_deregister(&p->pkt_misc);
		return ret;
	}

	g_saturn_pon = p;
	dev_info(&pdev->dev,
		 "Cortina Saturn multi-mode PON registered (pon0, /dev/saturn_omci, irq=%d, jtag=0x%08x)\n",
		 p->pon_irq, pon_glb_rd(p, GLB_JTAG_ID));
	return 0;
}

void ca_saturn_pon_remove(struct platform_device *pdev)
{
	struct saturn_pon *p = g_saturn_pon;

	if (!p)
		return;

	saturn_pon_set_mode(p, SATURN_PON_MODE_OFF);
	if (p->sysfs_dev)
		device_destroy(saturn_pon_class, MKDEV(0, 0));
	if (saturn_pon_class) {
		class_destroy(saturn_pon_class);
		saturn_pon_class = NULL;
	}
	if (p->pkt_misc_reg) {
		misc_deregister(&p->pkt_misc);
		p->pkt_misc_reg = false;
	}
	g_saturn_pon = NULL;
}
