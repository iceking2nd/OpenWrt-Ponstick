// SPDX-License-Identifier: GPL-2.0
/*
 * MaxLinear/Intel PRX300 PON IP Mailbox, Firmware Loader & Optical SerDes driver
 *
 * Reconstructed for Linux 6.18 from PRX126 XG_v0.0.9 mod_pon_mbox.ko.
 * Handles PRX300 PON IP hardware bringup, PLL5 & optical SerDes initialization,
 * ROM bootloader firmware download (prx_xpon_fw_b.bin / prx_gpon_fw_b.bin),
 * hardware mailbox TX/RX, Generic Netlink ("pon_mbox") API, kernel callbacks
 * for pon_eth, and debugfs control.
 */

#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pon_mbox.h>
#include <linux/random.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <net/genetlink.h>

#define DRV_NAME		"pon_mbox"

/* PON IP Mailbox Register indices (32-bit registers at reg * 4) */
#define MBOX_REG_IER		0x00
#define MBOX_REG_ISR		0x01
#define MBOX_REG_DATA1		0x02
#define MBOX_REG_LEN1		0x04
#define MBOX_REG_WM		0x06
#define MBOX_REG_CMD		0x08
#define MBOX_REG_RESET		0x09
#define MBOX_REG_BOOT_CTRL	0x10
#define MBOX_REG_BOOT_CAUSE	0x11
#define MBOX_REG_BOOT_STAT	0x12
#define MBOX_REG_BOOT_ID	0x13
#define MBOX_REG_BOOT_INFO	0x14
#define MBOX_REG_MAGIC		0x16

/* ISR/IER bit definitions */
#define MBOX_IRQ_BOOT_REQ	BIT(0)
#define MBOX_IRQ_FW_ERR		BIT(1)
#define MBOX_IRQ_DBG_FAIL	BIT(11)
#define MBOX_IRQ_DBG_KEEP	BIT(13)
#define MBOX_IRQ_DBG_END	BIT(14)
#define MBOX_IRQ_DBG_REQ	BIT(15)
#define MBOX_IRQ_TX_FREE	BIT(17)
#define MBOX_IRQ_RX_MSG		BIT(22)
#define MBOX_IRQ_RX_UDF		BIT(26)
#define MBOX_IRQ_TX_OVF		BIT(27)

#define MBOX_DEFAULT_IER	0x0c40e803U

/* Bootloader / Command constants */
#define MBOX_BOOT_STAT_TERM	0x43
#define MBOX_CMD_TX_READY	0x10000000U
#define MBOX_CMD_RX_DONE	0x11000000U
#define MBOX_CMD_FW_PREP	0x30000000U
#define MBOX_CMD_FW_START	0x00000001U

#define MBOX_MAX_PENDING	8
#define MBOX_MAX_MSG_BYTES	1000

static int default_pon_mode = PON_MODE_XGSPON;
module_param(default_pon_mode, int, 0444);
MODULE_PARM_DESC(default_pon_mode, "Initial PON mode (1=GPON, 2=XGPON, 3=XGSPON)");

/* PRX300 optical SerDes mode table (extracted from XG_v0.0.9 mod_pon_mbox.ko) */
struct prx300_serdes_mode_cfg {
	u8 ref_range;	/* +0x00 -> reg 0x20 << 3 */
	u8 pad0;
	u16 mplla_mult;	/* +0x02 -> reg 0x30[15:0] */
	u8 mplla_bw;	/* +0x04 -> reg 0x30[31:24] */
	u8 mplla_div;	/* +0x05 -> reg 0x30 bit 9 */
	u16 rx_vco;	/* +0x06 -> reg 0x50[15:0] */
	u8 rx_ref_ld;	/* +0x08 -> reg 0x50[23:16] */
	u8 tx_rate;	/* +0x09 -> reg 0x00 << 21 */
	u8 rx_rate;	/* +0x0a -> reg 0x00 << 19 */
	u8 pad1;
};

static const struct prx300_serdes_mode_cfg prx300_serdes_modes[] = {
	[PON_MODE_UNKNOWN]    = { 0 },
	[PON_MODE_GPON]       = { 0x05, 0, 0x006e, 0x20, 0, 0x0540, 0x2a, 3, 2, 0 },
	[PON_MODE_XGPON]      = { 0x05, 0, 0x0056, 0x20, 0, 0x0540, 0x2a, 2, 0, 0 },
	[PON_MODE_XGSPON]     = { 0x05, 0, 0x007b, 0x20, 0, 0x0540, 0x2a, 0, 0, 0 },
	[PON_MODE_NGPON2_2G5] = { 0x05, 0, 0x0056, 0x20, 0, 0x0540, 0x2a, 2, 0, 0 },
	[PON_MODE_NGPON2_10G] = { 0x05, 0, 0x007b, 0x20, 0, 0x0540, 0x2a, 0, 0, 0 },
};

/* PRX126 default SerDes EQ settings (from XG_v0.0.9 /etc/config/serdes) */
struct prx300_serdes_eq_cfg {
	u32 tx_eq_pre;
	u32 tx_eq_main;
	u32 tx_eq_post;
	u32 vboost_en;
	u32 vboost_lvl;
	u32 iboost_lvl;
	u32 rx_adapt_en;
	u32 rx_adapt_cont;
	u32 rx_eq_att_lvl;
	u32 rx_eq_ctle_boost;
	u32 rx_eq_ctle_pole;
	u32 rx_eq_dfe_tap1;
	u32 rx_eq_vga1_gain;
	u32 rx_eq_vga2_gain;
};

static const struct prx300_serdes_eq_cfg prx126_default_serdes_eq = {
	.tx_eq_pre = 0,
	.tx_eq_main = 40,
	.tx_eq_post = 0,
	.vboost_en = 0,
	.vboost_lvl = 5,
	.iboost_lvl = 15,
	.rx_adapt_en = 1,
	.rx_adapt_cont = 0,
	.rx_eq_att_lvl = 7,
	.rx_eq_ctle_boost = 0,
	.rx_eq_ctle_pole = 6,
	.rx_eq_dfe_tap1 = 0,
	.rx_eq_vga1_gain = 5,
	.rx_eq_vga2_gain = 5,
};

struct pon_mbox_pending {
	bool used;
	struct completion done;
	void *out_buf;
	size_t out_len;
	int ret;
};

struct pon_mbox_priv {
	struct platform_device *pdev;
	struct device *dev;
	struct class *cls;
	struct device *cls_dev;
	struct dentry *dbg_dir;

	void __iomem *ponip;
	void __iomem *serdes;
	void __iomem *pon_app;
	void __iomem *pon_apb_app;

	struct reset_control *rst_wanss;
	struct reset_control *rst_ponip;
	struct reset_control *rst_serdes;
	struct reset_control *rst_xpcs;
	bool xpcs_asserted;

	struct clk *clk_pon;
	struct clk *clk_freq;
	struct regmap *cgu;
	struct regmap *chiptop;
	struct gpio_desc *tx_disable_gpio;

	int irqs[3];
	u32 ier_mask;
	u32 wm_reg;
	u32 hw_ver;

	enum pon_mode mode;
	bool tx_ready;
	bool in_reset;
	bool fw_loaded;
	bool pll5_locked;
	bool serdes_ready;
	bool loop_ps_en;
	bool mode_configured;
	bool hw_inited;
	bool persistent_serdes_err;
	u8 dp_flags;
	u32 fw_ver_words[4];
	u32 ploam_state;

	struct prx300_serdes_eq_cfg serdes_eq;

	/* Kernel callbacks for pon_eth */
	void (*ploam_cb)(u32 state);
	void (*alloc_link_cb)(const void *msg, size_t len);
	void (*alloc_unlink_cb)(const void *msg, size_t len, u8 seq);
	int (*mode_cb)(enum pon_mode mode);

	struct mutex lock;
	wait_queue_head_t tx_waitq;
	u8 next_seq;
	struct pon_mbox_pending pending[MBOX_MAX_PENDING];

	struct work_struct post_boot_work;
	struct work_struct rand_work;
	struct work_struct alarm_reset_work;
	u8 rand_seq;
};

static struct pon_mbox_priv *g_pon_mbox;
static struct genl_family pon_mbox_genl_family;
static int pon_mbox_hw_reset_locked(struct pon_mbox_priv *priv);

static inline u32 mbox_rd(struct pon_mbox_priv *priv, u32 reg)
{
	return __raw_readl(priv->ponip + reg * 4);
}

static inline void mbox_wr(struct pon_mbox_priv *priv, u32 reg, u32 val)
{
	__raw_writel(val, priv->ponip + reg * 4);
}

static inline void pon_app_mask_wr(struct pon_mbox_priv *priv, u32 mask,
				   u32 val, u32 off)
{
	u32 v;

	if (!priv->pon_app)
		return;
	v = __raw_readl(priv->pon_app + off);
	v = (v & ~mask) | val;
	__raw_writel(v, priv->pon_app + off);
}

static inline void pon_serdes_mask_wr(struct pon_mbox_priv *priv, u32 mask,
				      u32 val, u32 off)
{
	u32 v;

	if (!priv->serdes)
		return;
	v = __raw_readl(priv->serdes + off);
	v = (v & ~mask) | val;
	__raw_writel(v, priv->serdes + off);
}

static int prx300_serdes_basic_init(struct pon_mbox_priv *priv)
{
	int ret;

	if (!priv->pon_app || !priv->pon_apb_app || !priv->cgu || !priv->chiptop)
		return -ENODEV;

	__raw_writel(0x64007d, priv->pon_apb_app);
	pon_app_mask_wr(priv, 1, 0, 8);
	pon_app_mask_wr(priv, 0x4030008, 7, 0);

	ret = regmap_update_bits(priv->chiptop, 0x120, 1, 0);
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0x124, 0x20000000, 0x20000000);
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0x140, 0x10000000, 0x10000000);
	if (ret)
		return ret;
	return regmap_update_bits(priv->cgu, 0x124, 0x40000000, 0);
}

static int prx300_ref_clk_sel(struct pon_mbox_priv *priv)
{
	int ret;

	if (!priv->cgu)
		return -ENODEV;

	ret = regmap_update_bits(priv->cgu, 0x140, 1, 1);
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0x140, 8, 0);
	if (ret)
		return ret;
	return regmap_update_bits(priv->cgu, 0x140, 0x30, 0);
}

static int prx300_pll5_init(struct pon_mbox_priv *priv)
{
	ktime_t deadline;
	u32 val = 0;
	int ret;

	if (!priv->cgu)
		return -ENODEV;
	if (priv->mode < PON_MODE_GPON || priv->mode > PON_MODE_NGPON2_10G)
		return -EINVAL;

	priv->pll5_locked = false;

	ret = regmap_update_bits(priv->cgu, 0xcc, 0x10fc0fff,
				 priv->loop_ps_en ? 0x1004007c : 0x100400f8);
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->cgu, 0xc4, 0x53fffffc,
				 priv->loop_ps_en ? 0x51a9fbe8 : 0x5353f7cc);
	if (ret)
		return ret;

	/* Trigger LD pulse and enable PLL5 */
	ret = regmap_update_bits(priv->cgu, 0xc4, BIT(31), 0);
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0xc4, BIT(31), BIT(31));
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0xc4, BIT(0), BIT(0));
	if (ret)
		return ret;

	/* Wait up to 1 ms for LD self-clear */
	deadline = ktime_add_us(ktime_get(), 1000);
	do {
		ret = regmap_read(priv->cgu, 0xc4, &val);
		if (ret)
			return ret;
		if (!(val & BIT(31)))
			break;
		usleep_range(3, 10);
	} while (ktime_before(ktime_get(), deadline));

	if (val & BIT(31)) {
		dev_err(priv->dev, "PLL5 LD self-clear timeout (0x%08x)\n", val);
		return -ETIMEDOUT;
	}

	/* Wait up to 50 ms for PLL5 lock (bit 1) */
	deadline = ktime_add_ms(ktime_get(), 50);
	do {
		ret = regmap_read(priv->cgu, 0xc4, &val);
		if (ret)
			return ret;
		if (val & BIT(1))
			break;
		usleep_range(3, 10);
	} while (ktime_before(ktime_get(), deadline));

	if (!(val & BIT(1))) {
		dev_err(priv->dev, "PLL5 lock timeout (0x%08x)\n", val);
		return -ETIMEDOUT;
	}

	ret = regmap_update_bits(priv->cgu, 0xc8, 0x23000fff,
				 priv->loop_ps_en ? 0x03000047 : 0x030000cf);
	if (ret)
		return ret;
	ret = regmap_update_bits(priv->cgu, 0x140, 0x10, 0x10);
	if (ret)
		return ret;

	priv->pll5_locked = true;
	dev_info(priv->dev, "PON PLL5 locked (0x%08x)\n", val);
	return 0;
}

static int prx300_serdes_init(struct pon_mbox_priv *priv)
{
	const struct prx300_serdes_mode_cfg *m;
	const struct prx300_serdes_eq_cfg *eq = &priv->serdes_eq;
	ktime_t deadline;
	u32 v;
	int ret;

	if (!priv->pon_app || !priv->serdes)
		return -ENODEV;
	if (priv->mode < PON_MODE_GPON || priv->mode > PON_MODE_NGPON2_10G)
		return -EINVAL;

	priv->serdes_ready = false;
	m = &prx300_serdes_modes[priv->mode];

	/* Configure PON APP SerDes rate & PLL parameters */
	v = ((u32)m->tx_rate << 21) | ((u32)m->rx_rate << 19) | 0x400;
	pon_app_mask_wr(priv, 0xf80500, v, 0x00);

	pon_app_mask_wr(priv, 0x3d, ((u32)m->ref_range << 3) | 1, 0x20);

	v = ((u32)m->mplla_bw << 24) | m->mplla_mult | (m->mplla_div ? 0x600 : 0x400);
	pon_app_mask_wr(priv, 0xff7f077f, v, 0x30);

	v = ((u32)m->rx_ref_ld << 16) | m->rx_vco | 0x4000;
	pon_app_mask_wr(priv, 0x3f1fff, v, 0x50);

	v = (eq->vboost_lvl << 16) | (eq->iboost_lvl << 4) | 0xf00;
	pon_app_mask_wr(priv, 0xf1ff0, v, 0x60);

	v = (eq->tx_eq_post << 13) | (eq->tx_eq_main << 19) | (eq->tx_eq_pre << 25) |
	    (eq->vboost_en ? 0x21c : 0x214);
	pon_app_mask_wr(priv, 0x7fffe236, v, 0x64);

	/* Bit 9 (0x18714) is required on 6.18 so 10G SerDes RX locks (0x3f81=0x00275110, 0x20011=0x003f0000) */
	pon_app_mask_wr(priv, 0x206, eq->rx_adapt_en ? 0x18714 : 0x18514, 0x68);

	v = (eq->rx_eq_att_lvl << 2) | (eq->rx_eq_ctle_boost << 8) |
	    (eq->rx_eq_ctle_pole << 13) | (eq->rx_eq_dfe_tap1 << 16) |
	    (eq->rx_eq_vga1_gain << 24) | (eq->rx_eq_vga2_gain << 28);
	pon_app_mask_wr(priv, 0xffffff1f, v, 0x40);

	/* Enable SerDes reference clock and wait for refclk valid (bit 30) */
	pon_app_mask_wr(priv, 0, 0x10000, 0x00);

	deadline = ktime_add_ms(ktime_get(), 50);
	do {
		v = __raw_readl(priv->pon_app);
		if (v & BIT(30))
			break;
		usleep_range(3, 10);
	} while (ktime_before(ktime_get(), deadline));

	if (!(v & BIT(30))) {
		dev_err(priv->dev, "PON SerDes ref clock timeout (0x%08x)\n", v);
		return -ETIMEDOUT;
	}

	/* Deassert SerDes reset and wait for SRAM init done (pon_app+8 bit 2) */
	ret = reset_control_deassert(priv->rst_serdes);
	if (ret) {
		dev_err(priv->dev, "SerDes reset deassert failed: %d\n", ret);
		return ret;
	}

	pon_app_mask_wr(priv, 1, 0, 8);

	deadline = ktime_add_ms(ktime_get(), 50);
	do {
		v = __raw_readl(priv->pon_app + 8);
		if (v & BIT(2))
			break;
		usleep_range(3, 10);
	} while (ktime_before(ktime_get(), deadline));

	if (!(v & BIT(2))) {
		dev_err(priv->dev, "PON SerDes SRAM init timeout (0x%08x)\n", v);
		return -ETIMEDOUT;
	}

	/* Signal external LD done, configure SerDes CR, clear TX/RX reset */
	pon_app_mask_wr(priv, 0, 2, 8);
	pon_serdes_mask_wr(priv, 0, 0x8000, 0xc020);
	pon_app_mask_wr(priv, 3, 0, 0x00);

	/* Wait for TX/RX ACK (bits 29:28 clear) */
	deadline = ktime_add_ms(ktime_get(), 50);
	do {
		v = __raw_readl(priv->pon_app);
		if ((v & 0x30000000) == 0)
			break;
		usleep_range(3, 10);
	} while (ktime_before(ktime_get(), deadline));

	if (v & 0x30000000) {
		dev_err(priv->dev, "PON SerDes TX/RX ACK timeout (0x%08x)\n", v);
		return -ETIMEDOUT;
	}

	if (priv->rst_xpcs && !priv->xpcs_asserted) {
		reset_control_assert(priv->rst_xpcs);
		priv->xpcs_asserted = true;
	}

	priv->serdes_ready = true;
	dev_info(priv->dev, "PON optical SerDes initialized (mode=%u)\n", priv->mode);
	return 0;
}

static void pon_mbox_fail_all_pending(struct pon_mbox_priv *priv, int err)
{
	int i;

	for (i = 0; i < MBOX_MAX_PENDING; i++) {
		if (priv->pending[i].used) {
			priv->pending[i].ret = err;
			complete(&priv->pending[i].done);
		}
	}
}

static int pon_mbox_write_raw(struct pon_mbox_priv *priv, u16 cmd, u8 rw,
			      u8 ack, u8 seq, const void *in, size_t in_len,
			      struct pon_mbox_pending **out_pend,
			      void *out_buf, size_t out_len)
{
	u32 hdr, len1, tx_free_bytes;
	const __be32 *words = in;
	size_t i;
	int ret;

	if ((in_len & 3) || in_len > MBOX_MAX_MSG_BYTES)
		return -EINVAL;

	for (;;) {
		if (priv->in_reset)
			return -ENODEV;

		mutex_lock(&priv->lock);
		if (priv->tx_ready) {
			struct pon_mbox_pending *p = NULL;

			if (ack == 0) {
				u8 idx = priv->next_seq & 7;
				int tries;

				for (tries = 0; tries < MBOX_MAX_PENDING; tries++) {
					if (!priv->pending[idx].used) {
						p = &priv->pending[idx];
						seq = idx;
						break;
					}
					idx = (idx + 1) & 7;
				}
				if (!p) {
					mutex_unlock(&priv->lock);
					return -EBUSY;
				}
				p->used = true;
				p->out_buf = out_buf;
				p->out_len = out_len;
				p->ret = 0;
				init_completion(&p->done);
				priv->next_seq = (seq + 1) & 7;
				if (out_pend)
					*out_pend = p;
			}

			len1 = mbox_rd(priv, MBOX_REG_LEN1);
			tx_free_bytes = ((len1 >> 16) & 0x1ff) << 2;
			if (in_len + 4 <= tx_free_bytes) {
				hdr = ((u32)(rw & 1) << 31) |
				      ((u32)(cmd & 0x7fff) << 16) |
				      ((u32)(ack & 0xf) << 12) |
				      ((u32)(ack == 0 ? 1 : 0) << 11) |
				      ((u32)(seq & 7) << 8) |
				      (u32)((in_len >> 2) & 0xff);

				mbox_wr(priv, MBOX_REG_DATA1, hdr);
				for (i = 0; i < in_len / 4; i++)
					mbox_wr(priv, MBOX_REG_DATA1,
						be32_to_cpu(words[i]));
				mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_TX_READY);
				mutex_unlock(&priv->lock);
				return 0;
			}

			if (p)
				p->used = false;
			priv->wm_reg = (priv->wm_reg & 0xfe00ffffU) |
				       (((in_len >> 2) + 1) << 16);
			mbox_wr(priv, MBOX_REG_WM, priv->wm_reg);
			priv->tx_ready = false;
			priv->ier_mask |= MBOX_IRQ_TX_FREE;
			mbox_wr(priv, MBOX_REG_IER, priv->ier_mask);
			mutex_unlock(&priv->lock);
		} else {
			mutex_unlock(&priv->lock);
		}

		ret = wait_event_interruptible_timeout(priv->tx_waitq,
						       priv->tx_ready || priv->in_reset,
						       msecs_to_jiffies(2500));
		if (ret == 0)
			return -ETIMEDOUT;
		if (ret < 0)
			return ret;
	}
}

int pon_mbox_send(u16 cmd, u8 rw, const void *in, size_t in_len,
		  void *out, size_t out_len)
{
	struct pon_mbox_priv *priv = g_pon_mbox;
	struct pon_mbox_pending *p = NULL;
	unsigned long rem;
	int ret;

	if (!priv)
		return -ENODEV;

	ret = pon_mbox_write_raw(priv, cmd, rw, 0, 0, in, in_len, &p, out, out_len);
	if (ret < 0)
		return ret;
	if (!p)
		return -EBUSY;

	rem = wait_for_completion_timeout(&p->done, msecs_to_jiffies(5000));
	mutex_lock(&priv->lock);
	if (rem == 0)
		ret = -ETIMEDOUT;
	else
		ret = p->ret;
	p->used = false;
	p->out_buf = NULL;
	p->out_len = 0;
	mutex_unlock(&priv->lock);

	return ret;
}
EXPORT_SYMBOL(pon_mbox_send);

int pon_mbox_send_ack(u16 cmd, u8 rw, u8 seq)
{
	struct pon_mbox_priv *priv = g_pon_mbox;

	if (!priv)
		return -ENODEV;
	return pon_mbox_write_raw(priv, cmd, rw, 1, seq, NULL, 0, NULL, NULL, 0);
}
EXPORT_SYMBOL(pon_mbox_send_ack);

enum pon_mode pon_mbox_get_pon_mode(void)
{
	return g_pon_mbox ? g_pon_mbox->mode : PON_MODE_UNKNOWN;
}
EXPORT_SYMBOL(pon_mbox_get_pon_mode);

void pon_mbox_save_pon_dp_flags(u8 *flags)
{
	if (g_pon_mbox && flags)
		g_pon_mbox->dp_flags = *flags;
}
EXPORT_SYMBOL(pon_mbox_save_pon_dp_flags);

struct pon_mbox_alloc_ev_work {
	struct work_struct work;
	struct pon_mbox_priv *priv;
	u16 cmd;
	u8 seq;
	u8 len;
	u8 data[16];
};

static void pon_mbox_alloc_ev_work_fn(struct work_struct *work)
{
	struct pon_mbox_alloc_ev_work *ev =
		container_of(work, struct pon_mbox_alloc_ev_work, work);
	struct pon_mbox_priv *priv = ev->priv;

	if (ev->cmd == PONFW_ALLOC_ID_LINK_CMD_ID) {
		if (priv->alloc_link_cb)
			priv->alloc_link_cb(ev->data, ev->len);
	} else if (ev->cmd == PONFW_ALLOC_ID_UNLINK_CMD_ID) {
		if (priv->alloc_unlink_cb)
			priv->alloc_unlink_cb(ev->data, ev->len, ev->seq);
		else
			pon_mbox_send_ack(PONFW_ALLOC_ID_UNLINK_CMD_ID,
					  PON_MBOX_D_WRITE, ev->seq);
	}
	kfree(ev);
}

void pon_mbox_ploam_state_callback_func_register(void (*cb)(u32 state))
{
	if (g_pon_mbox)
		g_pon_mbox->ploam_cb = cb;
}
EXPORT_SYMBOL(pon_mbox_ploam_state_callback_func_register);

void pon_mbox_alloc_id_link_callback_register(void (*cb)(const void *msg, size_t len))
{
	if (g_pon_mbox)
		g_pon_mbox->alloc_link_cb = cb;
}
EXPORT_SYMBOL(pon_mbox_alloc_id_link_callback_register);

void pon_mbox_alloc_id_unlink_callback_register(void (*cb)(const void *msg, size_t len, u8 seq))
{
	if (g_pon_mbox)
		g_pon_mbox->alloc_unlink_cb = cb;
}
EXPORT_SYMBOL(pon_mbox_alloc_id_unlink_callback_register);

void pon_mbox_mode_callback_register(int (*cb)(enum pon_mode mode))
{
	if (g_pon_mbox)
		g_pon_mbox->mode_cb = cb;
}
EXPORT_SYMBOL(pon_mbox_mode_callback_register);

static void pon_mbox_broadcast_event(u16 cmd, u8 rw, u8 ack,
				     const void *data, size_t len)
{
	struct sk_buff *skb;
	void *hdr;

	skb = genlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!skb)
		return;

	hdr = genlmsg_put(skb, 0, 0, &pon_mbox_genl_family, 0, PON_MBOX_C_MSG);
	if (!hdr) {
		nlmsg_free(skb);
		return;
	}

	if (nla_put_u8(skb, PON_MBOX_A_READ_WRITE, rw) ||
	    nla_put_u16(skb, PON_MBOX_A_COMMAND, cmd) ||
	    nla_put_u8(skb, PON_MBOX_A_ACK, ack) ||
	    (data && len && nla_put(skb, PON_MBOX_A_DATA, len, data))) {
		genlmsg_cancel(skb, hdr);
		nlmsg_free(skb);
		return;
	}

	genlmsg_end(skb, hdr);
	genlmsg_multicast(&pon_mbox_genl_family, skb, 0, 0, GFP_KERNEL);
}

static void pon_mbox_rand_work(struct work_struct *work)
{
	struct pon_mbox_priv *priv = container_of(work, struct pon_mbox_priv,
						  rand_work);
	u8 rnd[16];
	int ret;

	get_random_bytes(rnd, sizeof(rnd));
	ret = pon_mbox_write_raw(priv, PONFW_RANDOM_NUM_CMD_ID,
				 PON_MBOX_D_READ, 1, priv->rand_seq,
				 rnd, sizeof(rnd), NULL, NULL, 0);
	if (ret < 0)
		dev_err(priv->dev, "Sending random bytes to PON FW failed: %d\n", ret);
}

static void pon_mbox_post_boot_work(struct work_struct *work)
{
	struct pon_mbox_priv *priv = container_of(work, struct pon_mbox_priv,
						  post_boot_work);
	u32 ver[4] = { 0 };
	u32 hw_ver_msg;
	u32 v0, major, minor, patch, build;
	int ret;

	ret = pon_mbox_send(PONFW_FW_VERSION_CMD_ID, PON_MBOX_D_READ,
			    NULL, 0, ver, sizeof(ver));
	if (ret < 0) {
		dev_err(priv->dev, "Unable to get PON FW version (ret=%d)\n", ret);
		return;
	}

	memcpy(priv->fw_ver_words, ver, sizeof(ver));
	priv->fw_loaded = true;

	v0 = ver[1];
	major = (v0 >> 24) & 0x7f;
	minor = (v0 >> 16) & 0xff;
	patch = (v0 >> 8) & 0xff;
	build = v0 & 0xff;
	dev_info(priv->dev, "PON FW running: v%u.%u.%u.%u (raw: %08x %08x %08x %08x)\n",
		 major, minor, patch, build, ver[0], ver[1], ver[2], ver[3]);

	hw_ver_msg = 0x2;
	pon_mbox_send(PONFW_HW_VERSION_CMD_ID, PON_MBOX_D_WRITE,
		      &hw_ver_msg, sizeof(hw_ver_msg), NULL, 0);

	/* Bring up PRX300 optical PLL5 and SerDes only once the real PON mode has been
	 * configured (via GENL reset from omcid or debugfs), matching stock mod_pon_mbox.ko
	 * so SerDes initializes cleanly from cold reset in the target mode (e.g. XGPON 2.5G TX). */
	if (priv->mode_configured) {
		priv->hw_inited = true;
		prx300_pll5_init(priv);
		prx300_serdes_init(priv);
	}
}

static void pon_mbox_alarm_reset_work(struct work_struct *work)
{
	struct pon_mbox_priv *priv = container_of(work, struct pon_mbox_priv,
						  alarm_reset_work);

	cancel_work_sync(&priv->post_boot_work);

	mutex_lock(&priv->lock);
	pon_mbox_hw_reset_locked(priv);
	mutex_unlock(&priv->lock);
	if (priv->ploam_cb)
		priv->ploam_cb(0);
}

static void pon_mbox_read_msg(struct pon_mbox_priv *priv)
{
	u32 len1, avail_words, msg_cnt, hdr;
	u32 payload_words, payload_bytes;
	u16 cmd;
	u8 rw, ack, src, seq;
	u32 tmp[MBOX_MAX_MSG_BYTES / 4];
	u32 i;

	len1 = mbox_rd(priv, MBOX_REG_LEN1);
	avail_words = len1 & 0x1ff;
	msg_cnt = (priv->hw_ver < 7) ? ((len1 >> 12) & 0xf) : ((len1 >> 9) & 0x7f);

	if (msg_cnt == 0 || avail_words == 0) {
		dev_warn_ratelimited(priv->dev,
				     "RX IRQ with empty FIFO (len1=0x%08x)\n", len1);
		return;
	}

	hdr = mbox_rd(priv, MBOX_REG_DATA1);
	rw = (hdr >> 31) & 0x1;
	cmd = (hdr >> 16) & 0x7fff;
	ack = (hdr >> 12) & 0xf;
	src = (hdr >> 11) & 0x1;
	seq = (hdr >> 8) & 0x7;
	payload_words = hdr & 0xff;
	payload_bytes = payload_words * 4;

	if (payload_words >= avail_words || payload_bytes > sizeof(tmp)) {
		dev_err(priv->dev, "Invalid RX msg (hdr=0x%08x avail=%u)\n",
			hdr, avail_words);
		mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_RX_DONE);
		return;
	}

	for (i = 0; i < payload_words; i++)
		tmp[i] = mbox_rd(priv, MBOX_REG_DATA1);

	mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_RX_DONE);

	if (src == 1) {
		struct pon_mbox_pending *p = &priv->pending[seq];

		if (!p->used) {
			dev_warn(priv->dev, "Orphan response seq=%u cmd=0x%x\n",
				 seq, cmd);
			return;
		}

		if (ack == 0 || ack == 1) {
			if (p->out_buf && payload_bytes) {
				size_t cp = min(p->out_len, (size_t)payload_bytes);

				memcpy(p->out_buf, tmp, cp);
				p->ret = cp;
			} else {
				p->ret = payload_bytes;
			}
		} else {
			p->ret = -EIO;
		}
		complete(&p->done);
	} else {
		if (cmd == PONFW_RANDOM_NUM_CMD_ID) {
			priv->rand_seq = seq;
			schedule_work(&priv->rand_work);
		} else {
			if (cmd == PONFW_PLOAM_STATE_CMD_ID && payload_words >= 1) {
				u32 raw = (payload_words >= 2) ? (tmp[1] & 0xff) : (tmp[0] & 0xff);
				u32 norm = (raw >= 10 && raw < 80) ? (raw / 10) : raw;

				priv->ploam_state = norm;
				if (norm == 5)
					priv->persistent_serdes_err = false;
				dev_info(priv->dev, "PLOAM state changed to O%u (raw=%u)\n",
					 norm, raw);
				if (priv->ploam_cb)
					priv->ploam_cb(raw);
			} else if (cmd == PONFW_ALARM_SET_CMD_ID && payload_bytes == 8) {
				u16 alarm_id = tmp[1] & 0xffff;

				if (alarm_id == 0x0017) {
					dev_err(priv->dev,
						"Received persistent crossbar access error alarm (0x0017), triggering WAN subsystem reset\n");
					schedule_work(&priv->alarm_reset_work);
				} else if (alarm_id == 0x0018) {
					if (priv->persistent_serdes_err) {
						dev_err_ratelimited(priv->dev,
								    "Persistent SerDes error alarm (0x0018) received again, ignoring\n");
					} else {
						priv->persistent_serdes_err = true;
						dev_err(priv->dev,
							"Received persistent SerDes error alarm (0x0018), triggering WAN subsystem reset\n");
						schedule_work(&priv->alarm_reset_work);
					}
				} else if (alarm_id == 0x0101) {
					dev_err(priv->dev,
						"PON FW version error alarm (0x0101): firmware does not fit PON IP hw_ver=%u\n",
						priv->hw_ver);
				} else {
					dev_warn_ratelimited(priv->dev,
							     "PON FW alarm set: id=0x%04x (raw=0x%08x 0x%08x)\n",
							     alarm_id, tmp[0], tmp[1]);
				}
			} else if ((cmd == PONFW_ALLOC_ID_LINK_CMD_ID ||
				    cmd == PONFW_ALLOC_ID_UNLINK_CMD_ID) &&
				   payload_bytes > 0 && payload_bytes <= 16) {
				struct pon_mbox_alloc_ev_work *ev =
					kzalloc(sizeof(*ev), GFP_KERNEL);
				if (ev) {
					INIT_WORK(&ev->work, pon_mbox_alloc_ev_work_fn);
					ev->priv = priv;
					ev->cmd = cmd;
					ev->seq = seq;
					ev->len = payload_bytes;
					memcpy(ev->data, tmp, payload_bytes);
					schedule_work(&ev->work);
				}
			}
			pon_mbox_broadcast_event(cmd, rw, ack, tmp, payload_bytes);
		}
	}
}

static int pon_mbox_download_fw(struct pon_mbox_priv *priv, u32 boot_stat)
{
	const struct firmware *fw;
	const char *fname;
	const __be32 *words;
	u32 nwords, csum = 0, expected, i, pos = 0;
	u32 boot_id, stat = 0;
	int ret;

	priv->tx_ready = false;
	priv->in_reset = true;
	wake_up_all(&priv->tx_waitq);

	if (boot_stat == MBOX_BOOT_STAT_TERM) {
		dev_err(priv->dev, "FW download triggered while already loaded\n");
		return -EINVAL;
	}

	if (priv->mode == PON_MODE_GPON)
		fname = (priv->hw_ver >= 7) ? "prx_gpon_fw_b.bin" : "prx_gpon_fw_a.bin";
	else
		fname = (priv->hw_ver >= 7) ? "prx_xpon_fw_b.bin" : "prx_xpon_fw_a.bin";

	ret = request_firmware(&fw, fname, priv->dev);
	if (ret) {
		dev_err(priv->dev, "request_firmware(%s) failed: %d\n", fname, ret);
		return ret;
	}

	if (fw->size < 8 || (fw->size & 3)) {
		dev_err(priv->dev, "Invalid firmware size %zu\n", fw->size);
		ret = -EINVAL;
		goto out_rel;
	}

	words = (const __be32 *)fw->data;
	nwords = fw->size / 4;
	for (i = 0; i < nwords - 1; i++)
		csum += be32_to_cpu(words[i]);
	expected = be32_to_cpu(words[nwords - 1]);
	if (csum != expected) {
		dev_err(priv->dev, "FW %s checksum mismatch (file=0x%08x calc=0x%08x)\n",
			fname, expected, csum);
		ret = -EINVAL;
		goto out_rel;
	}

	dev_info(priv->dev, "Downloading %s (%zu bytes, csum=0x%08x)...\n",
		 fname, fw->size, csum);

	mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_FW_PREP);
	mbox_wr(priv, MBOX_REG_BOOT_CTRL, 3);
	mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_FW_START);

	if (priv->rst_xpcs && !priv->xpcs_asserted) {
		reset_control_assert(priv->rst_xpcs);
		priv->xpcs_asserted = true;
	}
	if (priv->rst_serdes)
		reset_control_assert(priv->rst_serdes);

	mbox_wr(priv, MBOX_REG_BOOT_ID, 0);

	while (pos < nwords) {
		u32 free_words = 0;
		int wait_cnt;

		for (wait_cnt = 0; wait_cnt < 10000; wait_cnt++) {
			free_words = (mbox_rd(priv, MBOX_REG_LEN1) >> 16) & 0x1ff;
			if (free_words > 0)
				break;
			udelay(5);
		}
		if (free_words == 0) {
			dev_err(priv->dev, "FW download FIFO timeout at word %u/%u\n",
				pos, nwords);
			ret = -ETIMEDOUT;
			goto out_rel;
		}

		if (free_words > nwords - pos)
			free_words = nwords - pos;

		for (i = 0; i < free_words; i++)
			mbox_wr(priv, MBOX_REG_DATA1, be32_to_cpu(words[pos++]));
	}

	for (i = 0; i < 100; i++) {
		stat = mbox_rd(priv, MBOX_REG_BOOT_STAT);
		if (stat == MBOX_BOOT_STAT_TERM)
			break;
		usleep_range(30, 60);
	}
	if (stat != MBOX_BOOT_STAT_TERM) {
		dev_err(priv->dev, "PON bootloader did not reach TERM (stat=0x%x)\n",
			stat);
		ret = -EIO;
		goto out_rel;
	}

	boot_id = mbox_rd(priv, MBOX_REG_BOOT_ID);
	if (boot_id != csum) {
		dev_err(priv->dev, "PON bootloader csum mismatch (hw=0x%08x sw=0x%08x)\n",
			boot_id, csum);
		ret = -EIO;
		goto out_rel;
	}

	pon_mbox_fail_all_pending(priv, -EIO);
	priv->in_reset = false;
	priv->tx_ready = true;
	wake_up_all(&priv->tx_waitq);
	schedule_work(&priv->post_boot_work);
	ret = 0;

out_rel:
	release_firmware(fw);
	return ret;
}

static int pon_mbox_hw_reset_locked(struct pon_mbox_priv *priv)
{
	priv->in_reset = true;
	priv->tx_ready = false;
	priv->fw_loaded = false;
	priv->pll5_locked = false;
	priv->serdes_ready = false;
	priv->ploam_state = 0;
	wake_up_all(&priv->tx_waitq);

	mbox_wr(priv, MBOX_REG_IER, 0);

	/* Warm/cold reset: restore WANSS, optical SerDes, PON APP, and CGU refclk mux
	 * to clean power-on state (matching stock mod_pon_mbox.ko 0x8110..0x81f8). */
	if (priv->rst_wanss) {
		reset_control_assert(priv->rst_wanss);
		usleep_range(200, 400);
		reset_control_deassert(priv->rst_wanss);
	}
	if (priv->rst_serdes)
		reset_control_assert(priv->rst_serdes);
	priv->xpcs_asserted = false;
	prx300_serdes_basic_init(priv);
	pon_app_mask_wr(priv, 3, 0, 8); /* clear both bit 0 and bit 1 (ext_ld_done) */
	prx300_ref_clk_sel(priv);

	mbox_wr(priv, MBOX_REG_RESET, 1);
	msleep(50);
	mbox_wr(priv, MBOX_REG_IER, priv->ier_mask);
	return 0;
}

int pon_mbox_set_mode_and_reset(enum pon_mode mode)
{
	struct pon_mbox_priv *priv = g_pon_mbox;
	int ret;

	if (!priv)
		return -ENODEV;
	if (mode < PON_MODE_GPON || mode > PON_MODE_NGPON2_10G)
		return -EINVAL;

	if (priv->mode_cb) {
		ret = priv->mode_cb(mode);
		if (ret)
			return ret;
	}

	cancel_work_sync(&priv->alarm_reset_work);
	cancel_work_sync(&priv->post_boot_work);

	mutex_lock(&priv->lock);
	priv->mode = mode;
	ret = pon_mbox_hw_reset_locked(priv);
	mutex_unlock(&priv->lock);
	if (!ret && priv->ploam_cb)
		priv->ploam_cb(0);
	return ret;
}
EXPORT_SYMBOL(pon_mbox_set_mode_and_reset);

static irqreturn_t pon_mbox_hard_irq(int irq, void *dev_id)
{
	struct pon_mbox_priv *priv = dev_id;
	int i;

	for (i = 0; i < ARRAY_SIZE(priv->irqs); i++) {
		if (priv->irqs[i] > 0)
			disable_irq_nosync(priv->irqs[i]);
	}
	return IRQ_WAKE_THREAD;
}

static irqreturn_t pon_mbox_thread_irq(int irq, void *dev_id)
{
	struct pon_mbox_priv *priv = dev_id;
	u32 isr, clear_mask = 0;
	int i;

	mutex_lock(&priv->lock);
	mbox_wr(priv, MBOX_REG_IER, 0);

	for (i = 0; i < ARRAY_SIZE(priv->irqs); i++) {
		if (priv->irqs[i] > 0)
			enable_irq(priv->irqs[i]);
	}

	isr = mbox_rd(priv, MBOX_REG_ISR) & priv->ier_mask;

	if (isr & MBOX_IRQ_BOOT_REQ) {
		u32 boot_cause = mbox_rd(priv, MBOX_REG_BOOT_CAUSE);
		u32 boot_stat = mbox_rd(priv, MBOX_REG_BOOT_STAT);
		(void)mbox_rd(priv, MBOX_REG_BOOT_INFO);

		dev_dbg(priv->dev, "BOOT_REQ IRQ: cause=%u stat=%u\n",
			boot_cause, boot_stat);
		pon_mbox_download_fw(priv, boot_stat);
		clear_mask |= MBOX_IRQ_BOOT_REQ;
	} else if (isr & MBOX_IRQ_FW_ERR) {
		dev_err(priv->dev, "PON FW error IRQ -> resetting mailbox\n");
		mbox_wr(priv, MBOX_REG_CMD, MBOX_CMD_FW_PREP);
		pon_mbox_fail_all_pending(priv, -EIO);
		priv->in_reset = false;
		clear_mask |= MBOX_IRQ_FW_ERR;
	} else {
		if (isr & MBOX_IRQ_RX_UDF) {
			dev_err_ratelimited(priv->dev, "MBOX RX underflow\n");
			clear_mask |= MBOX_IRQ_RX_UDF;
		}
		if (isr & MBOX_IRQ_TX_OVF) {
			dev_err_ratelimited(priv->dev, "MBOX TX overflow\n");
			clear_mask |= MBOX_IRQ_TX_OVF;
		}
		if (isr & MBOX_IRQ_RX_MSG)
			pon_mbox_read_msg(priv);
		if (isr & MBOX_IRQ_TX_FREE) {
			priv->tx_ready = true;
			priv->ier_mask &= ~MBOX_IRQ_TX_FREE;
			wake_up_all(&priv->tx_waitq);
		}
	}

	if (clear_mask)
		mbox_wr(priv, MBOX_REG_ISR, clear_mask);

	mbox_wr(priv, MBOX_REG_IER, priv->ier_mask);
	mutex_unlock(&priv->lock);

	return IRQ_HANDLED;
}

/* ---- Generic Netlink ("pon_mbox") interface ---- */

static const struct nla_policy pon_mbox_genl_policy[PON_MBOX_A_MAX + 1] = {
	[PON_MBOX_A_READ_WRITE] = { .type = NLA_U8 },
	[PON_MBOX_A_COMMAND]    = { .type = NLA_U16 },
	[PON_MBOX_A_ACK]        = { .type = NLA_U8 },
	[PON_MBOX_A_DATA]       = { .type = NLA_BINARY, .len = MBOX_MAX_MSG_BYTES },
	[PON_MBOX_A_MODE]       = { .type = NLA_U8 },
};

static int pon_mbox_genl_msg(struct sk_buff *skb, struct genl_info *info)
{
	struct sk_buff *reply;
	void *hdr;
	const void *in = NULL;
	size_t in_len = 0;
	u8 rw, ack;
	u16 cmd;
	u8 out_buf[MBOX_MAX_MSG_BYTES];
	int ret;

	if (!g_pon_mbox)
		return -ENODEV;
	if (!info->attrs[PON_MBOX_A_READ_WRITE] ||
	    !info->attrs[PON_MBOX_A_COMMAND] ||
	    !info->attrs[PON_MBOX_A_ACK])
		return -EINVAL;

	rw = nla_get_u8(info->attrs[PON_MBOX_A_READ_WRITE]);
	cmd = nla_get_u16(info->attrs[PON_MBOX_A_COMMAND]);
	ack = nla_get_u8(info->attrs[PON_MBOX_A_ACK]);
	if (cmd == PONFW_RANDOM_NUM_CMD_ID)
		return -EPERM;

	if (info->attrs[PON_MBOX_A_DATA]) {
		in = nla_data(info->attrs[PON_MBOX_A_DATA]);
		in_len = nla_len(info->attrs[PON_MBOX_A_DATA]);
	}

	ret = pon_mbox_send(cmd, rw, in, in_len, out_buf, sizeof(out_buf));
	if (ret < 0)
		return ret;

	reply = genlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!reply)
		return -ENOMEM;

	hdr = genlmsg_put_reply(reply, info, &pon_mbox_genl_family, 0,
				PON_MBOX_C_MSG);
	if (!hdr) {
		nlmsg_free(reply);
		return -EMSGSIZE;
	}

	if (nla_put_u8(reply, PON_MBOX_A_READ_WRITE, rw) ||
	    nla_put_u16(reply, PON_MBOX_A_COMMAND, cmd) ||
	    nla_put_u8(reply, PON_MBOX_A_ACK, 1) ||
	    (ret > 0 && nla_put(reply, PON_MBOX_A_DATA, ret, out_buf))) {
		genlmsg_cancel(reply, hdr);
		nlmsg_free(reply);
		return -EMSGSIZE;
	}

	genlmsg_end(reply, hdr);
	return genlmsg_reply(reply, info);
}

static int pon_mbox_genl_reset(struct sk_buff *skb, struct genl_info *info)
{
	enum pon_mode mode;

	if (!g_pon_mbox)
		return -ENODEV;

	mode = info->attrs[PON_MBOX_A_MODE] ?
	       nla_get_u8(info->attrs[PON_MBOX_A_MODE]) : g_pon_mbox->mode;

	g_pon_mbox->persistent_serdes_err = false;
	g_pon_mbox->mode_configured = true;
	return pon_mbox_set_mode_and_reset(mode);
}

static const struct genl_ops pon_mbox_genl_ops[] = {
	{
		.cmd = PON_MBOX_C_MSG,
		.flags = GENL_ADMIN_PERM,
		.doit = pon_mbox_genl_msg,
	},
	{
		.cmd = PON_MBOX_C_RESET,
		.flags = GENL_ADMIN_PERM,
		.doit = pon_mbox_genl_reset,
	},
};

static const struct genl_multicast_group pon_mbox_genl_mcgrps[] = {
	{ .name = "events" },
};

static struct genl_family pon_mbox_genl_family = {
	.name = PON_MBOX_GENL_NAME,
	.version = PON_MBOX_GENL_VERSION,
	.maxattr = PON_MBOX_A_MAX,
	.policy = pon_mbox_genl_policy,
	.module = THIS_MODULE,
	.ops = pon_mbox_genl_ops,
	.n_ops = ARRAY_SIZE(pon_mbox_genl_ops),
	.mcgrps = pon_mbox_genl_mcgrps,
	.n_mcgrps = ARRAY_SIZE(pon_mbox_genl_mcgrps),
};

/* ---- debugfs interface ---- */

static int pon_mbox_status_show(struct seq_file *s, void *unused)
{
	struct pon_mbox_priv *priv = s->private;

	seq_printf(s, "hw_ver:       %u\n", priv->hw_ver);
	seq_printf(s, "mode:         %u (%s)\n", priv->mode,
		   priv->mode == PON_MODE_GPON ? "gpon" :
		   priv->mode == PON_MODE_XGPON ? "xgpon" :
		   priv->mode == PON_MODE_XGSPON ? "xgspon" : "other");
	seq_printf(s, "fw_loaded:    %u\n", priv->fw_loaded);
	seq_printf(s, "pll5_locked:  %u\n", priv->pll5_locked);
	seq_printf(s, "serdes_ready: %u\n", priv->serdes_ready);
	seq_printf(s, "fw_version:   %08x %08x %08x %08x\n",
		   priv->fw_ver_words[0], priv->fw_ver_words[1],
		   priv->fw_ver_words[2], priv->fw_ver_words[3]);
	seq_printf(s, "ploam_state:  O%u\n", priv->ploam_state);
	seq_printf(s, "boot_stat:    0x%08x\n", mbox_rd(priv, MBOX_REG_BOOT_STAT));
	seq_printf(s, "len1:         0x%08x\n", mbox_rd(priv, MBOX_REG_LEN1));
	if (priv->cgu) {
		u32 c4 = 0, c8 = 0, cc = 0, r140 = 0;
		regmap_read(priv->cgu, 0xc4, &c4);
		regmap_read(priv->cgu, 0xc8, &c8);
		regmap_read(priv->cgu, 0xcc, &cc);
		regmap_read(priv->cgu, 0x140, &r140);
		seq_printf(s, "cgu:          c4=%08x c8=%08x cc=%08x 140=%08x\n",
			   c4, c8, cc, r140);
	}
	if (priv->pon_app) {
		seq_printf(s, "pon_app:      00=%08x 08=%08x 20=%08x 30=%08x 40=%08x 50=%08x 60=%08x 64=%08x 68=%08x\n",
			   __raw_readl(priv->pon_app + 0x00),
			   __raw_readl(priv->pon_app + 0x08),
			   __raw_readl(priv->pon_app + 0x20),
			   __raw_readl(priv->pon_app + 0x30),
			   __raw_readl(priv->pon_app + 0x40),
			   __raw_readl(priv->pon_app + 0x50),
			   __raw_readl(priv->pon_app + 0x60),
			   __raw_readl(priv->pon_app + 0x64),
			   __raw_readl(priv->pon_app + 0x68));
	}
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(pon_mbox_status);

static ssize_t pon_mbox_mode_write(struct file *filp, const char __user *ubuf,
				   size_t count, loff_t *ppos)
{
	char buf[32];
	enum pon_mode mode;
	int ret;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	if (sysfs_streq(buf, "gpon"))
		mode = PON_MODE_GPON;
	else if (sysfs_streq(buf, "xgpon"))
		mode = PON_MODE_XGPON;
	else if (sysfs_streq(buf, "xgspon"))
		mode = PON_MODE_XGSPON;
	else
		return -EINVAL;

	if (g_pon_mbox) {
		g_pon_mbox->persistent_serdes_err = false;
		g_pon_mbox->mode_configured = true;
	}
	ret = pon_mbox_set_mode_and_reset(mode);
	return ret ? ret : count;
}

static const struct file_operations pon_mbox_mode_fops = {
	.owner	= THIS_MODULE,
	.write	= pon_mbox_mode_write,
};

static ssize_t pon_mbox_tx_dis_read(struct file *filp, char __user *ubuf,
				    size_t count, loff_t *ppos)
{
	struct pon_mbox_priv *priv = filp->private_data;
	char buf[4];
	int val = priv->tx_disable_gpio ?
		  gpiod_get_value_cansleep(priv->tx_disable_gpio) : -1;
	int len = scnprintf(buf, sizeof(buf), "%d\n", val);

	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static ssize_t pon_mbox_tx_dis_write(struct file *filp, const char __user *ubuf,
				     size_t count, loff_t *ppos)
{
	struct pon_mbox_priv *priv = filp->private_data;
	bool dis;
	int ret;

	if (!priv->tx_disable_gpio)
		return -ENODEV;
	ret = kstrtobool_from_user(ubuf, count, &dis);
	if (ret)
		return ret;
	gpiod_set_value_cansleep(priv->tx_disable_gpio, dis ? 1 : 0);
	return count;
}

static const struct file_operations pon_mbox_tx_dis_fops = {
	.owner	= THIS_MODULE,
	.open	= simple_open,
	.read	= pon_mbox_tx_dis_read,
	.write	= pon_mbox_tx_dis_write,
};

static void __iomem *pon_remap_opt(struct platform_device *pdev, const char *name)
{
	struct resource *res;

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
	if (!res)
		return NULL;
	return devm_ioremap_resource(&pdev->dev, res);
}

static int pon_mbox_probe(struct platform_device *pdev)
{
	static const char * const irq_names[] = { "receiver", "transmitter", "general" };
	struct device *dev = &pdev->dev;
	struct pon_mbox_priv *priv;
	u32 isr = 0, boot_stat, magic;
	int i, ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->pdev = pdev;
	priv->dev = dev;
	priv->ier_mask = MBOX_DEFAULT_IER;
	priv->mode = default_pon_mode;
	priv->serdes_eq = prx126_default_serdes_eq;
	mutex_init(&priv->lock);
	init_waitqueue_head(&priv->tx_waitq);
	INIT_WORK(&priv->post_boot_work, pon_mbox_post_boot_work);
	INIT_WORK(&priv->rand_work, pon_mbox_rand_work);
	INIT_WORK(&priv->alarm_reset_work, pon_mbox_alarm_reset_work);
	platform_set_drvdata(pdev, priv);

	priv->ponip = pon_remap_opt(pdev, "ponip");
	if (IS_ERR_OR_NULL(priv->ponip)) {
		dev_err(dev, "Missing or invalid ponip MMIO resource\n");
		return priv->ponip ? PTR_ERR(priv->ponip) : -ENOENT;
	}
	priv->serdes = pon_remap_opt(pdev, "serdes");
	if (IS_ERR(priv->serdes))
		priv->serdes = NULL;
	priv->pon_app = pon_remap_opt(pdev, "pon_app");
	if (IS_ERR(priv->pon_app))
		return PTR_ERR(priv->pon_app);
	priv->pon_apb_app = pon_remap_opt(pdev, "pon_apb_app");
	if (IS_ERR(priv->pon_apb_app))
		return PTR_ERR(priv->pon_apb_app);

	priv->rst_wanss = devm_reset_control_get_optional_exclusive(dev, "wanss");
	if (IS_ERR(priv->rst_wanss))
		return PTR_ERR(priv->rst_wanss);
	priv->rst_ponip = devm_reset_control_get_optional_exclusive(dev, "ponip");
	if (IS_ERR(priv->rst_ponip))
		return PTR_ERR(priv->rst_ponip);
	priv->rst_serdes = devm_reset_control_get_optional_exclusive(dev, "serdes");
	if (IS_ERR(priv->rst_serdes))
		return PTR_ERR(priv->rst_serdes);
	priv->rst_xpcs = devm_reset_control_get_optional_exclusive(dev, "xpcs");
	if (IS_ERR(priv->rst_xpcs))
		return PTR_ERR(priv->rst_xpcs);

	priv->cgu = syscon_regmap_lookup_by_phandle(dev->of_node, "intel,cgu-syscon");
	if (IS_ERR(priv->cgu))
		priv->cgu = NULL;
	priv->chiptop = syscon_regmap_lookup_by_phandle(dev->of_node, "intel,chiptop-syscon");
	if (IS_ERR(priv->chiptop))
		priv->chiptop = NULL;

	priv->clk_pon = devm_clk_get_optional(dev, "pon");
	if (IS_ERR(priv->clk_pon))
		return PTR_ERR(priv->clk_pon);
	priv->clk_freq = devm_clk_get_optional(dev, "freq");
	if (IS_ERR(priv->clk_freq))
		return PTR_ERR(priv->clk_freq);

	priv->tx_disable_gpio = devm_gpiod_get_optional(dev, "tx-disable",
							GPIOD_OUT_HIGH);
	if (IS_ERR(priv->tx_disable_gpio))
		return PTR_ERR(priv->tx_disable_gpio);
	if (priv->tx_disable_gpio)
		dev_info(dev, "PON laser TX muted at boot (tx-disable asserted until optic cfg)\n");

	reset_control_deassert(priv->rst_wanss);
	if (priv->rst_serdes)
		reset_control_assert(priv->rst_serdes);

	if (priv->clk_freq) {
		ret = clk_set_rate(priv->clk_freq, 625000000);
		if (ret)
			dev_dbg(dev, "clk_set_rate(freq, 625MHz) returned %d\n", ret);
		ret = clk_prepare_enable(priv->clk_freq);
		if (ret)
			return ret;
	}
	if (priv->clk_pon) {
		ret = clk_prepare_enable(priv->clk_pon);
		if (ret)
			return ret;
	}

	/*
	 * U-Boot 2026.10's host XPCS init (run on every boot during its Web
	 * Failsafe window) clears CGU IF_CLK bit 0 (PON IP reference clock
	 * enable). Restore that bit before probing the PON IP; the full
	 * prx300_ref_clk_sel() below also clears IF_CLK bits 4/5, so it must
	 * stay after the magic check.
	 */
	if (priv->cgu)
		regmap_update_bits(priv->cgu, 0x140, 1, 1);

	/*
	 * Pulse the PON IP reset after its reference clock is running: if the
	 * reference clock was gated during boot (or on a warm reboot), the PON
	 * IP boot ROM can be left in a stale state where MAGIC reads back 0/1
	 * instead of 0x004f4e07. Assert+deassert returns it to boot mode.
	 */
	if (priv->rst_ponip) {
		reset_control_assert(priv->rst_ponip);
		usleep_range(200, 400);
		reset_control_deassert(priv->rst_ponip);
		usleep_range(1000, 2000);
	}

	/* Wait for PON ROM boot mode valid */
	for (i = 0; i < 20; i++) {
		usleep_range(30, 50);
		isr = mbox_rd(priv, MBOX_REG_ISR);
		if (isr & MBOX_IRQ_BOOT_REQ)
			break;
	}
	if (!(isr & MBOX_IRQ_BOOT_REQ)) {
		dev_err(dev, "PON IP boot mode not valid (isr=0x%08x)\n", isr);
		return -ENODEV;
	}

	mbox_wr(priv, MBOX_REG_ISR, 0);
	boot_stat = mbox_rd(priv, MBOX_REG_BOOT_STAT);
	priv->tx_ready = (boot_stat == MBOX_BOOT_STAT_TERM);
	priv->in_reset = !priv->tx_ready;

	magic = mbox_rd(priv, MBOX_REG_MAGIC);
	priv->hw_ver = magic & 0xff;
	if (((magic >> 8) & 0xffff) != 0x4f4e) {
		dev_err(dev, "Unexpected PON IP magic: 0x%08x\n", magic);
		return -ENODEV;
	}
	mbox_wr(priv, MBOX_REG_IER, 0);

	dev_info(dev, "PRX300 PON IP detected (magic=0x%08x, hw_ver=%u, boot_stat=0x%x)\n",
		 magic, priv->hw_ver, boot_stat);

	for (i = 0; i < ARRAY_SIZE(irq_names); i++) {
		int irq = platform_get_irq_byname(pdev, irq_names[i]);

		if (irq < 0) {
			dev_err(dev, "Failed to get IRQ %s: %d\n", irq_names[i], irq);
			return irq;
		}
		priv->irqs[i] = irq;
		ret = devm_request_threaded_irq(dev, irq, pon_mbox_hard_irq,
						pon_mbox_thread_irq, 0,
						irq_names[i], priv);
		if (ret)
			return ret;
	}

	prx300_serdes_basic_init(priv);
	prx300_ref_clk_sel(priv);

	g_pon_mbox = priv;

	priv->cls = class_create("pon_mbox");
	if (!IS_ERR(priv->cls))
		priv->cls_dev = device_create(priv->cls, dev, 0, NULL, "pon_mbox0");

	priv->dbg_dir = debugfs_create_dir("pon_mbox", NULL);
	if (!IS_ERR_OR_NULL(priv->dbg_dir)) {
		debugfs_create_file("status", 0444, priv->dbg_dir, priv,
				    &pon_mbox_status_fops);
		debugfs_create_file("mode", 0200, priv->dbg_dir, priv,
				    &pon_mbox_mode_fops);
		debugfs_create_file("tx_disable", 0644, priv->dbg_dir, priv,
				    &pon_mbox_tx_dis_fops);
	}

	/* Trigger initial PON firmware boot (XGS-PON by default) */
	pon_mbox_set_mode_and_reset(priv->mode);

	return 0;
}

static void pon_mbox_remove(struct platform_device *pdev)
{
	struct pon_mbox_priv *priv = platform_get_drvdata(pdev);

	cancel_work_sync(&priv->alarm_reset_work);
	cancel_work_sync(&priv->post_boot_work);
	cancel_work_sync(&priv->rand_work);
	debugfs_remove_recursive(priv->dbg_dir);
	if (!IS_ERR_OR_NULL(priv->cls)) {
		device_destroy(priv->cls, 0);
		class_destroy(priv->cls);
	}
	mbox_wr(priv, MBOX_REG_IER, 0);
	clk_disable_unprepare(priv->clk_pon);
	clk_disable_unprepare(priv->clk_freq);
	g_pon_mbox = NULL;
}

static const struct of_device_id pon_mbox_of_match[] = {
	{ .compatible = "intel,prx300-pon-mbox" },
	{ }
};
MODULE_DEVICE_TABLE(of, pon_mbox_of_match);

static struct platform_driver pon_mbox_driver = {
	.probe	= pon_mbox_probe,
	.remove	= pon_mbox_remove,
	.driver	= {
		.name		= DRV_NAME,
		.of_match_table	= pon_mbox_of_match,
	},
};

static int __init pon_mbox_init(void)
{
	int ret;

	ret = genl_register_family(&pon_mbox_genl_family);
	if (ret)
		return ret;

	ret = platform_driver_register(&pon_mbox_driver);
	if (ret)
		genl_unregister_family(&pon_mbox_genl_family);

	return ret;
}

static void __exit pon_mbox_exit(void)
{
	platform_driver_unregister(&pon_mbox_driver);
	genl_unregister_family(&pon_mbox_genl_family);
}

late_initcall(pon_mbox_init);
module_exit(pon_mbox_exit);

MODULE_DESCRIPTION("MaxLinear PRX300 PON IP Mailbox, Firmware Loader & Optical SerDes Driver");
MODULE_LICENSE("GPL");
