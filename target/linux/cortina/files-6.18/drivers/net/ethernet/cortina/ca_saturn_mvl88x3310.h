/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Cortina Access Saturn (CA8271S) PER_MDIO Clause 45 & Marvell 88X3310
 * 10GBASE-T / NBASE-T USXGMII PHY support (Nokia XS-010X-Q).
 */
#ifndef _CA_SATURN_MVL88X3310_H
#define _CA_SATURN_MVL88X3310_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/device.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#endif

/* Cortina PER_MDIO register block (KSEG1 direct MMIO, ca_peri 0xb2224018 + 0xc0) */
#define SATURN_PER_MDIO_BASE		0xb22240d8UL
#define PER_MDIO_CFG			0x00	/* [31:16] pre_scale, [0] manual_mode */
#define PER_MDIO_ADDR			0x04	/* [19:18] op, [16] c45, [15] rd, [12:8] devad, [4:0] phy */
#define PER_MDIO_WRDATA			0x08	/* [15:0] reg_addr or wr_data */
#define PER_MDIO_RDDATA			0x0c	/* [15:0] rd_data */
#define PER_MDIO_CTRL			0x10	/* [7] start, [0] done (W1C) */

#define PER_MDIO_OP_ADDR		0U
#define PER_MDIO_OP_WRITE		1U
#define PER_MDIO_OP_READ		3U

#define SATURN_MVL88X3310_PHY_ADDR	16U
#define SATURN_MVL88X3310_FW_NAME	"mvl_10gphy_fw.hdr"
#define SATURN_MVL88X3310_HDR_LEN	32U

/* Marvell 88X3310 PHY IDs (MMD 1, regs 0x0002 / 0x0003) */
#define MVL_PHY_ID1_88X3310		0x002bU
#define MVL_PHY_ID2_MASK		0xfff0U
#define MVL_PHY_ID2_88X3310		0x09a0U

/* Marvell 88X3310 MMD registers */
#define MVL_MMD_PMAPMD			1U
#define MVL_MMD_PCS			3U
#define MVL_MMD_PHYXS			4U
#define MVL_MMD_CUNIT			31U

#define MVL_PMAPMD_ID1			0x0002U
#define MVL_PMAPMD_ID2			0x0003U
#define MVL_PMAPMD_FW_VER_MAJMIN	0xc011U
#define MVL_PMAPMD_FW_VER_INCTEST	0xc012U
#define MVL_PMAPMD_BOOT_STATUS		0xc050U
#define MVL_BOOT_FATAL_ERR		(1U << 0)
#define MVL_BOOT_APP_STARTED		(1U << 4)
#define MVL_BOOT_APP_START_CMD		(1U << 6)
#define MVL_BOOT_READY_MDIO		0x000aU

#define MVL_PCS_CSSR1			0x8008U
#define MVL_PCS_RAM_ADDR_LO		0xd0f0U
#define MVL_PCS_RAM_ADDR_HI		0xd0f1U
#define MVL_PCS_RAM_DATA		0xd0f2U
#define MVL_PCS_RAM_CSUM		0xd0f3U

#define MVL_PHYXS_USXGMII_CTRL		0xf0a0U
#define MVL_PHYXS_USXGMII_AN_STS	0xf0a6U

#define MVL_CUNIT_MODE_CFG		0xf001U
#define MVL_CUNIT_PORT_CTRL		0xf008U
#define MVL_CUNIT_LED0_CTRL		0xf020U
#define MVL_CUNIT_LED1_CTRL		0xf021U
#define MVL_CUNIT_LED2_CTRL		0xf022U
#define MVL_CUNIT_LED_BLINK		0xf027U

/* CA8271S XFI USXGMII speed codes (matching XFI_LINKSPDCTL_REG[2:0] & 4.F0A6[11:9]) */
enum ca_usxgmii_speed {
	USXGMII_SPEED_10M  = 0,
	USXGMII_SPEED_100M = 1,
	USXGMII_SPEED_1G   = 2,
	USXGMII_SPEED_10G  = 3,
	USXGMII_SPEED_2G5  = 4,
	USXGMII_SPEED_5G   = 5,
};

struct ca_mvl_status {
	bool link_up;
	bool full_duplex;
	int speed_mbps;
	u8 usxgmii_code;
};

/* Pure helper encodings (shared with host unit tests). */
static inline u32 ca_saturn_mdio_c45_addr_word(u8 phy_addr, u8 devad,
					       u8 op, bool is_read)
{
	return ((u32)(op & 0x3U) << 18) |
	       (1U << 16) |
	       (is_read ? (1U << 15) : 0U) |
	       ((u32)(devad & 0x1fU) << 8) |
	       ((u32)(phy_addr & 0x1fU));
}

static inline u32 ca_saturn_mdio_prescale(u32 khz)
{
	u32 div;

	if (!khz || khz > 20000U)
		return 0;
	div = 125000U / (2U * khz);
	if ((125000U % (2U * khz)) <= khz && div > 0)
		div--;
	return (div & 0xffffU) << 16;
}

static inline bool ca_saturn_mvl_id_match(u16 id1, u16 id2)
{
	return id1 == MVL_PHY_ID1_88X3310 &&
	       (id2 & MVL_PHY_ID2_MASK) == MVL_PHY_ID2_88X3310;
}

static inline bool ca_saturn_mvl_hdr_valid(const u8 *data, size_t size)
{
	u32 payload_len;

	if (!data || size <= SATURN_MVL88X3310_HDR_LEN)
		return false;
	payload_len = (u32)(size - SATURN_MVL88X3310_HDR_LEN);
	if (payload_len & 1U)
		return false;
	/* First 32-bit LE word in .hdr carries the executable image length */
	{
		u32 hdr_len = (u32)data[0] | ((u32)data[1] << 8) |
			      ((u32)data[2] << 16) | ((u32)data[3] << 24);
		if (hdr_len && hdr_len != payload_len)
			return false;
	}
	return true;
}

static inline u16 ca_saturn_mvl_ram_checksum(const u8 *payload, size_t len)
{
	u32 sum = 0;
	size_t i;

	for (i = 0; i + 1 < len; i += 2)
		sum = (sum + payload[i] + payload[i + 1]) & 0xffffU;
	return (u16)sum;
}

static inline void ca_saturn_mvl_decode_cssr1(u16 cssr1,
					      struct ca_mvl_status *st)
{
	u8 hi = (cssr1 >> 14) & 0x3U;
	u8 lo = (cssr1 >> 2) & 0x3U;

	st->link_up = !!(cssr1 & (1U << 10)) && !!(cssr1 & (1U << 11));
	st->full_duplex = !!(cssr1 & (1U << 13));
	st->speed_mbps = -1;
	st->usxgmii_code = USXGMII_SPEED_10G;

	if (!st->link_up)
		return;

	switch (hi) {
	case 0:
		st->speed_mbps = 10;
		st->usxgmii_code = USXGMII_SPEED_10M;
		break;
	case 1:
		st->speed_mbps = 100;
		st->usxgmii_code = USXGMII_SPEED_100M;
		break;
	case 2:
		st->speed_mbps = 1000;
		st->usxgmii_code = USXGMII_SPEED_1G;
		break;
	default:
		if (lo == 0) {
			st->speed_mbps = 10000;
			st->usxgmii_code = USXGMII_SPEED_10G;
		} else if (lo == 1) {
			st->speed_mbps = 2500;
			st->usxgmii_code = USXGMII_SPEED_2G5;
		} else if (lo == 2) {
			st->speed_mbps = 5000;
			st->usxgmii_code = USXGMII_SPEED_5G;
		}
		break;
	}
}

static inline int ca_saturn_usxgmii_code_to_mbps(u8 code)
{
	switch (code) {
	case USXGMII_SPEED_10M:
		return 10;
	case USXGMII_SPEED_100M:
		return 100;
	case USXGMII_SPEED_1G:
		return 1000;
	case USXGMII_SPEED_2G5:
		return 2500;
	case USXGMII_SPEED_5G:
		return 5000;
	case USXGMII_SPEED_10G:
		return 10000;
	default:
		return -1;
	}
}

#ifdef __KERNEL__
struct ca_saturn_mvl {
	bool present;
	bool fw_loaded;
	bool usxgmii_synced;
	u8 phy_addr;
	u8 fw_ver[4];
	u8 active_code;
	int speed_mbps;
	bool full_duplex;
};

int ca_saturn_mdio_set_speed(u32 khz);
int ca_saturn_mdio_c45_read(u8 phy_addr, u8 devad, u16 reg, u16 *val);
int ca_saturn_mdio_c45_write(u8 phy_addr, u8 devad, u16 reg, u16 val);

bool ca_saturn_mvl_probe(struct device *dev, struct ca_saturn_mvl *mvl,
			 u8 phy_addr);
int ca_saturn_mvl_bringup(struct device *dev, struct ca_saturn_mvl *mvl);
int ca_saturn_mvl_read_status(struct ca_saturn_mvl *mvl,
			      struct ca_mvl_status *st);
int ca_saturn_usxgmii_sw_an(struct device *dev, void __iomem *ne,
			    struct ca_saturn_mvl *mvl, u8 target_code);
#endif

#endif /* _CA_SATURN_MVL88X3310_H */
