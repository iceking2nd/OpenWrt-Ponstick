/* SPDX-License-Identifier: GPL-2.0+ */
/* Ported from Linux ca_saturn_eth.c. */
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
#define TX_HDR_SIZE			16
#define TX_BUF_SIZE			1600

#define RX_BUF_COUNT			128
#define RX_BUF_SIZE			2048
#define EPP_FIFO_BYTES			512	/* 128 x 4-byte descriptors */
#define EPP_VOQ_COUNT			8	/* CPU0 VOQs 0..7 */

#define SATURN_PORT_XFI1		6
#define SATURN_LDPID_CPU0		0x10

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
