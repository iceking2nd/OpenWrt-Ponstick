// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) Ethernet Driver
 *
 * Open-source Linux 6.18 driver for Cortina Access Saturn SFP+ ONT stick.
 * Data path:
 *   - PHY/SerDes: XFI0 (shared CMN/PLL) + XFI1 (Port 6, 10GBASE-R / 2.5G / 1G)
 *   - MAC:        XGE1 (Port 6, 0xb4004c80)
 *   - TX:         DMA LSO VP0 TXQ0 (0xb400a000) -> Port 6 (fe_bypass=1, ldpid=6)
 *   - RX:         Port 6 -> L2FE ILPB[6] -> L3QM EQ0 -> CPU0 EPP FIFO (0xb4007000)
 */

#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/if_vlan.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

#include "ca_saturn_xfi_tbl.h"
#include "ca_saturn_mvl88x3310.h"
#include "ca_saturn_pon.h"
#include "ca_saturn_hl_key.h"
#include "ca_saturn_hl_profile.h"
#include <linux/iopoll.h>

#define DRV_NAME		"ca-saturn-eth"

/* Saturn MIPS KSEG1 direct MMIO base for NE (phys 0x14000000) & Global Reset */
#define SATURN_NE_BASE		0xb4000000UL
#define SATURN_GLB_BLK_RST	0xbc100028UL
#define GLB_RST_NE_MASK		(BIT(0) | BIT(1) | BIT(2) | BIT(3) | \
				 BIT(5) | BIT(16) | BIT(26))

/* Offsets within SATURN_NE_BASE */
#define L2FE_PPB_PORT_EN0	0x1114
#define L2FE_PPB_PORT_EN1	0x1118
#define L2FE_ILPB_ACCESS	0x11e0
#define L2FE_ILPB_DATA4		0x11e4
#define L2FE_ILPB_DATA3		0x11e8
#define L2FE_ILPB_DATA2		0x11ec
#define L2FE_ILPB_DATA1		0x11f0
#define L2FE_ILPB_DATA0		0x11f4
#define L2FE_ELPB_ACCESS	0x1420
#define L2FE_ELPB_DATA		0x1424
#define L2FE_PLE_CTRL		0x1500
#define L2FE_ARB_CTRL		0x1600
#define L2FE_ARB_MAP_ACCESS	0x1650
#define L2FE_ARB_MAP_DATA	0x1654
#define L2FE_CLS_KEY_ACCESS	0x1b10
#define L2FE_CLS_KEY_DATA(n)	(0x1b44 - ((n) * 4))
#define L2FE_CLS_EGR_KEY_ACCESS	0x1b48
#define L2FE_CLS_EGR_KEY_DATA(n) (0x1b7c - ((n) * 4))
#define L2FE_CLS_FIB_ACCESS	0x1b80
#define L2FE_CLS_FIB_DATA(n)	(0x1b84 + ((n) * 4))
#define L2FE_CLS_EGR_FIB_ACCESS	0x1b98
#define L2FE_CLS_EGR_FIB_DATA(n) (0x1b9c + ((n) * 4))
#define L2FE_SPECPKT_ETHTYPE_ACCESS	0x1304
#define L2FE_SPECPKT_ETHTYPE_DATA	0x1308
#define L2FE_SPECPKT_ETHTYPE_SLOTS	32

#define SATURN_EPON_ARP_ETHERTYPE	0x0806U
#define SATURN_EPON_ARP_CLS_SLOT	0

/* EPON service VLAN provisioned through CTC OAM (hardware CLS slots). */
#define SATURN_EPON_VLAN_ENTRIES	16
#define SATURN_EPON_VLAN_US_SLOT	1
#define SATURN_EPON_VLAN_DS_SLOT	32

struct saturn_epon_vlan_entry {
	u16 old_tpid;
	u16 old_vid;
	u16 new_tpid;
	u16 new_vid;
};

struct saturn_epon_vlan_cfg {
	u8 mode;
	u16 def_tpid;
	u16 def_vid;
	u8 count;
	struct saturn_epon_vlan_entry entries[SATURN_EPON_VLAN_ENTRIES];
};

/* L2TM Egress Scheduler offsets (within SATURN_NE_BASE) */
#define L2TM_ES_PORT_EN		0x2300	/* bit 31: global en, bits 15:0: port en */
#define L2TM_ES_VOQ_EN_BASE	0x2304	/* stride 12 bytes per port */

#define NI_HV_GLB_INIT_DONE		0x4004
#define NI_HV_GLB_INTF_RST_CONFIG	0x4008
#define NI_HV_GLB_STATIC_CFG		0x400c
#define NI_HV_GLB_MAC_ADDR_CFG0		0x4010
#define NI_HV_GLB_MAC_ADDR_CFG1		0x4014
#define NI_HV_GLB_RXMUX_CFG		0x40a4
#define NI_HV_GLB_INTERNAL_PORT_ID_CFG	0x41c8
#define NI_HV_GLB_NIRX_L3FE_DEMUX0	0x41d8
#define NI_HV_GLB_NIRX_L3FE_DEMUX1	0x41dc
#define NI_HV_GLB_NIRX_L3FE_DEMUX2	0x41e0
#define NI_HV_GLB_NIRX_L3FE_DEMUX3	0x41e4
#define NI_HV_GLB_NIRX_L3FE_DEMUX4	0x41e8
#define NI_HV_GLB_NIRX_L3FE_DEMUX5	0x41ec
#define NI_HV_GLB_NIRX_L3FE_DEMUX6	0x41f0
#define NI_HV_GLB_NIRX_L3FE_DEMUX7	0x41f4
#define NI_HV_GLB_RX_PKT_LEN_CFG	0x4248

/* NI_HV_GLB_INTF_RST_CONFIG bits */
#define NI_RST_PCS_P5			BIT(15)
#define NI_RST_PCS_P6			BIT(16)
#define NI_RST_MAC_P5			BIT(17)
#define NI_RST_MAC_P6			BIT(18)

/* XGE MAC 0 / 1 offsets */
#define XGE0_OFF			0x4b80
#define XGE1_OFF			0x4c80
#define XGE_CMN_CFG			0x00
#define XGE_RX_CFG			0x04
#define XGE_TX_CFG			0x08
#define XGE_FRAME_LEN			0x0c
#define XGE_MISC_CFG			0x10
#define XGE_CMN_RX_RST			BIT(14)
#define XGE_CMN_TX_RST			BIT(15)

/* XFI 0 / 1 PCS offsets */
#define XFI0_OFF			0x5000
#define XFI1_OFF			0x5800
#define XFI_LINKSPDCTL_REG		0x000
#define XFI_PCS_RST_REG			0x00c
#define XFI_MODE_REG			0x05c	/* bit 0: 1=SGMII/HSGMII, 0=10G */
#define XFI_10G_STS_REG			0x280	/* bit 12: 10G link up */
#define XFI_SGMII_STS_REG		0x404	/* bit 2: SGMII/HSGMII link up */
#define XFI_SGMII_CFG_REG		0x45c

/* XFI 0 / 1 SerDes offsets */
#define XFI0_SERDES_OFF			0xc000
#define XFI1_SERDES_OFF			0xd000

/* L3QM offsets (within SATURN_NE_BASE) */
#define QM_CFG0				0x7104	/* bit 31: rx_en */
#define QM_CFG1				0x7108	/* bits 7:0: tx_cpu_en */
#define QM_CFG2				0x710c	/* NI/EPP enable */
#define QM_EQ_PROFILE0			0x7124
#define QM_DEST_PORT0_EQ_CFG		0x7144
#define QM_CFG0_EQ0			0x71a4
#define QM_CFG1_EQ0			0x71a8
#define QM_CFG2_EQ0			0x71ac
#define QM_CFG3_EQ0			0x71b0
#define QM_CPU_PUSH_RDY0		0x7324
#define QM_CPU_PUSH_PADDR0		0x7328
#define QM_EQ_CFG_LOAD			0x7364
#define QM_VOQ_EN0			0x7380
#define QM_CPU_EPP0_CFG			0x74cc
#define QM_CPU_EPP_FIFO_CFG_P0		0x74f0
#define QM_MAGIC_KEY			0x7648
#define QM_INIT_DONE			0x77a8	/* bit 30: qm_init_done */
#define QM_CPUEPP64_WRPTR0		0x8000
#define QM_CPUEPP64_RDPTR0		0x8100
#define QM_CPUEPP64_PADDR0		0x8200

/* DMA LSO offsets (within SATURN_NE_BASE) */
#define DMA_LSO_GLB_CTRL		0xa000
#define DMA_LSO_AXI_USER		0xa014
#define DMA_LSO_BUS_CFG0		0xa018
#define DMA_LSO_BUS_CFG1		0xa01c
#define DMA_LSO_BUS_CFG2		0xa020
#define DMA_LSO_BUS_CFG3		0xa024
#define DMA_LSO_VP0_CTRL		0xa100
#define DMA_LSO_VP0_TXQ_ACCESS		0xa104
#define DMA_LSO_VP0_TXQ_DATA1		0xa108
#define DMA_LSO_VP0_TXQ_DATA0		0xa10c
#define DMA_LSO_VP0_TXQ0_WPTR		0xa118
#define DMA_LSO_VP0_TXQ0_RPTR		0xa11c
#define DMA_LSO_GLB_TXDMA_EN		0xa900	/* bit 31: master TXDMA enable */
#define DMA_LSO_GLB_SSP_CTRL		0xad80	/* bits 14:0: AXI/TX enables */

/* Ring geometry */
#define TX_RING_ORDER			6	/* 2^6 = 64 descriptors */
#define TX_RING_SIZE			(1U << TX_RING_ORDER)
#define TX_RING_MASK			(TX_RING_SIZE - 1)
#define TX_SLOTS			(TX_RING_SIZE / 2)	/* 2 descs per pkt */
#define TX_HDR_SIZE			16
#define TX_BUF_SIZE			1600

#define RX_BUF_COUNT			128
#define RX_BUF_SIZE			2048
#define EPP_FIFO_BYTES			512	/* 128 x 4-byte descriptors */
#define EPP_VOQ_COUNT			8	/* CPU0 VOQs 0..7 */

#define SATURN_PORT_XFI1		6
#define SATURN_LDPID_CPU0		0x10
#define QM_CPU_EPP_INT_EN0		0x710c	/* bits 7:0: CPU0 EPP FIFO0..7 */
#define RX_POLL_NS			(250 * NSEC_PER_USEC)

struct ca_tx_desc {
	u32 buf_addr;
	u32 ctrl;
} __packed;

enum ca_xfi_mode {
	XFI_MODE_10G = 0,
	XFI_MODE_2G5 = 1,
	XFI_MODE_1G  = 2,
	XFI_MODE_MAX
};

static const char *ca_xfi_mode_name(enum ca_xfi_mode mode)
{
	switch (mode) {
	case XFI_MODE_10G:
		return "10GBASE-R";
	case XFI_MODE_2G5:
		return "2.5G HSGMII";
	default:
		return "1G SGMII";
	}
}

#define SATURN_EPON_ARB_MC_MAX	64
#define SATURN_EPON_ARB_MC_FIRST	4
#define SATURN_EPON_MCGID_MAX	256

struct saturn_epon_mcast_entry {
	bool valid;
	u8 mac[6];
	u16 vid;
	u64 ports;
	u16 mcgid;
};

struct saturn_epon_arb_mc_entry {
	bool valid;
	u8 dst;
	u8 refs;
};

struct ca_saturn_priv {
	struct net_device *wan;
	/* Atomic snapshot: GEM slot [7:0], T-CONT [11:8], VID [27:16]. */
	u32 wan_path;
	struct net_device *ndev;
	struct device *dev;
	void __iomem *ne;

	/* Coherent DMA rings & buffers (KSEG1 uncached on MIPS Taroko) */
	struct ca_tx_desc *tx_ring;
	dma_addr_t tx_ring_dma;
	u8 *tx_hdrs;
	dma_addr_t tx_hdrs_dma;
	u8 *tx_bufs;
	dma_addr_t tx_bufs_dma;
	u32 tx_wptr;
	u32 tx_slot;

	u32 *epp_fifo;
	dma_addr_t epp_fifo_dma;
	u8 *rx_pool;
	dma_addr_t rx_pool_dma;
	u32 rx_rdptr[EPP_VOQ_COUNT];

	struct napi_struct napi;
	struct hrtimer rx_timer;
	struct delayed_work link_work;
	spinlock_t tx_lock;
	int rx_irq;
	bool link_up;
	enum ca_xfi_mode xfi_mode;
	struct ca_saturn_mvl mvl;
	bool hw_inited;
	bool epon_arp_cls;
	bool gpon_untag_cls;
	u16 epon_pvid;
	u8 epon_vlan_port;
	struct saturn_epon_vlan_cfg epon_vlan[SATURN_EPON_VLAN_PORTS];
	struct saturn_epon_mcast_entry epon_mcast[SATURN_EPON_MCAST_MAX];
	struct saturn_epon_arb_mc_entry epon_arb_mc[SATURN_EPON_ARB_MC_MAX];
	u8 epon_mcgid_used[SATURN_EPON_MCGID_MAX];
	struct mutex epon_l2_lock;
	unsigned int down_ticks;
};

static inline u32 ne_rd(struct ca_saturn_priv *priv, u32 off)
{
	return readl(priv->ne + off);
}

static inline void ne_wr(struct ca_saturn_priv *priv, u32 off, u32 val)
{
	writel(val, priv->ne + off);
}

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
		dev_warn(priv->dev, "L3QM init_done not set (0x%08x)\n",
			 ne_rd(priv, QM_INIT_DONE));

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
		ne_wr(priv, QM_CPUEPP64_RDPTR0 + i * 4, wrp);
		priv->rx_rdptr[i] = wrp;
	}

	/* Enable NI/EPP paths */
	ne_wr(priv, QM_CFG2, 0x000000ffU);

	/* Refill EQ0 with RX_BUF_COUNT coherent 2048B buffers */
	for (i = 0; i < RX_BUF_COUNT; i++) {
		dma_addr_t paddr = priv->rx_pool_dma + i * RX_BUF_SIZE;

		if (!ca_saturn_l3qm_push_buf(priv, paddr, 0)) {
			dev_warn(priv->dev, "L3QM EQ0 push timeout at %u\n", i);
			break;
		}
	}

	/* Enable L3QM TX to CPU0 and L3QM RX */
	ne_wr(priv, QM_CFG1, 0x8666ff01U);
	ne_wr(priv, QM_CFG0, 0x80000000U);
}

static void ca_saturn_init_dma_lso_tx(struct ca_saturn_priv *priv)
{
	void __iomem *blk_rst = (void __iomem *)SATURN_GLB_BLK_RST;
	u32 rst;
	int i;

	/* Pulse dma_reset (bit 16 of GLOBAL_BLOCK_RESET), matching ca_ni_global_reset */
	rst = readl(blk_rst);
	writel(rst | BIT(16), blk_rst);
	udelay(1000);
	writel(rst & ~BIT(16), blk_rst);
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
	wmb();

	/* Indirect write TXQ0 base/depth (matching aal_ni_set_dma_lso_base_depth_addr) */
	ne_wr(priv, DMA_LSO_VP0_TXQ_DATA0,
	      ((u32)priv->tx_ring_dma & ~0xfU) | TX_RING_ORDER);
	ne_wr(priv, DMA_LSO_VP0_TXQ_DATA1, 0x00000000U);
	ne_wr(priv, DMA_LSO_VP0_TXQ_ACCESS, 0xc0000000U); /* write TXQ 0 */
	for (i = 0; i < 1000 && (ne_rd(priv, DMA_LSO_VP0_TXQ_ACCESS) & BIT(31)); i++)
		udelay(1);

	priv->tx_wptr = ne_rd(priv, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fffU;
	ne_wr(priv, DMA_LSO_VP0_TXQ0_WPTR, priv->tx_wptr);
	priv->tx_slot = 0;

	ne_wr(priv, DMA_LSO_VP0_CTRL, 0x000000ffU);
}

static void l2fe_tbl_wr(struct ca_saturn_priv *priv, u32 acc, u32 dat,
			u32 idx, u32 val)
{
	int i;

	ne_wr(priv, dat, val);
	ne_wr(priv, acc, 0xc0000000U | idx);
	for (i = 0; i < 1000 && (ne_rd(priv, acc) & BIT(31)); i++)
		udelay(1);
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
		while (ne_rd(priv, 0x2da0) & BIT(31))
			udelay(1);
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
		while (ne_rd(priv, 0x656c) & BIT(31))
			udelay(1);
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
		while (ne_rd(priv, 0x6588) & BIT(31))
			udelay(1);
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
		for (w = 0; w < 1000 && (ne_rd(priv, 0x3300U) & BIT(31)); w++)
			udelay(1);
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
		for (w = 0; w < 1000 && (ne_rd(priv, 0x3330U) & BIT(31)); w++)
			udelay(1);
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
	void __iomem *blk_rst = (void __iomem *)SATURN_GLB_BLK_RST;
	u32 rst;
	int i;

	/* Release NI, L2FE, L2TM, L3FE, TQM, DMA-LSO, and FBM resets */
	rst = readl(blk_rst);
	writel(rst & ~GLB_RST_NE_MASK, blk_rst);
	udelay(100);

	/* Wait for NI_HV init_done */
	for (i = 0; i < 10000; i++) {
		if (ne_rd(priv, NI_HV_GLB_INIT_DONE) & BIT(1))
			break;
		udelay(10);
	}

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
		while (ne_rd(priv, 0x155c) & BIT(31))
			udelay(1);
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
	 * with Ingress CLS range cls_start=0, cls_length=24 (DATA1 bits[20:7]) for
	 * hardware VLAN -> PON T-CONT/GEM forwarding (slots 0..21) and untagged
	 * MY_MAC/ARP CPU0 traps (slots 22..23).
	 */
	ne_wr(priv, L2FE_ILPB_DATA4, 0x00000000U);
	ne_wr(priv, L2FE_ILPB_DATA3, 0x00008001U);
	ne_wr(priv, L2FE_ILPB_DATA2, 0xc60088a8U);
	ne_wr(priv, L2FE_ILPB_DATA1, 0xe0a00c7bU);
	ne_wr(priv, L2FE_ILPB_DATA0, 0xe0800308U);
	ne_wr(priv, L2FE_ILPB_ACCESS, 0xc0000000U | SATURN_PORT_XFI1);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_ILPB_ACCESS) & BIT(31)); i++)
		udelay(1);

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
		for (w = 0; w < 1000 && (ne_rd(priv, L2FE_CLS_KEY_ACCESS) & BIT(31)); w++)
			udelay(1);

		for (w = 0; w < 5; w++)
			ne_wr(priv, L2FE_CLS_FIB_DATA(w), 0);
		ne_wr(priv, L2FE_CLS_FIB_ACCESS, BIT(31) | BIT(30) | i);
		for (w = 0; w < 1000 && (ne_rd(priv, L2FE_CLS_FIB_ACCESS) & BIT(31)); w++)
			udelay(1);
	}

	ca_saturn_init_l2tm(priv);
	ca_saturn_init_l3te(priv);
	ca_saturn_init_l3fe(priv);
}

static int ca_saturn_cls_prog_mymac(struct ca_saturn_priv *priv, u8 idx,
				    const u8 *mac);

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

	if (priv->gpon_untag_cls)
		ca_saturn_cls_prog_mymac(priv, SATURN_GPON_MYMAC_CLS_SLOT, mac);
}

static void ca_saturn_hw_init(struct ca_saturn_priv *priv)
{
	if (!priv->hw_inited) {
		ca_saturn_init_ni_l2fe(priv);
		ca_saturn_init_l3qm_rx(priv);
		ca_saturn_init_dma_lso_tx(priv);
		ca_saturn_xfi_init(priv, XFI_MODE_10G);
		priv->hw_inited = true;
	} else {
		/* Re-enable DMA-LSO TX, L3QM RX, and XGE1 MAC without corrupting EQ0 */
		ne_wr(priv, DMA_LSO_VP0_CTRL, 0x000000ffU);
		ne_wr(priv, QM_CFG0, 0x80000000U);
		ne_wr(priv, XGE1_OFF + XGE_RX_CFG, 0x00001aa3U);
		ne_wr(priv, XGE1_OFF + XGE_TX_CFG, 0x00000001U);
		ne_wr(priv, XGE1_OFF + XGE_CMN_CFG, 0x00000014U);
	}

	ca_saturn_set_mac_addr(priv, priv->ndev->dev_addr);
}

static void ca_saturn_link_poll(struct work_struct *work)
{
	struct ca_saturn_priv *priv =
		container_of(work, struct ca_saturn_priv, link_work.work);
	bool up;

	if (priv->mvl.present) {
		struct ca_mvl_status st;

		if (!priv->mvl.fw_loaded) {
			if (priv->down_ticks == 0)
				ca_saturn_mvl_bringup(priv->dev, &priv->mvl);
			priv->down_ticks = (priv->down_ticks + 1) % 5;
		}
		if (priv->mvl.fw_loaded &&
		    !ca_saturn_mvl_read_status(&priv->mvl, &st) &&
		    st.link_up) {
			up = true;
			priv->mvl.speed_mbps = st.speed_mbps;
			priv->mvl.full_duplex = st.full_duplex;
			if (!priv->link_up || !priv->mvl.usxgmii_synced ||
			    st.usxgmii_code != priv->mvl.active_code)
				ca_saturn_usxgmii_sw_an(priv->dev, priv->ne,
							&priv->mvl,
							st.usxgmii_code);
		} else {
			up = false;
			priv->mvl.usxgmii_synced = false;
			priv->mvl.speed_mbps = -1;
		}
	} else {
		up = ca_saturn_xfi_link_up(priv);
		if (up) {
			priv->down_ticks = 0;
		} else {
			priv->down_ticks++;
			if (priv->down_ticks >= 3) {
				enum ca_xfi_mode next = (priv->xfi_mode + 1) % XFI_MODE_MAX;

				priv->down_ticks = 0;
				ca_saturn_xfi_init(priv, next);
				up = ca_saturn_xfi_link_up(priv);
				netdev_info(priv->ndev,
					    "XFI1 auto-switch to %s (mode=0x%x link=%s)\n",
					    ca_xfi_mode_name(priv->xfi_mode),
					    ne_rd(priv, XFI1_OFF + XFI_MODE_REG),
					    up ? "UP" : "DOWN");
			}
		}
	}

	if (up != priv->link_up) {
		priv->link_up = up;
		if (up) {
			netif_carrier_on(priv->ndev);
			if (priv->mvl.present)
				netdev_info(priv->ndev,
					    "Link is Up (88X3310 USXGMII %d Mbps/%s)\n",
					    priv->mvl.speed_mbps,
					    priv->mvl.full_duplex ? "Full" : "Half");
			else
				netdev_info(priv->ndev, "Link is Up (XFI1 Port 6 %s)\n",
					    ca_xfi_mode_name(priv->xfi_mode));
		} else {
			netif_carrier_off(priv->ndev);
			netdev_info(priv->ndev, "Link is Down\n");
		}
	}

	if (netif_running(priv->ndev))
		schedule_delayed_work(&priv->link_work, HZ);
}

static void ca_saturn_rx_irq_enable(struct ca_saturn_priv *priv, bool enable)
{
	u32 val = ne_rd(priv, QM_CPU_EPP_INT_EN0);

	if (enable)
		val |= 0x000000ffU;
	else
		val &= ~0x000000ffU;
	ne_wr(priv, QM_CPU_EPP_INT_EN0, val);
}

static irqreturn_t ca_saturn_rx_irq(int irq, void *dev_id)
{
	struct ca_saturn_priv *priv = dev_id;

	ca_saturn_rx_irq_enable(priv, false);
	if (likely(napi_schedule_prep(&priv->napi)))
		__napi_schedule(&priv->napi);
	return IRQ_HANDLED;
}

/* PDC marks the dedicated WAN GEM with a different source than OMCC.
 * Only accept single-tagged PPPoE for the provisioned service. Never
 * fall through to the management interface, even when pppd is stopped.
 */
static bool saturn_wan_frame(const u8 *frame, u32 len, u32 path)
{
	const struct vlan_ethhdr *vh = (const void *)frame;

	return path && len >= VLAN_ETH_HLEN &&
	       vh->h_vlan_proto == htons(ETH_P_8021Q) &&
	       (ntohs(vh->h_vlan_TCI) & VLAN_VID_MASK) == (path >> 16) &&
	       (vh->h_vlan_encapsulated_proto == htons(ETH_P_PPP_DISC) ||
		vh->h_vlan_encapsulated_proto == htons(ETH_P_PPP_SES));
}

/*
 * EPON tag/trunk mode programs the L2FE PVID on Port 6, which tags
 * untagged LAN ingress frames in hardware.  Frames redirected to CPU0
 * by the ingress CLS ARP trap therefore arrive with the PVID 802.1Q
 * header even though the management interface has no VLAN subinterface;
 * the stack would mark them PACKET_OTHERHOST and drop them, so ARP
 * replies stop.  Match exactly those frames so RX can strip the tag.
 */
static bool ca_saturn_epon_pvid_tagged(const u8 *frame, u32 len, u16 pvid)
{
	u16 tci;

	if (!pvid || len < VLAN_ETH_HLEN)
		return false;
	if (frame[12] != (ETH_P_8021Q >> 8) || frame[13] != (ETH_P_8021Q & 0xff))
		return false;
	tci = ((u16)frame[14] << 8) | frame[15];
	return (tci & VLAN_VID_MASK) == pvid;
}

static int ca_saturn_rx_poll(struct napi_struct *napi, int budget)
{
	struct ca_saturn_priv *priv =
		container_of(napi, struct ca_saturn_priv, napi);
	struct net_device *ndev = priv->ndev;
	int work_done = 0;
	u32 voq;

	for (voq = 0; voq < EPP_VOQ_COUNT && work_done < budget; voq++) {
		u32 wrptr = ne_rd(priv, QM_CPUEPP64_WRPTR0 + voq * 4) & 0x00ffffffU;
		u32 rdptr = priv->rx_rdptr[voq];
		u32 *fifo = priv->epp_fifo + voq * (EPP_FIFO_BYTES / 4);

		while (work_done < budget && rdptr != wrptr) {
			u32 desc = READ_ONCE(fifo[rdptr / 4]);
			dma_addr_t paddr = desc & ~0x7fU;
			u32 eqid = desc & 0xfU;
			u32 offset_in_pool;
			u8 *buf;
			u32 hdr0, hdr1, pkt_len, hdr_bytes;
			struct sk_buff *skb;

			rdptr += 4;
			if (rdptr >= EPP_FIFO_BYTES)
				rdptr = 0;

			if (paddr < priv->rx_pool_dma ||
			    paddr >= priv->rx_pool_dma + RX_BUF_COUNT * RX_BUF_SIZE) {
				ndev->stats.rx_errors++;
				work_done++;
				continue;
			}

			offset_in_pool = (u32)(paddr - priv->rx_pool_dma);
			buf = priv->rx_pool + offset_in_pool;
			rmb();

			/* L3QM writes HEADER_A in big-endian word order into DDR */
			hdr0 = be32_to_cpu(*(const __be32 *)(buf + 0));
			hdr1 = be32_to_cpu(*(const __be32 *)(buf + 4));
			pkt_len = (hdr1 >> 15) & 0x3fffU;

			/*
			 * 8-byte HEADER_CPU follows HEADER_A when header_type==2 (CPU)
			 * in hdr1 bits[31:30] or bit 31 of hdr0 is set.
			 */
			if ((hdr0 & BIT(31)) || ((hdr1 >> 30) == 2)) {
				hdr_bytes = 16;
				if (pkt_len >= 8)
					pkt_len -= 8;
			} else {
				hdr_bytes = 8;
			}

			/* L2FE/XGE already stripped FCS; pkt_len is the exact Ethernet frame size */
			if (pkt_len >= ETH_HLEN && pkt_len <= RX_BUF_SIZE - hdr_bytes) {
				u32 copy_len = pkt_len;
				u8 lspid = (hdr1 >> 9) & 0x3fU;
				u8 cos = hdr1 & 0x7U;
				bool vlan_strip = false;

				struct net_device *rx = ndev;
				const u8 *frame = buf + hdr_bytes;

				/* Port 24 can also deliver EPON slow protocols while
				 * ponwan exists without a configured GPON service.
				 */
				if (ca_saturn_pon_rx_pkt(frame, copy_len, lspid, cos))
					goto recycle;
				if (lspid == SATURN_WAN_LSPID && READ_ONCE(priv->wan)) {
					rx = priv->wan;
					if (!netif_running(rx) ||
					    !saturn_wan_frame(frame, copy_len, READ_ONCE(priv->wan_path)))
						goto recycle;
					copy_len -= VLAN_HLEN;
					vlan_strip = true;
				} else if (ca_saturn_epon_pvid_tagged(frame, copy_len,
								      READ_ONCE(priv->epon_pvid))) {
					copy_len -= VLAN_HLEN;
					vlan_strip = true;
				}
				skb = netdev_alloc_skb_ip_align(rx, copy_len);
				if (skb) {
					if (vlan_strip) {
						skb_put_data(skb, frame, 2 * ETH_ALEN);
						skb_put_data(skb, frame + 2 * ETH_ALEN + VLAN_HLEN,
							     copy_len - 2 * ETH_ALEN);
					} else {
						skb_put_data(skb, frame, copy_len);
					}
					skb->protocol = eth_type_trans(skb, rx);
					rx->stats.rx_packets++;
					rx->stats.rx_bytes += copy_len;
					napi_gro_receive(napi, skb);
				} else {
					rx->stats.rx_dropped++;
				}
			} else {
				ndev->stats.rx_errors++;
			}

recycle:
			/* Return buffer to L3QM EQ0 */
			ca_saturn_l3qm_push_buf(priv, paddr, eqid);
			work_done++;
		}

		if (rdptr != priv->rx_rdptr[voq]) {
			priv->rx_rdptr[voq] = rdptr;
			ne_wr(priv, QM_CPUEPP64_RDPTR0 + voq * 4, rdptr);
		}
	}

	if (work_done < budget) {
		napi_complete_done(napi, work_done);
		if (netif_running(ndev)) {
			if (priv->rx_irq > 0) {
				bool pending = false;

				ca_saturn_rx_irq_enable(priv, true);
				/* Catch packets that arrived during unmask window */
				for (voq = 0; voq < EPP_VOQ_COUNT; voq++) {
					u32 wrp = ne_rd(priv, QM_CPUEPP64_WRPTR0 + voq * 4) & 0x00ffffffU;

					if (wrp != priv->rx_rdptr[voq]) {
						pending = true;
						break;
					}
				}
				if (pending && napi_schedule_prep(napi)) {
					ca_saturn_rx_irq_enable(priv, false);
					__napi_schedule(napi);
				}
			} else {
				hrtimer_start(&priv->rx_timer,
					      ns_to_ktime(RX_POLL_NS),
					      HRTIMER_MODE_REL);
			}
		}
	}

	return work_done;
}

static enum hrtimer_restart ca_saturn_rx_timer(struct hrtimer *t)
{
	struct ca_saturn_priv *priv =
		container_of(t, struct ca_saturn_priv, rx_timer);
	u32 voq;

	if (!netif_running(priv->ndev))
		return HRTIMER_NORESTART;

	for (voq = 0; voq < EPP_VOQ_COUNT; voq++) {
		u32 wrptr = ne_rd(priv, QM_CPUEPP64_WRPTR0 + voq * 4) & 0x00ffffffU;

		if (wrptr != priv->rx_rdptr[voq]) {
			napi_schedule(&priv->napi);
			return HRTIMER_NORESTART;
		}
	}

	hrtimer_forward_now(t, ns_to_ktime(RX_POLL_NS));
	return HRTIMER_RESTART;
}

static netdev_tx_t ca_saturn_start_xmit(struct sk_buff *skb,
					struct net_device *ndev)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	unsigned long flags;
	u32 rptr, wptr, free_descs, len, slot;
	u32 *hdr;
	u8 *buf;
	dma_addr_t hdr_dma, buf_dma;
	struct ca_tx_desc *d0, *d1;

	if (skb->len > TX_BUF_SIZE) {
		dev_kfree_skb_any(skb);
		ndev->stats.tx_dropped++;
		return NETDEV_TX_OK;
	}

	spin_lock_irqsave(&priv->tx_lock, flags);

	rptr = ne_rd(priv, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fffU;
	wptr = priv->tx_wptr;
	free_descs = (rptr + TX_RING_SIZE - 1 - wptr) & TX_RING_MASK;
	if (free_descs < 2) {
		spin_unlock_irqrestore(&priv->tx_lock, flags);
		ndev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	slot = priv->tx_slot;
	priv->tx_slot = (slot + 1) % TX_SLOTS;

	hdr = (u32 *)(priv->tx_hdrs + slot * TX_HDR_SIZE);
	hdr_dma = priv->tx_hdrs_dma + slot * TX_HDR_SIZE;
	buf = priv->tx_bufs + slot * TX_BUF_SIZE;
	buf_dma = priv->tx_bufs_dma + slot * TX_BUF_SIZE;

	len = skb->len;
	skb_copy_and_csum_dev(skb, buf);
	if (len < ETH_ZLEN) {
		memset(buf + len, 0, ETH_ZLEN - len);
		len = ETH_ZLEN;
	}

	/*
	 * 16-byte TX header (matching stock Saturn 4.14 DMA_LSO):
	 *   word0: LSO_PARA_WORD0 = 0x002505ea (MTU 1514)
	 *   word1: LSO_PARA_WORD1 = BIT(16) | len (pkt_len_valid + len)
	 *   word2: HEADER_A[31:0] = 0
	 *   word3: HEADER_A[63:32]: fe_bypass=1 (BIT 29),
	 *          pkt_size=len (28:15), lspid=CPU0 (14:9), ldpid=Port6 (8:3)
	 */
	hdr[0] = 0x002505eaU;
	hdr[1] = BIT(16) | (len & 0xffffU);
	hdr[2] = 0;
	hdr[3] = BIT(29) | ((len & 0x3fffU) << 15) |
		 ((SATURN_LDPID_CPU0 & 0x3fU) << 9) |
		 ((SATURN_PORT_XFI1 & 0x3fU) << 3);

	d0 = &priv->tx_ring[wptr & TX_RING_MASK];
	d0->buf_addr = (u32)hdr_dma;
	d0->ctrl = 0x41000000U | (TX_HDR_SIZE << 8);
	wptr = (wptr + 1) & TX_RING_MASK;

	d1 = &priv->tx_ring[wptr & TX_RING_MASK];
	d1->buf_addr = (u32)buf_dma;
	d1->ctrl = 0x20000000U | ((len & 0xffffU) << 8);
	wptr = (wptr + 1) & TX_RING_MASK;

	wmb();
	priv->tx_wptr = wptr;
	ne_wr(priv, DMA_LSO_VP0_TXQ0_WPTR, wptr);

	ndev->stats.tx_packets++;
	ndev->stats.tx_bytes += skb->len;
	spin_unlock_irqrestore(&priv->tx_lock, flags);

	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

#if IS_ENABLED(CONFIG_CA_SATURN_PON)
int ca_saturn_eth_tx_pon_dpid(struct net_device *ndev, const u8 *data, u32 len,
			      u8 ldpid, u8 cos, u16 pol_id)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	unsigned long flags;
	u32 rptr, wptr, free_descs, slot, pad_len;
	u32 *hdr;
	u8 *buf;
	dma_addr_t hdr_dma, buf_dma;
	struct ca_tx_desc *d0, *d1;

	if (!priv->hw_inited || len == 0 || len > TX_BUF_SIZE)
		return -EINVAL;

	spin_lock_irqsave(&priv->tx_lock, flags);

	rptr = ne_rd(priv, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fffU;
	wptr = priv->tx_wptr;
	free_descs = (rptr + TX_RING_SIZE - 1 - wptr) & TX_RING_MASK;
	if (free_descs < 2) {
		spin_unlock_irqrestore(&priv->tx_lock, flags);
		return -EBUSY;
	}

	slot = priv->tx_slot;
	priv->tx_slot = (slot + 1) % TX_SLOTS;

	hdr = (u32 *)(priv->tx_hdrs + slot * TX_HDR_SIZE);
	hdr_dma = priv->tx_hdrs_dma + slot * TX_HDR_SIZE;
	buf = priv->tx_bufs + slot * TX_BUF_SIZE;
	buf_dma = priv->tx_bufs_dma + slot * TX_BUF_SIZE;

	memcpy(buf, data, len);
	pad_len = len;
	if (pad_len < ETH_ZLEN) {
		memset(buf + pad_len, 0, ETH_ZLEN - pad_len);
		pad_len = ETH_ZLEN;
	}

	/* Route via DMA-LSO bypass directly to PON (ldpid, cos, pol_id) */
	hdr[0] = 0x002505eaU;
	hdr[1] = BIT(16) | (pad_len & 0xffffU);
	hdr[2] = pol_id ? (BIT(16) | ((u32)(pol_id & 0x1ffU) << 18)) : 0U;
	hdr[3] = BIT(29) | ((pad_len & 0x3fffU) << 15) |
		 ((SATURN_LDPID_CPU0 & 0x3fU) << 9) |
		 ((ldpid & 0x3fU) << 3) | (cos & 0x7U);

	d0 = &priv->tx_ring[wptr & TX_RING_MASK];
	d0->buf_addr = (u32)hdr_dma;
	d0->ctrl = 0x41000000U | (TX_HDR_SIZE << 8);
	wptr = (wptr + 1) & TX_RING_MASK;

	d1 = &priv->tx_ring[wptr & TX_RING_MASK];
	d1->buf_addr = (u32)buf_dma;
	d1->ctrl = 0x20000000U | ((pad_len & 0xffffU) << 8);
	wptr = (wptr + 1) & TX_RING_MASK;

	wmb();
	priv->tx_wptr = wptr;
	ne_wr(priv, DMA_LSO_VP0_TXQ0_WPTR, wptr);
	spin_unlock_irqrestore(&priv->tx_lock, flags);
	return 0;
}

int ca_saturn_eth_tx_pon(struct net_device *ndev, const u8 *data, u32 len,
			 u8 cos, u16 pol_id)
{
	return ca_saturn_eth_tx_pon_dpid(ndev, data, len, 7, cos, pol_id);
}

/* Direct, non-clearing configuration registers only. A configured profile
 * is not evidence of a flow hit. Do not touch the indirect table selectors.
 */
ssize_t ca_saturn_eth_l3fe_status(struct net_device *ndev, char *buf)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u32 path = READ_ONCE(priv->wan_path);
	int len, i;

	if (!READ_ONCE(priv->hw_inited))
		return -ENODEV;
	len = sysfs_emit(buf, "ponwan=%s gem_slot=%u tcont=%u vid=%u hw_nat=0\n",
			 path ? "cpu" : "inactive", path & 0xff, (path >> 8) & 15, path >> 16);
	len += sysfs_emit_at(buf, len, "stg0=%08x pppoe_cfg=%08x ppp_protocols=%08x\n",
			     ne_rd(priv, 0x3380), ne_rd(priv, 0x3500), ne_rd(priv, 0x3504));
	len += sysfs_emit_at(buf, len, "hl_size_mode=%u hl_age=%08x hl_check=%08x hl_ctrl=%08x\n",
			     ne_rd(priv, 0x3d00) & 1, ne_rd(priv, 0x3e60),
			     ne_rd(priv, 0x3e84), ne_rd(priv, 0x3e88));
	/* aal_hashlite_action_group_get: two banks, 14 profiles each. */
	for (i = 0; i < 14; i++) {
		u32 lo = ne_rd(priv, 0x3dac + 4 * i) & 0xffffff;
		u32 hi = ne_rd(priv, 0x3de4 + 4 * i) & 0xffffff;

		if (lo || hi)
			len += sysfs_emit_at(buf, len, "hashlite[%d]=%06x/%06x\n", i, lo, hi);
	}
	return len;
}

#define HL_ACCESS 0x3e64
#define HL_DATA(i) (0x3e7c - 4 * (i))
#define HL_TEST_INDEX 1023

#define L3E_ACCESS 0x3000
#define L3E_DATA(i) (0x300c - 4 * (i))
#define L3E_TEST_ID 63
#define LPB_INDEX_ACCESS 0x33b8
#define LPB_INDEX_DATA 0x33bc

static int saturn_table_idle(struct ca_saturn_priv *priv, u32 reg)
{
	u32 val;

	return readl_poll_timeout(priv->ne + reg, val, !(val & BIT(31)), 1, 1000);
}

/* Keep indirect reads separate from the regular l3fe status path.
 * The caller serializes access with reg_rw and the self-tests.
 */
ssize_t ca_saturn_eth_ingress_status(struct net_device *ndev, char *buf)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int i, len = 0, ret;
	u64 ports[4] = {};

	if (!READ_ONCE(priv->hw_inited))
		return -ENODEV;
	/* ca_ni_virtual_instance_alloc gets dma_l3fe from the high byte
	 * of NI_HV_GLB_INTERNAL_PORT_ID_CFG. Only VP0 has a TX ring here.
	 */
	len = sysfs_emit(buf, "dma_l3fe_mask=%02x tx_vp=0 lpb_idx_mode=%u\n",
			 ne_rd(priv, NI_HV_GLB_INTERNAL_PORT_ID_CFG) >> 24,
			 ne_rd(priv, 0x3380) & 1);
	if (!(ne_rd(priv, 0x3380) & 1))
		return len;
	ret = saturn_table_idle(priv, LPB_INDEX_ACCESS);
	if (ret)
		return ret;
	for (i = 0; i < 64; i++) {
		ne_wr(priv, LPB_INDEX_ACCESS, BIT(31) | i);
		ret = saturn_table_idle(priv, LPB_INDEX_ACCESS);
		if (ret)
			return ret;
		ports[ne_rd(priv, LPB_INDEX_DATA) & 3] |= BIT_ULL(i);
	}
	for (i = 0; i < 4; i++) {
		u32 ctrl = ne_rd(priv, 0x338c + 12 * i);
		u32 port = ne_rd(priv, 0x3390 + 12 * i);

		len += sysfs_emit_at(buf, len,
			"lpb[%d] inputs=%016llx lspid=%u default_ldpid=%u t1=%u t5=%u\n",
			i, ports[i], (port >> 24) & 63, (port >> 4) & 63,
			(ctrl >> 10) & 15, (ctrl >> 6) & 15);
	}
	return len;
}

static int saturn_l3e_io(struct ca_saturn_priv *priv, struct saturn_l3e_if *ifc,
			 unsigned int id, bool write)
{
	int ret, i;

	ret = saturn_table_idle(priv, L3E_ACCESS);
	if (ret)
		return ret;
	if (write)
		for (i = 0; i < 3; i++)
			ne_wr(priv, L3E_DATA(i), ifc->word[i]);
	ne_wr(priv, L3E_ACCESS, BIT(31) | (write ? BIT(30) : 0) | id);
	ret = saturn_table_idle(priv, L3E_ACCESS);
	if (!ret && !write)
		for (i = 0; i < 3; i++)
			ifc->word[i] = ne_rd(priv, L3E_DATA(i));
	return ret;
}

static int saturn_l3e_verify(struct ca_saturn_priv *priv, struct saturn_l3e_if *ifc,
			     unsigned int id)
{
	struct saturn_l3e_if got;
	int ret;

	ret = saturn_l3e_io(priv, ifc, id, true);
	if (!ret)
		ret = saturn_l3e_io(priv, &got, id, false);
	if (ret)
		return ret;
	return memcmp(&got, ifc, sizeof(got)) ? -EIO : 0;
}

/* No active classifier or hash action may reference this scratch slot. */
static int saturn_l3e_test(struct net_device *ndev)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	struct saturn_l3e_if saved, up, down;
	int ret;

	if (saturn_l3e_pack(&up, 0x1357, 111, 0, 32) ||
	    saturn_l3e_pack(&down, 0, 0, 0, 6))
		return -EINVAL;
	ret = saturn_l3e_io(priv, &saved, L3E_TEST_ID, false);
	if (ret)
		return ret;
	if (memchr_inv(&saved, 0, sizeof(saved)))
		return -EBUSY;
	ret = saturn_l3e_verify(priv, &up, L3E_TEST_ID);
	if (!ret)
		ret = saturn_l3e_verify(priv, &down, L3E_TEST_ID);
	if (saturn_l3e_verify(priv, &saved, L3E_TEST_ID)) {
		netdev_err(ndev, "L3 egress restore failed at slot %u\n", L3E_TEST_ID);
		return -EIO;
	}
	return ret;
}

/* The caller holds the PON mutex for the entire save/test/restore cycle.
 * Keep lookup disabled. None of these commands selects a live profile.
 */
static int saturn_hl_io(struct ca_saturn_priv *priv, u32 addr, u32 *words,
			unsigned int count, bool write)
{
	int ret;
	unsigned int i;

	ret = saturn_table_idle(priv, HL_ACCESS);
	if (ret)
		return ret;
	if (write)
		for (i = 0; i < count; i++)
			ne_wr(priv, HL_DATA(i), words[i]);
	ne_wr(priv, HL_ACCESS, BIT(31) | (write ? BIT(30) : 0) | addr);
	ret = saturn_table_idle(priv, HL_ACCESS);
	if (ret)
		return ret;
	if (!write)
		for (i = 0; i < count; i++)
			words[i] = ne_rd(priv, HL_DATA(i));
	return 0;
}

static int saturn_hl_verify(struct ca_saturn_priv *priv, u32 addr, u32 *words,
			    unsigned int count)
{
	u32 got[6];
	int ret;

	if (!count || count > ARRAY_SIZE(got))
		return -EINVAL;
	ret = saturn_hl_io(priv, addr, words, count, true);
	if (!ret)
		ret = saturn_hl_io(priv, addr, got, count, false);
	if (ret)
		return ret;
	return memcmp(words, got, count * sizeof(*got)) ? -EIO : 0;
}

/* Saturn ARB layout from ca-ne build 3ee9167d. Only the reserved L2
 * recirculation port is touched, never the PUC or CPU destination.
 */
static int saturn_port_io(struct ca_saturn_priv *priv, unsigned int port, u32 *word,
			  bool write)
{
	u32 access = port ? L2FE_ARB_MAP_ACCESS : L2FE_ELPB_ACCESS;
	u32 data = port ? L2FE_ARB_MAP_DATA : L2FE_ELPB_DATA;
	u32 index = 25 | (port == 2 ? BIT(7) : 0);
	u32 got;
	int ret;

	ret = saturn_table_idle(priv, access);
	if (ret)
		return ret;
	if (write) {
		ne_wr(priv, data, *word);
		ne_wr(priv, access, BIT(31) | BIT(30) | index);
		ret = saturn_table_idle(priv, access);
		if (ret)
			return ret;
	}
	ne_wr(priv, access, BIT(31) | index);
	ret = saturn_table_idle(priv, access);
	if (ret)
		return ret;
	got = ne_rd(priv, data);
	if (write && got != *word)
		return -EIO;
	*word = got;
	return 0;
}

static int saturn_pair_io(void *ctx, u32 addr, u32 *words, unsigned int count, int write)
{
	if (addr >= SATURN_HL_DIRECT) {
		struct ca_saturn_priv *priv = ctx;
		u32 reg = addr - SATURN_HL_DIRECT;
		u32 got;

		if (count != 1)
			return -EINVAL;
		switch (reg) {
		case SATURN_HL_DEFAULT(14):
		case SATURN_HL_DEFAULT(15):
		case SATURN_HL_HIT(12):
		case SATURN_HL_HIT(13):
		case SATURN_HL_PROFILE(12):
		case SATURN_HL_PROFILE(13):
		case SATURN_HL_PROFILE(12) + 8:
		case SATURN_HL_PROFILE(13) + 8:
			break;
		default:
			return -EINVAL;
		}
		if (write)
			ne_wr(priv, reg, *words);
		got = ne_rd(priv, reg);
		if (write && got != *words)
			return -EIO;
		*words = got;
		return 0;
	}
	if (addr >= SATURN_PAIR_PORT) {
		if (count != 1 || addr - SATURN_PAIR_PORT > 2)
			return -EINVAL;
		return saturn_port_io(ctx, addr - SATURN_PAIR_PORT, words, write);
	}
	if (addr >= SATURN_PAIR_L3E) {
		struct saturn_l3e_if ifc;
		unsigned int id = addr - SATURN_PAIR_L3E;
		int ret;

		if (count != 3 || id > 63)
			return -EINVAL;
		if (write) {
			memcpy(ifc.word, words, sizeof(ifc));
			return saturn_l3e_verify(ctx, &ifc, id);
		}
		ret = saturn_l3e_io(ctx, &ifc, id, false);
		if (!ret)
			memcpy(words, ifc.word, sizeof(ifc));
		return ret;
	}
	if (write)
		return saturn_hl_verify(ctx, addr, words, count);
	return saturn_hl_io(ctx, addr, words, count, false);
}

static int saturn_pair_test(struct net_device *ndev, enum saturn_hl_test mode)
{
	bool routed = mode != SATURN_TEST_PAIR;
	static const struct saturn_hl_path path = {
		.hop = {
			{ { 2, 0, 0, 0, 0, 1 }, { 2, 0, 0, 0, 0, 2 }, 62 },
			{ { 2, 0, 0, 0, 0, 3 }, { 2, 0, 0, 0, 0, 4 }, 63 },
		},
		.vid = 111, .gem = 4, .tcont = 1, .ttl_cmd = 1, .pol_en = 1,
	};
	const struct saturn_nat4 ct = {
		.original = { 0xc0000201, 0xcb007109, 54321, 443 },
		.reply = { 0xcb007109, 0xc6336407, 443, 45678 },
		.sid = 0x1357, .proto = 6, .lan_port = routed ? 25 : 6, .wan_port = 24,
		.path = routed ? &path : NULL,
	};
	struct saturn_hl_pair pair = {};
	struct saturn_profile profile = {};
	void *ctx = netdev_priv(ndev);
	int ret;

	ret = saturn_pair_stage(&pair, &ct, saturn_pair_io, ctx);
	if (!ret && mode == SATURN_TEST_PROFILE)
		ret = saturn_profile_install(&profile, pair.mask, saturn_pair_io, ctx);
	if (saturn_profile_remove(&profile, saturn_pair_io, ctx)) {
		netdev_err(ndev, "HashLite profile restore failed at operation %u\n", profile.used);
		return -EUCLEAN;
	}
	if (saturn_pair_restore(&pair, saturn_pair_io, ctx)) {
		netdev_err(ndev, "HashLite pair restore failed at slots %u/%u\n",
			   pair.dir[0].index, pair.dir[1].index);
		return -EUCLEAN;
	}
	return ret;
}

int ca_saturn_eth_hl_test(struct net_device *ndev, enum saturn_hl_test mode)
{
	const struct saturn_hl_flow flow = {
		.src = { 0xc0000201 }, .dst = { 0xcb007109 },
		.sport = 54321, .dport = 443, .proto = 6, .lspid = 24, .sid = 0x1357,
	};
	const struct saturn_hl_tuple4 in = { flow.src[0], flow.dst[0], flow.sport, flow.dport };
	const struct saturn_hl_tuple4 out = { flow.src[0], 0xc6336407, flow.sport, 8443 };
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	struct saturn_hl_action saved, test;
	struct saturn_hl_key key;
	struct saturn_hl_match m;
	u32 tags[16], ages[2], orig[2], zero = 0;
	u32 index = HL_TEST_INDEX, row = 0;
	bool age_dirty = false, key_dirty = false;
	int i, ret, slot, restore = 0;

	if (!READ_ONCE(priv->hw_inited))
		return -ENODEV;
	if (ne_rd(priv, 0x3380) != 0x000c7c7f || ne_rd(priv, 0x3d00) ||
	    ne_rd(priv, 0x3e60) || ne_rd(priv, 0x3e88))
		return -EBUSY;
	for (i = 0; i < 28; i++)
		if (ne_rd(priv, 0x3dac + i * 4) & 0xffffff)
			return -EBUSY;

	if (mode == SATURN_TEST_PAIR || mode == SATURN_TEST_PATH || mode == SATURN_TEST_PROFILE) {
		if (READ_ONCE(priv->wan_path))
			return -EBUSY;
		return saturn_pair_test(ndev, mode);
	}
	if (mode == SATURN_TEST_EGRESS)
		return saturn_l3e_test(ndev);
	if (mode == SATURN_TEST_ENTRY) {
		if (saturn_hl_make_key(&key, &flow))
			return -EINVAL;
		m = saturn_hl_match_key(&key);
		if (m.tag != 0x5faf57be || m.selector != 0xefc2)
			return -EIO;
		row = saturn_hl_row(m.selector);
		for (i = 0; i < 16; i++) {
			ret = saturn_hl_io(priv, 0x1000 + row * 16 + i, &tags[i], 1, false);
			if (ret)
				return ret;
		}
		slot = saturn_hl_find_slot(tags, m.tag);
		if (slot < 0)
			return -EBUSY;
		index = row * 16 + slot;
		ret = saturn_hl_io(priv, 0x6000 + row, orig, 2, false);
		if (ret)
			return ret;
		if (orig[0] || orig[1])
			return -EBUSY;
		memcpy(ages, orig, sizeof(ages));
		if (saturn_hl_age_update(ages, slot, 7))
			return -EINVAL;
	} else {
		ret = saturn_hl_io(priv, 0x1000 + index, tags, 1, false);
		if (ret || tags[0])
			return ret ? ret : -EBUSY;
	}
	for (i = 0; i < 2; i++) {
		ret = saturn_hl_io(priv, 0x3000 + index + i * 1024,
				   saved.word + i * 6, 6, false);
		if (ret)
			return ret;
	}

	saturn_hl_nat4(&test, &in, &out);
	for (i = 0; i < 2; i++) {
		ret = saturn_hl_verify(priv, 0x3000 + index + i * 1024,
				       test.word + i * 6, 6);
		if (ret)
			goto undo;
	}
	if (mode == SATURN_TEST_ENTRY) {
		key_dirty = true;
		ret = saturn_hl_verify(priv, 0x1000 + index, &m.tag, 1);
		if (ret)
			goto undo;
		age_dirty = true;
		ret = saturn_hl_verify(priv, 0x6000 + row, ages, 2);
	}
undo:
	/* A timeout may have happened after a write reached SRAM. */
	if (age_dirty && saturn_hl_verify(priv, 0x6000 + row, orig, 2))
		restore = -EIO;
	if (key_dirty && saturn_hl_verify(priv, 0x1000 + index, &zero, 1))
		restore = -EIO;
	for (i = 0; i < 2; i++)
		if (saturn_hl_verify(priv, 0x3000 + index + i * 1024,
				     saved.word + i * 6, 6))
			restore = -EIO;
	if (restore)
		netdev_err(ndev, "HashLite restore failed at slot %u\n", index);
	return restore ? restore : ret;
}

static netdev_tx_t saturn_wan_xmit(struct sk_buff *skb, struct net_device *wan)
{
	struct ca_saturn_priv *priv = *(struct ca_saturn_priv **)netdev_priv(wan);
	u32 path = READ_ONCE(priv->wan_path);
	unsigned int len = skb->len;
	u8 tcont = (path >> 8) & 15;
	int ret;

	if (!path || !netif_running(priv->ndev) || len < ETH_HLEN ||
	    (skb->protocol != htons(ETH_P_PPP_DISC) && skb->protocol != htons(ETH_P_PPP_SES)) ||
	    skb_linearize(skb) || __vlan_insert_tag(skb, htons(ETH_P_8021Q), path >> 16))
		goto drop;

	ret = ca_saturn_eth_tx_pon_dpid(priv->ndev, skb->data, skb->len,
				       0x20 + tcont - 1, 0, path & 0xff);
	if (ret)
		goto drop;
	wan->stats.tx_packets++;
	wan->stats.tx_bytes += len;
	dev_consume_skb_any(skb);
	return NETDEV_TX_OK;
drop:
	wan->stats.tx_dropped++;
	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

static const struct net_device_ops saturn_wan_ops = {
	.ndo_start_xmit = saturn_wan_xmit,
	.ndo_set_mac_address = eth_mac_addr,
	.ndo_validate_addr = eth_validate_addr,
};

void ca_saturn_eth_wan_path(struct net_device *ndev, u8 gem, u8 tc, u16 vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u32 path = gem ? ((u32)vid << 16) | (tc << 8) | gem : 0;

	if (!priv->wan || path == READ_ONCE(priv->wan_path))
		return;
	WRITE_ONCE(priv->wan_path, 0);
	netif_carrier_off(priv->wan);
	synchronize_net();
	if (path) {
		WRITE_ONCE(priv->wan_path, path);
		netif_carrier_on(priv->wan);
	}
}

static int saturn_wan_register(struct ca_saturn_priv *priv)
{
	struct net_device *wan = devm_alloc_etherdev(priv->dev, sizeof(priv));
	u8 addr[ETH_ALEN];
	int ret;

	if (!wan)
		return -ENOMEM;
	*(struct ca_saturn_priv **)netdev_priv(wan) = priv;
	SET_NETDEV_DEV(wan, priv->dev);
	strscpy(wan->name, "ponwan", IFNAMSIZ);
	wan->netdev_ops = &saturn_wan_ops;
	wan->needed_headroom = VLAN_HLEN;
	wan->max_mtu = ETH_DATA_LEN;
	ether_addr_copy(addr, priv->ndev->dev_addr);
	addr[0] |= 2;
	addr[5] ^= 1;
	eth_hw_addr_set(wan, addr);
	netif_carrier_off(wan);
	ret = register_netdev(wan);
	if (!ret)
		WRITE_ONCE(priv->wan, wan);
	return ret;
}

/*
 * Enable the L3FE/L2FE special-packet path used by 10G-EPON OAM.
 * PDC LLID0 frames (ldpid=6, lspid=0x18, fe_bypass=0) go through L3FE, where
 * slow-protocol OAM frames match this rule and are punted to CPU0; all other
 * frames continue to L2FE and its bridge defaults.
 */
static void ca_saturn_init_epon_spcl(struct ca_saturn_priv *priv)
{
	int i;

	/* aal_l3_specpkt_init + __special_packet_pon_init (epon_16b_hdr = 0) */
	ne_wr(priv, 0x3244, 0x0000fff1U);
	ne_wr(priv, 0x3218, 0x07399d26U);
	ne_wr(priv, 0x321c, 0x0000007fU);
	ne_wr(priv, 0x3298, 0x840013c4U);
	ne_wr(priv, 0x329c, 0x840113c4U);
	ne_wr(priv, 0x3230, 0x00aa8800U);
	ne_wr(priv, 0x3234, 0x00005800U);
	ne_wr(priv, 0x323c, 0xfffffa19U);
	ne_wr(priv, 0x3240, 0x00000000U);
	ne_wr(priv, 0x3244, 0x8902fff1U);
	ne_wr(priv, 0x3218, 0x07399f26U);

	/* L3 specpkt ctrl table entry 0x0a = 0x0a1c0004 */
	ne_wr(priv, 0x33c0, BIT(31) | 0x0aU);
	for (i = 0; i < 1000 && (ne_rd(priv, 0x33c0) & BIT(31)); i++)
		udelay(1);
	ne_wr(priv, 0x33c4, 0x0a1c0004U);
	ne_wr(priv, 0x33c0, BIT(31) | BIT(30) | 0x0aU);
	for (i = 0; i < 1000 && (ne_rd(priv, 0x33c0) & BIT(31)); i++)
		udelay(1);

	/* aal_l2_specpkt_init: clear bit 17 in 0x11cc */
	ne_wr(priv, 0x11cc, ne_rd(priv, 0x11cc) & ~BIT(17));
	ne_wr(priv, 0x1184, 0x25000000U);
	ne_wr(priv, 0x1188, 0x00000013U);
	ne_wr(priv, 0x118c, 0x0000fff0U);
	ne_wr(priv, 0x1190, 0x25000001U);
	ne_wr(priv, 0x1194, 0x00000013U);
	ne_wr(priv, 0x1198, 0x0000fff1U);
	/* L2 specpkt profile table entry 0x4c = 0x68000001 */
	l2fe_tbl_wr(priv, 0x130c, 0x1310, 0x4c, 0x68000001U);
}

/*
 * Find or allocate an L2 special-packet EtherType encode slot. The L2R CLS
 * key cannot carry a raw 16-bit EtherType; it stores a 5-bit index into the
 * 32-entry EtherType encode table at 0x1304/0x1308 instead.
 */
static int ca_saturn_epon_ethtype_get(struct ca_saturn_priv *priv, u16 ethertype)
{
	u32 v;
	int i, slot = -1;

	for (i = 0; i < L2FE_SPECPKT_ETHTYPE_SLOTS; i++) {
		int w;

		ne_wr(priv, L2FE_SPECPKT_ETHTYPE_ACCESS, BIT(31) | (u32)i);
		for (w = 0; w < 1000 &&
			    (ne_rd(priv, L2FE_SPECPKT_ETHTYPE_ACCESS) & BIT(31)); w++)
			udelay(1);
		if (w == 1000)
			return -ETIMEDOUT;
		v = ne_rd(priv, L2FE_SPECPKT_ETHTYPE_DATA);
		if (((v >> 5) & 0xffffU) == ethertype)
			return (int)(v & 0x1fU);
		if (((v >> 5) & 0xffffU) == 0 && slot < 0)
			slot = i;
	}
	if (slot < 0)
		return -ENOSPC;

	ne_wr(priv, L2FE_SPECPKT_ETHTYPE_DATA,
	       ((u32)ethertype << 5) | (u32)slot);
	ne_wr(priv, L2FE_SPECPKT_ETHTYPE_ACCESS,
	       BIT(31) | BIT(30) | (u32)slot);
	for (i = 0; i < 1000 &&
		    (ne_rd(priv, L2FE_SPECPKT_ETHTYPE_ACCESS) & BIT(31)); i++)
		udelay(1);
	return i == 1000 ? -ETIMEDOUT : slot;
}

static void ca_saturn_cls_clear_entry(struct ca_saturn_priv *priv, u8 idx);

/*
 * Redirect untagged ARP frames from Port 6 (LAN) to CPU0 so the Linux stack
 * can answer ARP for eth0 while the PLE default path keeps forwarding other
 * LAN traffic to the PON.
 */
static int ca_saturn_epon_arp_cls_add(struct ca_saturn_priv *priv)
{
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };
	int code, i;

	code = ca_saturn_epon_ethtype_get(priv, SATURN_EPON_ARP_ETHERTYPE);
	if (code < 0)
		return code;

	/* FIB slot 0: dpid=CPU0, permit/permit_vld, dpid_pri */
	f[1] = ((u32)(SATURN_LDPID_CPU0 >> 2) & 0xfU);
	f[2] = BIT(29) | (((u32)SATURN_LDPID_CPU0 & 0x3U) << 30) |
	       BIT(14) | BIT(13) | BIT(12) | (3U << 10);

	/*
	 * L2R 1st key: precedence=2, ethernet_type_vld=1, field control bits
	 * for an untagged EtherType-only match, encoded EtherType slot in
	 * k[7] bits[16:12], and the standard enabled key status.
	 */
	k[5] = 2U << 29;
	k[6] = (3U << 10) | (3U << 8) | (3U << 6) | (3U << 3) | BIT(1);
	k[7] = ((u32)code & 0x1fU) << 12;
	k[11] = BIT(31) | (1U << 28);
	k[12] = BIT(1);

	for (i = 0; i < 5; i++)
		ne_wr(priv, L2FE_CLS_FIB_DATA(i), f[i]);
	ne_wr(priv, L2FE_CLS_FIB_ACCESS,
	       BIT(31) | BIT(30) | SATURN_EPON_ARP_CLS_SLOT);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_FIB_ACCESS) & BIT(31)); i++)
		udelay(1);
	if (i == 1000)
		return -ETIMEDOUT;

	for (i = 0; i < 13; i++)
		ne_wr(priv, L2FE_CLS_KEY_DATA(i), k[i]);
	ne_wr(priv, L2FE_CLS_KEY_ACCESS,
	       BIT(31) | BIT(30) | SATURN_EPON_ARP_CLS_SLOT);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_KEY_ACCESS) & BIT(31)); i++)
		udelay(1);
	return i == 1000 ? -ETIMEDOUT : 0;
}

static void l2fe_ilpb_wr(struct ca_saturn_priv *priv, u8 port,
			u32 d4, u32 d3, u32 d2, u32 d1, u32 d0)
{
	int i;

	ne_wr(priv, L2FE_ILPB_DATA4, d4);
	ne_wr(priv, L2FE_ILPB_DATA3, d3);
	ne_wr(priv, L2FE_ILPB_DATA2, d2);
	ne_wr(priv, L2FE_ILPB_DATA1, d1);
	ne_wr(priv, L2FE_ILPB_DATA0, d0);
	ne_wr(priv, L2FE_ILPB_ACCESS, 0xc0000000U | port);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_ILPB_ACCESS) & BIT(31)); i++)
		udelay(1);
}

static void l2fe_ilpb_rd(struct ca_saturn_priv *priv, u8 port,
			u32 *d4, u32 *d3, u32 *d2, u32 *d1, u32 *d0)
{
	int i;

	ne_wr(priv, L2FE_ILPB_ACCESS, BIT(31) | port);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_ILPB_ACCESS) & BIT(31)); i++)
		udelay(1);
	*d4 = ne_rd(priv, L2FE_ILPB_DATA4);
	*d3 = ne_rd(priv, L2FE_ILPB_DATA3);
	*d2 = ne_rd(priv, L2FE_ILPB_DATA2);
	*d1 = ne_rd(priv, L2FE_ILPB_DATA1);
	*d0 = ne_rd(priv, L2FE_ILPB_DATA0);
}

static void ca_saturn_epon_vlan_pvid_apply(struct ca_saturn_priv *priv);
static int ca_saturn_epon_vlan_program(struct ca_saturn_priv *priv, u8 port);

static void ca_saturn_epon_l2fe_mcast_init(struct ca_saturn_priv *priv)
{
	u32 v;
	int i;

	/*
	 * aal_l2_vlan_init(): default VLAN membership masks, 2-tag insert
	 * count for logical ports 0..11, and L3FE L2-VLAN global enable.
	 */
	v = ne_rd(priv, 0x1508);
	ne_wr(priv, 0x1508, (v & ~0xffffU) | 0x81c8U);
	v = ne_rd(priv, 0x1510);
	ne_wr(priv, 0x1510, (v & ~0xffffU) | 0x81c8U);
	v = ne_rd(priv, 0x411c);
	ne_wr(priv, 0x411c, (v & ~0x00ffffffU) | 0x00aaaaaaU);
	v = ne_rd(priv, 0x30ac);
	ne_wr(priv, 0x30ac, v | BIT(31));

	/*
	 * aal_mcgid_alloc(): default flooding-domain replication vector for
	 * the four ARB FIB entries programmed in ca_saturn_init_ni_l2fe()
	 * (ports 3, 6, 16/CPU0, PON).
	 */
	ne_wr(priv, 0x4acc, 0x0000000fU);
	ne_wr(priv, 0x4ac8, 0x00000000U);
	ne_wr(priv, 0x4ac4, 0xc0000000U);
	for (i = 0; i < 1000 && (ne_rd(priv, 0x4ac4) & BIT(31)); i++)
		udelay(1);
}

void ca_saturn_eth_set_pon_bridge(struct net_device *ndev, bool enable, bool epon)
{
	static const u8 ds_ports[] = { 7, 24, 25 };
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u32 ilpb_d1 = (enable && epon) ? 0xa0a40c7bU : 0xe0a40c7bU;
	u32 us_ple = (enable && epon) ? 0x00001840U : 0x00000021U;
	int i, p;

	if (!priv->hw_inited)
		return;

	if (enable && epon) {
		ca_saturn_init_epon_spcl(priv);
		ca_saturn_epon_l2fe_mcast_init(priv);
		if (!priv->epon_arp_cls) {
			int ret = ca_saturn_epon_arp_cls_add(priv);

			if (ret) {
				netdev_warn(ndev, "L2FE EPON ARP trap setup failed (%d)\n",
					    ret);
			} else {
				priv->epon_arp_cls = true;
				netdev_info(ndev, "L2FE EPON ARP trap to CPU0 enabled\n");
			}
		}
	} else if (priv->epon_arp_cls) {
		ca_saturn_cls_clear_entry(priv, SATURN_EPON_ARP_CLS_SLOT);
		priv->epon_arp_cls = false;
	}

	/* Enable L2FE ELPB for Port 7 (PON) matching Port 6 */
	l2fe_tbl_wr(priv, L2FE_ELPB_ACCESS, L2FE_ELPB_DATA, 7, 0x001c0187U);

	/*
	 * Configure L2FE ILPB[7, 24, 25] (PON & L3FE WAN->L2FE ingress) with
	 * cls_start=32, cls_length=24 (isolated from Port 6 entries 0..23).
	 * For EPON, clear bit 30 of DATA1 to disable source-MAC learning on
	 * the PON ingress ports so unknown-unicast upstream frames keep using
	 * the PLE default forward instead of being switched back to the PON
	 * ingress port by a learned AC MAC entry.
	 */
	for (p = 0; p < ARRAY_SIZE(ds_ports); p++) {
		u8 port = ds_ports[p];

		l2fe_ilpb_wr(priv, port, 0x00000000U, 0x00008001U,
			     0xc60088a8U, ilpb_d1, 0xe0800308U);

		for (i = 0; i < 4; i++)
			l2fe_tbl_wr(priv, 0x154c, 0x1550, ((u32)port << 2) | i,
				    enable ? 0x0000180cU : 0x00000000U);
	}

	/*
	 * EPON logical LLID ports 32..63: L3FE keeps the PDC lspid unchanged
	 * (STG0 keep_lspid_unchange), so broadcast/multicast LLID frames (which
	 * map to internal LLID index 0x1f -> PDC lspid 0x3f) enter L2FE with
	 * lspid 32..63.  Configure their ILPB with the stock PON-LLID profile so
	 * VLAN tags are preserved and the STP/ILPB checks pass, and install the
	 * PLE default-forward redirect to Port 6 (XFI1) used by multicast/broadcast.
	 */
	if (epon) {
		for (p = 32; p < 64; p++) {
			l2fe_ilpb_wr(priv, (u8)p, 0x00000400U, 0x00000001U,
				     0x000088a8U, 0x80000000U, 0x00000008U);
			for (i = 0; i < 4; i++)
				l2fe_tbl_wr(priv, 0x154c, 0x1550, ((u32)p << 2) | i,
					    enable ? 0x0000180cU : 0x00000000U);
		}
	}

	/*
	 * Port 6 unknown traffic: EPON bridge forwards upstream to the PUC
	 * (ldpid 0x20, EPON LLID0), otherwise keep routing to CPU0.
	 */
	for (i = 0; i < 4; i++)
		l2fe_tbl_wr(priv, 0x154c, 0x1550, (SATURN_PORT_XFI1 << 2) | i,
			    us_ple);

	if (enable && epon) {
		/*
		 * Mode changes and service rule clears wipe the L2FE CLS
		 * slots; rebuild the saved EPON VLAN programming (which also
		 * reapplies the hardware PVID) instead of only the PVID.
		 */
		if (priv->epon_vlan_port)
			ca_saturn_epon_vlan_program(priv, priv->epon_vlan_port);
		else
			ca_saturn_epon_vlan_pvid_apply(priv);
	}

	netdev_info(ndev, "L2FE Port 7 (PON) <-> Port 6 (XFI1) bridge %s (%s)\n",
		    enable ? "ENABLED" : "DISABLED", epon ? "EPON" : "GPON");
}

/*
 * Program one L2FE Ingress CLS entry (1st short L2R key + FIB slot 0).
 * Bit positions verified against aal_l2_cls_l2r_1st_key_set,
 * aal_l2_cls_entry_status_set, and aal_l2_cls_fib_set in ca-ne.ko.
 */
static int ca_saturn_cls_write(struct ca_saturn_priv *priv, u8 idx,
			       const u32 k[13], const u32 f[5])
{
	int i;

	/* Write FIB before enabling the key */
	for (i = 0; i < 5; i++)
		ne_wr(priv, L2FE_CLS_FIB_DATA(i), f[i]);
	ne_wr(priv, L2FE_CLS_FIB_ACCESS, BIT(31) | BIT(30) | (idx & 0x7fU));
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_FIB_ACCESS) & BIT(31)); i++)
		udelay(1);
	if (i == 1000)
		return -ETIMEDOUT;

	for (i = 0; i < 13; i++)
		ne_wr(priv, L2FE_CLS_KEY_DATA(i), k[i]);
	ne_wr(priv, L2FE_CLS_KEY_ACCESS, BIT(31) | BIT(30) | (idx & 0x7fU));
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_KEY_ACCESS) & BIT(31)); i++)
		udelay(1);
	return i == 1000 ? -ETIMEDOUT : 0;
}

static int ca_saturn_cls_prog_mymac(struct ca_saturn_priv *priv, u8 idx,
				    const u8 *mac)
{
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };

	/*
	 * L2R 1st key: pri=3 (beats pri=1 untagged PON rule), exact MAC DA
	 * range match (mac_da_max == mac_da_min == eth0 MAC, k[6] bits[11:10]=2),
	 * ignore VID/802.1p/vlan_cnt/EtherType.
	 */
	k[5]  = 3U << 29;
	k[6]  = (2U << 10) | (3U << 8) | (3U << 6) | (3U << 3) | BIT(2) | BIT(1);
	k[8]  = (((u32)mac[4] << 8) | mac[5]) << 19;
	k[9]  = ((u32)mac[0] << 27) | ((u32)mac[1] << 19) |
		((u32)mac[2] << 11) | ((u32)mac[3] << 3) | ((u32)mac[4] >> 5);
	k[10] = ((((u32)mac[2] << 24) | ((u32)mac[3] << 16) |
		  ((u32)mac[4] << 8) | mac[5]) << 3) | ((u32)mac[0] >> 5);
	k[11] = BIT(31) | (1U << 28) | ((u32)mac[0] << 11) |
		((u32)mac[1] << 3) | ((u32)mac[2] >> 5);
	k[12] = BIT(1);

	f[1] = ((u32)(SATURN_LDPID_CPU0 >> 2) & 0xfU);
	f[2] = BIT(29) | (((u32)SATURN_LDPID_CPU0 & 0x3U) << 30) |
	       BIT(14) | BIT(13) | BIT(12) | (3U << 10);

	return ca_saturn_cls_write(priv, idx, k, f);
}

static int ca_saturn_cls_prog_untag_arp(struct ca_saturn_priv *priv, u8 idx)
{
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };
	int code;

	code = ca_saturn_epon_ethtype_get(priv, SATURN_EPON_ARP_ETHERTYPE);
	if (code < 0)
		return code;

	/* pri=3, vlan_cnt=0 (k[6] BIT1=0, k[7][18:17]=0) + ARP EtherType -> CPU0 */
	k[5]  = 3U << 29;
	k[6]  = (3U << 10) | (3U << 8) | (3U << 6) | (3U << 3);
	k[7]  = ((u32)code & 0x1fU) << 12;
	k[11] = BIT(31) | (1U << 28);
	k[12] = BIT(1);

	f[1] = ((u32)(SATURN_LDPID_CPU0 >> 2) & 0xfU);
	f[2] = BIT(29) | (((u32)SATURN_LDPID_CPU0 & 0x3U) << 30) |
	       BIT(14) | BIT(13) | BIT(12) | (3U << 10);

	return ca_saturn_cls_write(priv, idx, k, f);
}

static int ca_saturn_cls_prog_untag_push(struct ca_saturn_priv *priv, u8 idx,
					 u8 dpid, u8 gem_idx, u8 cos,
					 u16 new_vid)
{
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };

	/*
	 * L2R 1st key: pri=1 (below MY_MAC/ARP CPU0 traps at pri=3),
	 * vlan_cnt == 0 (k[6] BIT1=0, k[7][18:17]=0), ignore MAC/VID/EtherType.
	 */
	k[5]  = 1U << 29;
	k[6]  = (3U << 10) | (3U << 8) | (3U << 6) | (3U << 3) | BIT(2);
	k[11] = BIT(31) | (1U << 28);
	k[12] = BIT(1);

	/* FIB: PUSH C-TAG new_vid (top_vlan_cmd=1, top_vid_vld=1, top_sc_ind=0) */
	f[0] = (1U << 4) | BIT(3) | (((u32)new_vid & 0xfffU) << 7);
	f[1] = ((u32)(dpid >> 2) & 0xfU) | BIT(4) | (((u32)cos & 0x7U) << 7);
	f[2] = BIT(29) | (((u32)dpid & 0x3U) << 30) | BIT(14) | BIT(13) |
	       BIT(12) | (3U << 10) | BIT(16) | (((u32)gem_idx & 0xfffU) << 17);

	return ca_saturn_cls_write(priv, idx, k, f);
}

static int ca_saturn_cls_prog_vlan_cmd(struct ca_saturn_priv *priv, u8 idx,
				       u16 match_vid, u8 dpid, bool set_gem,
				       u8 gem_idx, u8 cos, u8 vlan_cmd,
				       bool vid_vld, u16 new_vid)
{
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };

	/* L2R 1st key: pri=2, top_vid == match_vid (C-TAG 0x8100: k[8] BIT(6), vlan_msk=1) */
	k[5]  = (2U << 29);
	k[6]  = (3U << 10) | (1U << 8) | (3U << 6) | (3U << 3) | BIT(2) | BIT(1);
	k[7]  = (((u32)match_vid & 0x3fU) << 26);
	k[8]  = (((u32)match_vid & 0xfffU) << 7) | BIT(6) | (((u32)match_vid >> 6) & 0x3fU);
	/* Status: dual-short mode (DATA11[31]=1), 1st_key=L2R (DATA11[29:28]=1), valid (DATA12[1]=1) */
	k[11] = BIT(31) | (1U << 28);
	k[12] = BIT(1);

	/* FIB slot 0: dpid_pri=1 (BIT14), permit=1 (BIT13), permit_vld=1 (BIT12), vl_type=3, dpid_vld=1 */
	f[1] = ((u32)(dpid >> 2) & 0xfU);
	f[2] = BIT(29) | (((u32)dpid & 0x3U) << 30) | BIT(14) | BIT(13) | BIT(12) | (3U << 10);

	if (set_gem) {
		/* Upstream PON: cos_vld=1 + cos, pol_en=1 + pol_id=gem_idx */
		f[1] |= BIT(4) | (((u32)cos & 0x7U) << 7);
		f[2] |= BIT(16) | (((u32)gem_idx & 0xfffU) << 17);
	}

	if (vlan_cmd) {
		/* top_vlan_cmd: 3=SWAP, 2=POP, 1=PUSH; top_vid_vld gates top_vid. */
		f[0] = (((u32)vlan_cmd & 0x3U) << 4) |
		       (vid_vld ? BIT(3) : 0) |
		       (((u32)new_vid & 0xfffU) << 7);
	}

	return ca_saturn_cls_write(priv, idx, k, f);
}

static int ca_saturn_cls_prog_vlan(struct ca_saturn_priv *priv, u8 idx,
				    u16 match_vid, u8 dpid, bool set_gem,
				    u8 gem_idx, u8 cos, bool swap_vid,
				    u16 new_vid)
{
	return ca_saturn_cls_prog_vlan_cmd(priv, idx, match_vid, dpid, set_gem,
					   gem_idx, cos, swap_vid ? 3 : 0,
					   swap_vid, new_vid);
}

static int ca_saturn_cls_prog_vlan_pop(struct ca_saturn_priv *priv, u8 idx,
					u16 match_vid, u8 dpid)
{
	return ca_saturn_cls_prog_vlan_cmd(priv, idx, match_vid, dpid, false,
					   0, 0, 2, false, 0);
}

static void ca_saturn_cls_clear_entry(struct ca_saturn_priv *priv, u8 idx)
{
	int i;

	for (i = 0; i < 13; i++)
		ne_wr(priv, L2FE_CLS_KEY_DATA(i), 0);
	ne_wr(priv, L2FE_CLS_KEY_ACCESS, BIT(31) | BIT(30) | (idx & 0x7fU));
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_KEY_ACCESS) & BIT(31)); i++)
		udelay(1);

	for (i = 0; i < 5; i++)
		ne_wr(priv, L2FE_CLS_FIB_DATA(i), 0);
	ne_wr(priv, L2FE_CLS_FIB_ACCESS, BIT(31) | BIT(30) | (idx & 0x7fU));
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_FIB_ACCESS) & BIT(31)); i++)
		udelay(1);
}

int ca_saturn_eth_epon_cls_rule(struct net_device *ndev, u8 slot,
				u16 ethertype, u16 match_vid, u8 dpid,
				u8 action, u16 new_vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u32 k[13] = { 0 };
	u32 f[5] = { 0 };
	int i, code;

	if (!priv->hw_inited)
		return -ENODEV;
	if (slot > 63 || action > 3)
		return -EINVAL;
	if (ethertype == 0 && (!match_vid || match_vid > 0xfff))
		return -EINVAL;
	if (action == 3 && new_vid > 0xfff)
		return -EINVAL;
	k[5] = 2U << 29;
	k[11] = BIT(31) | (1U << 28);
	k[12] = BIT(1);
	if (ethertype) {
		code = ca_saturn_epon_ethtype_get(priv, ethertype);
		if (code < 0)
			return code;
		k[6] = (3U << 10) | (3U << 8) | (3U << 6) | (3U << 3) | BIT(1);
		k[7] = ((u32)code & 0x1fU) << 12;
	} else {
		k[6] = (3U << 10) | (1U << 8) | (3U << 6) | (3U << 3) |
		       BIT(2) | BIT(1);
		k[7] = ((u32)match_vid & 0x3fU) << 26;
		k[8] = (((u32)match_vid & 0xfffU) << 7) | BIT(6) |
		       (((u32)match_vid >> 6) & 0x3fU);
	}
	f[1] = ((u32)dpid >> 2) & 0xfU;
	f[2] = BIT(29) | (((u32)dpid & 0x3U) << 30) | (3U << 10);
	if (action != 1)
		f[2] |= BIT(14) | BIT(13) | BIT(12);
	if (action == 2 || action == 3) {
		f[0] = ((u32)action & 0x3U) << 4;
		if (action == 3)
			f[0] |= BIT(3) | (((u32)new_vid & 0xfffU) << 7);
	}
	for (i = 0; i < 5; i++)
		ne_wr(priv, L2FE_CLS_FIB_DATA(i), f[i]);
	ne_wr(priv, L2FE_CLS_FIB_ACCESS, BIT(31) | BIT(30) | slot);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_FIB_ACCESS) & BIT(31)); i++)
		udelay(1);
	if (i == 1000)
		return -ETIMEDOUT;
	for (i = 0; i < 13; i++)
		ne_wr(priv, L2FE_CLS_KEY_DATA(i), k[i]);
	ne_wr(priv, L2FE_CLS_KEY_ACCESS, BIT(31) | BIT(30) | slot);
	for (i = 0; i < 1000 && (ne_rd(priv, L2FE_CLS_KEY_ACCESS) & BIT(31)); i++)
		udelay(1);
	return i == 1000 ? -ETIMEDOUT : 0;
}

int ca_saturn_eth_epon_cls_clear(struct net_device *ndev, u8 slot)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	if (slot > 63)
		return -EINVAL;
	ca_saturn_cls_clear_entry(priv, slot);
	return 0;
}

int ca_saturn_eth_epon_vlan_action(struct net_device *ndev, u8 slot,
				   u16 match_vid, u8 dpid, u8 action,
				   u16 new_vid)
{
	if (action > 3 || action == 1)
		return -EINVAL;
	return ca_saturn_eth_epon_cls_rule(ndev, slot, 0, match_vid, dpid,
					   action, new_vid);
}

/* EPON L2 multicast hardware begin */
#define L2FE_ARB_MC_FIB_ACCESS	0x162c
#define L2FE_ARB_MC_FIB_DATA(n)	(0x1630 + ((n) * 4))
#define L2FE_FDB_CTRL		0x1c2c
#define L2FE_FDB_ACCESS		0x1ca4
#define L2FE_FDB_DATA0		0x1ca8
#define L2FE_FDB_DATA1		0x1cac
#define L2FE_FDB_DATA2		0x1cb0
#define L2FE_FDB_DATA3		0x1cb4
#define L2FE_MCGID_ACCESS	0x4ac4
#define L2FE_MCGID_DATA_LO	0x4acc
#define L2FE_MCGID_DATA_HI	0x4ac8

static int epon_l2_mc_wait_idle(struct ca_saturn_priv *priv, u32 off)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if (!(ne_rd(priv, off) & BIT(31)))
			return 0;
		udelay(1);
	}
	return -ETIMEDOUT;
}

static int epon_mcgid_hw_set(struct ca_saturn_priv *priv, u16 mcgid,
			     u64 bitmap)
{
	if (mcgid >= SATURN_EPON_MCGID_MAX)
		return -EINVAL;
	ne_wr(priv, L2FE_MCGID_DATA_LO, lower_32_bits(bitmap));
	ne_wr(priv, L2FE_MCGID_DATA_HI, upper_32_bits(bitmap));
	ne_wr(priv, L2FE_MCGID_ACCESS, 0xc0000000U | (mcgid & 0xff));
	return epon_l2_mc_wait_idle(priv, L2FE_MCGID_ACCESS);
}

static int epon_mcgid_hw_get(struct ca_saturn_priv *priv, u16 mcgid,
			     u64 *bitmap)
{
	u32 lo, hi;
	int ret;

	if (mcgid >= SATURN_EPON_MCGID_MAX)
		return -EINVAL;
	ne_wr(priv, L2FE_MCGID_ACCESS, 0x80000000U | (mcgid & 0xff));
	ret = epon_l2_mc_wait_idle(priv, L2FE_MCGID_ACCESS);
	if (ret)
		return ret;
	lo = ne_rd(priv, L2FE_MCGID_DATA_LO);
	hi = ne_rd(priv, L2FE_MCGID_DATA_HI);
	*bitmap = ((u64)hi << 32) | lo;
	return 0;
}

static int epon_arb_mc_fib_hw_set(struct ca_saturn_priv *priv, u8 index,
				  const u32 words[4])
{
	int i;

	if (index >= SATURN_EPON_ARB_MC_MAX)
		return -EINVAL;
	for (i = 0; i < 4; i++)
		ne_wr(priv, L2FE_ARB_MC_FIB_DATA(i), words[i]);
	ne_wr(priv, L2FE_ARB_MC_FIB_ACCESS, 0xc0000000U | (index & 0x3f));
	return epon_l2_mc_wait_idle(priv, L2FE_ARB_MC_FIB_ACCESS);
}

static int epon_arb_mc_fib_hw_get(struct ca_saturn_priv *priv, u8 index,
				  u32 words[4])
{
	int i, ret;

	if (index >= SATURN_EPON_ARB_MC_MAX)
		return -EINVAL;
	ne_wr(priv, L2FE_ARB_MC_FIB_ACCESS, 0x80000000U | (index & 0x3f));
	ret = epon_l2_mc_wait_idle(priv, L2FE_ARB_MC_FIB_ACCESS);
	if (ret)
		return ret;
	for (i = 0; i < 4; i++)
		words[i] = ne_rd(priv, L2FE_ARB_MC_FIB_DATA(i));
	return 0;
}

static void epon_fdb_mcast_words(const u8 mac[6], u16 vid, u16 mcgid,
				 u32 w[4])
{
	w[0] = ((u32)mac[0] >> 5) & 0x7U;
	w[1] = ((u32)mac[0] << 27) | ((u32)mac[1] << 19) |
	       ((u32)mac[2] << 11) | ((u32)mac[3] << 3) |
	       ((u32)mac[4] >> 5);
	w[2] = ((((u32)mac[4] & 0x1fU) << 8) | mac[5]) << 19 |
	       (((u32)vid & 0xfffU) << 7);
	/* multicast=1, static=1, mc=1, mcgid in bits 0..9 */
	w[3] = (mcgid & 0x3ffU) | BIT(10) | BIT(19) | BIT(20);
}

static int epon_fdb_mcast_hw_set(struct ca_saturn_priv *priv,
				 const u8 mac[6], u16 vid, u16 mcgid,
				 bool add)
{
	u32 w[4];

	epon_fdb_mcast_words(mac, vid, mcgid, w);
	ne_wr(priv, L2FE_FDB_CTRL, 0);
	ne_wr(priv, L2FE_FDB_DATA3, w[3]);
	ne_wr(priv, L2FE_FDB_DATA2, w[2]);
	ne_wr(priv, L2FE_FDB_DATA1, w[1]);
	ne_wr(priv, L2FE_FDB_DATA0, w[0]);
	ne_wr(priv, L2FE_FDB_ACCESS, 0x80000000U | (add ? 0x45U : 0x85U));
	return epon_l2_mc_wait_idle(priv, L2FE_FDB_ACCESS);
}

static int epon_mcgid_alloc_locked(struct ca_saturn_priv *priv, u16 *out)
{
	int i;

	for (i = 1; i < SATURN_EPON_MCGID_MAX; i++) {
		if (priv->epon_mcgid_used[i])
			continue;
		priv->epon_mcgid_used[i] = 1;
		*out = i;
		return 0;
	}
	return -ENOSPC;
}

static void epon_arb_mc_release_dst_locked(struct ca_saturn_priv *priv, u8 dst)
{
	int i;

	for (i = SATURN_EPON_ARB_MC_FIRST; i < SATURN_EPON_ARB_MC_MAX; i++) {
		struct saturn_epon_arb_mc_entry *a = &priv->epon_arb_mc[i];
		u32 zero[4] = { 0 };

		if (!a->valid || a->dst != dst)
			continue;
		if (--a->refs)
			return;
		memset(a, 0, sizeof(*a));
		epon_arb_mc_fib_hw_set(priv, i, zero);
		return;
	}
}

static int epon_arb_mc_acquire_locked(struct ca_saturn_priv *priv, u8 dst,
				      u8 *index)
{
	int i;

	dst &= 0x3f;
	for (i = SATURN_EPON_ARB_MC_FIRST; i < SATURN_EPON_ARB_MC_MAX; i++) {
		struct saturn_epon_arb_mc_entry *a = &priv->epon_arb_mc[i];

		if (a->valid && a->dst == dst) {
			if (a->refs < 0xff)
				a->refs++;
			*index = i;
			return 0;
		}
	}
	for (i = SATURN_EPON_ARB_MC_FIRST; i < SATURN_EPON_ARB_MC_MAX; i++) {
		struct saturn_epon_arb_mc_entry *a = &priv->epon_arb_mc[i];
		u32 words[4] = { 0xc002U | ((u32)dst << 4), 0, 0, 0 };
		int ret;

		if (a->valid)
			continue;
		ret = epon_arb_mc_fib_hw_set(priv, i, words);
		if (ret)
			return ret;
		a->valid = true;
		a->dst = dst;
		a->refs = 1;
		*index = i;
		return 0;
	}
	return -ENOSPC;
}

static int epon_mcast_hw_bind_locked(struct ca_saturn_priv *priv,
				     struct saturn_epon_mcast_entry *e)
{
	u64 done = 0, bitmap = 0;
	int dst, ret;
	u8 arb_idx;

	for (dst = 0; dst < 64; dst++) {
		if (!(e->ports & BIT_ULL(dst)))
			continue;
		ret = epon_arb_mc_acquire_locked(priv, (u8)dst, &arb_idx);
		if (ret)
			goto err_release;
		bitmap |= BIT_ULL(arb_idx);
		done |= BIT_ULL(dst);
	}
	ret = epon_mcgid_hw_set(priv, e->mcgid, bitmap);
	if (ret)
		goto err_release;
	ret = epon_fdb_mcast_hw_set(priv, e->mac, e->vid, e->mcgid, true);
	if (ret) {
		epon_mcgid_hw_set(priv, e->mcgid, 0);
		goto err_release;
	}
	return 0;

err_release:
	for (dst = 0; dst < 64; dst++) {
		if (done & BIT_ULL(dst))
			epon_arb_mc_release_dst_locked(priv, dst);
	}
	return ret;
}

static int epon_mcast_entry_remove_locked(struct ca_saturn_priv *priv,
					  struct saturn_epon_mcast_entry *e)
{
	int dst, ret, clear_ret;

	ret = epon_fdb_mcast_hw_set(priv, e->mac, e->vid, e->mcgid, false);
	clear_ret = epon_mcgid_hw_set(priv, e->mcgid, 0);
	for (dst = 0; dst < 64; dst++) {
		if (e->ports & BIT_ULL(dst))
			epon_arb_mc_release_dst_locked(priv, dst);
	}
	priv->epon_mcgid_used[e->mcgid] = 0;
	memset(e, 0, sizeof(*e));
	return ret ? ret : clear_ret;
}

int ca_saturn_eth_epon_mcast_add(struct net_device *ndev, const u8 mac[6],
				 u16 vid, u64 ports)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	struct saturn_epon_mcast_entry *e = NULL, *free_e = NULL;
	u16 mcgid;
	int i, ret;

	if (!priv->hw_inited)
		return -ENODEV;
	if (!(mac[0] & 1) || vid > 0xfff || !ports)
		return -EINVAL;
	mutex_lock(&priv->epon_l2_lock);
	for (i = 0; i < SATURN_EPON_MCAST_MAX; i++) {
		struct saturn_epon_mcast_entry *cur = &priv->epon_mcast[i];

		if (cur->valid && cur->vid == vid &&
		    !memcmp(cur->mac, mac, 6)) {
			e = cur;
			break;
		}
		if (!cur->valid && !free_e)
			free_e = cur;
	}
	if (e) {
		if (e->ports == ports) {
			mutex_unlock(&priv->epon_l2_lock);
			return 0;
		}
		ret = epon_mcast_entry_remove_locked(priv, e);
		if (ret) {
			mutex_unlock(&priv->epon_l2_lock);
			return ret;
		}
	} else if (free_e) {
		e = free_e;
	} else {
		mutex_unlock(&priv->epon_l2_lock);
		return -ENOSPC;
	}
	ret = epon_mcgid_alloc_locked(priv, &mcgid);
	if (ret) {
		mutex_unlock(&priv->epon_l2_lock);
		return ret;
	}
	e->valid = true;
	memcpy(e->mac, mac, 6);
	e->vid = vid;
	e->ports = ports;
	e->mcgid = mcgid;
	ret = epon_mcast_hw_bind_locked(priv, e);
	if (ret) {
		priv->epon_mcgid_used[mcgid] = 0;
		memset(e, 0, sizeof(*e));
	}
	mutex_unlock(&priv->epon_l2_lock);
	return ret;
}

int ca_saturn_eth_epon_mcast_del(struct net_device *ndev, const u8 mac[6],
				 u16 vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int i, ret;

	if (!priv->hw_inited)
		return -ENODEV;
	mutex_lock(&priv->epon_l2_lock);
	for (i = 0; i < SATURN_EPON_MCAST_MAX; i++) {
		struct saturn_epon_mcast_entry *e = &priv->epon_mcast[i];

		if (e->valid && e->vid == vid && !memcmp(e->mac, mac, 6)) {
			ret = epon_mcast_entry_remove_locked(priv, e);
			mutex_unlock(&priv->epon_l2_lock);
			return ret;
		}
	}
	mutex_unlock(&priv->epon_l2_lock);
	return -ENOENT;
}

ssize_t ca_saturn_eth_epon_mcast_status(struct net_device *ndev, char *buf,
					size_t size)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int len = 0, i;

	if (!priv->hw_inited)
		return -ENODEV;
	mutex_lock(&priv->epon_l2_lock);
	for (i = 0; i < SATURN_EPON_MCAST_MAX && (size_t)len < size; i++) {
		const struct saturn_epon_mcast_entry *e = &priv->epon_mcast[i];
		u64 hw_map = 0;

		if (!e->valid)
			continue;
		epon_mcgid_hw_get(priv, e->mcgid, &hw_map);
		len += scnprintf(buf + len, size - len,
				 "group %pM vid %u ports 0x%016llx mcgid %u hw 0x%llx\n",
				 e->mac, e->vid, e->ports, e->mcgid,
				 hw_map);
	}
	for (i = SATURN_EPON_ARB_MC_FIRST;
	     i < SATURN_EPON_ARB_MC_MAX && (size_t)len < size; i++) {
		const struct saturn_epon_arb_mc_entry *a = &priv->epon_arb_mc[i];
		u32 fib[4];

		if (!a->valid)
			continue;
		if (epon_arb_mc_fib_hw_get(priv, i, fib))
			continue;
		len += scnprintf(buf + len, size - len,
				 "arb %d dst %u w0 0x%08x\n", i, a->dst,
				 fib[0]);
	}
	mutex_unlock(&priv->epon_l2_lock);
	return len;
}
/* EPON L2 multicast hardware end */

static u16 ca_saturn_epon_vlan_tag_vid(struct ca_saturn_priv *priv)
{
	int p;

	for (p = 0; p < SATURN_EPON_VLAN_PORTS; p++) {
		const struct saturn_epon_vlan_cfg *cfg = &priv->epon_vlan[p];

		if ((cfg->mode == 1 || cfg->mode == 4) && cfg->def_vid)
			return cfg->def_vid & 0x0fffU;
	}
	return 0;
}

static void ca_saturn_epon_vlan_pvid_apply(struct ca_saturn_priv *priv)
{
	u32 d4, d3, d2, d1, d0;
	u16 vid = ca_saturn_epon_vlan_tag_vid(priv);

	WRITE_ONCE(priv->epon_pvid, vid);
	l2fe_ilpb_rd(priv, SATURN_PORT_XFI1, &d4, &d3, &d2, &d1, &d0);
	/* ILPB DATA3 bits[12:1] = PVID, DATA2 bit27 = PVID valid. */
	d3 &= ~0x1ffeU;
	d2 &= ~BIT(27);
	if (vid) {
		d3 |= (u32)vid << 1;
		d2 |= BIT(27);
	}
	l2fe_ilpb_wr(priv, SATURN_PORT_XFI1, d4, d3, d2, d1, d0);
}

static void ca_saturn_epon_vlan_clear_hw(struct ca_saturn_priv *priv)
{
	int i;

	for (i = 0; i < SATURN_EPON_VLAN_ENTRIES; i++) {
		ca_saturn_cls_clear_entry(priv, SATURN_EPON_VLAN_US_SLOT + i);
		ca_saturn_cls_clear_entry(priv, SATURN_EPON_VLAN_DS_SLOT + i);
	}
	/* Entry DS slot is reserved for the default-VLAN pop rule. */
	ca_saturn_cls_clear_entry(priv, SATURN_EPON_VLAN_DS_SLOT + SATURN_EPON_VLAN_ENTRIES);
}

static int ca_saturn_epon_vlan_program(struct ca_saturn_priv *priv, u8 port)
{
	const struct saturn_epon_vlan_cfg *cfg;
	int i, n = 0;
	u16 tag_vid;

	if (port > SATURN_EPON_VLAN_PORTS)
		return -EINVAL;
	priv->epon_vlan_port = port;
	ca_saturn_epon_vlan_clear_hw(priv);
	ca_saturn_epon_vlan_pvid_apply(priv);
	cfg = &priv->epon_vlan[port - 1];
	tag_vid = ca_saturn_epon_vlan_tag_vid(priv);

	if (cfg->mode == 1 || cfg->mode == 4) {
		if (tag_vid) {
			int ret = ca_saturn_cls_prog_vlan_pop(priv,
						SATURN_EPON_VLAN_DS_SLOT,
						tag_vid, SATURN_PORT_XFI1);

			if (ret)
				return ret;
		}
		if (cfg->mode == 1)
			return 0;
	}
	if (cfg->mode != 2 && cfg->mode != 3 && cfg->mode != 4)
		return 0;
	for (i = 0; i < cfg->count && i < SATURN_EPON_VLAN_ENTRIES; i++) {
		const struct saturn_epon_vlan_entry *e = &cfg->entries[i];
		u16 old_vid = e->old_vid & 0x0fffU;
		u16 new_vid = e->new_vid & 0x0fffU;
		bool swap = old_vid != new_vid;
		int ret;

		if (!old_vid || !new_vid)
			continue;
		/* LAN (Port 6) -> EPON PUC LLID0 (ldpid 0x20). */
		ret = ca_saturn_cls_prog_vlan(priv, SATURN_EPON_VLAN_US_SLOT + n,
					      old_vid, 0x20U, false, 0, 0,
					      swap, new_vid);
		if (ret)
			return ret;
		/*
		 * EPON PON ingress (LLID0 L2FE port 24) -> LAN (Port 6).
		 * Trunk entries use old_vid == new_vid, so this installs a
		 * hardware match/forward rule that preserves the tag.
		 */
		ret = ca_saturn_cls_prog_vlan(priv,
					      SATURN_EPON_VLAN_DS_SLOT + 1 + n,
					      new_vid, SATURN_PORT_XFI1, false, 0,
					      0, swap, old_vid);
		if (ret)
			return ret;
		n++;
	}
	return 0;
}

int ca_saturn_eth_epon_vlan_clear(struct net_device *ndev, u8 port)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	if (port < 1 || port > SATURN_EPON_VLAN_PORTS)
		return -EINVAL;
	memset(&priv->epon_vlan[port - 1], 0, sizeof(priv->epon_vlan[port - 1]));
	priv->epon_vlan[port - 1].def_tpid = 0x8100;
	return ca_saturn_epon_vlan_program(priv, port);
}

int ca_saturn_eth_epon_vlan_config(struct net_device *ndev, u8 port, u8 mode,
				   u16 tpid, u16 vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	if (port < 1 || port > SATURN_EPON_VLAN_PORTS || mode > 4)
		return -EINVAL;
	if (!tpid)
		tpid = 0x8100;
	priv->epon_vlan[port - 1].mode = mode;
	priv->epon_vlan[port - 1].def_tpid = tpid;
	priv->epon_vlan[port - 1].def_vid = vid & 0x0fffU;
	return ca_saturn_epon_vlan_program(priv, port);
}

int ca_saturn_eth_epon_vlan_default(struct net_device *ndev, u8 port,
				    u16 tpid, u16 vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	if (port < 1 || port > SATURN_EPON_VLAN_PORTS)
		return -EINVAL;
	priv->epon_vlan[port - 1].def_tpid = tpid ?: 0x8100;
	priv->epon_vlan[port - 1].def_vid = vid & 0x0fffU;
	return ca_saturn_epon_vlan_program(priv, port);
}

ssize_t ca_saturn_eth_epon_vlan_status(struct net_device *ndev, char *buf,
				       size_t size)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int len = 0, p;

	for (p = 0; p < SATURN_EPON_VLAN_PORTS; p++) {
		const struct saturn_epon_vlan_cfg *cfg = &priv->epon_vlan[p];
		int i;

		if (!cfg->mode && !cfg->count)
			continue;
		len += scnprintf(buf + len, size - len,
				 "port %d mode %u def %04x/%u entries %u\n",
				 p + 1, cfg->mode, cfg->def_tpid, cfg->def_vid,
				 cfg->count);
		for (i = 0; i < cfg->count && len < size; i++)
			len += scnprintf(buf + len, size - len,
					 "  %04x/%u -> %04x/%u\n",
					 cfg->entries[i].old_tpid,
					 cfg->entries[i].old_vid,
					 cfg->entries[i].new_tpid,
					 cfg->entries[i].new_vid);
	}
	return len;
}

int ca_saturn_eth_epon_vlan_entry(struct net_device *ndev, u8 port,
				  u16 old_tpid, u16 old_vid,
				  u16 new_tpid, u16 new_vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	struct saturn_epon_vlan_cfg *cfg;

	if (!priv->hw_inited)
		return -ENODEV;
	if (port < 1 || port > SATURN_EPON_VLAN_PORTS)
		return -EINVAL;
	cfg = &priv->epon_vlan[port - 1];
	if (cfg->count >= SATURN_EPON_VLAN_ENTRIES)
		return -ENOSPC;
	cfg->entries[cfg->count].old_tpid = old_tpid ?: 0x8100;
	cfg->entries[cfg->count].old_vid = old_vid & 0x0fffU;
	cfg->entries[cfg->count].new_tpid = new_tpid ?: 0x8100;
	cfg->entries[cfg->count].new_vid = new_vid & 0x0fffU;
	cfg->count++;
	return 0;
}

int ca_saturn_eth_epon_vlan_apply(struct net_device *ndev, u8 port)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	return ca_saturn_epon_vlan_program(priv, port);
}

/* Reserve the first downstream key while the dedicated WAN GEM exists.
 * The PDC -> L3FE keep_orig_pkt -> L2FE path preserves PPP control frames.
 * Direct PDC CPU bypass changed LCP (0xc021) to IPv4 (0x0021) on CA8271S.
 */
int ca_saturn_eth_wan_cls(struct net_device *ndev, u16 vid)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	if (!priv->hw_inited)
		return -ENODEV;
	return ca_saturn_cls_prog_vlan(priv, SATURN_MAX_SVC_RULES, vid,
				       SATURN_LDPID_CPU0, false, 0, 0, false, 0);
}

void ca_saturn_eth_clear_svc_rules(struct net_device *ndev, bool keep_wan)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int i;

	if (!priv->hw_inited)
		return;

	for (i = 0; i < 2 * SATURN_MAX_SVC_RULES; i++) {
		if (keep_wan && i == SATURN_MAX_SVC_RULES)
			continue;
		ca_saturn_cls_clear_entry(priv, i);
	}
	priv->epon_arp_cls = false;
	priv->gpon_untag_cls = false;
}

int ca_saturn_eth_set_svc_rule(struct net_device *ndev, u8 slot, u8 gem_idx,
			       u8 tcont_idx, u16 router_vid, u16 olt_vid,
			       bool mc)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u8 us_dpid;
	bool swap, untag;
	int ret;

	if (!priv->hw_inited)
		return -ENODEV;
	if (slot >= SATURN_GPON_MYMAC_CLS_SLOT || !gem_idx || gem_idx >= SATURN_MAX_GEMS ||
	    (!mc && (!tcont_idx || tcont_idx > 15)))
		return -EINVAL;
	if (router_vid > 4094 || olt_vid < 1 || olt_vid > 4094)
		return -EINVAL;

	untag = (router_vid == 0);
	swap = (!untag && router_vid != olt_vid);

	/*
	 * Upstream (Port 6 -> PON Port 7 PUC):
	 *   T-CONT 1..15 maps to PUC PVTBL[1..15] -> VOQ (tcont-1)*8 -> ldpid 0x20 + (tcont-1).
	 *   T-CONT 0 (OMCI) maps to VOQ 120..127 -> ldpid 0x2f.
	 *   pol_id carries the XGEM hardware port index (gem_idx).
	 *
	 * For untagged router traffic (router_vid == 0, uvlan/PVID), install high-priority
	 * CPU0 traps for eth0's own MAC and untagged ARP first so local SSH/Web management
	 * remains reachable while untagged PPPoE/WAN frames get PUSH olt_vid to PON.
	 */
	if (!mc) {
		us_dpid = 0x20U + tcont_idx - 1U;
		if (untag) {
			if (!priv->gpon_untag_cls) {
				ret = ca_saturn_cls_prog_mymac(priv,
							       SATURN_GPON_MYMAC_CLS_SLOT,
							       ndev->dev_addr);
				if (ret)
					return ret;
				ret = ca_saturn_cls_prog_untag_arp(priv,
								   SATURN_GPON_ARP_CLS_SLOT);
				if (ret) {
					ca_saturn_cls_clear_entry(priv,
								  SATURN_GPON_MYMAC_CLS_SLOT);
					return ret;
				}
				priv->gpon_untag_cls = true;
			}
			ret = ca_saturn_cls_prog_untag_push(priv, slot, us_dpid,
							    gem_idx, 0, olt_vid);
		} else {
			ret = ca_saturn_cls_prog_vlan(priv, slot, router_vid, us_dpid,
						      true, gem_idx, 0, swap, olt_vid);
		}
		if (ret)
			return ret;
	}

	/* Downstream (PON Port 7 -> Port 6 XFI1, entries 32..63) */
	if (untag)
		ret = ca_saturn_cls_prog_vlan_pop(priv, SATURN_MAX_SVC_RULES + slot,
						  olt_vid, SATURN_PORT_XFI1);
	else
		ret = ca_saturn_cls_prog_vlan(priv, SATURN_MAX_SVC_RULES + slot,
					      olt_vid, SATURN_PORT_XFI1, false,
					      0, 0, swap, router_vid);
	if (ret) {
		if (!mc)
			ca_saturn_cls_clear_entry(priv, slot);
		return ret;
	}

	if (untag)
		netdev_info(ndev,
			    "L2FE svc_rule[%u]: %s rvid=untag <-> ovid=%u (gem_idx=%u tcont=%u)\n",
			    slot, mc ? "MC-DS" : "BIDIR", olt_vid,
			    gem_idx, tcont_idx);
	else
		netdev_info(ndev,
			    "L2FE svc_rule[%u]: %s rvid=%u <-> ovid=%u (gem_idx=%u tcont=%u)\n",
			    slot, mc ? "MC-DS" : "BIDIR", router_vid, olt_vid,
			    gem_idx, tcont_idx);
	return 0;
}
#endif

static int ca_saturn_open(struct net_device *ndev)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	u32 voq;

	ca_saturn_hw_init(priv);
	for (voq = 0; voq < EPP_VOQ_COUNT; voq++)
		priv->rx_rdptr[voq] = ne_rd(priv, QM_CPUEPP64_RDPTR0 + voq * 4) & 0x00ffffffU;

	if (priv->mvl.present) {
		struct ca_mvl_status st;

		priv->down_ticks = 0;
		if (!ca_saturn_mvl_bringup(priv->dev, &priv->mvl) &&
		    !ca_saturn_mvl_read_status(&priv->mvl, &st) &&
		    st.link_up) {
			priv->mvl.speed_mbps = st.speed_mbps;
			priv->mvl.full_duplex = st.full_duplex;
			ca_saturn_usxgmii_sw_an(priv->dev, priv->ne,
						&priv->mvl, st.usxgmii_code);
			priv->link_up = true;
		} else {
			priv->link_up = false;
		}
	} else {
		priv->link_up = ca_saturn_xfi_link_up(priv);
	}
	if (priv->link_up)
		netif_carrier_on(ndev);
	else
		netif_carrier_off(ndev);

	napi_enable(&priv->napi);
	if (priv->rx_irq > 0) {
		ca_saturn_rx_irq_enable(priv, true);
		enable_irq(priv->rx_irq);
	} else {
		hrtimer_start(&priv->rx_timer, ns_to_ktime(RX_POLL_NS),
			      HRTIMER_MODE_REL);
	}
	schedule_delayed_work(&priv->link_work, HZ);
	netif_start_queue(ndev);

	netdev_info(ndev,
		    "opened (DMA-LSO/L3QM, irq=%d, XFI1 mode=0x%x link=%s, tx_rptr=%u rx_wptr=%u)\n",
		    priv->rx_irq,
		    ne_rd(priv, XFI1_OFF + XFI_MODE_REG),
		    priv->link_up ? "UP" : "DOWN",
		    ne_rd(priv, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fffU,
		    ne_rd(priv, QM_CPUEPP64_WRPTR0) & 0x00ffffffU);
	return 0;
}

static int ca_saturn_stop(struct net_device *ndev)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	netif_stop_queue(ndev);
	cancel_delayed_work_sync(&priv->link_work);
	if (priv->rx_irq > 0) {
		disable_irq(priv->rx_irq);
		ca_saturn_rx_irq_enable(priv, false);
	}
	hrtimer_cancel(&priv->rx_timer);
	napi_disable(&priv->napi);

	ne_wr(priv, DMA_LSO_VP0_CTRL, 0);
	ne_wr(priv, QM_CFG0, ne_rd(priv, QM_CFG0) & ~BIT(31));
	return 0;
}

static void ca_saturn_get_drvinfo(struct net_device *ndev,
				  struct ethtool_drvinfo *info)
{
	strscpy(info->driver, DRV_NAME, sizeof(info->driver));
	strscpy(info->bus_info, dev_name(ndev->dev.parent),
		sizeof(info->bus_info));
}

static int ca_saturn_get_link_ksettings(struct net_device *ndev,
					struct ethtool_link_ksettings *cmd)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	ethtool_link_ksettings_zero_link_mode(cmd, supported);
	ethtool_link_ksettings_zero_link_mode(cmd, advertising);

	if (priv->mvl.present) {
		ethtool_link_ksettings_add_link_mode(cmd, supported, 10baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, 100baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, 1000baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, 2500baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, 5000baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, 10000baseT_Full);
		ethtool_link_ksettings_add_link_mode(cmd, supported, Autoneg);
		ethtool_link_ksettings_add_link_mode(cmd, supported, TP);
		linkmode_copy(cmd->link_modes.advertising,
			      cmd->link_modes.supported);

		cmd->base.port = PORT_TP;
		cmd->base.autoneg = AUTONEG_ENABLE;
		if (priv->link_up && priv->mvl.speed_mbps > 0) {
			cmd->base.speed = priv->mvl.speed_mbps;
			cmd->base.duplex = priv->mvl.full_duplex ?
					   DUPLEX_FULL : DUPLEX_HALF;
		} else {
			cmd->base.speed = SPEED_UNKNOWN;
			cmd->base.duplex = DUPLEX_UNKNOWN;
		}
		return 0;
	}

	ethtool_link_ksettings_add_link_mode(cmd, supported, 10000baseT_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 2500baseX_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 1000baseX_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, FIBRE);

	cmd->base.port = PORT_FIBRE;
	cmd->base.autoneg = AUTONEG_DISABLE;

	if (priv->link_up) {
		switch (priv->xfi_mode) {
		case XFI_MODE_10G:
			cmd->base.speed = SPEED_10000;
			break;
		case XFI_MODE_2G5:
			cmd->base.speed = SPEED_2500;
			break;
		default:
			cmd->base.speed = SPEED_1000;
			break;
		}
		cmd->base.duplex = DUPLEX_FULL;
	} else {
		cmd->base.speed = SPEED_UNKNOWN;
		cmd->base.duplex = DUPLEX_UNKNOWN;
	}

	return 0;
}

static const struct ethtool_ops ca_saturn_ethtool_ops = {
	.get_drvinfo		= ca_saturn_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_link_ksettings	= ca_saturn_get_link_ksettings,
};

static int ca_saturn_set_mac(struct net_device *ndev, void *p)
{
	struct ca_saturn_priv *priv = netdev_priv(ndev);
	int ret = eth_mac_addr(ndev, p);

	if (ret)
		return ret;
	ca_saturn_set_mac_addr(priv, ndev->dev_addr);
	return 0;
}

static const struct net_device_ops ca_saturn_netdev_ops = {
	.ndo_open		= ca_saturn_open,
	.ndo_stop		= ca_saturn_stop,
	.ndo_start_xmit		= ca_saturn_start_xmit,
	.ndo_set_mac_address	= ca_saturn_set_mac,
	.ndo_validate_addr	= eth_validate_addr,
};

static int ca_saturn_probe(struct platform_device *pdev)
{
	struct net_device *ndev;
	struct ca_saturn_priv *priv;
	u8 default_mac[ETH_ALEN] = { 0x10, 0x39, 0x4e, 0xb5, 0xdc, 0x82 };
	int ret;

	ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	ndev = devm_alloc_etherdev(&pdev->dev, sizeof(*priv));
	if (!ndev)
		return -ENOMEM;

	SET_NETDEV_DEV(ndev, &pdev->dev);
	platform_set_drvdata(pdev, ndev);

	priv = netdev_priv(ndev);
	priv->ndev = ndev;
	priv->dev = &pdev->dev;
	priv->ne = (void __iomem *)SATURN_NE_BASE;
	spin_lock_init(&priv->tx_lock);
	mutex_init(&priv->epon_l2_lock);
	priv->epon_mcgid_used[0] = 1;	/* MCGID 0 is the default flood group */

	/* Allocate coherent DMA rings & buffers */
	priv->tx_ring = dmam_alloc_coherent(&pdev->dev,
					    TX_RING_SIZE * sizeof(struct ca_tx_desc),
					    &priv->tx_ring_dma, GFP_KERNEL);
	priv->tx_hdrs = dmam_alloc_coherent(&pdev->dev,
					    TX_SLOTS * TX_HDR_SIZE,
					    &priv->tx_hdrs_dma, GFP_KERNEL);
	priv->tx_bufs = dmam_alloc_coherent(&pdev->dev,
					    TX_SLOTS * TX_BUF_SIZE,
					    &priv->tx_bufs_dma, GFP_KERNEL);
	priv->epp_fifo = dmam_alloc_coherent(&pdev->dev,
					     EPP_FIFO_BYTES * EPP_VOQ_COUNT,
					     &priv->epp_fifo_dma, GFP_KERNEL);
	priv->rx_pool = dmam_alloc_coherent(&pdev->dev,
					    RX_BUF_COUNT * RX_BUF_SIZE,
					    &priv->rx_pool_dma, GFP_KERNEL);
	if (!priv->tx_ring || !priv->tx_hdrs || !priv->tx_bufs ||
	    !priv->epp_fifo || !priv->rx_pool)
		return -ENOMEM;

	eth_hw_addr_set(ndev, default_mac);
	ndev->netdev_ops = &ca_saturn_netdev_ops;
	ndev->ethtool_ops = &ca_saturn_ethtool_ops;
	ndev->min_mtu = ETH_ZLEN;
	ndev->max_mtu = ETH_DATA_LEN;

	netif_napi_add(ndev, &priv->napi, ca_saturn_rx_poll);
	hrtimer_setup(&priv->rx_timer, ca_saturn_rx_timer, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	INIT_DELAYED_WORK(&priv->link_work, ca_saturn_link_poll);

	priv->rx_irq = platform_get_irq_byname_optional(pdev, "cpu_epp_fifo_0");
	if (priv->rx_irq > 0) {
		ret = devm_request_irq(&pdev->dev, priv->rx_irq,
				       ca_saturn_rx_irq, IRQF_NO_AUTOEN,
				       ndev->name, priv);
		if (ret) {
			dev_warn(&pdev->dev,
				 "cpu_epp_fifo_0 IRQ %d failed (%d), using hrtimer\n",
				 priv->rx_irq, ret);
			priv->rx_irq = 0;
		}
	}

	{
		u32 phy_addr = SATURN_MVL88X3310_PHY_ADDR;

		of_property_read_u32(pdev->dev.of_node, "cortina,phy-addr",
				     &phy_addr);
		ca_saturn_mvl_probe(&pdev->dev, &priv->mvl, (u8)phy_addr);
	}

	ret = register_netdev(ndev);
	if (ret) {
		netif_napi_del(&priv->napi);
		return ret;
	}

	dev_info(&pdev->dev,
		 "Cortina Saturn eth registered (%s, MAC %pM, DMA-LSO tx=%pad, L3QM epp=%pad)\n",
		 ndev->name, ndev->dev_addr, &priv->tx_ring_dma, &priv->epp_fifo_dma);


#if IS_ENABLED(CONFIG_CA_SATURN_PON)
	ret = saturn_wan_register(priv);
	if (ret) {
		unregister_netdev(ndev);
		netif_napi_del(&priv->napi);
		return ret;
	}
#endif
	ret = ca_saturn_pon_probe(pdev, ndev);
	if (ret)
		dev_warn(&pdev->dev, "Saturn PON core init failed (%d)\n", ret);

	return 0;
}

static void ca_saturn_remove(struct platform_device *pdev)
{
	struct net_device *ndev = platform_get_drvdata(pdev);
	struct ca_saturn_priv *priv = netdev_priv(ndev);

	ca_saturn_pon_remove(pdev);
	unregister_netdev(ndev);
	if (priv->wan)
		unregister_netdev(priv->wan);
	hrtimer_cancel(&priv->rx_timer);
	cancel_delayed_work_sync(&priv->link_work);
	netif_napi_del(&priv->napi);
}

static const struct of_device_id ca_saturn_of_match[] = {
	{ .compatible = "cortina,ni-interface" },
	{ }
};
MODULE_DEVICE_TABLE(of, ca_saturn_of_match);

static struct platform_driver ca_saturn_driver = {
	.driver = {
		.name = DRV_NAME,
		.of_match_table = ca_saturn_of_match,
	},
	.probe = ca_saturn_probe,
	.remove = ca_saturn_remove,
};
module_platform_driver(ca_saturn_driver);

MODULE_DESCRIPTION("Cortina Access Saturn (CA8271S) Ethernet Driver");
MODULE_LICENSE("GPL");
