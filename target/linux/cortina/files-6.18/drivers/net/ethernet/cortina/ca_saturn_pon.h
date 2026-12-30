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
#include <linux/workqueue.h>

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
#define PUC_PVTBL_ACCESS	0x8000
#define PUC_PVTBL_DATA0		0x8004
#define PUC_PVTBL_DATA1		0x8008
#define PUC_PVTBL_DATA2		0x800c
#define PUC_PVTBL_DATA3		0x8010
#define PUC_PVTBL_DATA4		0x8014
#define PUC_VOQMAP		0x804c
#define PUC_BTC_CFG		0x8050
#define PUC_CFG			0x808c
#define PUC_CTRL		0x80b4
#define PUC_VOQBP_ACCESS	0x80b8
#define PUC_VOQBP_DATA		0x80bc
#define PUC_VOQFLUSH		0x80c4
#define PUC_US_OMCI_HDR_A_CFG	0x8128
#define PUC_US_OMCI_HP_HDR_A	0x812c
#define PUC_BMC_OMCI_PKT_CNT	0x8140
#define PDC_CNTCFG		0x9000
#define PDC_CTRL		0x9014
#define PDC_MAP_MEM_ACCESS	0x9020
#define PDC_MAP_MEM_DATA0	0x9024	/* pol/no_drop/bit17 */
#define PDC_MAP_MEM_DATA1	0x9028	/* cos[2:0] | ldpid[8:3] | lspid[14:9] | fe_bypass[15] */

#define SATURN_WAN_LSPID	0x18
#define SATURN_OMCI_US_GEM_IDX	6
#define SATURN_OMCI_HP_GEM_IDX	7
#define SATURN_MAX_TCONTS	32
#define SATURN_MAX_GEMS		128
#define SATURN_MAX_LLIDS	32
#define SATURN_EPON_VLAN_PORTS	8
#define SATURN_EPON_MCAST_MAX	16
#define SATURN_MAX_SVC_RULES	32
/* Port 6 / Port 7 ILPB cls_length is 24 (entries 0..23 and 32..55);
 * slots 22..23 on Port 6 are reserved for untagged MY_MAC/ARP CPU0 traps.
 */
#define SATURN_GPON_MYMAC_CLS_SLOT	22
#define SATURN_GPON_ARP_CLS_SLOT	23
#define SATURN_PKT_MAX_LEN	2048
#define SATURN_EPON_PORT_ETH_STATS	42
#define SATURN_EPON_PORT_MPCP_STATS	5
#define SATURN_EPON_LLID_ETH_STATS	36
#define SATURN_EPON_LLID_MPCP_STATS	9
#define SATURN_EPON_MPCP_MIB_STATS	10
#define SATURN_EPON_FEC_STATS		9

struct saturn_pon_svc_rule {
	bool valid;
	bool mc;
	u8 gem_idx;
	u8 tcont_idx;
	u16 router_vid;
	u16 olt_vid;
};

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

struct saturn_epon_mpcp_status {
	u32 llid_mode;
	u32 reg_mask;
	u32 llid_en_mask;
	u16 sync_time;
	u16 retry_times;
	u8 reg_flag;
	u8 olt_mac[6];
	u16 llid_val[SATURN_MAX_LLIDS];
};

struct saturn_epon_fec_status {
	u8 enabled;
	u8 mode;
	u32 stats[SATURN_EPON_FEC_STATS];
};

struct saturn_epon_stats {
	u32 mpcp_mib[SATURN_EPON_MPCP_MIB_STATS];
	u32 port_eth[SATURN_EPON_PORT_ETH_STATS];
	u32 port_mpcp[SATURN_EPON_PORT_MPCP_STATS];
	u32 llid_eth[SATURN_EPON_LLID_ETH_STATS];
	u32 llid_mpcp[SATURN_EPON_LLID_MPCP_STATS];
};

struct saturn_pon_ops {
	const char *name;
	int (*init)(struct saturn_pon *p, enum saturn_pon_mode mode);
	void (*stop)(struct saturn_pon *p);
	void (*irq)(struct saturn_pon *p);
	void (*refresh_state)(struct saturn_pon *p);
	void (*apply_identity)(struct saturn_pon *p);
	void (*set_omci_msk)(struct saturn_pon *p, const u8 msk[16]);
	void (*sign_omci_tx)(struct saturn_pon *p, u8 *buf, u32 len);
	int (*set_tcont)(struct saturn_pon *p, u8 idx, u16 alloc_id, bool valid, bool omci);
	int (*set_gem)(struct saturn_pon *p, u8 idx, u16 gem_id, u8 tcont_idx,
		       bool valid, bool mc, bool aes);
	int (*set_llid)(struct saturn_pon *p, u8 idx, bool enable);
	int (*set_enc_mode)(struct saturn_pon *p, u8 mode);
	int (*set_enc_key)(struct saturn_pon *p, u8 llid, u8 key_idx,
			   const u8 key[16]);
	int (*set_enc_enable)(struct saturn_pon *p, u8 llid, u8 key_idx,
			      bool enable);
	int (*set_mpcp_timer)(struct saturn_pon *p, u16 timeout, u8 id);
	int (*get_mpcp_timer)(struct saturn_pon *p, u16 *timeout, u8 *id);
	int (*set_queue_thresholds)(struct saturn_pon *p, const u16 t[4]);
	int (*get_queue_thresholds)(struct saturn_pon *p, u16 t[4]);
	int (*get_mpcp_status)(struct saturn_pon *p,
			       struct saturn_epon_mpcp_status *st);
	int (*set_laser_mode)(struct saturn_pon *p, u8 mode);
	int (*get_laser_mode)(struct saturn_pon *p, u8 *mode);
	int (*get_fec)(struct saturn_pon *p, struct saturn_epon_fec_status *st);
	int (*set_fec)(struct saturn_pon *p, bool enable, u8 mode);
	int (*get_stats)(struct saturn_pon *p, u8 llid,
			 struct saturn_epon_stats *st);
	int (*set_mib_clear)(struct saturn_pon *p, bool clear);
	int (*set_llid_loopback)(struct saturn_pon *p, u8 llid, bool enable,
				 u8 mode);
	int (*set_llid_traffic)(struct saturn_pon *p, u8 llid, bool enable);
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
	struct delayed_work epon_reg_work;

	enum saturn_pon_mode mode;
	const struct saturn_pon_ops *ops;
	bool psds_synced;
	u8 burst_polarity;
	u8 laser_mode;
	bool laser_enabled;
	bool bridge_enabled;
	u16 wan_gem_id;
	u16 wan_vid;
	u8 wan_slot;

	/* Identity & live ONU status */
	u8 serial[8];		/* 4-byte ASCII vendor + 4-byte VSSN */
	u8 reg_id[36];		/* XG-PON/XGS-PON Reg ID or GPON 10B password */
	u8 mac_addr[6];		/* EPON ONU MAC address */
	u8 pon_tag[8];		/* XG-PON/XGS-PON PON_TAG from Profile PLOAM */
	bool pon_tag_valid;
	u8 msk[16];		/* ME 332 negotiated MSK (clears on leaving O5) */
	bool msk_valid;
	u8 omci_ik[16];		/* Derived G.987.3 OMCI_IK for AES-128-CMAC MIC */
	bool omci_ik_valid;
	u16 onu_id;
	u32 eqd;
	u32 usbg_omci_reg;	/* Read-back of XGPN_USBG_XGEM[6] (US OMCI slot) */
	u8 onu_state;		/* 0=O1/UNREG, 1=O2-3, 2=O4, 3=O5, 4=O6, 5=O7 */
	u32 llid_reg_mask;	/* EPON registered LLID bitmask (bits 0..31) */
	u32 llid_en_mask;	/* EPON LLID indices enabled for registration */
	u8 epon_enc_mode;	/* 0/1/2/4/5: EPON encryption mode */
	u8 epon_key[2][16];	/* per-key-index EPON key material (never logged) */
	u8 epon_key_valid[2];
	u8 epon_enc_on[2];
	u8 epon_stats_llid;
	u8 epon_loopback_mode;
	u32 epon_loopback_mask;
	u32 epon_traffic_mask;
	u16 llid_val[SATURN_MAX_LLIDS];

	/* Software shadow tables */
	struct saturn_pon_tcont tconts[SATURN_MAX_TCONTS];
	struct saturn_pon_gem gems[SATURN_MAX_GEMS];
	struct saturn_pon_svc_rule svc_rules[SATURN_MAX_SVC_RULES];

	/* OMCI / EPON OAM packet char device (/dev/saturn_omci) */
	struct miscdevice pkt_misc;
	bool pkt_misc_reg;
	spinlock_t rx_lock;
	DECLARE_KFIFO(rx_fifo, u8, 32768);
	wait_queue_head_t rx_wait;
	unsigned long omci_rx_pkts;
	unsigned long omci_tx_pkts;
	unsigned long oam_epoch; /* odd for an active EPON channel */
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
int saturn_pdc_map_set(struct saturn_pon *p, u8 idx, u8 ldpid, u8 lspid,
			u8 cos, bool fe_bypass);
int saturn_pdc_map_set_raw(struct saturn_pon *p, u8 idx, u32 d0, u32 d1);
void saturn_epon_reg_work(struct work_struct *work);

/* Mode backend ops */
extern const struct saturn_pon_ops saturn_xgpon_ops;
extern const struct saturn_pon_ops saturn_gpon_ops;
extern const struct saturn_pon_ops saturn_epon_ops;

/* Hooks between ca_saturn_eth and ca_saturn_pon */
#if IS_ENABLED(CONFIG_CA_SATURN_PON)
int ca_saturn_pon_probe(struct platform_device *pdev, struct net_device *ndev);
void ca_saturn_pon_remove(struct platform_device *pdev);
bool ca_saturn_pon_rx_pkt(const u8 *data, u32 len, u8 lspid, u8 cos);
int ca_saturn_eth_tx_pon_dpid(struct net_device *ndev, const u8 *data, u32 len,
			      u8 ldpid, u8 cos, u16 pol_id);
int ca_saturn_eth_tx_pon(struct net_device *ndev, const u8 *data, u32 len,
			 u8 cos, u16 pol_id);
enum saturn_hl_test {
	SATURN_TEST_ACTION,
	SATURN_TEST_ENTRY,
	SATURN_TEST_EGRESS,
	SATURN_TEST_PAIR,
	SATURN_TEST_PATH,
	SATURN_TEST_PROFILE,
};
ssize_t ca_saturn_eth_ingress_status(struct net_device *ndev, char *buf);
int ca_saturn_eth_hl_test(struct net_device *ndev, enum saturn_hl_test mode);
ssize_t ca_saturn_eth_l3fe_status(struct net_device *ndev, char *buf);
void ca_saturn_eth_wan_path(struct net_device *ndev, u8 gem, u8 tc, u16 vid);
void ca_saturn_eth_set_pon_bridge(struct net_device *ndev, bool enable, bool epon);
int ca_saturn_eth_wan_cls(struct net_device *ndev, u16 vid);
void ca_saturn_eth_clear_svc_rules(struct net_device *ndev, bool keep_wan);
int ca_saturn_eth_set_svc_rule(struct net_device *ndev, u8 slot, u8 gem_idx,
			       u8 tcont_idx, u16 router_vid, u16 olt_vid,
			       bool mc);
int ca_saturn_eth_epon_vlan_clear(struct net_device *ndev, u8 port);
int ca_saturn_eth_epon_vlan_config(struct net_device *ndev, u8 port, u8 mode,
				   u16 tpid, u16 vid);
int ca_saturn_eth_epon_vlan_default(struct net_device *ndev, u8 port,
				    u16 tpid, u16 vid);
int ca_saturn_eth_epon_vlan_entry(struct net_device *ndev, u8 port,
				  u16 old_tpid, u16 old_vid,
				  u16 new_tpid, u16 new_vid);
int ca_saturn_eth_epon_vlan_apply(struct net_device *ndev, u8 port);
ssize_t ca_saturn_eth_epon_vlan_status(struct net_device *ndev, char *buf,
				       size_t size);
int ca_saturn_eth_epon_cls_rule(struct net_device *ndev, u8 slot,
				u16 ethertype, u16 match_vid, u8 dpid,
				u8 action, u16 new_vid);
int ca_saturn_eth_epon_cls_clear(struct net_device *ndev, u8 slot);
int ca_saturn_eth_epon_vlan_action(struct net_device *ndev, u8 slot,
				   u16 match_vid, u8 dpid, u8 action,
				   u16 new_vid);
int ca_saturn_eth_epon_mcast_add(struct net_device *ndev, const u8 mac[6],
				 u16 vid, u64 ports);
int ca_saturn_eth_epon_mcast_del(struct net_device *ndev, const u8 mac[6],
				 u16 vid);
ssize_t ca_saturn_eth_epon_mcast_status(struct net_device *ndev, char *buf,
					size_t size);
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
static inline int ca_saturn_eth_epon_vlan_clear(struct net_device *ndev, u8 port)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_vlan_config(struct net_device *ndev,
						 u8 port, u8 mode, u16 tpid, u16 vid)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_vlan_default(struct net_device *ndev,
						  u8 port, u16 tpid, u16 vid)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_vlan_entry(struct net_device *ndev,
						u8 port, u16 old_tpid,
						u16 old_vid, u16 new_tpid,
						u16 new_vid)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_vlan_apply(struct net_device *ndev, u8 port)
{
	return -EOPNOTSUPP;
}
static inline ssize_t ca_saturn_eth_epon_vlan_status(struct net_device *ndev,
						     char *buf, size_t size)
{
	return 0;
}
static inline int ca_saturn_eth_epon_cls_rule(struct net_device *ndev,
					      u8 slot, u16 ethertype,
					      u16 match_vid, u8 dpid,
					      u8 action, u16 new_vid)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_cls_clear(struct net_device *ndev, u8 slot)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_vlan_action(struct net_device *ndev,
						 u8 slot, u16 match_vid,
						 u8 dpid, u8 action,
						 u16 new_vid)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_mcast_add(struct net_device *ndev,
					       const u8 mac[6], u16 vid,
					       u64 ports)
{
	return -EOPNOTSUPP;
}
static inline int ca_saturn_eth_epon_mcast_del(struct net_device *ndev,
					       const u8 mac[6], u16 vid)
{
	return -EOPNOTSUPP;
}
static inline ssize_t ca_saturn_eth_epon_mcast_status(struct net_device *ndev,
						      char *buf, size_t size)
{
	return 0;
}
#endif

#endif /* _CA_SATURN_PON_H_ */
