/* SPDX-License-Identifier: GPL-2.0+ */
/* Saturn Linux ca_saturn_eth.c initialization with bounded polling. */
static bool ca_saturn_xfi_link_up(struct ca_saturn_priv *priv)
{
	u32 mode = ne_rd(priv, XFI1_OFF + XFI_MODE_REG);
	u32 sts;

	if (mode & BIT(0)) {
		ne_rd(priv, XFI1_OFF + XFI_SGMII_STS_REG);
		sts = ne_rd(priv, XFI1_OFF + XFI_SGMII_STS_REG);
		return !!(sts & BIT(2));
	}

	ne_rd(priv, XFI1_OFF + XFI_10G_STS_REG);
	sts = ne_rd(priv, XFI1_OFF + XFI_10G_STS_REG);
	return !!(sts & BIT(12));
}

static void ca_saturn_xfi_init_lane(struct ca_saturn_priv *priv, int idx,
				    enum ca_xfi_mode mode)
{
	u32 xge = idx ? XGE1_OFF : XGE0_OFF;
	u32 xfi = idx ? XFI1_OFF : XFI0_OFF;
	u32 serdes = idx ? XFI1_SERDES_OFF : XFI0_SERDES_OFF;
	u32 intf_rst_bit = idx ? BIT(16) : BIT(17);
	const struct ca_xfi_reg_val *tbl;
	size_t n, i;
	u32 val;

	switch (mode) {
	case XFI_MODE_10G:
		tbl = ca_xfi_init_tbl_10g;
		n = ARRAY_SIZE(ca_xfi_init_tbl_10g);
		break;
	case XFI_MODE_2G5:
		tbl = ca_xfi_init_tbl_2d5g;
		n = ARRAY_SIZE(ca_xfi_init_tbl_2d5g);
		break;
	default:
		tbl = ca_xfi_init_tbl_1g;
		n = ARRAY_SIZE(ca_xfi_init_tbl_1g);
		break;
	}

	/* Deassert interface reset before touching XFI PCS (aal_xfi_speed_set) */
	val = ne_rd(priv, NI_HV_GLB_INTF_RST_CONFIG);
	ne_wr(priv, NI_HV_GLB_INTF_RST_CONFIG,
	      val & ~(intf_rst_bit | NI_RST_PCS_P5 | NI_RST_MAC_P6));
	udelay(1000);

	ne_wr(priv, xfi + XFI_PCS_RST_REG,
	      ne_rd(priv, xfi + XFI_PCS_RST_REG) | 0x1000U);

	ne_wr(priv, xge + XGE_CMN_CFG, 0xc014U);
	mdelay(1);

	val = ne_rd(priv, NI_HV_GLB_INTF_RST_CONFIG);
	ne_wr(priv, NI_HV_GLB_INTF_RST_CONFIG, val | intf_rst_bit);
	udelay(1000);

	ne_wr(priv, xfi + XFI_PCS_RST_REG,
	      ne_rd(priv, xfi + XFI_PCS_RST_REG) & ~0x1000U);

	ne_wr(priv, serdes + 0x104, ne_rd(priv, serdes + 0x104) & ~BIT(19));
	mdelay(1);

	for (i = 0; i < n; i++) {
		u16 off = tbl[i].off;
		u32 v = idx ? tbl[i].v1 : tbl[i].v0;

		if (off >= 0x10c && off <= 0x11c)
			continue;

		if (off == 0x104) {
			ne_wr(priv, serdes + 0x104, v & 0x0037ffffU);
			mdelay(31);
		} else if (off == 0x134) {
			/* Active lane XFI1 clears RG46 bit 8 (0x03030c00 on 4.14) */
			if (idx == 1 && mode == XFI_MODE_10G)
				v &= ~BIT(8);
			ne_wr(priv, serdes + 0x134, v);
			mdelay(mode == XFI_MODE_1G ? 11 : 21);
		} else {
			ne_wr(priv, serdes + off, v);
			mdelay(1);
		}
	}

	ne_wr(priv, serdes + 0x104, ne_rd(priv, serdes + 0x104) | BIT(19));
	mdelay(1);

	val = ne_rd(priv, NI_HV_GLB_INTF_RST_CONFIG);
	ne_wr(priv, NI_HV_GLB_INTF_RST_CONFIG,
	      val & ~(NI_RST_PCS_P5 | NI_RST_PCS_P6 | NI_RST_MAC_P5 | NI_RST_MAC_P6));
	udelay(1000);

	ne_wr(priv, xfi + XFI_PCS_RST_REG,
	      ne_rd(priv, xfi + XFI_PCS_RST_REG) | 0x1000U);

	/* __xfi_pcs_linkspdctl_cfg */
	if (mode == XFI_MODE_10G) {
		ne_wr(priv, xfi + XFI_MODE_REG, 0x80000000U);
		val = (ne_rd(priv, xfi + XFI_LINKSPDCTL_REG) & ~0x8007U) | 3U;
	} else if (mode == XFI_MODE_2G5) {
		ne_wr(priv, xfi + XFI_MODE_REG, 0x11U);
		ne_wr(priv, xfi + XFI_SGMII_CFG_REG, 0x14U);
		val = (ne_rd(priv, xfi + XFI_LINKSPDCTL_REG) & ~0x8007U) | 5U;
	} else {
		ne_wr(priv, xfi + XFI_MODE_REG, 0x01U);
		ne_wr(priv, xfi + XFI_SGMII_CFG_REG, 0x00U);
		val = (ne_rd(priv, xfi + XFI_LINKSPDCTL_REG) & ~0x8007U) | 2U;
	}
	ne_wr(priv, xfi + XFI_LINKSPDCTL_REG, val);
	mdelay(1);
	ne_wr(priv, xfi + XFI_LINKSPDCTL_REG, val | 0x8000U);
	mdelay(1);

	if (idx == 0) {
		/*
		 * XFI0 hosts the shared CMN/PLL only; power down its data lane
		 * (serdes + 0x104 BIT(15) = pdown), matching aal_xfi_speed_set.
		 */
		ne_wr(priv, serdes + 0x104, ne_rd(priv, serdes + 0x104) | BIT(15));
		mdelay(1);
		return;
	}

	/* Active lane XFI1: clear serdes 0x028 BIT(15) and ensure pdown=0 */
	ne_wr(priv, serdes + 0x028, ne_rd(priv, serdes + 0x028) & ~BIT(15));
	mdelay(1);
	ne_wr(priv, serdes + 0x104, ne_rd(priv, serdes + 0x104) & ~BIT(15));
	mdelay(1);

	/* Release XGE1 MAC RX/TX reset */
	ne_wr(priv, xge + XGE_CMN_CFG, 0x00000014U);
	mdelay(1);

	/* Release XFI1 PCS resets (aal_xfi_speed_set enabled-lane path) */
	ne_wr(priv, xfi + XFI_PCS_RST_REG, 0x1800U);
	mdelay(5);
	ne_wr(priv, xfi + XFI_PCS_RST_REG, 0x3800U);
	mdelay(5);

	/* Pulse XFI_MODE_REG BIT(31) soft reset and DEASSERT it! */
	if (mode == XFI_MODE_10G) {
		ne_wr(priv, xge + 0xa8, 0x000000ffU);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x80000000U);
		mdelay(30);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x00000000U);
	} else if (mode == XFI_MODE_2G5) {
		ne_wr(priv, xge + 0xa8, 0x800000ffU);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x80000011U);
		mdelay(30);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x00000011U);
		ne_wr(priv, xfi + XFI_SGMII_CFG_REG, 0x00000014U);
	} else {
		ne_wr(priv, xge + 0xa8, 0x800000ffU);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x80000001U);
		mdelay(30);
		ne_wr(priv, xfi + XFI_MODE_REG, 0x00000001U);
		ne_wr(priv, xfi + XFI_SGMII_CFG_REG, 0x00000000U);
	}
	mdelay(10);

	/* Configure XGE1 MAC (matching stock Saturn 4.14 live settings) */
	ne_wr(priv, xge + XGE_RX_CFG, 0x00001aa3U);
	ne_wr(priv, xge + XGE_TX_CFG, 0x00000001U);
	ne_wr(priv, xge + XGE_FRAME_LEN, 0x0000060eU);
	ne_wr(priv, xge + XGE_MISC_CFG, 0x0000000cU);
	ne_wr(priv, xge + 0x20, 0x00008100U);
	ne_wr(priv, xge + 0x24, 0x00008100U);
	ne_wr(priv, xge + 0x28, 0x00008100U);
	ne_wr(priv, xge + 0x2c, 0x00000040U);
	ne_wr(priv, xge + 0x30, 0x00002ee0U);
	ne_wr(priv, xge + 0x34, 0x00000180U);
	ne_wr(priv, xge + 0x38, 0x0000c200U);
	ne_wr(priv, xge + 0x3c, 0x00000001U);
	ne_wr(priv, xge + 0x40, 0x0000ffffU);
	ne_wr(priv, xge + 0x88, 0x00000600U);
	ne_wr(priv, xge + XGE_CMN_CFG, 0x00000014U);
}

static void ca_saturn_xfi_init(struct ca_saturn_priv *priv,
			       enum ca_xfi_mode mode)
{
	/* XFI0 hosts the shared SerDes CMN/PLL block; initialize XFI0 then XFI1 */
	ca_saturn_xfi_init_lane(priv, 0, mode);
	ca_saturn_xfi_init_lane(priv, 1, mode);

	priv->xfi_mode = mode;
}

static bool ca_saturn_l3qm_push_buf(struct ca_saturn_priv *priv,
				    dma_addr_t paddr, u32 eqid)
{
	int t;

	for (t = 0; t < 1000; t++) {
		if (ne_rd(priv, QM_CPU_PUSH_RDY0) & BIT(31)) {
			ne_wr(priv, QM_CPU_PUSH_PADDR0,
			      ((u32)paddr & ~0x7fU) | (eqid & 0xfU));
			return true;
		}
		udelay(1);
	}
	return false;
}

static void ca_saturn_init_l3qm_rx(struct ca_saturn_priv *priv)
{
	u32 i;

	/* Wait for L3QM internal init_done (bit 30 of 0x77a8) */
	for (i = 0; i < 10000; i++) {
		if (ne_rd(priv, QM_INIT_DONE) & BIT(30))
			break;
		udelay(10);
	}
	if (!(ne_rd(priv, QM_INIT_DONE) & BIT(30)))
		return fail(priv, QM_INIT_DONE);

	/* Disable L3QM RX and CPU0 TX during setup */
	ne_wr(priv, QM_CFG0, ne_rd(priv, QM_CFG0) & ~BIT(31));
	ne_wr(priv, QM_CFG1, ne_rd(priv, QM_CFG1) & ~0xffU);

	/* L3QM global & port EQ profile config (matching stock 4.14) */
	ne_wr(priv, 0x7000, 0x000002ffU);
	ne_wr(priv, 0x7114, 0x00000003U);
	for (i = 0; i < 8; i++)
		ne_wr(priv, 0x7164 + i * 4, 0x00000002U);
	/* Keep CPU port headroom = 0 so HEADER_A starts at buffer offset 0 */
	for (i = 0; i < 4; i++)
		ne_wr(priv, 0x7184 + i * 4, 0x00000000U);

	/* Profile 0 uses EQ0 only; CPU Port 0 uses Profile 0 */
	ne_wr(priv, QM_EQ_PROFILE0, 0x00000000U);
	ne_wr(priv, QM_DEST_PORT0_EQ_CFG, 0x00000000U);

	/* EQ0: RX_BUF_COUNT CPU buffers of 2048B (buffer_size=5, cpu_eq=1, bid_start=0x100) */
	ne_wr(priv, QM_CFG0_EQ0, 0x00000000U);
	ne_wr(priv, QM_CFG1_EQ0, (RX_BUF_COUNT << 16) | 0x0100U);
	ne_wr(priv, QM_CFG2_EQ0, (16U << 8) | 0x0dU);
	ne_wr(priv, QM_CFG3_EQ0, 0x20000020U);
	ne_wr(priv, QM_CFG0_EQ0, 0x00000001U);

	/* Load EQ config into L3QM hardware (matching aal_l3qm_load_eq_config) */
	ne_wr(priv, QM_MAGIC_KEY, 0x05102013U);
	ne_wr(priv, QM_EQ_CFG_LOAD, 0x0000ffffU);
	ne_wr(priv, QM_EQ_CFG_LOAD, 0x00000000U);
	ne_wr(priv, QM_MAGIC_KEY, 0x00000000U);

	/* L3QM buffer/threshold & VOQ enables (matching aal_l3qm_init_voq) */
	ne_wr(priv, 0x72e4, 0x00000007U);
	ne_wr(priv, 0x72e8, 0x00000008U);
	ne_wr(priv, 0x7370, 0x001a1410U);
	ne_wr(priv, 0x7374, 0x001a1410U);
	ne_wr(priv, 0x737c, 0x0000ffffU);
	for (i = 0; i < 48; i++)
		ne_wr(priv, QM_VOQ_EN0 + i * 4, 0x000000ffU);

	/* L3QM DWRR weights & scheduler (matching aal_l3qm_config_DWRR) */
	for (i = 0; i < 32; i++)
		ne_wr(priv, 0x7440 + i * 4, 0x01010101U);
	ne_wr(priv, 0x74c0, 0x11111111U);
	ne_wr(priv, 0x74c4, 0x11111111U);
	ne_wr(priv, 0x74c8, 0x00000114U);

	/* CPU0 EPP FIFOs (VOQ 0..7): map_mode=0, 512 bytes (128 x 4B descs) */
	ne_wr(priv, QM_CPU_EPP0_CFG, 0x00000000U);
	ne_wr(priv, 0x74ec, 0x00000000U);
	ne_wr(priv, QM_CPU_EPP_FIFO_CFG_P0, 0xe00020f2U);
	for (i = 1; i < 8; i++)
		ne_wr(priv, QM_CPU_EPP_FIFO_CFG_P0 + i * 4, 0xe0000801U);
	for (i = 0; i < EPP_VOQ_COUNT; i++) {
		u32 wrp;

		ne_wr(priv, 0x7518 + i * 4, 0x00000000U);
		ne_wr(priv, QM_CPUEPP64_PADDR0 + i * 4,
		      (u32)(priv->epp_fifo_dma + i * EPP_FIFO_BYTES));
		wrp = ne_rd(priv, QM_CPUEPP64_WRPTR0 + i * 4) & 0x00ffffffU;
		if (wrp >= EPP_FIFO_BYTES || (wrp & 3))
			return fail(priv, QM_CPUEPP64_WRPTR0 + i * 4);
		ne_wr(priv, QM_CPUEPP64_RDPTR0 + i * 4, wrp);
		priv->rx_rdptr[i] = wrp;
	}

	/* Enable NI/EPP paths */
	ne_wr(priv, QM_CFG2, 0x000000ffU);

	/* Refill EQ0 with RX_BUF_COUNT coherent 2048B buffers */
	for (i = 0; i < RX_BUF_COUNT; i++) {
		dma_addr_t paddr = priv->rx_pool_dma + i * RX_BUF_SIZE;

		if (!ca_saturn_l3qm_push_buf(priv, paddr, 0))
			return fail(priv, QM_CPU_PUSH_RDY0);
	}

	/* Enable L3QM TX to CPU0 and L3QM RX */
	ne_wr(priv, QM_CFG1, 0x8666ff01U);
	ne_wr(priv, QM_CFG0, 0x80000000U);
}

static void ca_saturn_init_dma_lso_tx(struct ca_saturn_priv *priv)
{
	volatile u32 *blk_rst = (volatile u32 *)SATURN_GLB_BLK_RST;
	u32 rst;

	/* Pulse dma_reset (bit 16 of GLOBAL_BLOCK_RESET), matching ca_ni_global_reset */
	rst = *blk_rst;
	*blk_rst = rst | BIT(16);
	udelay(1000);
	*blk_rst = rst & ~BIT(16);
	udelay(1000);

	/* Configure DMA LSO global & VP0 (matching aal_ni_init_ni) */
	ne_wr(priv, DMA_LSO_VP0_CTRL, 0x00000000U);
	ne_wr(priv, DMA_LSO_GLB_SSP_CTRL,
	      (ne_rd(priv, DMA_LSO_GLB_SSP_CTRL) & ~0x0700U) | 0x7affU);
	ne_wr(priv, DMA_LSO_AXI_USER, 0x00555555U);
	ne_wr(priv, DMA_LSO_BUS_CFG0, 0x02008080U);
	ne_wr(priv, DMA_LSO_BUS_CFG1, 0x02008080U);
	ne_wr(priv, DMA_LSO_BUS_CFG2, 0x02008080U);
	ne_wr(priv, DMA_LSO_BUS_CFG3, 0x02008080U);
	ne_wr(priv, DMA_LSO_GLB_TXDMA_EN,
	      ne_rd(priv, DMA_LSO_GLB_TXDMA_EN) | BIT(31));
	ne_wr(priv, DMA_LSO_GLB_CTRL, 0x0000002dU);

	memset(priv->tx_ring, 0, TX_RING_SIZE * sizeof(struct ca_tx_desc));
	barrier();

	/* Indirect write TXQ0 base/depth (matching aal_ni_set_dma_lso_base_depth_addr) */
	ne_wr(priv, DMA_LSO_VP0_TXQ_DATA0,
	      ((u32)priv->tx_ring_dma & ~0xfU) | TX_RING_ORDER);
	ne_wr(priv, DMA_LSO_VP0_TXQ_DATA1, 0x00000000U);
	ne_wr(priv, DMA_LSO_VP0_TXQ_ACCESS, 0xc0000000U); /* write TXQ 0 */
	if (!idle(priv, DMA_LSO_VP0_TXQ_ACCESS))
		return;

	priv->tx_wptr = ne_rd(priv, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fffU;
	if (priv->tx_wptr >= TX_RING_SIZE)
		return fail(priv, DMA_LSO_VP0_TXQ0_RPTR);
	ne_wr(priv, DMA_LSO_VP0_TXQ0_WPTR, priv->tx_wptr);

	ne_wr(priv, DMA_LSO_VP0_CTRL, 0x000000ffU);
}

static void l2fe_tbl_wr(struct ca_saturn_priv *priv, u32 acc, u32 dat,
			u32 idx, u32 val)
{
	ne_wr(priv, dat, val);
	ne_wr(priv, acc, 0xc0000000U | idx);
	if (!idle(priv, acc))
		return;
}

static void ca_saturn_init_l2tm(struct ca_saturn_priv *priv)
{
	int i;

	/* L2QM internal SRAM buffer pool (matching stock 4.14 aal_l2_qm_init) */
	ne_wr(priv, 0x2208, 0x81d80000U);
	ne_wr(priv, 0x2210, 0x40008021U);
	ne_wr(priv, 0x2214, 0x00000010U);
	ne_wr(priv, 0x2218, 0x0010001dU);
	ne_wr(priv, 0x221c, 0x00400020U);
	ne_wr(priv, 0x2220, 0x00c00080U);
	ne_wr(priv, 0x2224, 0x01400100U);

	/*
	 * Keep L2TE policer/shaper/WRED/tail-drop and L2TM CB drop disabled
	 * (0x2404=0, 0x2d0c=0) so unconfigured L2TE token buckets do not drop
	 * hardware-bridged downstream PON -> Port 6 traffic.
	 */
	ne_wr(priv, 0x2404, 0x00000000U);
	ne_wr(priv, 0x2410, 0x8700f000U);
	ne_wr(priv, 0x2414, 0x000007ffU);
	ne_wr(priv, 0x2418, 0x80000000U);
	ne_wr(priv, 0x2908, 0xff000000U);
	ne_wr(priv, 0x2910, 0x800030ffU);

	/* L2TM Cell Buffer thresholds & free buffer counts (matching aal_l2_tm_cb_init) */
	ne_wr(priv, 0x2d0c, 0x00000000U);
	ne_wr(priv, 0x2d60, 0x0041ffffU);
	ne_wr(priv, 0x2d7c, 0x03000010U);
	ne_wr(priv, 0x2d80, 0x7fff7fffU);
	ne_wr(priv, 0x2d84, 0x05000010U);
	ne_wr(priv, 0x2d88, 0x7fff7fffU);
	ne_wr(priv, 0x2d8c, 0x7fff3fffU);
	ne_wr(priv, 0x2d90, 0x7fff7fffU);
	ne_wr(priv, 0x2d94, 0x7fff3fffU);
	ne_wr(priv, 0x2d98, 0x7fff7fffU);

	/* Port threshold profiles 0..7 */
	for (i = 0; i < 8; i++) {
		u32 d1 = (i == 0) ? 0xc1000080U :
			 (i == 1) ? 0xc0c00060U :
			 (i == 2) ? 0xc2280400U : 0xffffffffU;
		ne_wr(priv, 0x2da4, 0x0fffffffU);
		ne_wr(priv, 0x2da8, d1);
		ne_wr(priv, 0x2da0, 0xc0000000U | i);
		if (!idle(priv, 0x2da0))
			return;
	}

	/* Port free buffer counts 0..15 */
	for (i = 0; i < 16; i++)
		l2fe_tbl_wr(priv, 0x2db4, 0x2db8, i, 0x9c008000U);

	/* VOQ & global CB thresholds */
	ne_wr(priv, 0x2dcc, 0x20000020U);
	for (i = 0; i < 8; i++)
		ne_wr(priv, 0x2dd0 + i * 4, 0x00200010U);
	for (i = 0; i < 4; i++)
		ne_wr(priv, 0x2df4 + i * 4, 0x0c000100U);
	ne_wr(priv, 0x2e08, 0x02800110U);
	for (i = 1; i < 8; i++)
		ne_wr(priv, 0x2e08 + i * 4, 0x01800110U);
	ne_wr(priv, 0x2e28, 0x02800110U);
	for (i = 1; i < 8; i++)
		ne_wr(priv, 0x2e28 + i * 4, 0x01800060U);
	ne_wr(priv, 0x2e58, 0x00007fffU);
	ne_wr(priv, 0x2e5c, 0x0e200010U);
	ne_wr(priv, 0x2e60, 0x0e200010U);
	ne_wr(priv, 0x2e64, 0x3fff3fffU);
	ne_wr(priv, 0x2e68, 0x7fff7fffU);
	ne_wr(priv, 0x2e6c, 0x0000ffffU);
	ne_wr(priv, 0x4a0c, 0x000005caU);

	/* Enable L2TM Egress Scheduler (global + ports 0..7 incl. PON Port 7 + VOQs) */
	ne_wr(priv, L2TM_ES_PORT_EN, 0x8000afffU);
	for (i = 0; i < 14; i++)
		ne_wr(priv, L2TM_ES_VOQ_EN_BASE + i * 12, 0x000400ffU);
}

static void ca_saturn_init_l3te(struct ca_saturn_priv *priv)
{
	static const u32 voq_prof[8][3] = {
		{ 0x00000000U, 0x03ffffffU, 0xf0038008U },
		{ 0x00000000U, 0x0cffffffU, 0xf0038008U },
		{ 0x00000000U, 0x19ffffffU, 0xf00e001fU },
		{ 0x00000000U, 0x19ffffffU, 0xf4000040U },
		{ 0x00000000U, 0x1effffffU, 0xffffffffU },
		{ 0x00000000U, 0x47ffffffU, 0xffffffffU },
		{ 0x0000003fU, 0xffffffffU, 0xffffffffU },
		{ 0x0000003fU, 0xffffffffU, 0xffffffffU },
	};
	int i;

	/*
	 * Keep L3TE policer/shaper/WRED/tail-drop disabled (0x6004=0, 0x650c=0)
	 * so unconfigured L3TE token buckets do not stall CPU RX after the
	 * initial burst.
	 */
	ne_wr(priv, 0x6004, 0x00000000U);
	ne_wr(priv, 0x6010, 0x8200f000U);
	ne_wr(priv, 0x6014, 0x00000fffU);
	ne_wr(priv, 0x6160, 0x2ff3e723U);
	ne_wr(priv, 0x6164, 0x000001f3U);
	ne_wr(priv, 0x6480, 0x00000001U);
	ne_wr(priv, 0x64c0, 0x00000001U);

	/* L3TE Cell Buffer controls & thresholds */
	ne_wr(priv, 0x650c, 0x00000000U);
	ne_wr(priv, 0x6514, 0x00010000U);
	ne_wr(priv, 0x653c, 0x000c000cU);
	ne_wr(priv, 0x655c, 0x0078000cU);
	ne_wr(priv, 0x657c, 0xffff0aaaU);

	/* Port threshold profiles 0..7 */
	for (i = 0; i < 8; i++) {
		ne_wr(priv, 0x6570, 0x3fff3fffU);
		ne_wr(priv, 0x6574, 0x3fff3fffU);
		ne_wr(priv, 0x656c, 0xc0000000U | i);
		if (!idle(priv, 0x656c))
			return;
	}

	/* Port free buffer counts 0..15 */
	for (i = 0; i < 16; i++) {
		u32 cnt = (i < 6) ? 0x43e843e8U :
			  (i < 8) ? 0x40804080U : 0x50005000U;
		l2fe_tbl_wr(priv, 0x6580, 0x6584, i, cnt);
	}

	/* VOQ threshold profiles 0..7 */
	for (i = 0; i < 8; i++) {
		ne_wr(priv, 0x658c, voq_prof[i][0]);
		ne_wr(priv, 0x6590, voq_prof[i][1]);
		ne_wr(priv, 0x6594, voq_prof[i][2]);
		ne_wr(priv, 0x6588, 0xc0000000U | i);
		if (!idle(priv, 0x6588))
			return;
	}

	/* VOQ profile selection (VOQs 0..127 -> profile 2) */
	for (i = 0; i < 128; i++)
		l2fe_tbl_wr(priv, 0x6598, 0x659c, i, 0x00000002U);

	/* Source priority / source port / DQSCH thresholds */
	for (i = 0; i < 8; i++)
		ne_wr(priv, 0x65b8 + i * 4, 0x003c001eU);
	ne_wr(priv, 0x65dc, 0x07300400U);
	ne_wr(priv, 0x65e0, 0x07330400U);
	for (i = 0; i < 8; i++)
		ne_wr(priv, 0x65e4 + i * 4, 0x00e60080U);
	ne_wr(priv, 0x6614, 0x01330000U);
	ne_wr(priv, 0x6618, 0x3fff0000U);
	ne_wr(priv, 0x661c, 0x3fff0000U);
	ne_wr(priv, 0x6620, 0x3fff0000U);
	for (i = 0; i < 8; i++)
		l2fe_tbl_wr(priv, 0x6628, 0x662c, i, 0x00000073U);
}

/*
 * Initialize L3FE in transparent L2 pass-through mode for downstream
 * PDC (fe_bypass=0) -> L3FE -> NI RX DEMUX (ldpid=0x19) -> L2FE (lspid=0x18).
 * L3_CLS Default FIB entries 0x100..0x107 set keep_orig_pkt=1 and bypass
 * T2/T3/T4/T5 so L3PE never rewrites PPPoE LCP/IP headers.
 */
static void ca_saturn_init_l3fe(struct ca_saturn_priv *priv)
{
	int i, w;

	/* L3FE global ILPB/ELPB/deepq (matching aal_l3fe_init) */
	ne_wr(priv, 0x30d4, 0x008f3133U);
	ne_wr(priv, 0x30e0, 0x0300007fU);
	ne_wr(priv, 0x30e4, 0x00000000U);
	ne_wr(priv, 0x30e8, 0x000000ffU);
	ne_wr(priv, 0x30ec, 0x00000000U);
	ne_wr(priv, 0x30f4, 0x0000000aU);
	ne_wr(priv, 0x30f8, 0x00000600U);

	/* L3FE STG0 control & LPB_TBL_0..3: T1 profile 0 enabled, T5 bypassed, lspid=0x18 -> ldpid=0x19 */
	ne_wr(priv, 0x3380, 0x000c7c7fU);
	for (i = 0; i < 4; i++) {
		u32 base = 0x3388U + i * 12U;

		ne_wr(priv, base + 0, 0x00000000U);
		ne_wr(priv, base + 4, 0x000003c0U);
		ne_wr(priv, base + 8, 0x18100190U);
	}

	/* Clear all 64 L3_CLS_KEY entries (0x3300, data 0x3304..0x332c) */
	for (w = 0; w < 11; w++)
		ne_wr(priv, 0x3304U + w * 4U, 0);
	for (i = 0; i < 64; i++) {
		ne_wr(priv, 0x3300U, BIT(31) | BIT(30) | i);
		if (!idle(priv, 0x3300U))
			return;
	}

	/*
	 * Program L3_CLS Default FIB pairs 0x100..0x107 (0x3330, data 0x3334..0x334c):
	 *   Even slot (fib_lo): 0x3334=0x000003ff (t2/t3_ctrl=0xf), 0x3338=0xffff0000 (keep_orig_pkt=1, t4/t5=0xf)
	 *   Odd  slot (fib_hi): 0x3334=0x00000800 (fib_mode=1)
	 */
	for (i = 0; i < 8; i++) {
		for (w = 0; w < 7; w++)
			ne_wr(priv, 0x3334U + w * 4U, 0);
		if ((i & 1) == 0) {
			ne_wr(priv, 0x3334U, 0x000003ffU);
			ne_wr(priv, 0x3338U, 0xffff0000U);
		} else {
			ne_wr(priv, 0x3334U, 0x00000800U);
		}
		ne_wr(priv, 0x3330U, BIT(31) | BIT(30) | (0x100U + i));
		if (!idle(priv, 0x3330U))
			return;
	}

	/* L3PE port egress behavior (12-byte stride, matching aal_l3pe_port_egress_behavior_init) */
	ne_wr(priv, 0x3528U, 0x00000019U);
	ne_wr(priv, 0x352cU, 0x00001023U);
	ne_wr(priv, 0x3530U, 0x00000000U);
	ne_wr(priv, 0x3534U, 0x00000007U);
	ne_wr(priv, 0x3538U, 0x00001021U);
	ne_wr(priv, 0x353cU, 0x00000000U);
	ne_wr(priv, 0x3540U, 0x00000019U);
	ne_wr(priv, 0x3544U, 0x00001023U);
	ne_wr(priv, 0x3548U, 0x00000000U);
	ne_wr(priv, 0x354cU, 0x00000000U);
	ne_wr(priv, 0x3550U, 0x00001020U);
}

static void ca_saturn_init_ni_l2fe(struct ca_saturn_priv *priv)
{
	volatile u32 *blk_rst = (volatile u32 *)SATURN_GLB_BLK_RST;
	u32 rst;
	int i;

	/* Release NI, L2FE, L2TM, L3FE, TQM, DMA-LSO, and FBM resets */
	rst = *blk_rst;
	*blk_rst = rst & ~GLB_RST_NE_MASK;
	udelay(100);

	/* Wait for NI_HV init_done */
	for (i = 0; i < 10000; i++) {
		if (ne_rd(priv, NI_HV_GLB_INIT_DONE) & BIT(1))
			break;
		udelay(10);
	}

	if (i == 10000)
		return fail(priv, NI_HV_GLB_INIT_DONE);

	/* Normal NI/DMA-LSO mode (port_to_cpu = 0xf) */
	ne_wr(priv, NI_HV_GLB_STATIC_CFG, 0x1a00012fU);
	ne_wr(priv, 0x4044, 0x84000110U);
	ne_wr(priv, 0x4048, 0x00008000U);
	ne_wr(priv, 0x404c, 0xffffffffU);
	ne_wr(priv, 0x4050, 0xffffffffU);
	ne_wr(priv, 0x4054, 0xffffffffU);
	ne_wr(priv, 0x4058, 0xffffffffU);
	ne_wr(priv, 0x405c, 0x00000005U);
	ne_wr(priv, 0x4074, 0x84000118U);
	ne_wr(priv, 0x4078, 0x00008000U);
	ne_wr(priv, 0x407c, 0xffffffffU);
	ne_wr(priv, 0x4080, 0xffffffffU);
	ne_wr(priv, 0x4084, 0xffffffffU);
	ne_wr(priv, 0x4088, 0xffffffffU);
	ne_wr(priv, 0x408c, 0x00000005U);
	ne_wr(priv, NI_HV_GLB_RXMUX_CFG, 0x700a09baU);
	ne_wr(priv, NI_HV_GLB_INTERNAL_PORT_ID_CFG, 0x0400007eU);

	/* NI RX DEMUX: ldpid 0..6 & 16..23 -> L3QM (0), ldpid 7..15 -> L2FE (2) */
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX0, 0xaaaaaaaaU);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX1, 0xaaaaaaaaU);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX2, 0x22aa0000U);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX3, 0xaaaa8000U);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX4, 0x00000000U);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX5, 0x00000000U);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX6, 0x22aa0000U);
	ne_wr(priv, NI_HV_GLB_NIRX_L3FE_DEMUX7, 0xaaaa0000U);
	ne_wr(priv, 0x41f8, 0x00084ffcU);
	ne_wr(priv, NI_HV_GLB_RX_PKT_LEN_CFG, 0x0a780a78U);

	/* L2FE global, PPB, PLC, VE, PE, PLE, ARB controls (matching stock 4.14) */
	ne_wr(priv, 0x1004, 0x00000054U);
	ne_wr(priv, 0x100c, 0x00000200U);
	ne_wr(priv, 0x1010, 0x00000001U);
	ne_wr(priv, 0x1100, 0x009d0000U);
	ne_wr(priv, 0x1104, 0x00000003U);
	ne_wr(priv, 0x1108, 0x00008100U);
	ne_wr(priv, 0x110c, 0x00008100U);
	ne_wr(priv, 0x1110, 0x00008100U);
	ne_wr(priv, L2FE_PPB_PORT_EN0, 0xffffffffU);
	ne_wr(priv, L2FE_PPB_PORT_EN1, 0x0000ffffU);
	ne_wr(priv, 0x111c, 0x25000001U);
	ne_wr(priv, 0x1120, 0x00000113U);
	ne_wr(priv, 0x1124, 0xffffffffU);
	ne_wr(priv, 0x1128, 0x0000ffffU);
	ne_wr(priv, 0x1138, 0xffffffffU);
	ne_wr(priv, 0x113c, 0x0000ffffU);
	ne_wr(priv, 0x1154, 0x00ffffffU);
	ne_wr(priv, 0x1160, 0x00ffffffU);
	ne_wr(priv, 0x116c, 0xffffffffU);
	ne_wr(priv, 0x1170, 0x0000ffffU);
	ne_wr(priv, 0x1174, 0xc2000000U);
	ne_wr(priv, 0x1178, 0x00000180U);
	ne_wr(priv, 0x117c, 0xfffffff0U);
	ne_wr(priv, 0x1180, 0x0000ffffU);
	ne_wr(priv, 0x1184, 0x25000000U);
	ne_wr(priv, 0x1188, 0x00000013U);
	ne_wr(priv, 0x118c, 0x0000fff0U);
	ne_wr(priv, 0x1190, 0x25000001U);
	ne_wr(priv, 0x1194, 0x00000013U);
	ne_wr(priv, 0x1198, 0x0000fff1U);
	ne_wr(priv, 0x11b4, 0x00000001U);
	ne_wr(priv, 0x11bc, 0x2adb2adbU);
	ne_wr(priv, 0x11d0, 0x0000000cU);
	ne_wr(priv, 0x11d4, 0x00000010U);
	for (i = 0; i < 64; i++)
		l2fe_tbl_wr(priv, 0x11d8, 0x11dc, i, i);
	for (i = 24; i < 32; i++)
		l2fe_tbl_wr(priv, 0x11f8, 0x11fc, i, 0x2c0U + i);

	ne_wr(priv, 0x1200, 0x840013c4U);
	ne_wr(priv, 0x1204, 0x840113c4U);
	ne_wr(priv, 0x1208, 0x04000000U);
	l2fe_tbl_wr(priv, 0x130c, 0x1310, 7, 0x68700011U);
	l2fe_tbl_wr(priv, 0x130c, 0x1310, 39, 0x68700011U);
	l2fe_tbl_wr(priv, 0x130c, 0x1310, 54, 0x28780001U);
	for (i = 1; i < 8; i++) {
		l2fe_tbl_wr(priv, 0x1314, 0x1318, i, i * 0x12U);
		l2fe_tbl_wr(priv, 0x1314, 0x1318, i + 8, i * 0x12U);
	}
	for (i = 1; i < 16; i++)
		l2fe_tbl_wr(priv, 0x131c, 0x1320, i, (i << 5) | (i >= 8 ? 2U : 0U));

	ne_wr(priv, 0x1404, 0x00000003U);
	ne_wr(priv, 0x1408, 0x220003d0U);
	ne_wr(priv, 0x140c, 0x08100810U);
	ne_wr(priv, 0x1410, 0x00000045U);
	ne_wr(priv, 0x1414, 0x00000001U);
	ne_wr(priv, 0x1418, 0x00000001U);

	ne_wr(priv, L2FE_PLE_CTRL, 0x00000013U);
	ne_wr(priv, 0x1504, 0x001b0001U);
	ne_wr(priv, 0x1508, 0x0000ffffU);
	ne_wr(priv, 0x150c, 0x00000001U);
	ne_wr(priv, 0x1510, 0x0000ffffU);
	ne_wr(priv, 0x1514, 0x00000012U);
	ne_wr(priv, 0x1520, 0x00000012U);
	ne_wr(priv, 0x152c, 0x00000610U);
	for (i = 0; i < 32; i++)
		l2fe_tbl_wr(priv, 0x153c, 0x1540, i, (i >> 3) * 9U);
	for (i = 0; i < 8; i++)
		l2fe_tbl_wr(priv, 0x1544, 0x1548, i, i);
	for (i = 0; i < 8; i++)
		l2fe_tbl_wr(priv, 0x1554, 0x1558, i, i);
	l2fe_tbl_wr(priv, 0x1554, 0x1558, 16, 8);
	l2fe_tbl_wr(priv, 0x1554, 0x1558, 17, 9);
	for (i = 19; i < 25; i++)
		l2fe_tbl_wr(priv, 0x1554, 0x1558, i, i - 9);
	l2fe_tbl_wr(priv, 0x1554, 0x1558, 25, 15);
	for (i = 32; i < 64; i++)
		l2fe_tbl_wr(priv, 0x1554, 0x1558, i, 7);

	/* L2FE PLE port membership bitmap (all ports permitted, matching 4.14) */
	for (i = 0; i < 64; i++) {
		ne_wr(priv, 0x1560, 0xffffffffU);
		ne_wr(priv, 0x1564, 0xffffffffU);
		ne_wr(priv, 0x155c, 0xc0000000U | i);
		if (!idle(priv, 0x155c))
			return;
	}

	/*
	 * Route all Port 6 ingress frames directly to CPU0 (ldpid=0x10, cos=0):
	 * PLE default-forward entries trigger drop_src[15], and ARB drop_src[15]
	 * redirects them as unicast CPU packets (HEADER_A ldpid=0x10, pdpid=9).
	 */
	l2fe_tbl_wr(priv, 0x154c, 0x1550, (SATURN_PORT_XFI1 << 2) | 0, 0x00000021U);
	l2fe_tbl_wr(priv, 0x154c, 0x1550, (SATURN_PORT_XFI1 << 2) | 1, 0x00000021U);
	l2fe_tbl_wr(priv, 0x154c, 0x1550, (SATURN_PORT_XFI1 << 2) | 2, 0x00000021U);
	l2fe_tbl_wr(priv, 0x154c, 0x1550, (SATURN_PORT_XFI1 << 2) | 3, 0x00000021U);

	ne_wr(priv, L2FE_ARB_CTRL, 0xc9c71c82U);
	l2fe_tbl_wr(priv, 0x1614, 0x1618, 15, 0x00000501U);
	for (i = 0; i < 32; i++) {
		u32 v = 0x0fU;

		if (i == 5)
			v = 1;
		else if (i == 7)
			v = 0;
		else if (i == 9)
			v = 3;
		else if (i == 11)
			v = 2;
		else if (i == 13)
			v = 5;
		else if (i == 15)
			v = 4;
		l2fe_tbl_wr(priv, 0x161c, 0x1620, i, v);
	}
	l2fe_tbl_wr(priv, 0x162c, 0x1630, 0, 0x0000c032U);
	l2fe_tbl_wr(priv, 0x162c, 0x1630, 1, 0x0000c062U);
	l2fe_tbl_wr(priv, 0x162c, 0x1630, 2, 0x0000c102U);
	l2fe_tbl_wr(priv, 0x162c, 0x1630, 3, 0x0000c002U);
	ne_wr(priv, 0x1648, 0x00000007U);
	ne_wr(priv, 0x1700, 0x000001f0U);
	ne_wr(priv, 0x1704, 0x00008100U);
	ne_wr(priv, 0x1708, 0x00008100U);
	ne_wr(priv, 0x170c, 0x00008100U);
	ne_wr(priv, 0x1710, 0x00008100U);
	ne_wr(priv, 0x1724, 0x00004343U);
	ne_wr(priv, 0x174c, 0x00000010U);
	for (i = 0; i < 64; i++)
		l2fe_tbl_wr(priv, 0x1758, 0x175c, i, 0x000000aaU);

	/*
	 * L2FE ILPB[6]: route Port 6 untagged/default ingress to CPU0 (ldpid=0x10),
	 * with Ingress CLS range cls_start=0, cls_length=32 (DATA1 bits[20:7]) for
	 * hardware VLAN -> PON T-CONT/GEM forwarding.
	 */
	ne_wr(priv, L2FE_ILPB_DATA4, 0x00000000U);
	ne_wr(priv, L2FE_ILPB_DATA3, 0x00008001U);
	ne_wr(priv, L2FE_ILPB_DATA2, 0xc60088a8U);
	ne_wr(priv, L2FE_ILPB_DATA1, 0xe0a00c7bU);
	ne_wr(priv, L2FE_ILPB_DATA0, 0xe0800308U);
	ne_wr(priv, L2FE_ILPB_ACCESS, 0xc0000000U | SATURN_PORT_XFI1);
	if (!idle(priv, L2FE_ILPB_ACCESS))
		return;

	/* L2FE ELPB for Port 6 (XFI1), Port 7 (PON), Port 16 (CPU0), and PON T-CONT ldpids 32..63 */
	l2fe_tbl_wr(priv, L2FE_ELPB_ACCESS, L2FE_ELPB_DATA, 6, 0x001c0187U);
	l2fe_tbl_wr(priv, L2FE_ELPB_ACCESS, L2FE_ELPB_DATA, 7, 0x001c0187U);
	l2fe_tbl_wr(priv, L2FE_ELPB_ACCESS, L2FE_ELPB_DATA, 16, 0x001c6047U);
	for (i = 32; i < 64; i++)
		l2fe_tbl_wr(priv, L2FE_ELPB_ACCESS, L2FE_ELPB_DATA, i, 0x001c0187U);

	/*
	 * L2FE ARB ldpid -> pdpid map (verified from aal_port_init):
	 *   0..7   -> 0..7 (ETH / XFI1 Port 6 / PON Port 7)
	 *   16..23 -> 9    (CPU0 L3QM EPP)
	 *   32..63 -> 7    (PON T-CONT / LLID virtual ldpids -> pdpid 7 PUC)
	 */
	for (i = 0; i < 8; i++) {
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i, i);
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i + 0x80, i);
	}
	for (i = 16; i < 24; i++) {
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i, 9);
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i + 0x80, 9);
	}
	for (i = 32; i < 64; i++) {
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i, 7);
		l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, i + 0x80, 7);
	}
	l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, 0x46, 8);
	l2fe_tbl_wr(priv, L2FE_ARB_MAP_ACCESS, L2FE_ARB_MAP_DATA, 0xc6, 8);

	/* Clear all 128 L2FE Ingress CLS entries so no stale bootloader rules remain */
	for (i = 0; i < 128; i++) {
		int w;

		for (w = 0; w < 13; w++)
			ne_wr(priv, L2FE_CLS_KEY_DATA(w), 0);
		ne_wr(priv, L2FE_CLS_KEY_ACCESS, BIT(31) | BIT(30) | i);
		if (!idle(priv, L2FE_CLS_KEY_ACCESS))
			return;

		for (w = 0; w < 5; w++)
			ne_wr(priv, L2FE_CLS_FIB_DATA(w), 0);
		ne_wr(priv, L2FE_CLS_FIB_ACCESS, BIT(31) | BIT(30) | i);
		if (!idle(priv, L2FE_CLS_FIB_ACCESS))
			return;
	}

	ca_saturn_init_l2tm(priv);
	if (!priv->failed)
		ca_saturn_init_l3te(priv);
	if (!priv->failed)
		ca_saturn_init_l3fe(priv);
}

static void ca_saturn_set_mac_addr(struct ca_saturn_priv *priv, const u8 *mac)
{
	u32 cfg0 = ((u32)mac[0] << 24) | ((u32)mac[1] << 16) |
		   ((u32)mac[2] << 8) | mac[3];
	u32 hi16 = ((u32)mac[0] << 8) | mac[1];
	u32 lo32 = ((u32)mac[2] << 24) | ((u32)mac[3] << 16) |
		   ((u32)mac[4] << 8) | mac[5];

	ne_wr(priv, NI_HV_GLB_MAC_ADDR_CFG0, cfg0);
	ne_wr(priv, NI_HV_GLB_MAC_ADDR_CFG1, mac[4]);

	/* Program NI_HV & L2FE_PPB MY_MAC registers for CPU RX trapping */
	ne_wr(priv, 0x406c, hi16);
	ne_wr(priv, 0x4070, lo32);
	ne_wr(priv, 0x114c, lo32);
	ne_wr(priv, 0x1150, hi16);
}
