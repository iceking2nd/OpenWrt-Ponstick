// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) Multi-Mode PON Core & PSDS SerDes Driver
 *
 * Open-source Linux 6.18 driver supporting:
 *   - Mode 0: 1G-EPON      (1.25G / 1.25G)
 *   - Mode 1: 10G/1G-EPON  (10.3125G / 1.25G)
 *   - Mode 2: 10G/10G-EPON (10.3125G / 10.3125G)
 *   - Mode 3: GPON         (2.48832G / 1.24416G)
 *   - Mode 4: XG-PON1      (9.95328G / 2.48832G)
 *   - Mode 5: XGS-PON      (9.95328G / 9.95328G)
 *
 * Hardware register blocks (KSEG1):
 *   - Global Control: 0xbc100000 (0x00 JTAG_ID, 0x04 EPON_CNTL, 0x0c GPON_CNTL,
 *                                 0x1c PON_CNTL, 0x20 OPT_MOD_CNTL, 0x24 PHY_CTRL,
 *                                 0x28 BLK_RST, 0x54 RX_POL, 0x9004 DPHY_RST/BEN)
 *   - PON / PSDS:     0xb4030000 (0x0000..0x9fff PON MAC/PDC/PUC, 0xa000..0xa2ff PSDS)
 *   - PON IRQ:        pon_ictl@0 -> Taroko LXCP0 vecintc[2]
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "ca_saturn_pon.h"
#include "ca_saturn_psds_tbl.h"

#define SATURN_GLB_BASE		0xbc100000UL
#define SATURN_PON_BASE		0xb4030000UL
#define SATURN_PSDS_OFF		0xa000U

/* Global block offsets (from SATURN_GLB_BASE) */
#define GLB_JTAG_ID		0x0000
#define GLB_EPON_CNTL		0x0004
#define GLB_GPON_CNTL		0x000c
#define GLB_PON_CNTL		0x001c
#define GLB_OPT_MOD_CNTL	0x0020	/* bit 2: opt_mod_absent (1=no module/los) */
#define GLB_PHY_CTRL		0x0024	/* bit 0: EPON(1)/GPON(0), bit 1: PCS rst, bit 2: ANA rst */
#define GLB_BLK_RST		0x0028
#define GLB_RX_POL_CTRL		0x0054	/* bit 10: rx polarity invert */
#define GLB_DPHY_RST		0x9004	/* bit 0: PSDS en, bit 4: laser burst en, bit 5: PLL en */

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
				 PSDS_STS_BER_NOTIFY) /* 0x9c01 */
#define PSDS_SYNC_EXPECT	(PSDS_STS_CKRDY_MPCP | PSDS_STS_CKRDY_RX | \
				 PSDS_STS_CKRDY_TX | PSDS_STS_BER_NOTIFY) /* 0x9c00 */

static const char * const saturn_pon_mode_names[SATURN_PON_MODE_MAX] = {
	[SATURN_PON_MODE_EPON_1G]	= "1g-epon",
	[SATURN_PON_MODE_EPON_D10G]	= "10g1g-epon",
	[SATURN_PON_MODE_EPON_BI10G]	= "10g-epon",
	[SATURN_PON_MODE_GPON]		= "gpon",
	[SATURN_PON_MODE_XGPON1]	= "xgpon1",
	[SATURN_PON_MODE_XGSPON]	= "xgspon",
};

struct saturn_pon {
	struct device *parent_dev;
	struct device *sysfs_dev;
	void __iomem *glb;
	void __iomem *pon;
	struct mutex lock;

	int pon_irq;
	bool irq_enabled;
	unsigned long irq_count;

	enum saturn_pon_mode mode;
	bool psds_synced;
	u8 burst_polarity;	/* 0 or 1 (applied to PSDS 0xa090 bit 5) */
	bool laser_enabled;

	/* Identity / activation state (populated by mode MAC handlers in Steps 3-5) */
	u8 serial[8];		/* 4-byte ASCII vendor + 4-byte VSSN */
	u8 reg_id[36];		/* XG-PON/XGS-PON Registration ID */
	u16 onu_id;
	u32 eqd;
	u8 onu_state;		/* 0=O1/UNREG, 1..7=O2..O7 */
};

static struct class *saturn_pon_class;
static struct saturn_pon *g_saturn_pon;

static inline u32 glb_rd(struct saturn_pon *p, u32 off)
{
	return readl(p->glb + off);
}

static inline void glb_wr(struct saturn_pon *p, u32 off, u32 val)
{
	writel(val, p->glb + off);
}

static inline u32 psds_rd(struct saturn_pon *p, u32 off)
{
	return readl(p->pon + SATURN_PSDS_OFF + off);
}

static inline void psds_wr(struct saturn_pon *p, u32 off, u32 val)
{
	writel(val, p->pon + SATURN_PSDS_OFF + off);
}

static void saturn_psds_burst_enable(struct saturn_pon *p, bool enable)
{
	u32 val = glb_rd(p, GLB_DPHY_RST);

	val &= ~BIT(4);
	if (enable)
		val |= BIT(4);
	glb_wr(p, GLB_DPHY_RST, val);
	p->laser_enabled = enable;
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

/*
 * Post-reset DFE/VCO calibration transfer (exact match to aal_psds_out_of_reset).
 */
static void saturn_psds_calibrate(struct saturn_pon *p)
{
	u32 v, cal;

	/* 0x0d -> A100[11:8], set A100[5:4]=1, latch A14C[15] */
	cal = saturn_psds_cal_read(p, 0x0d) & 0x0fU;
	v = (psds_rd(p, PSDS_REG_A100) & ~0x0f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A100, v);
	mdelay(1);

	v = (psds_rd(p, PSDS_REG_A100) & ~0x0030U) | 0x0010U;
	psds_wr(p, PSDS_REG_A100, v);
	mdelay(1);

	psds_wr(p, PSDS_REG_A14C, psds_rd(p, PSDS_REG_A14C) | 0x8000U);
	mdelay(1);

	/* 0x0e -> A128[7:0], set A100[5:4]=3, latch A138[14] */
	cal = saturn_psds_cal_read(p, 0x0e) & 0xffU;
	v = (psds_rd(p, PSDS_REG_A128) & ~0x00ffU) | cal;
	psds_wr(p, PSDS_REG_A128, v);
	mdelay(1);

	psds_wr(p, PSDS_REG_A100, psds_rd(p, PSDS_REG_A100) | 0x0030U);
	mdelay(1);

	psds_wr(p, PSDS_REG_A138, psds_rd(p, PSDS_REG_A138) | 0x4000U);
	mdelay(1);

	/* 0x22 -> A12C[12:8], 0x23 -> A12C[4:0] */
	cal = saturn_psds_cal_read(p, 0x22) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A12C) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A12C, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x23) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A12C) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A12C, v);
	mdelay(1);

	/* 0x24 -> A130[12:8], 0x25 -> A130[4:0] */
	cal = saturn_psds_cal_read(p, 0x24) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A130) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A130, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x25) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A130) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A130, v);
	mdelay(1);

	/* 0x26 -> A134[12:8], 0x27 -> A134[4:0] */
	cal = saturn_psds_cal_read(p, 0x26) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A134) & ~0x1f00U) | (cal << 8);
	psds_wr(p, PSDS_REG_A134, v);
	mdelay(1);

	cal = saturn_psds_cal_read(p, 0x27) & 0x1fU;
	v = (psds_rd(p, PSDS_REG_A134) & ~0x001fU) | cal;
	psds_wr(p, PSDS_REG_A134, v);
	mdelay(1);

	/* Sequentially assert A138 bits 8..13 */
	for (v = BIT(8); v <= BIT(13); v <<= 1) {
		psds_wr(p, PSDS_REG_A138, psds_rd(p, PSDS_REG_A138) | v);
		mdelay(1);
	}
}

/*
 * Full PSDS SerDes bring-up for any of the 6 PON modes.
 * Exact register & timing sequence verified against ca-ne.ko aal_psds_init +
 * aal_psds_out_of_reset + __psds_prof_load + __psds_prof_reset + __psds_sync.
 */
static int saturn_psds_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 val, sts = 0;
	int i, timeout;
	bool is_epon = (mode <= SATURN_PON_MODE_EPON_BI10G);

	if (mode < 0 || mode >= SATURN_PON_MODE_MAX)
		return -EINVAL;

	/* 1. Select EPON (bit 0 = 1) vs GPON/XG-PON/XGS-PON (bit 0 = 0) in GLB_PHY_CTRL */
	val = glb_rd(p, GLB_PHY_CTRL);
	if (is_epon)
		val |= BIT(0);
	else
		val &= ~BIT(0);
	glb_wr(p, GLB_PHY_CTRL, val);

	/* 2. For EPON modes, set rate bits [17:16] in GLB_EPON_CNTL (0xbc100004) */
	if (is_epon) {
		u32 rate_bits;

		if (mode == SATURN_PON_MODE_EPON_1G)
			rate_bits = 1U << 16;
		else if (mode == SATURN_PON_MODE_EPON_D10G)
			rate_bits = 2U << 16;
		else
			rate_bits = 3U << 16;

		val = (glb_rd(p, GLB_EPON_CNTL) & ~(3U << 16)) | rate_bits;
		glb_wr(p, GLB_EPON_CNTL, val);
	}

	/* 3. Pulse PSDS analog reset (GLB_PHY_CTRL bit 2) */
	val = glb_rd(p, GLB_PHY_CTRL) & ~BIT(2);
	glb_wr(p, GLB_PHY_CTRL, val);
	mdelay(1);
	glb_wr(p, GLB_PHY_CTRL, val | BIT(2));
	mdelay(100);

	/* 4. Load 142-row PSDS profile table (0xB403A000..0xB403A234) */
	for (i = 0; i < SATURN_PSDS_NUM_REGS; i++) {
		u16 off = saturn_psds_tbl[i].off;
		u32 rval = saturn_psds_tbl[i].val[mode];

		if (off == PSDS_REG_A090) {
			rval = (rval & ~0x30U) | ((p->burst_polarity & 1U) << 5);
		}
		psds_wr(p, off, rval);

		if (off >= PSDS_REG_A200 && off <= PSDS_REG_A218 &&
		    off != PSDS_REG_A214)
			mdelay(100);
		else
			udelay(10);
	}

	/* 5. __psds_prof_reset sequence (Saturn rev >= C) */
	glb_wr(p, GLB_DPHY_RST, 0x00000001);
	mdelay(1);
	psds_wr(p, PSDS_REG_A20C, 0x00000000);
	mdelay(1);
	psds_wr(p, PSDS_REG_A208, 0x00005754);
	mdelay(1);
	glb_wr(p, GLB_DPHY_RST, 0x00000021);
	mdelay(50);
	psds_wr(p, PSDS_REG_A20C,
		(mode == SATURN_PON_MODE_GPON) ? 0x00000007 : 0x00000006);
	mdelay(1);
	psds_wr(p, PSDS_REG_A208, 0x0000d754);
	mdelay(1);

	/* 6. Ensure PLL enable bit 5 in GLB_DPHY_RST and wait 100 ms */
	glb_wr(p, GLB_DPHY_RST, glb_rd(p, GLB_DPHY_RST) | BIT(5));
	mdelay(100);

	/* 7. Poll PSDS sync (0xB403A214: ckrdy_mpcp/rx/tx + ber_notify set, rx_los clear) */
	p->psds_synced = false;
	for (timeout = 0; timeout < 1000; timeout++) {
		sts = psds_rd(p, PSDS_REG_A214);
		if ((sts & PSDS_SYNC_MASK) == PSDS_SYNC_EXPECT) {
			p->psds_synced = true;
			break;
		}
		mdelay(1);
	}

	/* 8. Pulse PSDS digital/PCS reset (GLB_PHY_CTRL bit 1) */
	val = glb_rd(p, GLB_PHY_CTRL) & ~BIT(1);
	glb_wr(p, GLB_PHY_CTRL, val);
	mdelay(1);
	glb_wr(p, GLB_PHY_CTRL, val | BIT(1));
	mdelay(100);

	/* 9. Post-reset DFE/VCO calibration transfer */
	saturn_psds_calibrate(p);

	/* 10. Configure PSDS GBOX RX/TX bit order (0xB403A218) */
	val = psds_rd(p, PSDS_REG_A218);
	val &= ~(0x30U | 0xc0U);
	if (mode == SATURN_PON_MODE_EPON_1G) {
		/* rx_bit_order=0, tx_bit_order=0 */
	} else if (mode == SATURN_PON_MODE_EPON_D10G) {
		/* rx_bit_order=1, tx_bit_order=0 */
		val |= 0x10U;
	} else {
		/* 10G/10G-EPON, GPON, XG-PON1, XGS-PON: rx=1, tx=1 */
		val |= 0x10U | 0x40U;
	}
	psds_wr(p, PSDS_REG_A218, val);
	mdelay(1);

	dev_info(p->parent_dev,
		 "saturn-pon: PSDS init mode=%s (%d) %s (a214=0x%04x, gbox=0x%04x)\n",
		 saturn_pon_mode_names[mode], mode,
		 p->psds_synced ? "SYNCED" : "NO-SYNC (no optical signal?)",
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
		/* Match aal_xgpon_init reset sequence */
		glb_wr(p, GLB_PHY_CTRL, 0x0000000e);
		glb_wr(p, GLB_GPON_CNTL, 0x00000300);
		mdelay(100);
		glb_wr(p, GLB_PHY_CTRL, 0x0000030e);
		glb_wr(p, GLB_GPON_CNTL, 0x00000307);
		mdelay(100);
		glb_wr(p, GLB_GPON_CNTL,
		       (mode == SATURN_PON_MODE_XGPON1) ? 0x00000205 : 0x00000305);
		mdelay(100);
		break;

	case SATURN_PON_MODE_GPON:
		/* Match aal_gpon_init pre-PSDS reset release */
		glb_wr(p, GLB_GPON_CNTL, 0x00000003);
		mdelay(10);
		break;

	case SATURN_PON_MODE_EPON_1G:
	case SATURN_PON_MODE_EPON_D10G:
	case SATURN_PON_MODE_EPON_BI10G:
		/* Match aal_epon_csr_reset */
		val = glb_rd(p, GLB_EPON_CNTL);
		val &= ~0x0f6fU;
		glb_wr(p, GLB_EPON_CNTL, val);
		mdelay(100);
		val |= 0x0f6fU;
		val &= ~BIT(18);
		glb_wr(p, GLB_EPON_CNTL, val);
		mdelay(100);
		break;

	default:
		break;
	}
}

static int saturn_pon_set_mode(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	int ret;

	mutex_lock(&p->lock);

	/* Keep laser burst disabled during mode switch */
	saturn_psds_burst_enable(p, false);

	if (mode == SATURN_PON_MODE_OFF) {
		if (p->irq_enabled && p->pon_irq > 0) {
			disable_irq(p->pon_irq);
			p->irq_enabled = false;
		}
		p->mode = SATURN_PON_MODE_OFF;
		p->psds_synced = false;
		p->onu_state = 0;
		mutex_unlock(&p->lock);
		dev_info(p->parent_dev, "saturn-pon: mode set to off\n");
		return 0;
	}

	if (mode == SATURN_PON_MODE_GPON) {
		/* Match aal_gpon_init pre-PSDS global writes */
		glb_wr(p, GLB_DPHY_RST, 0x00000001);
		glb_wr(p, GLB_EPON_CNTL, 0x00030000);
		glb_wr(p, GLB_PHY_CTRL, 0x00000000);
		glb_wr(p, GLB_GPON_CNTL, 0x00000000);
		glb_wr(p, GLB_PHY_CTRL, 0x00000004);
	}

	ret = saturn_psds_init(p, mode);
	if (ret) {
		mutex_unlock(&p->lock);
		return ret;
	}

	saturn_pon_mac_reset_release(p, mode);
	p->mode = mode;
	p->onu_state = 0;

	mutex_unlock(&p->lock);
	return 0;
}

static irqreturn_t saturn_pon_irq_handler(int irq, void *dev_id)
{
	struct saturn_pon *p = dev_id;

	p->irq_count++;

	/*
	 * Mode-specific top-level IRQ dispatch will be attached in Steps 3-5
	 * (XG-PON/XGS-PON, GPON, 10G/1G-EPON). For now, keep the vectored IRQ
	 * line masked until a MAC handler claims and acks its source bits.
	 */
	disable_irq_nosync(irq);
	p->irq_enabled = false;
	return IRQ_HANDLED;
}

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
	u32 opt = glb_rd(p, GLB_OPT_MOD_CNTL);
	u32 dphy = glb_rd(p, GLB_DPHY_RST);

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

	return sysfs_emit(buf, "%u\n", !!(glb_rd(p, GLB_DPHY_RST) & BIT(4)));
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
		/* Accept ASCII registration ID / LOID directly */
		memcpy(tmp, s, slen);
	} else {
		return -EINVAL;
	}

	mutex_lock(&p->lock);
	memcpy(p->reg_id, tmp, sizeof(p->reg_id));
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(reg_id);

static ssize_t onu_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "state=%u onu_id=%u eqd=%u irq=%d irq_cnt=%lu\n",
			  p->onu_state, p->onu_id, p->eqd, p->pon_irq, p->irq_count);
}
static DEVICE_ATTR_RO(onu_state);

static ssize_t regs_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct saturn_pon *p = dev_get_drvdata(dev);

	return sysfs_emit(buf,
		"GLB: jtag=0x%08x epon=0x%08x gpon=0x%08x pon=0x%08x opt=0x%08x phy=0x%08x rst=0x%08x dphy=0x%08x\n"
		"PSDS: a090=0x%04x a100=0x%04x a138=0x%04x a208=0x%04x a20c=0x%04x a214=0x%04x a218=0x%04x\n",
		glb_rd(p, GLB_JTAG_ID),
		glb_rd(p, GLB_EPON_CNTL),
		glb_rd(p, GLB_GPON_CNTL),
		glb_rd(p, GLB_PON_CNTL),
		glb_rd(p, GLB_OPT_MOD_CNTL),
		glb_rd(p, GLB_PHY_CTRL),
		glb_rd(p, GLB_BLK_RST),
		glb_rd(p, GLB_DPHY_RST),
		psds_rd(p, PSDS_REG_A090) & 0xffff,
		psds_rd(p, PSDS_REG_A100) & 0xffff,
		psds_rd(p, PSDS_REG_A138) & 0xffff,
		psds_rd(p, PSDS_REG_A208) & 0xffff,
		psds_rd(p, PSDS_REG_A20C) & 0xffff,
		psds_rd(p, PSDS_REG_A214) & 0xffff,
		psds_rd(p, PSDS_REG_A218) & 0xffff);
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

	/* Allow safe access only to Saturn Global (0xbc10xxxx) or PON/NE (0xb4000000..0xb403affc) */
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
	&dev_attr_regs.attr,
	&dev_attr_reg_rw.attr,
	NULL,
};
ATTRIBUTE_GROUPS(saturn_pon);

int ca_saturn_pon_probe(struct platform_device *pdev)
{
	struct device_node *pon_np;
	struct saturn_pon *p;
	int ret;

	p = devm_kzalloc(&pdev->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;

	p->parent_dev = &pdev->dev;
	p->glb = (void __iomem *)SATURN_GLB_BASE;
	p->pon = (void __iomem *)SATURN_PON_BASE;
	p->mode = SATURN_PON_MODE_OFF;
	p->burst_polarity = 1;
	memcpy(p->serial, "ALCL\x00\x00\x00\x01", 8);
	mutex_init(&p->lock);

	/* Resolve pon_ictl@0 -> Taroko LXCP0 vecintc[2] */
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
	} else {
		dev_warn(&pdev->dev, "saturn-pon: pon_ictl IRQ not found in DTB\n");
	}

	saturn_pon_class = class_create("saturn-pon");
	if (IS_ERR(saturn_pon_class)) {
		ret = PTR_ERR(saturn_pon_class);
		saturn_pon_class = NULL;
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
		return ret;
	}

	g_saturn_pon = p;
	dev_info(&pdev->dev,
		 "Cortina Saturn PON core registered (pon0, irq=%d, jtag=0x%08x)\n",
		 p->pon_irq, glb_rd(p, GLB_JTAG_ID));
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
	g_saturn_pon = NULL;
}
