/* SPDX-License-Identifier: GPL-2.0-only */
/* pon_hal.h — Unified hardware abstraction layer for non-Falcon PON SoCs (PRX300 / Saturn). */
#ifndef OMNG_LIB_GPON_PON_HAL_H
#define OMNG_LIB_GPON_PON_HAL_H

#include "base/base.h"

enum pon_hal_soc {
	PON_HAL_SOC_FALCON = 0,
	PON_HAL_SOC_PRX300 = 1,
	PON_HAL_SOC_SATURN = 2,
};

#define PON_HAL_MODE_UNKNOWN		0u
#define PON_HAL_MODE_GPON		1u
#define PON_HAL_MODE_XGPON		2u
#define PON_HAL_MODE_XGSPON		3u

#define PON_HAL_MBOX_D_WRITE		0u
#define PON_HAL_MBOX_D_READ		1u

#define PON_HAL_FW_VERSION_CMD_ID	0x0001u
#define PON_HAL_OPTIC_CFG_CMD_ID	0x000au
#define PON_HAL_XGPON_CFG_CMD_ID	0x2003u
#define PON_HAL_GPON_CFG_CMD_ID		0x200fu
#define PON_HAL_PLOAMD_CFG_CMD_ID	0x201cu
#define PON_HAL_GTC_STATUS_CMD_ID	0x2023u
#define PON_HAL_PLOAM_STATE_CMD_ID	0x2024u
#define PON_HAL_OMCI_IK_CMD_ID		0x2027u
#define PON_HAL_BURST_PROFILE_CMD_ID	0x202du
#define PON_HAL_GTC_CFG_CMD_ID		0x2040u
#define PON_HAL_OMCI_CFG_CMD_ID		0x204bu
#define PON_HAL_XGPON_CRED_CMD_ID	0x2055u
#define PON_HAL_GPON_CRED_CMD_ID	0x2056u
#define PON_HAL_FEC_COUNTERS_CMD_ID	0x2081u
#define PON_HAL_PLOAM_DS_COUNTERS_CMD_ID 0x2085u
#define PON_HAL_PLOAM_US_COUNTERS_CMD_ID 0x2086u

struct pon_hal_ddm {
	s32 temp_c100;		/* temperature in 0.01 degC */
	u32 vcc_mv;		/* supply voltage in mV */
	u32 bias_ua;		/* TX bias current in uA */
	u32 tx_nw;		/* TX optical power in nW */
	u32 rx_nw;		/* RX optical power in nW */
	u16 raw_temp;		/* SFF-8472 A2[96..97] */
	u16 raw_vcc;		/* SFF-8472 A2[98..99] */
	u16 raw_bias;		/* SFF-8472 A2[100..101] */
	u16 raw_tx;		/* SFF-8472 A2[102..103] */
	u16 raw_rx;		/* SFF-8472 A2[104..105] */
	u8 status_ctrl;		/* SFF-8472 A2[110] */
	bool tx_enabled;
	bool rx_los;
};

/* Active non-Falcon platform detection. */
enum pon_hal_soc pon_hal_soc(void);
bool pon_hal_is_active(void);

static inline bool pon_hal_is_prx300(void)
{
	return pon_hal_soc() == PON_HAL_SOC_PRX300;
}

static inline bool pon_hal_is_saturn(void)
{
	return pon_hal_soc() == PON_HAL_SOC_SATURN;
}

/* Platform host LAN / LCT interface names ("eth0" on Saturn, "eth0_0" / "eth0_0_1_lct" on PRX300). */
const char *pon_hal_lan_ifname(void);
const char *pon_hal_lct_ifname(void);

/* Shared network interface flag helpers (SIOCSIFFLAGS). */
int pon_hal_if_set_flags(const char *ifname, unsigned int add_flags);
int pon_hal_if_set_up(const char *ifname);
int pon_hal_if_set_down(const char *ifname);

/* Send a PON FW mailbox command (PRX300 Generic Netlink; -EOPNOTSUPP on Saturn). */
int pon_hal_mbox_send(u16 cmd, u8 rw, const void *in, u32 in_len, void *out, u32 out_cap);

/* Reset PON IP into the requested PON mode (PON_HAL_MODE_*). */
int pon_hal_mbox_reset(u8 mode);

/* Query current PLOAM state (normalized to 0..7). */
int pon_hal_ploam_state_get(u32 *curr, u32 *prev, u32 *elapsed_ms);

/* Query live GTC status (ONU-ID, EqD, response time, DS/US FEC). */
struct pon_hal_gtc_status {
	u32 onu_id;
	u32 eqd;
	u32 response_time;
	u32 psm_state;
	u32 gtc_stat;
	bool ds_fec;
	bool us_fec;
};
int pon_hal_gtc_status_get(struct pon_hal_gtc_status *st);

/* Live FEC counters. */
struct pon_hal_fec_counters {
	u64 words_corr;
	u64 words_uncorr;
	u64 bytes_corr;
	u64 fec_sec;
	u64 frames;
	u64 words;
};
#define PON_HAL_FEC_WORDS_PER_FRAME 627u
int pon_hal_fec_counters_get(struct pon_hal_fec_counters *fc);
void pon_hal_fec_decode(const u8 *rep, struct pon_hal_fec_counters *fc);

/* PON FW PLOAM message counters. */
enum pon_hal_ploam_ds_counter {
	PON_HAL_PLOAM_DS_BURST_PROFILE,
	PON_HAL_PLOAM_DS_ASSIGN_ONU_ID,
	PON_HAL_PLOAM_DS_RANGING_TIME,
	PON_HAL_PLOAM_DS_DEACTIVATE_ONU_ID,
	PON_HAL_PLOAM_DS_DISABLE_SERIAL_NUMBER,
	PON_HAL_PLOAM_DS_REQUEST_REGISTRATION,
	PON_HAL_PLOAM_DS_ASSIGN_ALLOC_ID,
	PON_HAL_PLOAM_DS_KEY_CONTROL,
	PON_HAL_PLOAM_DS_SLEEP_ALLOW,
	PON_HAL_PLOAM_DS_CALIBRATION_REQUEST,
	PON_HAL_PLOAM_DS_ADJUST_TX_WAVELENGTH,
	PON_HAL_PLOAM_DS_TUNING_CONTROL,
	PON_HAL_PLOAM_DS_SYSTEM_PROFILE,
	PON_HAL_PLOAM_DS_CHANNEL_PROFILE,
	PON_HAL_PLOAM_DS_PROTECTION_CONTROL,
	PON_HAL_PLOAM_DS_POWER_LEVEL,
	PON_HAL_PLOAM_DS_POWER_CONS_INQUIRE,
	PON_HAL_PLOAM_DS_RATE_CONTROL,
	PON_HAL_PLOAM_DS_REBOOT_ONU,
	PON_HAL_PLOAM_DS_UNKNOWN,
	PON_HAL_PLOAM_DS_MIC_ERRORS,
	PON_HAL_PLOAM_DS__N
};
enum pon_hal_ploam_us_counter {
	PON_HAL_PLOAM_US_SERIAL_NUMBER,
	PON_HAL_PLOAM_US_REGISTRATION,
	PON_HAL_PLOAM_US_KEY_REPORT,
	PON_HAL_PLOAM_US_ACKNOWLEDGE,
	PON_HAL_PLOAM_US_SLEEP_REQUEST,
	PON_HAL_PLOAM_US_TUNING_RESPONSE,
	PON_HAL_PLOAM_US_POWER_CONSUMPTION,
	PON_HAL_PLOAM_US_RATE_RESPONSE,
	PON_HAL_PLOAM_US__N
};
struct pon_hal_ploam_counters {
	u32 ds[PON_HAL_PLOAM_DS__N];
	u32 us[PON_HAL_PLOAM_US__N];
};
int pon_hal_ploam_counters_get(struct pon_hal_ploam_counters *c);
void pon_hal_ploam_counters_decode(const u8 *ds, u32 ds_len, const u8 *us, u32 us_len,
				   struct pon_hal_ploam_counters *c);

/* OMCI performance monitoring (RMON + FEC intervals). */
enum pon_hal_rmon_ctr {
	PON_HAL_RMON_RX_PKTS, PON_HAL_RMON_RX_BYTES, PON_HAL_RMON_RX_BC, PON_HAL_RMON_RX_MC, PON_HAL_RMON_RX_FCS,
	PON_HAL_RMON_RX_UNDER, PON_HAL_RMON_RX_OVER, PON_HAL_RMON_RX_FRAG, PON_HAL_RMON_RX_ALIGN, PON_HAL_RMON_RX64,
	PON_HAL_RMON_RX127, PON_HAL_RMON_RX255, PON_HAL_RMON_RX511, PON_HAL_RMON_RX1023, PON_HAL_RMON_RXMAX, PON_HAL_RMON_RX_DROP,
	PON_HAL_RMON_TX_PKTS, PON_HAL_RMON_TX_BYTES, PON_HAL_RMON_TX_BC, PON_HAL_RMON_TX_MC, PON_HAL_RMON_TX64, PON_HAL_RMON_TX127,
	PON_HAL_RMON_TX255, PON_HAL_RMON_TX511, PON_HAL_RMON_TX1023, PON_HAL_RMON_TXMAX, PON_HAL_RMON_TX_SGL_COL,
	PON_HAL_RMON_TX_MUL_COL, PON_HAL_RMON_TX_LATE_COL, PON_HAL_RMON_TX_EXC_COL, PON_HAL_RMON_TX_DROP,
	PON_HAL_RMON_TX_OVER,
	PON_HAL_RMON_TX_UNDER,
	PON_HAL_RMON__N
};
struct pon_hal_rmon {
	u64 v[PON_HAL_RMON__N];
};
#define PON_HAL_LAN_LPORT       4u
#define PON_HAL_GEM_LPORT       2u
struct pon_hal_pm_src {
	int (*fec)(struct pon_hal_fec_counters *fc);
	int (*rmon)(u16 logical_port, u32 subif_group, struct pon_hal_rmon *out);
	int (*gtc)(struct pon_hal_gtc_status *st);
};
void pon_hal_pm_set_src(const struct pon_hal_pm_src *src);
void pon_hal_pm_step(void);
void pon_hal_pm_tick(void);
void pon_hal_pm_interval_end(void);

/* Unified management / OMCI IP Host (ME 134 / 347) MAC resolution. */
void pon_hal_mgmt_mac(u8 mac[6]);
void pon_hal_iphost_mac_from_serial(const u8 *serial, u32 n, u8 mac[6]);
int pon_hal_iphost_mac(u8 mac[6]);

/* Query PON firmware / driver version string and fill GPON_FIO_ONU_VERSION_GET payload. */
int pon_hal_fw_version_get(char *out, u32 cap);
void pon_hal_version_fill(u8 *b, u32 len);

/* SFP / PMD EEPROM access & SFF-8472 DDM telemetry. */
void pon_hal_at24_ensure_bound(void);
int pon_hal_sfp_eeprom_read(int minor, u32 off, u8 *buf, u32 len);
int pon_hal_sfp_a0_write(const u8 *want, const u8 *cur, u32 len);
void pon_hal_ddm_fill_a2(const u8 a2[16], bool tx_en, bool rx_los, struct pon_hal_ddm *ddm);
int pon_hal_ddm_read(struct pon_hal_ddm *ddm);
int pon_hal_tx_disable_write(bool dis);

/* Emulate Falcon typed getters (TY_RX/TX/LT/DT/VCC/PLOAM/PSM/VERSION) for omcid & omng. */
int pon_hal_typed_ioctl(bool is_optic, u32 req, void *buf, u32 len);

/* Read host LAN link state & speed in Mbps. */
int pon_hal_lan_status(bool *up, u32 *speed_mbps);

struct pon_hal_mac_entry {
	u8 mac[6];
	u32 fid;
	u32 bp;
	u16 subif;
	int age;
	bool is_static;
	bool hit;
};

/* Switch RMON & MAC table (PRX300 GSWIP-3.1; -EOPNOTSUPP on Saturn). */
int pon_hal_gsw_rmon_ctp(u16 logical_port, u32 subif_group,
			 u64 *rx_bytes, u64 *tx_bytes,
			 u32 *rx_pkts, u32 *tx_pkts);
int pon_hal_gsw_mac_table(struct pon_hal_mac_entry *out, u32 cap);

/* Configure / read ONU Serial Number & Registration ID / Password. */
int pon_hal_cred_set(const u8 sn[8], const u8 *reg_id, u32 reg_len, u8 pon_mode);
void pon_hal_cred_get(u8 sn[8], u8 reg_id[36]);
int pon_hal_cred_hw_read(u8 sn[8], u8 reg_id[36], u8 *mode_out);

/* GEM netdevice helpers (PRX300 pon_eth; -EOPNOTSUPP on Saturn). */
int pon_hal_gem_netdev_add(const char *ifname, u8 gem_idx, u16 gem_id);
int pon_hal_gem_netdev_del(const char *ifname);

/* PON mode, PON-TAG, and TC-layer SN queries. */
u8 pon_hal_pon_mode_get(void);
int pon_hal_pon_tag_get(u8 pon_tag[8]);
int pon_hal_xgpon_sn_get(u8 sn[8]);

/* Install OMCI_IK after ME 332 mutual authentication (direct IK on PRX300, MSK-derived on Saturn). */
void pon_hal_omci_ik_set(const u8 omci_ik[16]);
int pon_hal_omci_ik_set_msk(const u8 msk[16]);

/* Non-blocking OMCI frame transport. */
int pon_hal_omci_sock_open(bool *is_packet_sock);
int pon_hal_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len);
int pon_hal_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len);

/* Translate Falcon omcid ioctls to the active backend. */
int pon_hal_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size);
void pon_hal_gem_tcont_hint(u16 gem_port_id, int tcont_idx);
void pon_hal_gem_enc_hint(u16 gem_port_id, u8 enc_ring);

/* Periodic link recovery watchdog. */
void pon_hal_link_recovery_tick(u64 now_ms);

/* 10GBASE-R host LAN speed code (matches src/omcid/omcid_uni.h OMCID_LAN_SPEED_10000). */
#define PON_HAL_LAN_SPEED_10000	7u

u32 pon_hal_lan_speed_mode(bool up, u32 mbps);
bool pon_hal_lan_link_step(u64 now_ms, bool up, u32 mbps, u8 out[20]);
bool pon_hal_lan_link_event(u64 now_ms, u8 out[20]);

#define PON_HAL_SVC_VID_UNTAGGED	(-1)
#define PON_HAL_SVC_VID_ANY		(-3)

struct pon_hal_svc_rule {
	u16 alloc_id;
	u16 gem_id;
	s32 router_vid;	/* 1..4094, PON_HAL_SVC_VID_UNTAGGED (-1), or PON_HAL_SVC_VID_ANY (-3) */
	s32 olt_vid;	/* 1..4094, PON_HAL_SVC_VID_UNTAGGED (-1), or PON_HAL_SVC_VID_ANY (-3) */
	s8 router_pcp;	/* -1 = passthrough, 0..7 = explicit egress PCP */
	s8 olt_pcp;	/* -1 = passthrough, 0..7 = explicit egress PCP */
	bool mc;
};

#define PON_HAL_MGMT_IFNAME	"pon_mgmt"

void pon_hal_igmp_ver_set(u8 ver);
void pon_hal_nto1_mode_set(bool enable);
void pon_hal_svc_sync(const struct pon_hal_svc_rule *rules, u32 nrules);
void pon_hal_svc_ensure_up(void);
void pon_hal_mgmt_prepare(u16 gem_id, s32 olt_vid, s32 router_vid);
void pon_hal_mgmt_sync(u16 gem_id, s32 olt_vid, s32 router_vid);

#endif
