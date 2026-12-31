// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) PER_MDIO Clause 45 & Marvell 88X3310
 * 10GBASE-T / NBASE-T USXGMII PHY driver (Nokia XS-010X-Q).
 *
 * Register layouts and sequences verified against stock ca-plat-kernel.ko
 * (aal_mdio_read_indirect / aal_mdio_write_indirect / aal_mdio_speed_set),
 * mvl88x3310phy.ko (mvl_phy_init / mtdUpdateRamImage / mtdMdioRamDownload),
 * and ca-ne.ko (__usxgmii_do_sw_an).
 */

#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/mutex.h>

#include "ca_saturn_mvl88x3310.h"

/* XFI1 PCS & XGE1 MAC offsets within SATURN_NE_BASE (0xb4000000) */
#define XGE1_OFF			0x4c80U
#define XGE1_SPEED_CTRL			(XGE1_OFF + 0xa8U)
#define XFI1_OFF			0x5800U
#define XFI1_LINKSPDCTL			(XFI1_OFF + 0x000U)
#define XFI1_PCS_CTRL			(XFI1_OFF + 0x004U)
#define XFI1_USXGMII_INT		(XFI1_OFF + 0x018U)
#define XFI1_USXGMII_RX_IDLE		(XFI1_OFF + 0x01cU)
#define XFI1_USXGMII_TX_CTRL		(XFI1_OFF + 0x048U)
#define XFI1_USXGMII_RX_CTRL		(XFI1_OFF + 0x050U)
#define XFI1_USXGMII_AN_CFG		(XFI1_OFF + 0x074U)
#define XFI1_10G_STS			(XFI1_OFF + 0x280U)

#define PER_MDIO_POLL_LIMIT		50000U

static DEFINE_MUTEX(saturn_mdio_lock);

static inline void __iomem *mdio_base(void)
{
	return (void __iomem *)SATURN_PER_MDIO_BASE;
}

static int mdio_wait_done(void)
{
	void __iomem *base = mdio_base();
	u32 i, v;

	for (i = 0; i < PER_MDIO_POLL_LIMIT; i++) {
		v = readl(base + PER_MDIO_CTRL);
		if (v & BIT(0)) {
			writel(v | BIT(0), base + PER_MDIO_CTRL);
			return 0;
		}
		udelay(1);
	}
	return -ETIMEDOUT;
}

int ca_saturn_mdio_set_speed(u32 khz)
{
	void __iomem *base = mdio_base();
	u32 cfg;

	if (!khz || khz > 20000U)
		return -EINVAL;

	mutex_lock(&saturn_mdio_lock);
	cfg = readl(base + PER_MDIO_CFG) & 0x0000ffffU;
	cfg |= ca_saturn_mdio_prescale(khz) | BIT(0);
	writel(cfg, base + PER_MDIO_CFG);
	mutex_unlock(&saturn_mdio_lock);
	return 0;
}

static int mdio_c45_addr_cycle(u8 phy_addr, u8 devad, u16 reg)
{
	void __iomem *base = mdio_base();

	writel(ca_saturn_mdio_c45_addr_word(phy_addr, devad,
					    PER_MDIO_OP_ADDR, false),
	       base + PER_MDIO_ADDR);
	writel(reg, base + PER_MDIO_WRDATA);
	(void)readl(base + PER_MDIO_ADDR);
	writel(BIT(7), base + PER_MDIO_CTRL);
	return mdio_wait_done();
}

int ca_saturn_mdio_c45_read(u8 phy_addr, u8 devad, u16 reg, u16 *val)
{
	void __iomem *base = mdio_base();
	int ret;

	mutex_lock(&saturn_mdio_lock);
	ret = mdio_c45_addr_cycle(phy_addr, devad, reg);
	if (ret)
		goto out;

	writel(ca_saturn_mdio_c45_addr_word(phy_addr, devad,
					    PER_MDIO_OP_READ, true),
	       base + PER_MDIO_ADDR);
	writel(readl(base + PER_MDIO_CTRL) | BIT(7), base + PER_MDIO_CTRL);
	ret = mdio_wait_done();
	if (!ret)
		*val = readl(base + PER_MDIO_RDDATA) & 0xffffU;

out:
	mutex_unlock(&saturn_mdio_lock);
	return ret;
}

int ca_saturn_mdio_c45_write(u8 phy_addr, u8 devad, u16 reg, u16 val)
{
	void __iomem *base = mdio_base();
	int ret;

	mutex_lock(&saturn_mdio_lock);
	ret = mdio_c45_addr_cycle(phy_addr, devad, reg);
	if (ret)
		goto out;

	writel(ca_saturn_mdio_c45_addr_word(phy_addr, devad,
					    PER_MDIO_OP_WRITE, false),
	       base + PER_MDIO_ADDR);
	writel(val, base + PER_MDIO_WRDATA);
	(void)readl(base + PER_MDIO_ADDR);
	writel(BIT(7), base + PER_MDIO_CTRL);
	ret = mdio_wait_done();

out:
	mutex_unlock(&saturn_mdio_lock);
	return ret;
}

static int mvl_rmw(u8 phy_addr, u8 devad, u16 reg, u16 mask, u16 val)
{
	u16 cur;
	int ret;

	ret = ca_saturn_mdio_c45_read(phy_addr, devad, reg, &cur);
	if (ret)
		return ret;
	cur = (cur & ~mask) | (val & mask);
	return ca_saturn_mdio_c45_write(phy_addr, devad, reg, cur);
}

static void mvl_read_fw_version(struct ca_saturn_mvl *mvl)
{
	u16 v0 = 0, v1 = 0;

	if (!ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PMAPMD,
				     MVL_PMAPMD_FW_VER_MAJMIN, &v0) &&
	    !ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PMAPMD,
				     MVL_PMAPMD_FW_VER_INCTEST, &v1)) {
		mvl->fw_ver[0] = v0 >> 8;
		mvl->fw_ver[1] = v0 & 0xffU;
		mvl->fw_ver[2] = v1 >> 8;
		mvl->fw_ver[3] = v1 & 0xffU;
	}
}

bool ca_saturn_mvl_probe(struct device *dev, struct ca_saturn_mvl *mvl,
			 u8 phy_addr)
{
	u16 id1 = 0, id2 = 0;

	ca_saturn_mdio_set_speed(4000U);

	if (ca_saturn_mdio_c45_read(phy_addr, MVL_MMD_PMAPMD,
				    MVL_PMAPMD_ID1, &id1) ||
	    ca_saturn_mdio_c45_read(phy_addr, MVL_MMD_PMAPMD,
				    MVL_PMAPMD_ID2, &id2))
		return false;

	if (!ca_saturn_mvl_id_match(id1, id2))
		return false;

	mvl->present = true;
	mvl->phy_addr = phy_addr;
	mvl->speed_mbps = -1;
	mvl->active_code = USXGMII_SPEED_10G;

	dev_info(dev,
		 "Detected Marvell 88X3310 10G PHY at MDIO addr %u (ID 0x%04x:0x%04x)\n",
		 phy_addr, id1, id2);
	return true;
}

static int mvl_download_ram_fw(struct device *dev, struct ca_saturn_mvl *mvl)
{
	const struct firmware *fw = NULL;
	const u8 *payload;
	size_t payload_len, i;
	u16 boot_sts = 0, hw_csum = 0, expected_csum;
	int ret;

	ret = request_firmware(&fw, SATURN_MVL88X3310_FW_NAME, dev);
	if (ret) {
		dev_warn(dev,
			 "88X3310 firmware %s not available (%d); copy it to /lib/firmware/\n",
			 SATURN_MVL88X3310_FW_NAME, ret);
		return ret;
	}

	if (!ca_saturn_mvl_hdr_valid(fw->data, fw->size)) {
		dev_err(dev, "88X3310 firmware %s has invalid header/size (%zu)\n",
			SATURN_MVL88X3310_FW_NAME, fw->size);
		ret = -EINVAL;
		goto out_release;
	}

	payload = fw->data + SATURN_MVL88X3310_HDR_LEN;
	payload_len = fw->size - SATURN_MVL88X3310_HDR_LEN;
	expected_csum = ca_saturn_mvl_ram_checksum(payload, payload_len);

	/* Put PHY into MDIO RAM download mode: 31.F008 bit 5 = 1 + T-unit HW reset */
	ret = mvl_rmw(mvl->phy_addr, MVL_MMD_CUNIT, MVL_CUNIT_PORT_CTRL,
		      BIT(5), BIT(5));
	if (ret)
		goto out_release;
	ret = mvl_rmw(mvl->phy_addr, MVL_MMD_CUNIT, MVL_CUNIT_MODE_CFG,
		      BIT(12), BIT(12));
	if (ret)
		goto out_release;
	msleep(250);

	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PMAPMD,
				      MVL_PMAPMD_BOOT_STATUS, &boot_sts);
	if (ret)
		goto out_release;
	if (boot_sts != MVL_BOOT_READY_MDIO) {
		dev_err(dev, "88X3310 not ready for MDIO download (1.C050=0x%04x)\n",
			boot_sts);
		ret = -EIO;
		goto out_release;
	}

	/* Clear hardware checksum accumulator and set RAM load base 0x00100000 */
	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PCS,
				      MVL_PCS_RAM_CSUM, &hw_csum);
	if (ret)
		goto out_release;
	ret = ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_PCS,
				       MVL_PCS_RAM_ADDR_LO, 0x0000U);
	if (ret)
		goto out_release;
	ret = ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_PCS,
				       MVL_PCS_RAM_ADDR_HI, 0x0010U);
	if (ret)
		goto out_release;

	dev_info(dev, "Downloading 88X3310 firmware (%zu bytes) over MDIO...\n",
		 payload_len);

	for (i = 0; i < payload_len; i += 2) {
		u16 word = (u16)payload[i] | ((u16)payload[i + 1] << 8);

		ret = ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_PCS,
					       MVL_PCS_RAM_DATA, word);
		if (ret) {
			dev_err(dev, "88X3310 MDIO download failed at offset %zu (%d)\n",
				i, ret);
			goto out_release;
		}
		if ((i & 0x3ffeU) == 0)
			cond_resched();
	}

	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PCS,
				      MVL_PCS_RAM_CSUM, &hw_csum);
	if (ret)
		goto out_release;
	if (hw_csum != expected_csum) {
		dev_err(dev, "88X3310 RAM checksum mismatch (hw=0x%04x expected=0x%04x)\n",
			hw_csum, expected_csum);
		ret = -EIO;
		goto out_release;
	}

	/* Start AppCode: 1.C050 bit 6 = 1 */
	ret = mvl_rmw(mvl->phy_addr, MVL_MMD_PMAPMD, MVL_PMAPMD_BOOT_STATUS,
		      MVL_BOOT_APP_START_CMD, MVL_BOOT_APP_START_CMD);
	if (ret)
		goto out_release;
	msleep(500);

out_release:
	release_firmware(fw);
	return ret;
}

static int mvl_configure_usxgmii_and_leds(struct device *dev,
					  struct ca_saturn_mvl *mvl)
{
	int ret;

	/* Select USXGMII MAC interface (31.F001[2:0] = 7) and SW reset C-unit */
	ret = mvl_rmw(mvl->phy_addr, MVL_MMD_CUNIT, MVL_CUNIT_MODE_CFG,
		      0x0007U, 0x0007U);
	if (ret)
		return ret;
	msleep(10);

	ret = mvl_rmw(mvl->phy_addr, MVL_MMD_CUNIT, MVL_CUNIT_MODE_CFG,
		      0x8000U, 0x8000U);
	if (ret)
		return ret;
	msleep(10);

	/* Nokia XS-010X-Q RJ45 LED configuration (from stock mvl_phy_init) */
	ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_CUNIT,
				 MVL_CUNIT_LED0_CTRL, 0x0128U);
	ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_CUNIT,
				 MVL_CUNIT_LED1_CTRL, 0x0058U);
	ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_CUNIT,
				 MVL_CUNIT_LED2_CTRL, 0x0128U);
	mvl_rmw(mvl->phy_addr, MVL_MMD_CUNIT, MVL_CUNIT_LED_BLINK,
		0x0700U, 0x0400U);

	dev_info(dev, "88X3310 configured for USXGMII (FW %u.%u.%u.%u)\n",
		 mvl->fw_ver[0], mvl->fw_ver[1], mvl->fw_ver[2], mvl->fw_ver[3]);
	return 0;
}

int ca_saturn_mvl_bringup(struct device *dev, struct ca_saturn_mvl *mvl)
{
	u16 boot_sts = 0;
	int i, ret;

	if (!mvl->present)
		return -ENODEV;
	if (mvl->fw_loaded)
		return 0;

	ca_saturn_mdio_set_speed(4000U);

	/* Check if AppCode is already running (e.g., warm reboot or bootloader) */
	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PMAPMD,
				      MVL_PMAPMD_BOOT_STATUS, &boot_sts);
	if (ret)
		return ret;

	if (!(boot_sts & MVL_BOOT_APP_STARTED) || (boot_sts & MVL_BOOT_FATAL_ERR)) {
		ret = mvl_download_ram_fw(dev, mvl);
		if (ret)
			return ret;

		for (i = 0; i < 1500; i++) {
			ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PMAPMD,
						      MVL_PMAPMD_BOOT_STATUS, &boot_sts);
			if (!ret && (boot_sts & MVL_BOOT_APP_STARTED))
				break;
			msleep(1);
		}
		if (!(boot_sts & MVL_BOOT_APP_STARTED)) {
			dev_err(dev, "88X3310 AppCode failed to start (1.C050=0x%04x)\n",
				boot_sts);
			return -ETIMEDOUT;
		}
		if (boot_sts & MVL_BOOT_FATAL_ERR) {
			dev_err(dev, "88X3310 fatal boot error (1.C050=0x%04x)\n",
				boot_sts);
			return -EIO;
		}
	}

	mvl_read_fw_version(mvl);
	ret = mvl_configure_usxgmii_and_leds(dev, mvl);
	if (ret)
		return ret;

	mvl->fw_loaded = true;
	return 0;
}

int ca_saturn_mvl_read_status(struct ca_saturn_mvl *mvl,
			      struct ca_mvl_status *st)
{
	u16 cssr1 = 0;
	int ret;

	memset(st, 0, sizeof(*st));
	st->speed_mbps = -1;

	if (!mvl->present || !mvl->fw_loaded)
		return -ENODEV;

	/* Read twice to clear latched status bits if any */
	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PCS,
				      MVL_PCS_CSSR1, &cssr1);
	if (ret)
		return ret;
	ret = ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PCS,
				      MVL_PCS_CSSR1, &cssr1);
	if (ret)
		return ret;

	ca_saturn_mvl_decode_cssr1(cssr1, st);
	return 0;
}

/*
 * Cortina CA8271S XFI1 USXGMII software auto-negotiation handshake.
 * Matches __usxgmii_do_sw_an() in stock ca-ne.ko:
 *   1. Trigger 88X3310 H-unit USXGMII AN (4.F0A0 = 0x0168) and read partner
 *      speed word from 4.F0A6[11:9] (falling back to copper CSSR1 speed).
 *   2. Pulse XFI1 USXGMII ACK (0x5848 BIT(0) for 1.6 ms).
 *   3. Transmit IDLEs (0x5848 BIT(24)), enable RX IDLE detect (0x581c BIT(24),
 *      0x5850 BIT(16)), and wait for 3 consecutive IDLE words (0x5818 BIT(24)).
 *   4. Program XFI1_LINKSPDCTL[2:0] = speed, pulse BIT(15), release IDLE mode,
 *      enable XFI1 PCS paths (0x5804 |= 0x63), and sync XGE1_SPEED_CTRL BIT(31).
 */
int ca_saturn_usxgmii_sw_an(struct device *dev, void __iomem *ne,
			    struct ca_saturn_mvl *mvl, u8 target_code)
{
	u32 v, tx_ctrl, rx_idle, rx_ctrl, spd_reg;
	u16 an_sts = 0;
	u8 speed_code = target_code;
	int attempt, wait;

	/* Wait for 10G USXGMII SerDes PCS lock before handshaking */
	for (wait = 0; wait < 200; wait++) {
		v = readl(ne + XFI1_USXGMII_INT);
		if (v & BIT(8)) {
			writel(v, ne + XFI1_USXGMII_INT);
			break;
		}
		if (readl(ne + XFI1_10G_STS) & BIT(12))
			break;
		msleep(1);
	}

	for (attempt = 0; attempt < 6; attempt++) {
		ca_saturn_mdio_c45_write(mvl->phy_addr, MVL_MMD_PHYXS,
					 MVL_PHYXS_USXGMII_CTRL, 0x0168U);
		msleep(100);

		an_sts = 0;
		ca_saturn_mdio_c45_read(mvl->phy_addr, MVL_MMD_PHYXS,
					MVL_PHYXS_USXGMII_AN_STS, &an_sts);

		v = readl(ne + XFI1_USXGMII_AN_CFG);
		v &= ~(BIT(0) | BIT(8));
		writel(v, ne + XFI1_USXGMII_AN_CFG);

		/* Pulse ACK */
		v = readl(ne + XFI1_USXGMII_TX_CTRL);
		writel(v | BIT(0), ne + XFI1_USXGMII_TX_CTRL);
		udelay(1600);
		writel(v & ~BIT(0), ne + XFI1_USXGMII_TX_CTRL);

		if (an_sts != 0x0000U && an_sts != 0xffffU) {
			u8 an_spd = (an_sts >> 9) & 0x7U;

			if (an_spd <= USXGMII_SPEED_5G)
				speed_code = an_spd;
			break;
		}
	}

	/* Enter IDLE transmit & detect phase */
	tx_ctrl = readl(ne + XFI1_USXGMII_TX_CTRL);
	tx_ctrl = (tx_ctrl | BIT(24)) & ~(BIT(16) | BIT(8) | BIT(0));
	writel(tx_ctrl, ne + XFI1_USXGMII_TX_CTRL);

	rx_idle = readl(ne + XFI1_USXGMII_RX_IDLE);
	rx_idle = (rx_idle & ~(BIT(16) | BIT(12))) | BIT(24);
	writel(rx_idle, ne + XFI1_USXGMII_RX_IDLE);

	rx_ctrl = readl(ne + XFI1_USXGMII_RX_CTRL);
	rx_ctrl = (rx_ctrl & ~(BIT(8) | BIT(0))) | BIT(16);
	writel(rx_ctrl, ne + XFI1_USXGMII_RX_CTRL);

	for (wait = 0; wait < 2000; wait++) {
		v = readl(ne + XFI1_USXGMII_INT);
		if (v & BIT(24)) {
			writel(v, ne + XFI1_USXGMII_INT);
			break;
		}
		udelay(10);
	}

	/* Latch negotiated speed into XFI1_LINKSPDCTL[2:0] and pulse BIT(15) */
	spd_reg = (readl(ne + XFI1_LINKSPDCTL) & ~0x8007U) |
		  (speed_code & 0x7U);
	writel(spd_reg, ne + XFI1_LINKSPDCTL);
	writel(spd_reg | BIT(15), ne + XFI1_LINKSPDCTL);

	/* Exit IDLE transmit & detect phase */
	writel(tx_ctrl & ~BIT(24), ne + XFI1_USXGMII_TX_CTRL);
	writel(rx_idle & ~BIT(24), ne + XFI1_USXGMII_RX_IDLE);
	writel(rx_ctrl & ~BIT(16), ne + XFI1_USXGMII_RX_CTRL);

	/* Enable XFI1 PCS data path */
	writel(readl(ne + XFI1_PCS_CTRL) | 0x63U, ne + XFI1_PCS_CTRL);
	udelay(100);

	/* Sync XGE1 rate adaptation bit: set BIT(31) for <= 1G, clear for >= 2.5G */
	v = readl(ne + XGE1_SPEED_CTRL);
	if (speed_code < USXGMII_SPEED_10G)
		v |= BIT(31);
	else
		v &= ~BIT(31);
	writel(v, ne + XGE1_SPEED_CTRL);

	mvl->active_code = speed_code;
	mvl->usxgmii_synced = true;

	dev_info(dev,
		 "XFI1 USXGMII SW-AN complete (speed_code=%u, %d Mbps, an_sts=0x%04x, idle_wait=%d)\n",
		 speed_code, ca_saturn_usxgmii_code_to_mbps(speed_code),
		 an_sts, wait);
	return 0;
}
