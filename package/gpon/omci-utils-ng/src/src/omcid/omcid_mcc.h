/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_mcc.h — the MULTICAST CONTROL CORE (MCC) of our own omcid (TASKS #375): IGMP v2/v3 + MLD v1/v2 snooping on the
 * GPE exception path, the per-LAN-port flow/group/client/source state, the OMCI-side restrictions (ME 309/65531 ACLs,
 * ME 310 capacities, ME 281 address tables) and the MC forwarding programming (FIO_GPE_*_MC_PORT_* / *_MC_FILTER_ADD).
 *
 * Decoded from STOCK2's omcid (md5 5a40144b, MIPS16e; port_scoping/scripts/mips16_dis.py): the dev layer 0x43123c-0x431868,
 * the packet layer 0x4308fc-0x4310a4 + the IGMP ops table @0x481b30 / MLD ops @0x481c50, the omci layer 0x42f10c-0x43070c,
 * the core + the packet thread 0x42b0bc-0x42ea80 (VAs at each function in omcid_mcc.c). The 8.6.3-derived MCC port in
 * external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_onu-4.5.0/src/mcc/ (a sanctioned USERLAND reference) has the
 * same structure and struct layouts; where stock2 differs it is followed and the site says so.
 *
 * THE SEAM (brief item 2): the MCC never touches a socket. A received exception frame enters through omci_mcc_rx(); the
 * frame to re-inject leaves through io->send(); time comes from io->now_ms(). The daemon wires them to the raw socket on
 * the "exc" netdev (omcid_sys_mcc.c, MIPS only); the unit test wires recorders. Every driver ioctl goes through
 * omci_api_issue (ctx->dev_issue) like every other group.
 *
 * Threads (INFERENCE): stock runs the MCC in its own thread ("mcc_pkt") under the MIB lock + per-port locks; ours runs in
 * the daemon's single loop (rx + tick), which serialises it with the OMCI handlers exactly as those locks do.
 */
#ifndef OMCID_MCC_H
#define OMCID_MCC_H
#include "omcid.h"
#include "base/base.h"
#include <sys/socket.h>

#define OMCID_MCC_PORTS            4u      /* DATA: MCC_PORT_MAX — mcc_init's 4 ports, every `sltiu ...,4` port bound */
#define OMCID_MCC_PKT_MAX          2048u   /*@ DATA: mcc_pkt_receive recvfrom(…, 2048, …) @0x430b0a */
#define OMCID_MCC_VLAN_UNAWARE_SVID 4097u  /* DATA: the wlist vid "unaware" value (flow_control / rec_process `4097`) */

enum omci_mcc_vlan_mode { OMCI_MCC_VLAN_UNAWARE = 0, OMCI_MCC_VLAN_AWARE = 1 };

/* one multicast flow as the ME handlers describe it (DATA shape: stock's mcc_mc_flow {cvid, svid, da[16], sa[16], ca[16]};
 * an IPv4 address sits in bytes 12..15, an IPv6 address fills all 16 with byte 0 = 0xFF) */
struct omci_mcc_flow {
	u16 cvid, svid;
	u8 da[16], sa[16], ca[16];
};
struct omci_mcc_flow_range {   /* stock mcc_mc_flow_range {cvid, svid, {da_s, da_e, sa, ca}} */
	u16 cvid, svid;
	u8 da_s[16], da_e[16], sa[16], ca[16];
};

/* =============================================================================== the ME-side API (stock names) ===
 * me_id = the ME 310 / 311 instance (= its ME 47 bridge port). Return 0 or < 0 (stock: -2 a port out of range, -14 a bad
 * monitor type, an ioctl's error, -4 no free entry). */
int omci_mcc_vlan_mode_set(struct omci_ctx *ctx, u8 mode);                    /*@ stock mcc_vlan_mode_set @0x42bc64 */
u8 omci_mcc_vlan_mode_get(void);   /* the mode last set (omcid_me_mcast.c's mode rule sets it again only on a change) */
void omci_mcc_ports_forget(struct omci_ctx *ctx);                           /* every port's groups: a MIB teardown */
int omci_mcc_port_reset(struct omci_ctx *ctx, u16 me_id);
int omci_mcc_port_static_flow_create(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f);
int omci_mcc_port_static_flow_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f);
int omci_mcc_port_static_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r);
int omci_mcc_port_dynamic_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r);
/*@ ME 311's counters (stock mcc_port_monitor_data_get @0x42b5c8: 0 = the largest imputed bandwidth, 1 = join messages, 2 =
 * bandwidth-exceeded messages, else -14) */
int omci_mcc_port_monitor_data_get(struct omci_ctx *ctx, u16 me_id, u8 type, u32 *val);
/*@ ME 311's active group lists (stock mcc_port_monitor_agl_get @0x42b310 -> mcc_port_agl_get @0x42b0bc): IPv4 rows of 24 B
 * (row 24) or IPv6 rows of 58 B (row 58) into buf (cap bytes); *num = rows written. -2 = a bad row size. */
int omci_mcc_port_agl_get(struct omci_ctx *ctx, u16 me_id, u32 row, u8 *buf, u32 cap, u32 *num);
/*@ ME 309/65531's lost groups (stock mcc_policy_lgl_get @0x42b6d4): 22-B rows {vlan 2, source 4, destination 16} */
int omci_mcc_policy_lgl_get(struct omci_ctx *ctx, u16 class_id, u16 me_id, u8 *buf, u32 cap, u32 *num);

/* the owner's TV choice changes the tag the router sends its joins with; the
 * service package rows of ME 310 (attribute 6, VID UNI) name the tag the OLT's design expects there. While on, a join on
 * LAN port `port` whose client VID (the exception header's, 4096 = untagged) is `from` is matched as `to` — the router's tag
 * in the OLT's design. Set by the placement's compile (omcid_place.h R7's TV arm); off = every client VID as received */ /*@ TASKS #740 (W1160, ours — OMCID-FIX(tv choice)) */
void omci_mcc_tv_cvid_set(bool on, u8 port, u16 from, u16 to);
/* while on, no IGMP / MLD report or leave from LAN port `port` is processed or
 * passed on to the OLT (dropped as a refused one: the refused counter), so the core makes no group and no forwarding entry for
 * that port; switched on (or to another port), the groups the router joined there are left as a leave leaves them (deleted, the
 * forwarding refreshed: stock2's mcc_fwd_refresh); a static group of the OLT's (ME 310's static ACL) stays. Set by the
 * placement's compile (omcid_place.h R7's TV arm, gpon.onu.mc_vlan "x") */ /*@ W1437 (OMCID-FIX(owner turns the tv off), ours) */
void omci_mcc_tv_block_set(struct omci_ctx *ctx, bool on, u8 port);

/* ======================================================================================= the daemon side ======== */
struct omci_mcc_io {
	void *user;
	/* re-inject one processed frame (exception header included) on the exception path; 0 or < 0 */
	int (*send)(void *user, const u8 *frame, u32 len);
	/* monotonic milliseconds (the aging timers, the 1-s rate-limit window). NULL = time stands at 0. */
	u64 (*now_ms)(void *user);
};
/*@ stock mcc_init @0x42bcae minus the socket: the exception queue (FIO_GPE_EXCEPTION_QUEUE_CFG_SET {23, 176, 0, 0, 0}), 4
 * empty ports, VLAN mode 0 (= the SCE vlan_unaware_l3_mc bit 1). io is copied (NULL = no send / no clock). Returns the
 * first ioctl error, else 0. */
int  omci_mcc_init(struct omci_ctx *ctx, const struct omci_mcc_io *io);
void omci_mcc_reset(void);                       /* forget every port's state + the io (process start / tests; no ioctl) */
/* the same start-up step a NEW process runs, for the in-process re-registration (omcid_reload.c): the state reset
 * and omci_mcc_init again with the io the socket set up (kept apart from the state, which the MIB rebuild's omci_mcc_reset
 * clears; the socket stays open). Before any omci_mcc_init with an io: -1, nothing. */ /*@ TASKS #620 */
int  omci_mcc_reinit(struct omci_ctx *ctx);
/* one frame from the exception socket: parsed, processed, re-injected through io->send unless dropped. Returns 1 sent,
 * 0 dropped (stock: an unsupported / blocked / malformed packet, a rate-limited or unauthorised report), < 0 a send error. */
int  omci_mcc_rx(struct omci_ctx *ctx, const u8 *frame, u32 len);
/* run every due MCC timer (group aging; ME 309/65531's 1-s subscriber refresh) — call on each loop turn */
void omci_mcc_tick(struct omci_ctx *ctx);
s64  omci_mcc_next_due_ms(void);                 /* the earliest due time (io->now_ms clock), -1 = nothing pending */
u64  omci_mcc_now_ms(void);                      /* io->now_ms, 0 without one (the ME group's 1-s timers use it too) */

/* what the core holds and did, for a reader; no decision of the core
 * reads any of it. omci_mcc_groups: every group, port by port and flow by flow in the core's list order, into out (cap
 * entries; NULL / 0 = count only) — the total returned (more than cap: the rest not written). Per group: the LAN port, its
 * flow's FID / client VID (4096 = none) and the group's svid (the outer tag's VID, 0 untagged), the address (IPv4 in da[0..3],
 * IPv6 whole — the core's form), EXCLUDE or INCLUDE, its LINKED sources (the RFC 3376 state the forwarding entry carries: an
 * INCLUDE group's allowed sources, an EXCLUDE group's blocked ones; *any* not listed) — nsrc counts them all, the first
 * OMCI_MCC_INFO_SRC kept —, its clients (the IGMP / MLD senders: the router's address) the same way, the largest imputed
 * bandwidth of its sources (ME 311's), the clock (io->now_ms) at its creation and at the last report record naming it, and
 * its aging timer (armed by a query, cleared by a report).
 * omci_mcc_change: moves whenever the groups may have changed (a group made / deleted, a report record processed).
 * omci_mcc_stats: per exception frame since the process started (a MIB rebuild forgets the groups, not these). */ /*@ W1150 (OURS, OUTPUT ONLY — the TV overview, omcid_tv.h) */
#define OMCI_MCC_INFO_SRC 8u
#define OMCI_MCC_INFO_CLT 4u
struct omci_mcc_group_info {
	u8 port, fid;
	u16 cvid, svid;
	bool v6, is_static, exclude, age_armed;
	u8 da[16];
	u32 nsrc, nclt;
	u8 src[OMCI_MCC_INFO_SRC][16];
	u8 clt[OMCI_MCC_INFO_CLT][16];
	u32 ibw;
	u64 joined_ms, report_ms, age_due_ms;
};
u32 omci_mcc_groups(struct omci_mcc_group_info *out, u32 cap);
/* every group the core holds, in omci_mcc_groups' order, handed to fn one at a time (the info is
 * the caller's only for the call) — the count returned. A reader that must look at EVERY group (not the first `cap`) */ /*@ TASKS #750 (output only) */
u32 omci_mcc_groups_each(void (*fn)(const struct omci_mcc_group_info *g, void *user), void *user);
u32 omci_mcc_change(void);
/* does profile prof (an ME 309 or 65531) carry access-control rows,
 * and does one of them — dynamic or static — name group da (the core's address form: IPv4 in da[0..3], IPv6 whole)? The
 * core's own row matchers (omci_policy_wlist's), the source ignored. -1 = the profile has no row at all (no list), 0 = rows,
 * none names it, 1 = a row names it. */ /*@ TASKS #750 (output only, the TV overview's channel test) */
int omci_mcc_acl_covers(const struct me *prof, const u8 da[16]);
/*@ why the core did not take an exception frame (TASKS #750: igmp.malformed said nothing of it — sudo, r678). The order is the
 * parse's (omcid_mcc.c pkt_parse) */
enum omci_mcc_bad {
	OMCI_MCC_BAD_EXCEPTION = 0,   /* no IGMP / MLD exception header (exception index other than 23) */
	OMCI_MCC_BAD_TAGGING,         /* a tag layout the core does not read, or PPPoE carrying other than IP */
	OMCI_MCC_BAD_CHECKSUM,        /* an IPv4 header checksum error */
	OMCI_MCC_BAD_NOT_IGMP,        /* not IGMP / MLD: an IP version other than 4 / 6, an IPv4 protocol other than IGMP, an IPv6
				       * packet without an MLD message (another next header, an extension header the walk ends on) */
	OMCI_MCC_BAD_SHORT,           /* a header runs past the frame or its packet, or a message is cut short */
	OMCI_MCC_BAD_TYPE,            /* an IGMP / ICMPv6 message type the core does not take (stats.last_type) */
	OMCI_MCC_BAD_DIRECTION,       /* the wrong way: a query from the router's side, a report or leave from the OLT's, an IGMPv1
				       * report (blocked everywhere) */
	OMCI_MCC_BAD_N
};

/* the step a report or query stopped at when its processing failed (stats.failed_why) */ /*@ TASKS #759 (ours, OUTPUT ONLY) */
enum omci_mcc_step {
	OMCI_MCC_STEP_SUBSCRIBER = 0, /* the port's ME 310 or its ME 309 profile (rate limit, port lookup) */
	OMCI_MCC_STEP_LIST,           /* the profile's access control lists and the restrictions they set */
	OMCI_MCC_STEP_BRIDGE,         /* the port's bridge and its forwarding id */
	OMCI_MCC_STEP_TABLE,          /* the multicast bridge ports' chain to ME 281 and ME 268 (the address table) */
	OMCI_MCC_STEP_MEMORY,         /* no room for a flow, group, client or rate limiter */
	OMCI_MCC_STEP_FORWARD,        /* writing the group's forwarding entries */
	OMCI_MCC_STEP_QUERY,          /* a query from the OLT's side */
	OMCI_MCC_STEP_N
};
#define OMCI_MCC_QVIDS 8u
struct omci_mcc_stats {
	u32 reports;        /* membership reports taken (IGMPv2/v3, MLDv1/v2 reports and leaves) */
	u32 leaves;         /* report RECORDS that leave a group: INCLUDE {} (IGMPv2 Leave, MLDv1 Done, a v3 TO_IN {}) */
	u32 queries;        /* queries taken (from the OLT's side) */
	u32 rate_dropped;   /* reports dropped by ME 309's upstream rate limit */
	u32 refused;        /* reports dropped because no record was allowed (the access control list, unauthorised joins) */
	u32 malformed;      /* frames the core could not take: the sum of why[] */
	u32 why[OMCI_MCC_BAD_N];   /* ... each by its reason */
	bool has_last_type;
	u8 last_type;       /* the message type of the last frame refused for its type (OMCI_MCC_BAD_TYPE) */
	u32 own;            /* the module's OWN frames sent on the exception interface (the socket sees every frame there, its
			     * own kernel's included — omci_mcc_own_frame); never parsed, never counted as malformed */
	u32 failed;         /* frames whose processing failed (a driver error, no memory): the sum of failed_why[] */
	u32 failed_why[OMCI_MCC_STEP_N];   /*... each by the step it stopped at */ /*@ TASKS #759 */
	u32 outside_table;  /* report records for a group outside ME 281's address table: passed on to the OLT, the group never
			     * opened towards the router (stock2's "no MC table match", which ends the record without an error) */
	/* the VLANs the queries come on (the evidence for the TV's VLAN where the OLT names none): the
	 * first OMCI_MCC_QVIDS in first-seen order (vid 0 = untagged or priority-tagged), the queries on any further one apart */ /*@ TASKS #841 (ours, OUTPUT ONLY) */
	u8 nqvid;
	struct omci_mcc_qvid { u16 vid; u32 n; } qvid[OMCI_MCC_QVIDS];
	u32 qvid_other;
	/* ... and the LAST frame whose processing failed: the step it stopped at, the driver request that failed in it (when one
	 * did), its result, the core's time in seconds — "a join was taken and made its entry" told apart from "TV is set up" */
	bool has_failed_last, failed_last_has_req;
	u8 failed_last_step;
	u32 failed_last_req, failed_last_at_s;
	int failed_last_rc;
};
const struct omci_mcc_stats *omci_mcc_stats(void);
void omci_mcc_stats_reset(void);   /* tests */
/* the daemon's socket saw a frame the module itself SENT on the exception interface (PACKET_OUTGOING: another
 * sender's — the kernel's own IPv6 — never the core's re-injection, which the socket does not see): counted, nothing else */ /*@ TASKS #750 */
void omci_mcc_own_frame(void);

#if defined(__mips__)
/*@ omcid_sys_mcc.c (the daemon's half): open the "exc" AF_PACKET socket (stock2 mcc_dev_net_init @0x431288) and run
 * omci_mcc_init with io = {send on that socket, mono_ms}; returns the fd to poll, or < 0. omci_mcc_sys_rx: one recv ->
 * omci_mcc_rx. THE DAEMON LOOP (omcid_main.c, the framework's) needs three calls:
 *   after mib_init + omci_ctx_open:   int mcc_fd = omci_mcc_sys_open(&g_ctx);
 *   poll mcc_fd with the ONU fd; on POLLIN: (void)omci_mcc_sys_rx(&g_ctx);
 *   every loop turn:                    omci_mcc_tick(&g_ctx);   (poll timeout = omci_mcc_next_due_ms() - mono_ms()) */
int omci_mcc_sys_open(struct omci_ctx *ctx);
int omci_mcc_sys_rx(struct omci_ctx *ctx);
#endif

#endif
