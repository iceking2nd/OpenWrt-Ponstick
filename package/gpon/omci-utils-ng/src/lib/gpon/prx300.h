/* SPDX-License-Identifier: GPL-2.0-only */
/* prx300.h — MaxLinear PRX300 / PRX126 hardware backend (pon_mbox Generic Netlink + SFF-8472 DDM). */
#ifndef OMNG_LIB_GPON_PRX300_H
#define OMNG_LIB_GPON_PRX300_H

#include "base/base.h"

#define PRX300_PON_MODE_UNKNOWN		0u
#define PRX300_PON_MODE_GPON		1u
#define PRX300_PON_MODE_XGPON		2u
#define PRX300_PON_MODE_XGSPON		3u

#define PRX300_MBOX_D_WRITE		0u
#define PRX300_MBOX_D_READ		1u

#define PRX300_FW_VERSION_CMD_ID	0x0001u
#define PRX300_OPTIC_CFG_CMD_ID		0x000au
#define PRX300_XGPON_CFG_CMD_ID		0x2003u
#define PRX300_GPON_CFG_CMD_ID		0x200fu
#define PRX300_PLOAMD_CFG_CMD_ID	0x201cu
#define PRX300_GTC_STATUS_CMD_ID	0x2023u
#define PRX300_PLOAM_STATE_CMD_ID	0x2024u
#define PRX300_OMCI_IK_CMD_ID		0x2027u
#define PRX300_BURST_PROFILE_CMD_ID	0x202du
#define PRX300_GTC_CFG_CMD_ID		0x2040u
#define PRX300_OMCI_CFG_CMD_ID		0x204bu
#define PRX300_XGPON_CRED_CMD_ID	0x2055u
#define PRX300_GPON_CRED_CMD_ID		0x2056u
#define PRX300_FEC_COUNTERS_CMD_ID	0x2081u
#define PRX300_PLOAM_DS_COUNTERS_CMD_ID	0x2085u
#define PRX300_PLOAM_US_COUNTERS_CMD_ID	0x2086u

struct prx300_ddm {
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

/* Returns true on PRX300 (no /dev/onu0, PRX300 SFP/I2C or pon_mbox present). */
bool prx300_is_active(void);

/* Send a PON FW mailbox command over the kernel "pon_mbox" Generic Netlink family.
 * Returns reply payload byte count (>= 0) on success, or -errno on error. */
int prx300_mbox_send(u16 cmd, u8 rw, const void *in, u32 in_len, void *out, u32 out_cap);

/* Reset PON IP into the requested PON mode (PRX300_PON_MODE_*). */
int prx300_mbox_reset(u8 mode);

/* Query current PLOAM state (normalized to 0..7) via PONFW_PLOAM_STATE_CMD_ID. */
int prx300_ploam_state_get(u32 *curr, u32 *prev, u32 *elapsed_ms);

/* Query live GTC status (ONU-ID, EqD, response time, DS/US FEC) via PONFW 0x2023. */
struct prx300_gtc_status {
	u32 onu_id;
	u32 eqd;
	u32 response_time;
	u32 psm_state;
	u32 gtc_stat;
	bool ds_fec;
	bool us_fec;
};
int prx300_gtc_status_get(struct prx300_gtc_status *st);

/* Query live FEC counters via PONFW 0x2081: the reply as MaxLinear's libpon decodes it (fapi_pon_fec_counters_get's callback
 * @0xea68 in the PRX126 stock libpon.so.0.0.0, the `pon fec_counters_get` order bytes_corr words_corr words_uncorr words
 * seconds): corrected bytes @0x0f, corrected codewords @0x17, uncorrectable codewords @0x1f (40 bits each), the downstream
 * PHY frames @0x27 (40 bits; 627 FEC codewords each — libpon multiplies by 0x273), FEC errored seconds @0x34 (32 bits). */
struct prx300_fec_counters {
	u64 words_corr;
	u64 words_uncorr;
	u64 bytes_corr;
	u64 fec_sec;
	u64 frames;      /* downstream PHY frames */
	u64 words;       /* every FEC codeword received: frames x PRX300_FEC_WORDS_PER_FRAME */
};
#define PRX300_FEC_WORDS_PER_FRAME 627u
int prx300_fec_counters_get(struct prx300_fec_counters *fc);
void prx300_fec_decode(const u8 *rep, struct prx300_fec_counters *fc);   /* a 0x2081 reply (56 B at least) */

/* PON FW PLOAM message counters: 0x2085 = 21 downstream counters (big-endian u32, 84 B at least),
 * 0x2086 = 8 upstream counters (big-endian u32, 32 B at least). The firmware's debug names are preserved
 * in the enum comments; these are the counters the OLT's PLOAM handling leaves behind. */
enum prx300_ploam_ds_counter {
	PRX300_PLOAM_DS_BURST_PROFILE,
	PRX300_PLOAM_DS_ASSIGN_ONU_ID,
	PRX300_PLOAM_DS_RANGING_TIME,
	PRX300_PLOAM_DS_DEACTIVATE_ONU_ID,
	PRX300_PLOAM_DS_DISABLE_SERIAL_NUMBER,
	PRX300_PLOAM_DS_REQUEST_REGISTRATION,
	PRX300_PLOAM_DS_ASSIGN_ALLOC_ID,
	PRX300_PLOAM_DS_KEY_CONTROL,
	PRX300_PLOAM_DS_SLEEP_ALLOW,
	PRX300_PLOAM_DS_CALIBRATION_REQUEST,
	PRX300_PLOAM_DS_ADJUST_TX_WAVELENGTH,
	PRX300_PLOAM_DS_TUNING_CONTROL,
	PRX300_PLOAM_DS_SYSTEM_PROFILE,
	PRX300_PLOAM_DS_CHANNEL_PROFILE,
	PRX300_PLOAM_DS_PROTECTION_CONTROL,
	PRX300_PLOAM_DS_POWER_LEVEL,
	PRX300_PLOAM_DS_POWER_CONS_INQUIRE,
	PRX300_PLOAM_DS_RATE_CONTROL,
	PRX300_PLOAM_DS_REBOOT_ONU,
	PRX300_PLOAM_DS_UNKNOWN,
	PRX300_PLOAM_DS_MIC_ERRORS,
	PRX300_PLOAM_DS__N
};
enum prx300_ploam_us_counter {
	PRX300_PLOAM_US_SERIAL_NUMBER,
	PRX300_PLOAM_US_REGISTRATION,
	PRX300_PLOAM_US_KEY_REPORT,
	PRX300_PLOAM_US_ACKNOWLEDGE,
	PRX300_PLOAM_US_SLEEP_REQUEST,
	PRX300_PLOAM_US_TUNING_RESPONSE,
	PRX300_PLOAM_US_POWER_CONSUMPTION,
	PRX300_PLOAM_US_RATE_RESPONSE,
	PRX300_PLOAM_US__N
};
struct prx300_ploam_counters {
	u32 ds[PRX300_PLOAM_DS__N];   /* DS PLOAM messages received */
	u32 us[PRX300_PLOAM_US__N];   /* US PLOAM messages sent */
};
int prx300_ploam_counters_get(struct prx300_ploam_counters *c);
void prx300_ploam_counters_decode(const u8 *ds, u32 ds_len, const u8 *us, u32 us_len,
				  struct prx300_ploam_counters *c);

/* OMCI performance monitoring (prx300.c, "PM counters"): the counters omcid's PM ioctls read (omcid_pm.h), kept here from the
 * PRX126's running totals — GSWIP RMON per CTP (the UNI: logical port 4, sub-interface group 0; a GEM port: logical port 2,
 * sub-interface group = its slot) and the FEC counters above — with Falcon's current and previous 15-min intervals. */
enum prx300_rmon_ctr {
	PRX300_RMON_RX_PKTS, PRX300_RMON_RX_BYTES, PRX300_RMON_RX_BC, PRX300_RMON_RX_MC, PRX300_RMON_RX_FCS,
	PRX300_RMON_RX_UNDER, PRX300_RMON_RX_OVER, PRX300_RMON_RX_FRAG, PRX300_RMON_RX_ALIGN, PRX300_RMON_RX64,
	PRX300_RMON_RX127, PRX300_RMON_RX255, PRX300_RMON_RX511, PRX300_RMON_RX1023, PRX300_RMON_RXMAX, PRX300_RMON_RX_DROP,
	PRX300_RMON_TX_PKTS, PRX300_RMON_TX_BYTES, PRX300_RMON_TX_BC, PRX300_RMON_TX_MC, PRX300_RMON_TX64, PRX300_RMON_TX127,
	PRX300_RMON_TX255, PRX300_RMON_TX511, PRX300_RMON_TX1023, PRX300_RMON_TXMAX, PRX300_RMON_TX_SGL_COL,
	PRX300_RMON_TX_MUL_COL, PRX300_RMON_TX_LATE_COL, PRX300_RMON_TX_EXC_COL, PRX300_RMON_TX_DROP,
	PRX300_RMON_TX_OVER,     /* good frames over 1518 octets sent (a VLAN-tagged full-size frame is 1522): in no size bucket */
	PRX300_RMON_TX_UNDER,
	PRX300_RMON__N
};
struct prx300_rmon {
	u64 v[PRX300_RMON__N];   /* as the switch counts them: the byte counts 64-bit, every other count 32-bit */
};
#define PRX300_LAN_LPORT       4u        /* the UNI's GSWIP logical port (sub-interface group 0) */
#define PRX300_GEM_LPORT       2u        /* the PON's: a GEM port is the sub-interface group of its slot */
/* where the counters come from: NULL members (or NULL) = the hardware. A test sets its own; setting a source starts every
 * counter anew */
struct prx300_pm_src {
	int (*fec)(struct prx300_fec_counters *fc);
	int (*rmon)(u16 logical_port, u32 subif_group, struct prx300_rmon *out);
	int (*gtc)(struct prx300_gtc_status *st);   /* the PON FW status (0x2023): ANI-G's ONU response time, GTC_STATUS_GET */
};
void prx300_pm_set_src(const struct prx300_pm_src *src);
void prx300_pm_step(void);           /* one sample of every counter, on any module (the test's entry) */
void prx300_pm_tick(void);           /* omcid's 1-s PM tick: prx300_pm_step on a PRX300, nothing elsewhere */
/* the 15-min interval end (omcid's PM tick, the interval end time the OLT reads — nothing on the PRX126 raises Falcon's
 * ONU_EVENT_15MIN_INTERVAL_END): every counter sampled, its interval up to now becomes the previous one */
void prx300_pm_interval_end(void);

/* Unified PRX300 management / OMCI IP Host (ME 134 / 347) MAC resolution:
 * 1. gpon.onu.mgmt_mac
 * 2. network.mgmt.macaddr / pon_mgmt / host_dev / host device macaddr
 * 3. Cloned LCT/LAN MAC (eth0_0_1_lct / br-lan / lct / lan) if different from U-Boot ethaddr
 * 4. U-Boot ethaddr + 1 (falling back to SFP EEPROM serial derivation only if ethaddr is absent). */
void prx300_mgmt_mac(u8 mac[6]);
void prx300_iphost_mac_from_serial(const u8 *serial, u32 n, u8 mac[6]);
int prx300_iphost_mac(u8 mac[6]);

/* Query PON firmware version string via PONFW_FW_VERSION_CMD_ID. */
int prx300_fw_version_get(char *out, u32 cap);

/* Rebind at24 PMD EEPROM drivers (0-0050/51, 0-004e/4f) if boot-time probe missed them. */
void prx300_at24_ensure_bound(void);

/* Read SFF-8472 DDM telemetry from physical PMD EEPROM (0-0051 / /dev/sfp_eeprom1). */
int prx300_ddm_read(struct prx300_ddm *ddm);

/* Emulate Falcon typed getters (TY_RX/TX/LT/DT/VCC/PLOAM/PSM/VERSION) for omci_ngd. */
int prx300_typed_ioctl(bool is_optic, u32 req, void *buf, u32 len);

/* Read LAN (eth0_0) link state & speed in Mbps from sysfs. */
int prx300_lan_status(bool *up, u32 *speed_mbps);

struct prx300_mac_entry {
	u8 mac[6];
	u32 fid;
	u32 bp;
	u16 subif;
	int age;
	bool is_static;
	bool hit;
};

/* Query GSWIP-3.1 CTP RMON counters via /dev/switch_api/0. */
int prx300_gsw_rmon_ctp(u16 logical_port, u32 subif_group,
			u64 *rx_bytes, u64 *tx_bytes,
			u32 *rx_pkts, u32 *tx_pkts);

/* Read GSWIP-3.1 hardware MAC bridge table via /dev/switch_api/0. */
int prx300_gsw_mac_table(struct prx300_mac_entry *out, u32 cap);

/* Configure ONU Serial Number & Registration ID / Password via pon_mbox. */
int prx300_cred_set(const u8 sn[8], const u8 *reg_id, u32 reg_len, u8 pon_mode);
void prx300_cred_get(u8 sn[8], u8 reg_id[36]);
/* Read active ONU Serial Number & Registration ID / Password directly from PON FW (0x2055/0x2056). */
int prx300_cred_hw_read(u8 sn[8], u8 reg_id[36], u8 *mode_out);

/* Create/delete a pon_eth RTNL "gem" netdevice on pon0 and bring it UP. */
int prx300_gem_netdev_add(const char *ifname, u8 gem_idx, u16 gem_id);
int prx300_gem_netdev_del(const char *ifname);

/* Query current active PON mode (PRX300_PON_MODE_*). */
u8 prx300_pon_mode_get(void);

/* Query the 8-byte PON-TAG from the PON FW burst profile (0x202d, rep[24..31]). */
int prx300_pon_tag_get(u8 pon_tag[8]);

/* Query the 8-byte TC-layer Serial Number currently active in PON FW (0x2055, rep[0..7]). */
int prx300_xgpon_sn_get(u8 sn[8]);

/* Install a newly derived 16-byte OMCI_IK after ME 332 mutual authentication. */
void prx300_omci_ik_set_msk(const u8 omci_ik[16]);

/* Open/close non-blocking AF_PACKET OMCI socket on gem-omci (or eventfd fallback). */
int prx300_omci_sock_open(bool *is_packet_sock);
int prx300_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len);
int prx300_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len);

/* Translate Falcon omcid ioctls to PRX300 pon_mbox / pon_eth / SFF-8472 DDM. */
int prx300_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size);
/* Hint the exact T-CONT index (0..31) for a unicast GEM port before/on GEM_PORT_ADD/SET. */
void prx300_gem_tcont_hint(u16 gem_port_id, int tcont_idx);
/* Hint the ME 268 attr 10 Encryption key ring (0..3) for XGS-PON GEM ports. */
void prx300_gem_enc_hint(u16 gem_port_id, u8 enc_ring);

/* Periodic watchdog called by omcid: if stuck in O1 with valid optical RX signal
 * (e.g. after fiber unplug/replug or booting dark), re-run PON SerDes/FW bringup. */
void prx300_link_recovery_tick(u64 now_ms);

/* The LAN speed of the 10GBASE-R host link in the Falcon driver's enum lan_mode_speed numbering (the speed_mode of
 * OMCID_IOC_LAN_PORT_CFG_GET and the speed of a LAN link-state event). The driver's own values end at 2500 (5) and
 * UNKNOWN (6): 7 is this backend's 10G. = src/omcid/omcid_uni.h OMCID_LAN_SPEED_10000 (asserted there). */
#define PRX300_LAN_SPEED_10000	7u

/* eth0_0's link (up, Mb/s) as enum lan_mode_speed: 10 -> 1, 100 -> 2, 1000 -> 4, 2500 -> 5; any other rate, a link
 * that is down or a speed sysfs does not give -> PRX300_LAN_SPEED_10000 (the port's 10GBASE-R configuration). */
u32 prx300_lan_speed_mode(bool up, u32 mbps);

/* A LAN link-state event as the Falcon driver posts it (OMCID_ONU_EV_LINK_STATE_CHANGE: {port, old, new, speed,
 * duplex}, 5 x BE32, port 0, new != 0 = up, duplex 1 = FULL) for eth0_0, which posts none on PRX300:
 *   prx300_lan_link_step   the pure part: given the link read at now_ms, fills out and returns true on the first call,
 *                          when the state or speed changed, and otherwise every 5 s (omcid re-applies an unchanged state
 *                          as a no-op; the repeat restores ME 11's Configuration ind after an OLT MIB reset)
 *   prx300_lan_link_event  on PRX300 only: reads eth0_0 at most once a second and runs the step */
bool prx300_lan_link_step(u64 now_ms, bool up, u32 mbps, u8 out[20]);
bool prx300_lan_link_event(u64 now_ms, u8 out[20]);

#define PRX300_SVC_VID_UNTAGGED	(-1)
#define PRX300_SVC_VID_ANY	(-3)

struct prx300_svc_rule {
	u16 alloc_id; /* Upstream T-CONT Alloc-ID, zero when unspecified */
	u16 gem_id;
	s32 router_vid;	/* 1..4094, PRX300_SVC_VID_UNTAGGED (-1), or PRX300_SVC_VID_ANY (-3) */
	s32 olt_vid;	/* 1..4094, PRX300_SVC_VID_UNTAGGED (-1), or PRX300_SVC_VID_ANY (-3) */
	s8 router_pcp;	/* -1 = unspecified/passthrough, 0..7 = explicit 802.1p egress PCP */
	s8 olt_pcp;	/* -1 = unspecified/passthrough, 0..7 = explicit 802.1p egress PCP */
	bool mc;
};

#define PRX300_MGMT_IFNAME	"pon_mgmt"

/* Configure desired IGMP version (0 = auto/default, 1..3 = explicit) on managed PRX300 bridges. */
void prx300_igmp_ver_set(u8 ver);

/* Enable or disable N:1 shared-VLAN bridge mode (multiple eth0_0.<rvid> sharing one swv<ovid> with gem<id>.<ovid>). */
void prx300_nto1_mode_set(bool enable);

/* Synchronize PRX300 Linux 802.1Q VLAN sub-interfaces & per-service bridges with omcid's Service Map. */
void prx300_svc_sync(const struct prx300_svc_rule *rules, u32 nrules);
void prx300_svc_ensure_up(void);

/* Manage the management/TR-069 virtual NIC (pon_mgmt) on its backing GEM netdev.
 * When router_vid is 1..4094, pon_mgmt is created as a bridge containing both
 * gem<id>.<olt_vid> and eth0_0.<router_vid> so the VLAN passes through to the
 * backend router while the module also runs local DHCP on pon_mgmt. */
void prx300_mgmt_prepare(u16 gem_id, s32 olt_vid, s32 router_vid);
void prx300_mgmt_sync(u16 gem_id, s32 olt_vid, s32 router_vid);

#endif
