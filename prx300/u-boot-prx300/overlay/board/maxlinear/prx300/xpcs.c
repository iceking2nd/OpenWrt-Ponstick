// SPDX-License-Identifier: GPL-2.0+
/* PRX300 ComboPHY + XPCS SerDes bringup (10GBASE-KR, 2.5G SGMII, 1G XAUI, 10G XAUI).
 * Register sequence matches vendor U-Boot 2016.07 & PRX300 Linux 6.18 xpcs driver. */
#include <config.h>
#include <env.h>
#include <stdio.h>
#include <linux/delay.h>
#include <linux/string.h>
#include "regs.h"
#include "xpcs.h"
#include "xpcs_regs.h"

struct xpcs_mode_cfg {
	u32 pma_type;
	u32 pcs_type;
	u32 mplla_mult;
	u32 mplla_bw;
	u32 mpllb_mult;
	u32 mpllb_bw;
	u32 vco_ld_val0;
	u32 vco_ld_val1;
	u32 vco_ref_ld0;
	u32 tx_rate0;
	u32 rx_rate0;
	u32 tx_width0;
	u32 rx_width0;
	u32 mplla_div165_clk_en;
	u32 mplla_div10_clk_en;
	u32 mplla_div8_clk_en;
	u32 mplla_div_clk_en;
	u32 mpllb_div_clk_en;
	u32 mpllb_div10_clk_en;
	u32 mpllb_div8_clk_en;
	u32 rx_div165_clk_en;
	u32 tx_eq_ovrride;
	u32 ref_clk_ctrl;
	u32 los_thr;
	u32 rx_vref_ctrl;
	/* PRX126 SFP+ SerDes TX/RX EQ defaults (from prx126-sfp-pon.dts) */
	u32 afe_en;
	u32 dfe_en;
	u32 cont_adapt;
	u32 rx_attn;
	u32 rx_ctle_boost;
	u32 rx_ctle_pole;
	u32 rx_vga2_gain;
	u32 rx_vga1_gain;
	u32 tx_eq_pre;
	u32 tx_eq_post;
	u32 tx_eq_main;
	u32 tx_iboost;
	u32 tx_vboost_lvl;
};

static const struct xpcs_mode_cfg xpcs_cfgs[4] = {
	[PRX_XPCS_10G_KR] = {
		.pma_type = PMA_TYPE_10G_BASE_KR,
		.pcs_type = PCS_TYPE_10G_BASE_R,
		.mplla_mult = 0x21,
		.mplla_bw = 0x7b,
		.vco_ld_val0 = 0x549,
		.vco_ref_ld0 = 0x29,
		.tx_rate0 = 0,
		.rx_rate0 = 0,
		.tx_width0 = 2,
		.rx_width0 = 2,
		.mplla_div165_clk_en = 1,
		.mplla_div8_clk_en = 1,
		.tx_eq_ovrride = 1,
		.ref_clk_ctrl = 0x171,
		.los_thr = 4,
		.rx_vref_ctrl = 0,
		.afe_en = 0, .dfe_en = 1, .cont_adapt = 1,
		.rx_attn = 7, .rx_ctle_boost = 0, .rx_ctle_pole = 6,
		.rx_vga2_gain = 5, .rx_vga1_gain = 5,
		.tx_eq_pre = 0, .tx_eq_post = 0, .tx_eq_main = 0x28,
		.tx_iboost = 0xf, .tx_vboost_lvl = 5,
	},
	[PRX_XPCS_10G_XAUI] = {
		.pma_type = PMA_TYPE_10G_BASE_KR,
		.pcs_type = PCS_TYPE_10G_BASE_X,
		.mplla_mult = 0x28,
		.mplla_bw = 0x56,
		.mpllb_mult = 0x28,
		.mpllb_bw = 0x56,
		.vco_ld_val0 = 0x550,
		.vco_ref_ld0 = 0x22,
		.tx_rate0 = 2,
		.rx_rate0 = 2,
		.tx_width0 = 1,
		.rx_width0 = 1,
		.mpllb_div10_clk_en = 1,
		.tx_eq_ovrride = 1,
		.ref_clk_ctrl = 0x171,
		.los_thr = 1,
		.rx_vref_ctrl = 0xf,
		.afe_en = 0, .dfe_en = 0, .cont_adapt = 1,
		.rx_attn = 7, .rx_ctle_boost = 0, .rx_ctle_pole = 6,
		.rx_vga2_gain = 5, .rx_vga1_gain = 5,
		.tx_eq_pre = 0, .tx_eq_post = 0, .tx_eq_main = 0x28,
		.tx_iboost = 0xf, .tx_vboost_lvl = 5,
	},
	[PRX_XPCS_1G_XAUI] = {
		.pma_type = PMA_TYPE_1G_BASE_KX,
		.pcs_type = PCS_TYPE_10G_BASE_X,
		.mplla_mult = 0x20,
		.mplla_bw = 0x6e,
		.vco_ld_val0 = 0x540,
		.vco_ref_ld0 = 0x2a,
		.tx_rate0 = 3,
		.rx_rate0 = 3,
		.tx_width0 = 1,
		.rx_width0 = 1,
		.mplla_div10_clk_en = 1,
		.tx_eq_ovrride = 1,
		.ref_clk_ctrl = 0x1f1,
		.los_thr = 4,
		.rx_vref_ctrl = 0xf,
		.afe_en = 0, .dfe_en = 1, .cont_adapt = 1,
		.rx_attn = 7, .rx_ctle_boost = 0, .rx_ctle_pole = 6,
		.rx_vga2_gain = 5, .rx_vga1_gain = 5,
		.tx_eq_pre = 0, .tx_eq_post = 1, .tx_eq_main = 0x0c,
		.tx_iboost = 0xf, .tx_vboost_lvl = 5,
	},
	[PRX_XPCS_2P5G_SGMII] = {
		.pma_type = PMA_TYPE_1G_BASE_KX,
		.pcs_type = PCS_TYPE_10G_BASE_X,
		.mplla_mult = 0x28,
		.mplla_bw = 0x56,
		.mpllb_mult = 0x28,
		.mpllb_bw = 0x56,
		.vco_ld_val0 = 0x550,
		.vco_ld_val1 = 0x550,
		.vco_ref_ld0 = 0x22,
		.tx_rate0 = 2,
		.rx_rate0 = 2,
		.tx_width0 = 1,
		.rx_width0 = 1,
		.mplla_div10_clk_en = 1,
		.mpllb_div10_clk_en = 1,
		.tx_eq_ovrride = 1,
		.ref_clk_ctrl = 0x1f1,
		.los_thr = 1,
		.rx_vref_ctrl = 0xf,
		.afe_en = 0, .dfe_en = 1, .cont_adapt = 1,
		.rx_attn = 7, .rx_ctle_boost = 0, .rx_ctle_pole = 6,
		.rx_vga2_gain = 5, .rx_vga1_gain = 5,
		.tx_eq_pre = 0, .tx_eq_post = 1, .tx_eq_main = 0x0c,
		.tx_iboost = 0xf, .tx_vboost_lvl = 5,
	},
};

static enum prx_xpcs_mode cur_lan1_mode = PRX_XPCS_10G_KR;

static inline u32 xpcs_rd(ulong base, u32 reg)
{
	ulong addr_reg = base + (0xffU << 2);
	ulong data_reg = base | (reg & 0x3ffU);
	u32 page = ((reg >> 2) & 0x001fff00U) >> 8;
	u32 val;

	prx_w32(addr_reg, page);
	val = prx_r32(data_reg);
	/* Hardware requires a dummy second read after page switch */
	prx_w32(addr_reg, page);
	val = prx_r32(data_reg);
	return val;
}

static inline void xpcs_wr(ulong base, u32 reg, u32 val)
{
	ulong addr_reg = base + (0xffU << 2);
	ulong data_reg = base | (reg & 0x3ffU);
	u32 page = ((reg >> 2) & 0x001fff00U) >> 8;

	prx_w32(addr_reg, page);
	prx_w32(data_reg, val);
	prx_w32(addr_reg, page);
	(void)prx_r32(data_reg);
}

#define XPCS_SET_FIELD(base, reg, pos, width, val) do { \
	u32 _v = xpcs_rd((base), (reg)); \
	u32 _m = ((1U << (width)) - 1U) << (pos); \
	_v = (_v & ~_m) | (((u32)(val) << (pos)) & _m); \
	xpcs_wr((base), (reg), _v); \
} while (0)

#define XPCS_GET_FIELD(base, reg, pos, width) \
	((xpcs_rd((base), (reg)) >> (pos)) & ((1U << (width)) - 1U))

#define XPCS_WR_F(base, reg, field, val) \
	XPCS_SET_FIELD(base, reg, reg##_##field##_POS, reg##_##field##_WIDTH, val)
#define XPCS_RD_F(base, reg, field) \
	XPCS_GET_FIELD(base, reg, reg##_##field##_POS, reg##_##field##_WIDTH)

static int xpcs_vs_reset(ulong base)
{
	int i;

	XPCS_WR_F(base, PCS_DIG_CTRL1, VR_RST, 1);
	for (i = 0; i < 2000; i++) {
		if (!XPCS_RD_F(base, PCS_DIG_CTRL1, VR_RST))
			return 0;
		udelay(100);
	}
	return -1;
}

static int xpcs_rxtx_stable(ulong base)
{
	int i;

	for (i = 0; i < 2000; i++) {
		if (XPCS_RD_F(base, PCS_DIG_STS, PSEQ_STATE) == 4)
			return 0;
		udelay(20);
	}
	return -1;
}

static int xpcs_synphy_reset_sts(ulong base)
{
	int i;

	for (i = 0; i < 2000; i++) {
		if (!XPCS_RD_F(base, PCS_CTRL1, RST))
			return 0;
		udelay(20);
	}
	return -1;
}

static int xpcs_byp_pwrupseq(ulong base)
{
	XPCS_WR_F(base, PCS_DIG_CTRL1, BYP_PWRUP, 1);
	if (xpcs_vs_reset(base))
		return -1;
	return xpcs_rxtx_stable(base);
}

static int xpcs_enable_pwrupseq(ulong base)
{
	XPCS_WR_F(base, PCS_DIG_CTRL1, BYP_PWRUP, 0);
	if (xpcs_vs_reset(base))
		return -1;
	return xpcs_synphy_reset_sts(base);
}

static void xpcs_disable_an(ulong base)
{
	XPCS_WR_F(base, AN_CTRL, AN_EN, 0);
	XPCS_WR_F(base, PCS_DIG_CTRL1, CL37_BP, 0);
	XPCS_WR_F(base, SR_MII_CTRL, AN_ENABLE, 0);
	XPCS_WR_F(base, VR_MII_DIG_CTRL1, MAC_AUTO_SW, 0);
	XPCS_WR_F(base, VR_MII_AN_CTRL, PCS_MODE, 0);
	XPCS_WR_F(base, VR_MII_AN_CTRL, TX_CONFIG, 0);
	XPCS_WR_F(base, VR_MII_AN_CTRL, MII_AN_INTR_EN, 0);
}

static void xpcs_cfg_common(ulong base, const struct xpcs_mode_cfg *c, bool mpllb)
{
	if (mpllb) {
		XPCS_WR_F(base, PMA_MPLLB_C0, MPLLB_MULTIPLIER, c->mpllb_mult);
		XPCS_WR_F(base, PMA_MPLLB_C3, MPLLB_BANDWIDTH, c->mpllb_bw);
	} else {
		XPCS_WR_F(base, PMA_MPLLA_C0, MPLLA_MULTIPLIER, c->mplla_mult);
		XPCS_WR_F(base, PMA_MPLLA_C3, MPLLA_BANDWIDTH, c->mplla_bw);
	}

	XPCS_WR_F(base, PMA_VCO_CAL_LD0, VCO_LD_VAL_0, c->vco_ld_val0);
	XPCS_WR_F(base, PMA_VCO_CAL_REF0, VCO_REF_LD_0, c->vco_ref_ld0);
	XPCS_WR_F(base, PMA_TX_RATE_CTRL, TX_RATE_0, c->tx_rate0);
	XPCS_WR_F(base, PMA_RX_RATE_CTRL, RX_RATE_0, c->rx_rate0);
	XPCS_WR_F(base, PMA_TX_GENCTRL2, TX_WIDTH_0, c->tx_width0);
	XPCS_WR_F(base, PMA_RX_GENCTRL2, RX_WIDTH_0, c->rx_width0);
	XPCS_WR_F(base, PMA_TX_BOOST_CTRL, TX0_IBOOST, c->tx_iboost);

	XPCS_WR_F(base, PMA_AFE_DFE_EN_CTRL, AFE_EN_0, c->afe_en);
	XPCS_WR_F(base, PMA_AFE_DFE_EN_CTRL, AFE_EN_3_1, 0);
	XPCS_WR_F(base, PMA_AFE_DFE_EN_CTRL, DFE_EN_0, c->dfe_en);
	XPCS_WR_F(base, PMA_AFE_DFE_EN_CTRL, DFE_EN_3_1, 0);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL4, CONT_ADAPT_0, c->cont_adapt);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL4, CONT_ADAPT_3_1, 0);

	if (mpllb) {
		XPCS_WR_F(base, PMA_MPLLB_C2, MPLLB_DIV_CLK_EN, c->mpllb_div_clk_en);
		XPCS_WR_F(base, PMA_MPLLB_C2, MPLLB_DIV10_CLK_EN, c->mpllb_div10_clk_en);
		XPCS_WR_F(base, PMA_MPLLB_C2, MPLLB_DIV8_CLK_EN, c->mpllb_div8_clk_en);
		XPCS_WR_F(base, PMA_VCO_CAL_LD1, VCO_LD_VAL_1, c->vco_ld_val1);
	} else {
		XPCS_WR_F(base, PMA_MPLLA_C2, MPLLA_DIV16P5_CLK_EN, c->mplla_div165_clk_en);
		XPCS_WR_F(base, PMA_MPLLA_C2, MPLLA_DIV10_CLK_EN, c->mplla_div10_clk_en);
		XPCS_WR_F(base, PMA_MPLLA_C2, MPLLA_DIV8_CLK_EN, c->mplla_div8_clk_en);
		XPCS_WR_F(base, PMA_MPLLA_C2, MPLLA_DIV_CLK_EN, c->mplla_div_clk_en);
	}

	XPCS_WR_F(base, PMA_TX_EQ_C0, TX_EQ_MAIN, c->tx_eq_main);
	XPCS_WR_F(base, PMA_TX_EQ_C0, TX_EQ_PRE, c->tx_eq_pre);
	XPCS_WR_F(base, PMA_TX_EQ_C1, TX_EQ_POST, c->tx_eq_post);
	XPCS_WR_F(base, PMA_TX_EQ_C1, TX_EQ_OVR_RIDE, c->tx_eq_ovrride);
	XPCS_WR_F(base, PMA_TX_GENCTRL1, VBOOST_EN_0, 1);
	XPCS_WR_F(base, PMA_TX_GENCTRL1, VBOOST_LVL, c->tx_vboost_lvl);

	xpcs_wr(base, PMA_RX_GENCTRL3, c->los_thr);
	xpcs_wr(base, PMA_RX_ATTN_CTRL, c->rx_attn);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL0, CTLE_BOOST_0, c->rx_ctle_boost);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL0, CTLE_POLE_0, c->rx_ctle_pole);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL0, VGA2_GAIN_0, c->rx_vga2_gain);
	XPCS_WR_F(base, PMA_RX_EQ_CTRL0, VGA1_GAIN_0, c->rx_vga1_gain);
}

static int xpcs_setup_one(ulong base, enum prx_xpcs_mode mode)
{
	const struct xpcs_mode_cfg *c = &xpcs_cfgs[mode];

	if (xpcs_byp_pwrupseq(base))
		return -1;
	XPCS_WR_F(base, PMA_REF_CLK_CTRL, REF_USE_PAD, 0);

	if (mode == PRX_XPCS_10G_KR) {
		XPCS_WR_F(base, PMA_CTRL1, SS13, 1);
		if (xpcs_enable_pwrupseq(base))
			return -1;
		XPCS_WR_F(base, PCS_CTRL2, PCS_TYPE_SEL, c->pcs_type);
		XPCS_WR_F(base, PMA_CTRL2, PMA_TYPE, c->pma_type);
		xpcs_cfg_common(base, c, false);
		xpcs_wr(base, PMA_REF_CLK_CTRL, c->ref_clk_ctrl);
		if (xpcs_vs_reset(base))
			return -1;
		xpcs_disable_an(base);
	} else if (mode == PRX_XPCS_10G_XAUI) {
		XPCS_WR_F(base, PMA_CTRL1, SS13, 1);
		XPCS_WR_F(base, PCS_XAUI_CTRL, XAUI_MODE, 0);
		XPCS_WR_F(base, PCS_CTRL2, PCS_TYPE_SEL, c->pcs_type);
		XPCS_WR_F(base, PCS_CTRL1, SS13, 1);
		XPCS_WR_F(base, PMA_MPLL_CMN_CTRL, MPLLB_SEL_3_1, 0);
		XPCS_WR_F(base, PMA_MPLL_CMN_CTRL, MPLLB_SEL_0, 0);
		xpcs_cfg_common(base, c, false);
		XPCS_WR_F(base, PMA_MISC_C0, RX_VREF_CTRL, c->rx_vref_ctrl);
		if (xpcs_vs_reset(base))
			return -1;
		xpcs_disable_an(base);
	} else if (mode == PRX_XPCS_1G_XAUI) {
		XPCS_WR_F(base, PMA_CTRL1, SS13, 0);
		if (xpcs_enable_pwrupseq(base))
			return -1;
		XPCS_WR_F(base, PCS_XAUI_CTRL, XAUI_MODE, 0);
		XPCS_WR_F(base, PCS_CTRL2, PCS_TYPE_SEL, c->pcs_type);
		XPCS_WR_F(base, PMA_CTRL2, PMA_TYPE, c->pma_type);
		XPCS_WR_F(base, VR_MII_DIG_CTRL1, EN_2_5G_MODE, 0);
		XPCS_WR_F(base, SR_MII_CTRL, DUPLEX_MODE, 1);
		XPCS_WR_F(base, SR_MII_CTRL, SS13, 0);
		XPCS_WR_F(base, SR_MII_CTRL, SS6, 1);
		xpcs_cfg_common(base, c, false);
		XPCS_WR_F(base, PMA_MISC_C0, RX_VREF_CTRL, c->rx_vref_ctrl);
		xpcs_wr(base, PMA_REF_CLK_CTRL, c->ref_clk_ctrl);
		if (xpcs_vs_reset(base))
			return -1;
		xpcs_disable_an(base);
	} else {
		/* PRX_XPCS_2P5G_SGMII */
		XPCS_WR_F(base, PMA_CTRL1, SS13, 0);
		XPCS_WR_F(base, PCS_CTRL1, SS13, 0);
		if (xpcs_enable_pwrupseq(base))
			return -1;
		XPCS_WR_F(base, PCS_XAUI_CTRL, XAUI_MODE, 0);
		XPCS_WR_F(base, PCS_CTRL2, PCS_TYPE_SEL, c->pcs_type);
		XPCS_WR_F(base, PMA_CTRL2, PMA_TYPE, c->pma_type);
		XPCS_WR_F(base, VR_MII_DIG_CTRL1, EN_2_5G_MODE, 1);
		XPCS_WR_F(base, SR_MII_CTRL, DUPLEX_MODE, 1);
		XPCS_WR_F(base, SR_MII_CTRL, SS13, 0);
		XPCS_WR_F(base, SR_MII_CTRL, SS6, 1);
		XPCS_WR_F(base, PMA_MPLL_CMN_CTRL, MPLLB_SEL_3_1, 0);
		XPCS_WR_F(base, PMA_MPLL_CMN_CTRL, MPLLB_SEL_0, 1);
		xpcs_cfg_common(base, c, true);
		XPCS_WR_F(base, PMA_RX_GENCTRL1, RX_DIV16P5_CLK_EN, 0);
		XPCS_WR_F(base, PMA_MISC_C0, RX_VREF_CTRL, c->rx_vref_ctrl);
		XPCS_WR_F(base, PMA_MISC_C0, CR_PARA_SEL, 1);
		xpcs_wr(base, PMA_REF_CLK_CTRL, c->ref_clk_ctrl);
		if (xpcs_vs_reset(base))
			return -1;
		xpcs_disable_an(base);
	}

	return 0;
}

enum prx_xpcs_mode prx300_xpcs_parse_mode(const char *s)
{
	if (!s || !*s)
		return PRX_XPCS_10G_KR;
	if (!strcmp(s, "10G_KR_MODE"))
		return PRX_XPCS_10G_KR;
	if (!strcmp(s, "10G_XAUI_MODE"))
		return PRX_XPCS_10G_XAUI;
	if (!strcmp(s, "1G_XAUI_MODE"))
		return PRX_XPCS_1G_XAUI;
	if (!strcmp(s, "2P5G_SGMII_MODE") || !strcmp(s, "2P5G_GMII_MODE"))
		return PRX_XPCS_2P5G_SGMII;
	return PRX_XPCS_10G_KR;
}

const char *prx300_xpcs_mode_name(enum prx_xpcs_mode mode)
{
	switch (mode) {
	case PRX_XPCS_10G_KR:     return "10G_KR_MODE";
	case PRX_XPCS_10G_XAUI:   return "10G_XAUI_MODE";
	case PRX_XPCS_1G_XAUI:    return "1G_XAUI_MODE";
	case PRX_XPCS_2P5G_SGMII: return "2P5G_SGMII_MODE";
	default:                  return "10G_KR_MODE";
	}
}

int prx300_xpcs_init_all(enum prx_xpcs_mode lan0_mode, enum prx_xpcs_mode lan1_mode)
{
	int i, ret;

	/* Select XPCS mode on ComboPHY0 & ComboPHY1 (clear bit 17) */
	prx_rmw32(PRX_COMBOPHY0_BASE, BIT(17), 0);
	prx_rmw32(PRX_COMBOPHY1_BASE, BIT(17), 0);

	/* Configure CGU PLL3 & ComboPHY clocks (matches stock prx300_xpcs_init) */
	prx_w32(PRX_CGU_BASE + CGU_PLL3_CFG0, 0);
	prx_rmw32(PRX_CGU_BASE + CGU_PLL3_CFG2, 0x0ffc0fffU, 0x100400faU);
	prx_rmw32(PRX_CGU_BASE + CGU_PLL3_CFG0, 0, 0xc0000000U);
	prx_rmw32(PRX_CGU_BASE + CGU_PLL3_CFG1, 0x20ffffffU, 0x201083e4U);
	prx_rmw32(PRX_CGU_BASE + CGU_CBPHY_CLK, BIT(0), 0);
	prx_rmw32(PRX_CGU_BASE + CGU_PLL3_CFG0, 0, BIT(0));

	for (i = 0; i < 5000; i++) {
		if (prx_r32(PRX_CGU_BASE + CGU_PLL3_CFG0) & BIT(1))
			break;
		udelay(10);
	}
	prx_rmw32(PRX_CGU_BASE + CGU_PLL3_CFG1, 0, 0x0f000000U);
	udelay(1000);
	/*
	 * Clear bit 5 only and keep CGU IF_CLK bit 0 (PON IP reference clock
	 * select) set. The stock sequence cleared bit 0 too; since the Web
	 * Failsafe window runs this init on every boot, that would leave the
	 * PON IP unclocked before the kernel's pon_mbox probe reads its magic.
	 */
	prx_rmw32(PRX_CGU_BASE + CGU_GATE1_SR, 0x20U, 0x03001011U);

	/* Configure LAN1 (PRX126 SFP+ host interface at 0x1a842000) */
	cur_lan1_mode = lan1_mode;
	ret = xpcs_setup_one(PRX_XPCS1_BASE, lan1_mode);
	if (ret)
		printf("PRX300: lan1 XPCS (%s) init warning\n",
		       prx300_xpcs_mode_name(lan1_mode));
	else
		printf("PRX300: lan1 XPCS configured to %s\n",
		       prx300_xpcs_mode_name(lan1_mode));

	/* Also configure LAN0 if requested (non-fatal on SFP-only sticks) */
	(void)xpcs_setup_one(PRX_XPCS0_BASE, lan0_mode);

	return ret;
}

bool prx300_xpcs_lan1_link_up(void)
{
	u32 sts;

	if (cur_lan1_mode == PRX_XPCS_10G_KR || cur_lan1_mode == PRX_XPCS_10G_XAUI) {
		(void)xpcs_rd(PRX_XPCS1_BASE, PCS_STS1);
		sts = xpcs_rd(PRX_XPCS1_BASE, PCS_STS1);
		return !!(sts & BIT(2));
	}
	(void)xpcs_rd(PRX_XPCS1_BASE, SR_MII_STS);
	sts = xpcs_rd(PRX_XPCS1_BASE, SR_MII_STS);
	return !!(sts & BIT(2));
}
