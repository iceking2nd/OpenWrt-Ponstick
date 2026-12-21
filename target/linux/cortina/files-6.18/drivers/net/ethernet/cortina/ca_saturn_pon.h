/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Cortina Access Saturn (CA8271S) Multi-Mode PON Driver Interface
 * Supports XG-PON1, XGS-PON, GPON, 10G/10G-EPON, 10G/1G-EPON, and 1G-EPON.
 */

#ifndef _CA_SATURN_PON_H_
#define _CA_SATURN_PON_H_

#include <linux/io.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/wait.h>

struct platform_device;
struct net_device;
struct saturn_pon;

/* Matches scfg.txt CFG_ID_PON_MAC_MODE numbering */
enum saturn_pon_mode {
	SATURN_PON_MODE_OFF		= -1,
	SATURN_PON_MODE_EPON_1G		= 0,
	SATURN_PON_MODE_EPON_D10G	= 1,	/* 10G DS / 1G US */
	SATURN_PON_MODE_EPON_BI10G	= 2,	/* 10G DS / 10G US */
	SATURN_PON_MODE_GPON		= 3,	/* 2.5G DS / 1.25G US */
	SATURN_PON_MODE_XGPON1		= 4,	/* 10G DS / 2.5G US */
	SATURN_PON_MODE_XGSPON		= 5,	/* 10G DS / 10G US */
	SATURN_PON_MODE_MAX		= 6,
};

#define SATURN_GLB_BASE		0xbc100000UL
#define SATURN_PON_BASE		0xb4030000UL
#define SATURN_PSDS_OFF		0xa000U

/* Global block offsets (from SATURN_GLB_BASE = 0xbc100000) */
#define GLB_JTAG_ID		0x0000
#define GLB_EPON_CNTL		0x0004
#define GLB_GPON_CNTL		0x000c
#define GLB_PON_CNTL		0x001c
#define GLB_OPT_MOD_CNTL	0x0020	/* bit 2: opt_mod_absent */
#define GLB_PHY_CTRL		0x0024	/* bit 0: EPON(1)/GPON(0), 1:PCS rst, 2:ANA rst */
#define GLB_BLK_RST		0x0028
#define GLB_RX_POL_CTRL		0x0054	/* bit 10: rx polarity invert */
#define GLB_PON_INTE		0x00dc	/* bit 8: PON top IRQ gate to vecintc[2] */
#define GLB_DPHY_RST		0x9004	/* bit 0: PSDS en, bit 4: laser BEN, bit 5: PLL en */

/* PDC & PUC offsets (from SATURN_PON_BASE = 0xb4030000) */
#define PUC_US_OMCI_HDR_A_CFG	0x8128
#define PDC_CTRL		0x9014
#define PDC_MAP_MEM_ACCESS	0x9020
#define PDC_MAP_MEM_DATA0	0x9024
#define PDC_MAP_MEM_DATA1	0x9028

#define SATURN_MAX_TCONTS	32
#define SATURN_MAX_GEMS		128
#define SATURN_MAX_LLIDS	32
#define SATURN_PKT_MAX_LEN	2048

struct saturn_pon_tcont {
	bool valid;
	u16 alloc_id;
	bool omci;
};

struct saturn_pon_gem {
	bool valid;
	u16 gem_id;
	u8 tcont_idx;
	bool mc;
	bool aes;
};

struct saturn_pon_ops {
	const char *name;
	int (*init)(struct saturn_pon *p, enum saturn_pon_mode mode);
	void (*stop)(struct saturn_pon *p);
	void (*irq)(struct saturn_pon *p);
	void (*refresh_state)(struct saturn_pon *p);
	void (*apply_identity)(struct saturn_pon *p);
	int (*set_tcont)(struct saturn_pon *p, u8 idx, u16 alloc_id, bool valid, bool omci);
	int (*set_gem)(struct saturn_pon *p, u8 idx, u16 gem_id, u8 tcont_idx,
		       bool valid, bool mc, bool aes);
	int (*set_llid)(struct saturn_pon *p, u8 idx, bool enable);
	int (*dump_regs)(struct saturn_pon *p, char *buf, size_t max_len);
};

struct saturn_pon {
	struct device *parent_dev;
	struct device *sysfs_dev;
	struct net_device *ndev;
	void __iomem *glb;
	void __iomem *pon;
	struct mutex lock;

	int pon_irq;
	bool irq_enabled;
	unsigned long irq_count;

	enum saturn_pon_mode mode;
	const struct saturn_pon_ops *ops;
	bool psds_synced;
	u8 burst_polarity;
	bool laser_enabled;
	bool bridge_enabled;

	/* Identity & live ONU status */
	u8 serial[8];		/* 4-byte ASCII vendor + 4-byte VSSN */
	u8 reg_id[36];		/* XG-PON/XGS-PON Reg ID or GPON 10B password */
	u8 mac_addr[6];		/* EPON ONU MAC address */
	u16 onu_id;
	u32 eqd;
	u8 onu_state;		/* 0=O1/UNREG, 1=O2-3, 2=O4, 3=O5, 4=O6, 5=O7 */
	u32 llid_reg_mask;	/* EPON registered LLID bitmask (bits 0..31) */
	u16 llid_val[SATURN_MAX_LLIDS];

	/* Software shadow tables */
	struct saturn_pon_tcont tconts[SATURN_MAX_TCONTS];
	struct saturn_pon_gem gems[SATURN_MAX_GEMS];

	/* OMCI / EPON OAM packet char device (/dev/saturn_omci) */
	struct miscdevice pkt_misc;
	bool pkt_misc_reg;
	spinlock_t rx_lock;
	DECLARE_KFIFO(rx_fifo, u8, 32768);
	wait_queue_head_t rx_wait;
	unsigned long omci_rx_pkts;
	unsigned long omci_tx_pkts;
};

static inline u32 pon_glb_rd(struct saturn_pon *p, u32 off)
{
	return readl(p->glb + off);
}

static inline void pon_glb_wr(struct saturn_pon *p, u32 off, u32 val)
{
	writel(val, p->glb + off);
}

static inline u32 pon_rd(struct saturn_pon *p, u32 off)
{
	return readl(p->pon + off);
}

static inline void pon_wr(struct saturn_pon *p, u32 off, u32 val)
{
	writel(val, p->pon + off);
}

void saturn_psds_burst_enable(struct saturn_pon *p, bool enable);
void saturn_pdc_map_set(struct saturn_pon *p, u8 idx, u8 ldpid, u8 lspid,
			u8 cos, bool fe_bypass);

/* Mode backend ops */
extern const struct saturn_pon_ops saturn_xgpon_ops;
extern const struct saturn_pon_ops saturn_gpon_ops;
extern const struct saturn_pon_ops saturn_epon_ops;

/* Hooks between ca_saturn_eth and ca_saturn_pon */
#if IS_ENABLED(CONFIG_CA_SATURN_PON)
int ca_saturn_pon_probe(struct platform_device *pdev, struct net_device *ndev);
void ca_saturn_pon_remove(struct platform_device *pdev);
bool ca_saturn_pon_rx_pkt(const u8 *data, u32 len, u8 lspid, u8 cos);
int ca_saturn_eth_tx_pon(struct net_device *ndev, const u8 *data, u32 len,
			 u8 cos, u16 pol_id);
void ca_saturn_eth_set_pon_bridge(struct net_device *ndev, bool enable);
#else
static inline int ca_saturn_pon_probe(struct platform_device *pdev,
				      struct net_device *ndev)
{
	return 0;
}
static inline void ca_saturn_pon_remove(struct platform_device *pdev)
{
}
static inline bool ca_saturn_pon_rx_pkt(const u8 *data, u32 len, u8 lspid, u8 cos)
{
	return false;
}
#endif

#endif /* _CA_SATURN_PON_H_ */
