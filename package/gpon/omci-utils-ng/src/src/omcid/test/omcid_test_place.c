/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_place.c — TASKS #672 Part 1 (W970 §1.1, W973): the placement compiler (omcid_place.c), the overlay store and the
 * OLT's view of it (omcid_overlay.c, msg_handle, the MIB upload), the Service Map's tick and document (omcid_svc.c).
 *
 * Every test builds its own ctx + MIB (cap_ctx + mib_init, the shared fake GPE table store) and provisions it with real OMCI
 * frames under origin OLT — as msg_handle sees the OLT's. The router point is seeded as the template would: a PPTP UNI 0x0101
 * (ME 11, PPTP map -> LAN 0) or a VEIP 0x0e01 (ME 329, VEIP map -> LAN 0). Every rule has a positive case and a MUTANT (the
 * same MIB one fact different, or the compile not run) that must come out the other way. The expected rows are vi_core.c's,
 * re-derived from its own format strings below (vi_row_*), never from the code under test.
 */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_svc.h"
#include "omcid_place.h"
#include "omcid_overlay.h"
#include "omcid_uni.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_ubusapi.h"
#include "omcid_vlan.h"   /* the ext-VLAN entry sizes the fake driver keeps */
#include "omcid_mcast.h"  /* the ANI exception meter a ME 309 create needs */ /*@ W995 */
#include "omcid_pm.h"     /* the GEM port counters the hysteresis reads */ /*@ TASKS #696 */
#include "omcid_qos.h"    /* the exception profile requests (the fake keeps their masks) */ /*@ W1090 */
#include "omcid_untag.h"  /* the router-frame observer */ /*@ W1090 */
#include "omcid_lct.h"    /* the LAN port exception binding the fake keeps */ /*@ W1112 */
#include "omcid_tv.h"     /* the TV document */ /*@ W1150 */
#include "omcid_rbjson.h" /* the ubus method answered as JSON text */ /*@ W1150 */
#include "omcid_mcc.h"    /* the joins it shows */ /*@ W1150 */
#include "omcid_config.h" /* the identity a model gives (ONU-G attribute 4 as presented) */ /*@ W1430 §4 (e) */
#include "omcid_olt.h"    /*@ W1462 A1: the kept OLT the ALU 4.0 rule reads */
#include "omcid_alu.h"    /*@ W1462 A1: the G-010G-R's ALU 4.0 multicast tag */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x4000;

/* the fake driver's ext-VLAN entries and tagging filters (as omcid_test_vlan.c's vlan_issue): GET answers what SET stored,
 * a filter CREATE hands out the next index; the rest is the shared capture shim's table store */
static u8 g_ev[OMCID_EXT_VLAN_ENTRIES][OMCID_EXT_VLAN_BUF];
static u32 g_tf_next;
static bool g_fail_tf;    /* the driver refuses every tagging filter create (a refused ME 84 write) */ /*@ W1035 */
static bool g_fail_custom; /* the driver refuses the custom Ethertype read (an Ethertype row cannot be built) */ /*@ W1334 part KF */
static u32 g_issued;      /* every request this fake answered */
static u32 g_gem_tx;      /* the frames every GEM port counter answers sent (the hysteresis' traffic) */ /*@ TASKS #696 */
static u32 g_gem_reads;   /* ... and how many GEM counter reads were made */
static u64 g_bp_good, g_bp_disc;   /* what every bridge-port TOTAL read answers (ibp_good, ibp_discard) */ /*@ TASKS #727 */
static u32 g_bp_reads;
static bool g_bp_refused;
static u64 g_gem_rx_f, g_gem_rx_b, g_lan_mc;   /* what the GEM / LAN TOTAL reads answer (the TV document's traffic) */ /*@ W1150 */
static u64 g_gem_tx_f;                          /*... and the GEM total's sent frames (a placed-nowhere service's) */ /*@ W1180 */
static u32 g_gemt_reads, g_lant_reads;
static bool g_tot_refused;
static u32 g_exc_in[8], g_exc_eg[8];   /* the exception profiles' masks (GET answers what SET stored) */ /*@ W1090 */
/* the redirection table's rows (queue, snooping_enable; 7.5.1 gpe_exception_queue_cfg_get: index >= 32 refused), each
 * LAN port's and GEM port's exception profile (GET answers what SET stored; the driver's init: every port on profile 0) */ /*@ W1112 */
static u32 g_row_q[32], g_row_snoop[32];
static u32 g_lan_prof[4], g_ani_ds[256], g_ani_us[256];
static u32 g_exc_sets;       /* exception profile writes */
static bool g_row_refused;   /* the driver refuses the row read */
static u32 g_row_reads;      /* row reads answered */
static bool g_drop_lan_row;  /* a write of the LAN port's row (table 67) answers 0 and stores nothing (a write that
			      * did not take — the read-back judge must see it) */ /*@ TASKS #842 */
/* TV281: the GEM port SETs and the IPv4 multicast forwarding rows this fake was given (the capture's 96 events do not last a compile) */
static struct gpe_gem_port g_gps[16];
static u32 g_gps_n;
static u32 g_mcf_n, g_mcf_bridge, g_mcf_map, g_mcf_ip;
static void obs_rows(u32 queue, u32 snoop)
{
	static const u8 r[3] = { OMCID_UT_EXC_PPPOE_BC, OMCID_UT_EXC_DHCP, OMCID_UT_EXC_PPPOE };
	for (u32 i = 0; i < 3; i++) {
		g_row_q[r[i]] = queue;
		g_row_snoop[r[i]] = snoop;
	}
}
static int pl_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	g_issued++;
	if (g_drop_lan_row && cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && w[0] == OMCID_GPE_TBL_LAN_PORT)
		return 0;
	if (cmd == OMCID_IOC_GPE_GEM_PORT_SET && size >= sizeof g_gps[0]) {   /* TV281: kept, then the capture's own answer */
		memcpy(&g_gps[g_gps_n % ARRAY_LEN(g_gps)], data, sizeof g_gps[0]);
		g_gps_n++;
	}
	if (cmd == OMCID_IOC_GPE_IPV4_MC_FILTER_ADD && size >= 24u) {   /* {one, fid, bridge, port map, igmp, ip[4], ...} */
		g_mcf_n++;
		g_mcf_bridge = w[2];
		g_mcf_map = w[3];
		g_mcf_ip = get_be32((const u8 *)data + 20);
	}
	switch (cmd) {
	case OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET:
		g_row_reads++;
		if (g_row_refused || size < 20 || w[0] >= 32)
			return -5;
		w[1] = g_row_q[w[0]];
		w[2] = g_row_snoop[w[0]];
		w[3] = w[4] = 0;
		return 0;
	case OMCID_IOC_GPE_LAN_EXC_CFG_GET:
		if (size >= 16 && w[0] < 4)
			w[1] = g_lan_prof[w[0]];
		return 0;
	case OMCID_IOC_GPE_LAN_EXC_CFG_SET:
		if (size >= 16 && w[0] < 4)
			g_lan_prof[w[0]] = w[1];
		return 0;
	case OMCID_IOC_GPE_ANI_EXC_CFG_GET:
		if (size >= 12 && w[0] < 256) {
			w[1] = g_ani_ds[w[0]];
			w[2] = g_ani_us[w[0]];
		}
		return 0;
	case OMCID_IOC_GPE_ANI_EXC_CFG_SET:
		if (size >= 12 && w[0] < 256) {
			g_ani_ds[w[0]] = w[1];
			g_ani_us[w[0]] = w[2];
		}
		return 0;
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_GET:
		if (size >= 12 && w[0] < 8) {
			w[1] = g_exc_in[w[0]];
			w[2] = g_exc_eg[w[0]];
		}
		return 0;
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_SET:
		g_exc_sets++;
		if (size >= 12 && w[0] < 8) {
			g_exc_in[w[0]] = w[1];
			g_exc_eg[w[0]] = w[2];
		}
		return 0;
	case PM_IOC_BP_TOTAL_COUNTER_GET:   /* {index} in; {index, learning, ibp_good, ibp_discard,...} (u64 at +4) */ /*@ TASKS #727 */
		g_bp_reads++;
		if (g_bp_refused || size < 11u * 4u)
			return -1;
		memset(w + 1, 0, 10u * 4u);
		w[1 + BPC_IBP_GOOD / 4u] = (u32)(g_bp_good >> 32);
		w[2 + BPC_IBP_GOOD / 4u] = (u32)g_bp_good;
		w[1 + BPC_IBP_DISCARD / 4u] = (u32)(g_bp_disc >> 32);
		w[2 + BPC_IBP_DISCARD / 4u] = (u32)g_bp_disc;
		return 0;
	case PM_IOC_GEM_TOTAL_COUNTER_GET:   /* {gpix} in; the totals (u64, hi first) at word 1 on */ /*@ W1150 */
		g_gemt_reads++;
		if (g_tot_refused || size < 9u * 4u)
			return -1;
		memset(w + 1, 0, 8u * 4u);
		w[1 + GEM_RX_FRAMES / 4u] = (u32)(g_gem_rx_f >> 32);
		w[2 + GEM_RX_FRAMES / 4u] = (u32)g_gem_rx_f;
		w[1 + GEM_TX_FRAMES / 4u] = (u32)(g_gem_tx_f >> 32);
		w[2 + GEM_TX_FRAMES / 4u] = (u32)g_gem_tx_f;
		w[1 + GEM_RX_BYTES / 4u] = (u32)(g_gem_rx_b >> 32);
		w[2 + GEM_RX_BYTES / 4u] = (u32)g_gem_rx_b;
		return 0;
	case PM_IOC_LAN_TOTAL_COUNTER_GET:   /* {lan} in; the lan_cnt_val at word 1 */ /*@ W1150 */
		g_lant_reads++;
		if (g_tot_refused || size < PM_LAN_THR_WORDS * 4u)
			return -1;
		memset(w + 1, 0, (PM_LAN_THR_WORDS - 1u) * 4u);
		w[1 + LAN_SCE_TX_MC / 4u] = (u32)(g_lan_mc >> 32);
		w[2 + LAN_SCE_TX_MC / 4u] = (u32)g_lan_mc;
		return 0;
	case PM_IOC_GEM_COUNTER_GET:   /* {gpix, reset, curr} in; the counters at word 3 on (omci_api_gem_port_pmhd_cnt_get) */
		g_gem_reads++;
		if (size >= 11u * 4u) {
			memset(w + 3, 0, 8u * 4u);
			w[3 + GEM_TX_FRAMES / 4u + 1u] = g_gem_tx;
		}
		return 0;
	case OMCID_IOC_GPE_EXT_VLAN_GET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES) {
			u32 idx = w[0];
			memcpy(data, g_ev[idx], 1042);
			w[0] = idx;
		}
		return 0;
	case OMCID_IOC_GPE_EXT_VLAN_SET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES)
			memcpy(g_ev[w[0]], data, 1042);
		return 0;
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
		if (g_fail_tf)
			return -1;
		w[0] = g_tf_next++;
		return 0;
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET:
		if (g_fail_custom)
			return -1;
		/* fall through */
	case OMCID_IOC_GPE_TAGGING_FILTER_DELETE:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET:
	case OMCID_IOC_GPE_PARSER_CFG_GET:
	case OMCID_IOC_GPE_PARSER_CFG_SET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET:
		if ((cmd >> 29) & 2u)
			memset(data, 0, size);
		return 0;
	default:
		return cap_issue(ctx, cmd, data, size);
	}
}

static void fix(bool veip)
{
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	memset(g_ev, 0, sizeof g_ev);
	memset(g_exc_in, 0, sizeof g_exc_in);
	memset(g_exc_eg, 0, sizeof g_exc_eg);
	/*@ the driver's own init (gpe_redirection_table_init: queue 0xff, snooping 0; every port on profile 0) — and then the three
	 * observer rows COPYING to the exc netdev's first queue, the state the observer needs (W1112: t_untag_unavailable takes the
	 * driver's init and the bench's state instead) */
	for (u32 i = 0; i < 32; i++) {
		g_row_q[i] = 0xff;
		g_row_snoop[i] = 0;
	}
	obs_rows(OMCID_UT_EXC_QUEUE_LO, 1);
	memset(g_lan_prof, 0, sizeof g_lan_prof);
	memset(g_ani_ds, 0, sizeof g_ani_ds);
	memset(g_ani_us, 0, sizeof g_ani_us);
	g_row_refused = false;
	g_drop_lan_row = false;
	g_row_reads = g_exc_sets = 0;
	g_tf_next = 3;
	g_fail_tf = false;
	g_fail_custom = false;
	g_gem_tx = g_gem_reads = 0;
	C.dev_issue = pl_issue;
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	if (veip) {
		(void)mib_me_create(&M, 329, 0x0e01, NULL);
		(void)omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, 0x0e01, 0);
	} else {
		(void)mib_me_create(&M, 11, 0x0101, NULL);
		(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	}
	(void)mib_me_create(&M, 134, 0, NULL);
	omcid_iphost_settle(NULL, &M);   /* r684 part IH1: as a build's end binds THE IP host (this fixture runs no init) */
}

/* one OLT frame: the answer's result byte (0xff = no answer) */
static u8 olt(u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 prev = omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	int rc = xfer(&C, &M, g_tci++, action, cls, inst, c, n, rsp, &r);
	omcid_mib_origin(&M, prev);
	return rc == 0 && r.content_len ? r.content[0] : 0xff;
}

/* an OLT Get of one attribute: the answer's value bytes (after result + mask) into out */
static u8 olt_get(u16 cls, u16 inst, u8 attr, u8 *out, u32 n)
{
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	u8 prev = omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	int rc;
	set_be16(c, (u16)(0x8000u >> (attr - 1u)));
	rc = xfer(&C, &M, g_tci++, OMCI_ACT_GET, cls, inst, c, 2, rsp, &r);
	omcid_mib_origin(&M, prev);
	if (rc != 0 || !r.content_len)
		return 0xff;
	if (out && r.content_len >= 3u + n)
		memcpy(out, r.content + 3, n);
	return r.content[0];
}

static void bridge(u16 inst)
{
	u8 c[17];
	msbp_content(c, 1, 0, 0x8000, 0, 300);
	expect(olt(OMCI_ACT_CREATE, 45, inst, c, 17) == 0, "place: OLT Create ME 45");
}

static u8 port(u16 inst, u16 br, u8 pn, u8 tp, u16 ptr)
{
	u8 c[14];
	mbpcd_content(c, br, tp, ptr, 0);
	c[2] = pn;
	return olt(OMCI_ACT_CREATE, 47, inst, c, 14);
}

static u8 ev171(u16 inst, u8 assoc, u16 ptr)
{
	u8 c[3] = { assoc, (u8)(ptr >> 8), (u8)ptr };
	return olt(OMCI_ACT_CREATE, 171, inst, c, 3);
}

static u8 ev_row(u16 inst, const u8 *row)
{
	u8 c[18];
	set_be16(c, 0x0400);
	memcpy(c + 2, row, 16);
	return olt(OMCI_ACT_SET, 171, inst, c, 18);
}

static u8 filter84(u16 inst, const u16 *vid, u8 n, u8 op)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	for (u8 i = 0; i < n; i++)
		set_be16(c + 2 * i, vid[i]);
	c[24] = op;
	c[25] = n;
	return olt(OMCI_ACT_CREATE, 84, inst, c, 26);
}

static int compile(const struct omcid_intent *in)
{
	return omcid_place_compile(&C, in, 1000);
}

/* how many overlay entries in force a rule holds */ /*@ W1090 */
static u32 ov_rule_n(u8 rule)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		n += omcid_overlay_at(i)->rule == rule;
	return n;
}

static const struct omcid_ov *ov_find(u8 op, u16 cls, u16 inst, u8 attr)
{
	for (u32 i = 0; i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		if (e->op == op && e->cls == cls && e->inst == inst && (op != OMCID_OV_ATTR || e->attr == attr))
			return e;
	}
	return NULL;
}

/* ====================================================================== the rows: vi_core.c's own format strings */
static void hexrow(const char *txt, u8 row[16])
{
	unsigned b[16];
	memset(row, 0, 16);
	if (sscanf(txt, "%x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6],
		   &b[7], &b[8], &b[9], &b[10], &b[11], &b[12], &b[13], &b[14], &b[15]) == 16)
		for (u32 i = 0; i < 16; i++)
			row[i] = (u8)b[i];
}

/* vi_core.c uvlan_set (N) / ip_host_port's rule */
static void vi_row_untag(int uv, u8 row[16])
{
	char m[128];
	int t = uv * 8 + 4;
	snprintf(m, sizeof m, "f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 %02x %02x", (t >> 8) & 0xFF, t & 0xFF);
	hexrow(m, row);
}

/* vi_core.c vt_row */
static void vi_row_tvlan(int ia, int pa, int ib, int pb, u8 row[16])
{
	char set[128];
	int val_a = ia * 8, val_b = ib >= 0 ? ib * 8 : 0, b_prio = ib >= 0 ? pb : 0xf;
	snprintf(set, sizeof set, "f8 00 00 00 %x%01x %02x %x0 00 40 0f 00 00 00 0%x %02x %02x", pa, (val_a >> 12) & 0xF,
		 (val_a >> 4) & 0xFF, val_a & 0xF, b_prio, ib >= 0 ? (val_b >> 8) & 0xFF : 0, ib >= 0 ? val_b & 0xFF : 0);
	hexrow(set, row);
}

static void t_place_intent_parse(void)
{
	struct omcid_intent in;
	u8 row[16], want[16];
	expect(omcid_svc_intent_parse("2007", NULL, NULL, &in) == 0 && in.has_untag && in.untag.to_vid == 2007 &&
	       in.untag.to_pcp == 0, "intent: uvlan 2007");
	expect(omcid_place_row_untag(&in.untag, row), "intent: uvlan 2007 has a row");
	vi_row_untag(2007, want);
	expect(!memcmp(row, want, 16), "intent: uvlan 2007's row = vi_core.c's (Daniil's recorded ...3e bc)");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 3e bc", want);
	expect(!memcmp(row, want, 16), "intent: uvlan 2007's row = the recorded recipe write");
	expect(omcid_svc_intent_parse(" u ", NULL, NULL, &in) == 0 && in.has_untag && in.untag.to_pcp == 15 &&
	       omcid_place_row_untag(&in.untag, row), "intent: uvlan u");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", want);
	expect(!memcmp(row, want, 16), "intent: uvlan u = vi_core.c's untagged pass row");
	expect(omcid_svc_intent_parse("2u", NULL, NULL, &in) < 0 && !in.has_untag, "intent: uvlan '2u' refused");
	expect(omcid_svc_intent_parse("4095", NULL, NULL, &in) < 0 && !in.has_untag, "intent: uvlan 4095 refused");
	expect(omcid_svc_intent_parse(NULL, "6:47", NULL, &in) == 0 && in.n_tr == 1 && in.tr[0].from_vid == 6 &&
	       in.tr[0].to_vid == 47 && in.tr[0].from_pcp == -1 && in.tr[0].to_pcp == -1, "intent: tvlan 6:47");
	expect(omcid_place_row_tvlan(&in.tr[0], row), "intent: tvlan 6:47 has a row");
	hexrow("f8 00 00 00 80 03 00 00 40 0f 00 00 00 08 01 78", want);
	expect(!memcmp(row, want, 16), "intent: tvlan 6:47's row = Wacke's recorded recipe write");
	expect(omcid_svc_intent_parse(NULL, "307:307,3987:3987,3988:3988", NULL, &in) == 0 && in.n_tr == 3,
	       "intent: Micallan's three groups");
	{
		static const int v[3] = { 307, 3987, 3988 };
		bool all = true;
		for (u32 i = 0; i < 3; i++) {
			vi_row_tvlan(v[i], 8, v[i], 8, want);
			all = all && omcid_place_row_tvlan(&in.tr[i], row) && !memcmp(row, want, 16);
		}
		expect(all, "intent: 307 / 3987 / 3988 rows = vi_core.c vt_row's");
		hexrow("f8 00 00 00 80 99 80 00 40 0f 00 00 00 08 09 98", want);
		expect(omcid_place_row_tvlan(&in.tr[0], row) && !memcmp(row, want, 16),
		       "intent: 307:307 = Micallan's unit read-back row f800000080998000400f000000080998");
	}
	expect(omcid_svc_intent_parse(NULL, "10@3:20@5, 30:u", NULL, &in) == 0 && in.n_tr == 2 && in.tr[0].from_pcp == 3 &&
	       in.tr[0].to_pcp == 5 && in.tr[1].to_pcp == 15, "intent: priorities and an untag");
	vi_row_tvlan(10, 3, 20, 5, want);
	expect(omcid_place_row_tvlan(&in.tr[0], row) && !memcmp(row, want, 16), "intent: 10@3:20@5 = vi_core.c's");
	vi_row_tvlan(30, 8, -1, 8, want);
	expect(omcid_place_row_tvlan(&in.tr[1], row) && !memcmp(row, want, 16), "intent: 30:u = vi_core.c's");
	expect(omcid_svc_intent_parse(NULL, "5000:1,7:8", NULL, &in) < 0 && in.n_tr == 1 && in.tr[0].from_vid == 7,
	       "intent: a bad group refused, the others kept");
	expect(omcid_svc_intent_parse(NULL, NULL, "4015", &in) == 0 && in.mgmt_vid == 4015, "intent: mgmt_vlan 4015");
	{
		struct omcid_vid_map m = { 0, 4015, -1, 0, 0, 0 };
		hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 7d 7c", want);
		expect(omcid_place_row_untag(&m, row) && !memcmp(row, want, 16), "intent: mgmt 4015's row = Wacke's recorded");
	}
	expect(omcid_svc_intent_parse(NULL, NULL, "0", &in) < 0 && !in.mgmt_vid, "intent: mgmt_vlan 0 refused");
	expect(omcid_svc_intent_parse(NULL, NULL, NULL, &in) == 0 && !in.has_untag && !in.n_tr && !in.mgmt_vid,
	       "intent: nothing set = the empty intent");
	/* gpon.onu.mcast_vlan (user 2026-11-11: the 19.07 firmware's mvlan / mvlansource in tvlan's form, router side first) */
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
	expect(omcid_intent_mcast_parse("45", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == -1 && !in.mc_olt_vid,
	       "intent: mcast_vlan 45 = every multicast VID as 45");
	expect(omcid_intent_mcast_parse(" 45 : 4000 ", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == -1 &&
	       in.mc_olt_vid == 4000, "intent: mcast_vlan ' 45 : 4000 ' = the operator's 4000 as 45");
	expect(omcid_intent_mcast_parse("4094:1", &in) == 0 && in.mc_router_vid == 4094 && in.mc_olt_vid == 1,
	       "intent: mcast_vlan 4094:1 (the bounds)");
	expect(omcid_intent_mcast_parse("43@5", &in) == 0 && in.mc_router_vid == 43 && in.mc_router_pcp == 5 && !in.mc_olt_vid,
	       "intent: mcast_vlan 43@5 = router VID 43 with PCP 5");
	expect(omcid_intent_mcast_parse("43@7:40", &in) == 0 && in.mc_router_vid == 43 && in.mc_router_pcp == 7 &&
	       in.mc_olt_vid == 40, "intent: mcast_vlan 43@7:40 = router VID 43 PCP 7 from operator VID 40");
	expect(omcid_intent_mcast_parse("45@0:4000", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == 0 &&
	       in.mc_olt_vid == 4000, "intent: mcast_vlan 45@0:4000 = PCP 0 bound");
	{
		static const char *const bad[] = {
			"0", "4095", "45:0", "45:4095", "abc", "45:", ":45", "45:40:1", "u",
			"45@8", "45@", "45@a", "45:40@3", "43@5:0", "45@3@4", "-1"
		};
		for (u32 i = 0; i < sizeof bad / sizeof bad[0]; i++) {
			char what[64];
			(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
			snprintf(what, sizeof what, "intent: mcast_vlan '%s' refused, said", bad[i]);
			expect(omcid_intent_mcast_parse(bad[i], &in) < 0 && !in.mc_router_vid &&
			       in.mc_router_pcp == -1 && !in.mc_olt_vid && in.n_ref == 1 &&
			       !strcmp(in.ref[0].opt, "mcast_vlan"), what);
		}
	}
	expect(omcid_intent_mcast_parse("", &in) == 0 && !in.mc_router_vid && in.mc_router_pcp == -1 &&
	       omcid_intent_mcast_parse(NULL, &in) == 0 && !in.mc_router_vid && in.mc_router_pcp == -1,
	       "intent: mcast_vlan unset = the OLT's multicast VLAN");
	expect(omcid_intent_igmp_parse("", &in) == 0 && in.mc_igmp_ver == 0 &&
	       omcid_intent_igmp_parse(NULL, &in) == 0 && in.mc_igmp_ver == 0 &&
	       omcid_intent_igmp_parse("1", &in) == 0 && in.mc_igmp_ver == 1 &&
	       omcid_intent_igmp_parse("2", &in) == 0 && in.mc_igmp_ver == 2 &&
	       omcid_intent_igmp_parse("3", &in) == 0 && in.mc_igmp_ver == 3,
	       "intent: igmp_version accepts empty or 1..3");
	{
		static const char *const bad_igmp[] = { "0", "4", "12", "v2" };
		for (u32 i = 0; i < sizeof bad_igmp / sizeof bad_igmp[0]; i++) {
			(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
			expect(omcid_intent_igmp_parse(bad_igmp[i], &in) < 0 && !in.mc_igmp_ver && in.n_ref == 1 &&
			       !strcmp(in.ref[0].opt, "igmp_version"), "intent: bad igmp_version refused");
		}
	}
	expect(omcid_svc_intent_parse("2007", "6:47", "4015", &in) == 0 && omcid_intent_mcast_parse("45:4000", &in) == 0 &&
	       in.has_untag && in.n_tr == 1 && in.mgmt_vid == 4015 && in.mc_router_vid == 45,
	       "intent: mcast_vlan beside the other three, each kept");
}
OMCID_UTEST(t_place_intent_parse);

/* R1: only the bridge port whose TP is P binds LAN 0 */
static void t_place_r1(void)
{
	u32 lw0, lw1;
	fix(true);
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "r1: the VEIP bridge's port at P");
	expect(omcid_place_lan_owner(&C, 0x0e01), "r1: the port at P owns the LAN");
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "r1: the UNI-1 bridge's port on PPTP 0x0101 (also LAN 0)");
	expect(!omcid_place_lan_owner(&C, 0x0101), "r1: the port on another UNI does not");
	lw0 = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 0, 0, 0xffffffffu);
	lw1 = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 1, 0, 0xffffffffu);
	{
		u8 c[3] = { 0x00, 0x08, 4 };   /* a Set of attr 13 (learning depth): the port's update runs again */
		expect(olt(OMCI_ACT_SET, 47, 0x0101, c, 3) == 0, "r1: an OLT write to the other port later");
	}
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 0, 0, 0xffffffffu) == lw0 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 1, 0, 0xffffffffu) == lw1,
	       "r1: ... leaves the LAN port's row as the port at P wrote it");
	/* mutant: no router point -> stock2's last writer wins */
	fix(false);
	(void)mib_me_delete(&M, 11, 0x0101);
	expect(omcid_place_lan_owner(&C, 0x0101), "r1 mutant: no ME 11 / 329 in the MIB -> every port binds (stock2)");
}
OMCID_UTEST(t_place_r1);

/* R2: no port at P -> the first UNI-side port is realised at P; the OLT still reads its own values */
static void t_place_r2(void)
{
	struct omcid_intent none;
	struct me *bp;
	u8 v[2];
	u8 ds0;
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* a second UNI (LAN 1) */ /*@ TASKS #696 */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	expect(port(0x5901, 1, 1, 1, 0x0101) == 0, "r2: the OLT's port on PPTP 0x0101 (P is the VEIP)");
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0, "r2: compiled");
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01, "r2: the handlers see the port at P (tp 11, 0x0e01)");
	expect(ov_find(OMCID_OV_ATTR, 47, 0x5901, 3) && ov_find(OMCID_OV_ATTR, 47, 0x5901, 4), "r2: two overrides in force");
	expect(omcid_place_lan_owner(&C, 0x5901), "r2: the realised port owns the LAN");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "r2: the OLT's Get of attr 3 answers its own TP type 1");
	expect(olt_get(47, 0x5901, 4, v, 2) == 0 && get_be16(v) == 0x0101, "r2: ... and its own pointer 0x0101");
	expect(mib_data_sync_get(&M) == ds0, "r2: the MIB data sync did not move");
	expect(compile(&none) >= 0 && omcid_overlay_count() == 2, "r2: compiling again changes nothing");
	expect(omcid_place_map()->lan_rule == 2 && omcid_place_map()->lan_port == 0x5901, "r2: the map names R2's port");
	/* the OLT re-points it itself: its value is the new shadow, the next compile re-applies R2 */
	{
		u8 c[5];
		set_be16(c, 0x3000);
		c[2] = 1;
		set_be16(c + 3, 0x0101);
		expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 5) == 0, "r2: the OLT Sets attrs 3 / 4");
	}
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp->data[3] == 1, "r2: the OLT's write is in force until the compile");
	expect(compile(&none) >= 0 && bp->data[3] == 11, "r2: the compile re-applies");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "r2: ... and the OLT still reads the value it wrote");
	/* mutant: the port is on a PPTP the module lacks and its bridge has no service -> not re-pointed, and the OLT made a
	 * UNI-side port, so no LOCAL one either (it is building the line its own way; with a service it is R5's: t_place_route) */
	fix(true);
	bridge(1);
	expect(port(0x0101, 1, 1, 1, 0x0101) == 0 && compile(&none) >= 0 && omcid_overlay_count() == 0 &&
	       !omcid_place_map()->has_lan, "r2 mutant: a port on an absent PPTP, no service -> nothing placed (no R2, R3, R5)");
	/* mutant: the port IS at P -> no override */
	fix(true);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0 && compile(&none) >= 0 && omcid_overlay_count() == 0 &&
	       omcid_place_map()->lan_rule == 1, "r2 mutant: a port at P -> R1, no overlay");
}
OMCID_UTEST(t_place_r2);

/* R3: no UNI-side port at all -> a LOCAL ME 47 at P in the ANI ports' bridge, invisible to the OLT */
static void t_place_r3(void)
{
	struct omcid_intent none;
	u16 id;
	u8 ds0;
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0x0101, 1, 1, 5, 0x0105) == 0, "r3: the OLT's only port, on a GEM IW TP");
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0, "r3: compiled");
	id = omcid_place_map()->lan_port;
	expect(omcid_place_map()->lan_rule == 3 && id >= OMCID_OV_LOCAL_LO && id <= OMCID_OV_LOCAL_HI,
	       "r3: the LAN port is a LOCAL one in the local range");
	expect(mib_me_find(&M, 47, id) && mib_me_find(&M, 47, id)->data[3] == 11 && omcid_overlay_is_local(47, id) &&
	       omcid_overlay_is_local(79, id), "r3: a ME 47 at P exists; it and its ME 79 child are LOCAL");
	{
		u8 tp = 0xff;
		/* an instance the OLT never created is answered as present with defaults — never with OUR values */ /*@ W1079 */
		expect(olt_get(47, id, 3, &tp, 1) == OMCI_MR_OK && tp == 0,
		       "r3: the OLT's Get of it answers as a never-created ME (0, defaults), not with our port's type 11");
	}
	expect(mib_data_sync_get(&M) == ds0, "r3: the MIB data sync did not move");
	{
		bool seen = false;
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			seen = seen || (mib_copy_at(&M, i)->instance == id && (mib_copy_at(&M, i)->class_id == 47 ||
									      mib_copy_at(&M, i)->class_id == 79));
		expect(!seen, "r3: the MIB upload holds neither the LOCAL port nor its children");
	}
	/* the OLT creates its own port at P: the next compile drops ours */
	expect(port(0x0e01, 1, 2, 11, 0x0e01) == 0 && compile(&none) >= 0 && !mib_me_find(&M, 47, id) &&
	       omcid_place_map()->lan_rule == 1, "r3: an OLT port at P replaces the LOCAL one");
	/* the OLT creates an instance a LOCAL holds: ours yields, the Create succeeds */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)port(0x0101, 1, 1, 5, 0x0105);
	(void)compile(&none);
	id = omcid_place_map()->lan_port;
	expect(port(id, 1, 7, 5, 0x0105) == 0 && !omcid_overlay_is_local(47, id), "r3: the OLT's Create of the LOCAL id wins");
	/* mutant: no ANI port -> no bridge to put P in */
	fix(true);
	bridge(1);
	expect(compile(&none) >= 0 && !omcid_place_map()->has_lan && omcid_overlay_count() == 0,
	       "r3 mutant: no ANI port in any bridge -> nothing placed");
}
OMCID_UTEST(t_place_r3);

/* R4 + R7 rows: P's ext-VLAN realised at P, the intent's rows on it, the OLT reads its own rows */
static void t_place_r4_r7(void)
{
	struct omcid_intent in;
	u8 row[16], olt_row[16], v[2];
	struct me *ev;
	fix(true);
	bridge(1);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R4 re-points it) */
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0, "r4: the OLT's port at P");
	expect(ev171(0x5901, 2, 0x0101) == 0, "r4: the OLT's ME 171 on PPTP 0x0101 (not P, the VEIP)");
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) > 0, "r4: compiled");
	ev = mib_me_find(&M, 171, 0x5901);
	expect(ov_find(OMCID_OV_ATTR, 171, 0x5901, 1) && ov_find(OMCID_OV_ATTR, 171, 0x5901, 7), "r4: two overrides");
	expect(ev && ev->data[0] == 10 && get_be16(ev->data + 24) == 0x0e01, "r4: the handlers see association 10 -> P");
	expect(olt_get(171, 0x5901, 1, v, 1) == 0 && v[0] == 2, "r4: the OLT reads its own association 2");
	vi_row_untag(2007, row);
	expect(ov_find(OMCID_OV_ROW, 171, 0x5901, 6) && !memcmp(ov_find(OMCID_OV_ROW, 171, 0x5901, 6)->val, row, 16),
	       "r7: the uvlan row in force on P's ME 171");
	{
		u8 rows[8][16];
		u32 n = omcid_ev_olt_rows(0x5901, rows, 8);
		bool hidden = true;
		for (u32 i = 0; i < n; i++)
			hidden = hidden && memcmp(rows[i], row, 16) != 0;
		expect(n == 3 && hidden, "r7: the OLT's view of the table: its 3 default rows, not ours");
	}
	/* the OLT writes a row with the uvlan row's filter: it is the OLT's now, the compile puts ours back over it */
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 00 0c", olt_row);
	expect(ev_row(0x5901, olt_row) == 0, "r7: the OLT's own untagged row arrives");
	{
		struct omcid_ev_rowinfo ri;
		expect(omcid_ev_row_find(0x5901, row, &ri) && !ri.ours && !memcmp(ri.data, olt_row, 16),
		       "r7: ... and is in force until the compile");
		(void)compile(&in);
		expect(omcid_ev_row_find(0x5901, row, &ri) && ri.ours && ri.has_olt && !memcmp(ri.olt, olt_row, 16) &&
		       !memcmp(ri.data, row, 16), "r7: the compile puts ours back, the OLT's row kept as its shadow");
	}
	/* the intent goes: the OLT's row comes back */
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	{
		struct omcid_ev_rowinfo ri;
		expect(omcid_ev_row_find(0x5901, row, &ri) && !ri.ours && !memcmp(ri.data, olt_row, 16),
		       "r7: uvlan unset -> the OLT's row is back");
	}
	/* mutant: the OLT's own row equal to ours -> nothing written */
	fix(true);
	bridge(1);
	(void)port(0x5901, 1, 1, 11, 0x0e01);
	(void)ev171(0x5901, 10, 0x0e01);
	vi_row_untag(2007, row);
	(void)ev_row(0x5901, row);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) == 0 && omcid_overlay_count() == 0, "r7 mutant: the OLT's row is already uvlan's -> no overlay");
}
OMCID_UTEST(t_place_r4_r7);

static const char *svc_doc_now(void);   /*@ below (W995) */

/*@ r684 part IH1 (TASKS #825), OMCID-FIX(one ip host): mgmt_vlan's LOCAL IP-host port (ME 47 TP type 4) and its ext-VLAN (ME 171
 * association 3) point at THE IP host — instance 0 under the module's MIB (the control), instance 1 under a MIB that shows the OLT
 * IP host 1 alone (the PTIN-family models) — and with no IP host bound the VLAN is not placed, the reason said */
static void t_place_r7_iphost(void)
{
	struct omcid_intent in;
	for (u16 ih = 0; ih < 2; ih++) {
		struct me *p, *e;
		u8 a7[2] = { 0xff, 0xff };
		fix(false);
		if (ih) {
			(void)mib_me_delete(&M, 134, 0);
			(void)mib_me_create(&M, 134, 1, NULL);
			omcid_iphost_settle(NULL, &M);
		}
		bridge(1);
		(void)port(0x2081, 1, 0x21, 1, 0x0101);
		(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
		expect(compile(&in) > 0 && omcid_place_map()->mgmt_placed, ih ? "r7 ip host 1: mgmt_vlan placed" : "r7 ip host 0: mgmt_vlan placed");
		p = mib_me_find(&M, 47, OMCID_OV_LOCAL_LO + 1u);    /* (mgmt's LOCAL ids, as t_place_r7_local reads them) */
		e = mib_me_find(&M, 171, OMCID_OV_LOCAL_LO + 1u);
		expect(p && p->data[3] == 4 && get_be16(p->data + 4) == ih,
		       ih ? "r7 ip host 1: the LOCAL IP-host port's TP pointer names IP host 1" : "r7 ip host 0: its TP pointer names IP host 0");
		expect(e && e->data[0] == 3 && omcid_me_attr_get(&C, &M, e, 7, a7, 2) == 0 && get_be16(a7) == ih,
		       ih ? "r7 ip host 1: the LOCAL ext-VLAN's associated ME is IP host 1" : "r7 ip host 0: its associated ME is IP host 0");
	}
	fix(false);
	(void)mib_me_delete(&M, 134, 0);
	bridge(1);
	(void)port(0x2081, 1, 0x21, 1, 0x0101);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	expect(compile(&in) >= 0 && !omcid_place_map()->mgmt_placed && strstr(svc_doc_now(), "no_ip_host"),
	       "r7 ip host: none bound -> mgmt_vlan not placed, reason no_ip_host");
}
OMCID_UTEST(t_place_r7_iphost);

static const char *svc_doc_now(void);   /*@ below (W995); TASKS #787 reads the document here too */

/* R7 without an OLT ME 171 at P: a LOCAL one from vi_core.c's template; mgmt_vlan's IP-host port */
static void t_place_r7_local(void)
{
	struct omcid_intent in;
	const struct omcid_ov *loc;
	u8 row[16];
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "r7: Wacke's port at P");
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	expect(compile(&in) > 0, "r7: compiled");
	loc = ov_find(OMCID_OV_LOCAL, 171, OMCID_OV_LOCAL_LO, 0);
	expect(loc && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO)->data[0] == 2,
	       "r7: a LOCAL ME 171 at P (association 2 -> PPTP 0x0101)");
	{
		struct omcid_ev_rowinfo ri;
		u8 dis[16];
		/*@ OMCID-FIX(local ext-vlan untagged default), W1010: no PVID set -> the untagged default row stays G.988 9.3.13's
		 * (no treatment: frames pass), where vi_core.c's template wrote a DISCARD over it */
		hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", row);
		omcid_place_row_discard_untagged(dis);
		expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) && !memcmp(ri.data, row, 16) && memcmp(ri.data, dis, 16),
		       "r7: its untagged row passes untagged frames (the default; no PVID set)");
		vi_row_tvlan(6, 8, 47, 8, row);
		expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) && !memcmp(ri.data, row, 16), "r7: the tvlan row on it");
	}
	expect(omcid_place_map()->mgmt_placed && mib_me_find(&M, 47, OMCID_OV_LOCAL_LO + 1u) &&
	       mib_me_find(&M, 47, OMCID_OV_LOCAL_LO + 1u)->data[3] == 4 && mib_me_find(&M, 84, OMCID_OV_LOCAL_LO + 1u) &&
	       mib_me_find(&M, 171, OMCID_OV_LOCAL_LO + 1u) && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO + 1u)->data[0] == 3,
	       "r7: mgmt_vlan: the IP host's LOCAL port (TP 4), its ME 84 and its ME 171 (association 3)");
	{
		struct me *f = mib_me_find(&M, 84, OMCID_OV_LOCAL_LO + 1u);
		struct me *b = mib_me_find(&M, 79, OMCID_OV_LOCAL_LO + 1u);
		expect(f && get_be16(f->data) == 4015 && f->data[24] == 0x16 && f->data[25] == 1,
		       "r7: mgmt's ME 84: {4015}, forward operation 0x16, one entry (vi_core.c's writes)");
		expect(b && omcid_overlay_is_local(79, OMCID_OV_LOCAL_LO + 1u), "r7: mgmt's ME 79 is LOCAL with its port");
		vi_row_untag(4015, row);
		{
			struct omcid_ev_rowinfo ri;
			expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO + 1u, row, &ri) && !memcmp(ri.data, row, 16),
			       "r7: mgmt's row untagged <-> 4015 (vi_core.c's)");
		}
	}
	/* mutant: no tvlan, no mgmt -> nothing created */
	fix(false);
	bridge(1);
	(void)port(0x2081, 1, 0x21, 1, 0x0101);
	memset(&in, 0, sizeof in);
	expect(compile(&in) == 0 && omcid_overlay_count() == 0 && !mib_me_find(&M, 171, OMCID_OV_LOCAL_LO),
	       "r7 mutant: no intent -> no LOCAL ME 171 (the OLT's provisioning stands)");
	/* mutant: an OLT IP-host port -> mgmt_vlan is not placed, said */
	(void)port(0x0400, 1, 0x30, 4, 0);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	expect(compile(&in) >= 0 && !omcid_place_map()->mgmt_placed && omcid_place_map()->nconf >= 1,
	       "r7 mutant: the OLT's own IP host port -> mgmt_vlan not placed, a conflict said");
	/* the owner's mgmt_vlan (R7) is the owner's — in the model and in the document */ /*@ TASKS #787 */
	{
		bool owner = false;
		for (u32 i = 0; i < omcid_place_map()->nconf; i++)
			owner = owner || (omcid_place_map()->conf[i].rule == 7 && omcid_place_map()->conf[i].src == OMCID_PL_BY_OWNER);
		expect(owner, "conflict source: the mgmt_vlan conflict (R7) is the owner's");
		expect(strstr(svc_doc_now(), "\"rule\":\"R7\",\"source\":\"owner\"") != NULL,
		       "conflict source: the document says source owner for R7");
	}
}
OMCID_UTEST(t_place_r7_local);

/* R6: P's row whose padding names an ANI mapper port: kept at P, translated per GEM, the port's filter admits the VID */
/*@ MEO's shape: two mapper ports of P's bridge whose filters both take the OLT's 724; P's row VID 10 -> 724 names port `pad`.
 * second = 724 in the second port's filter too (false: VID 12 — the anime4000 shape, where the filters steer it already) */
static void r6_line(u8 pad, bool second)
{
	u16 itp[8], f724 = 724, f12 = 12;
	u8 c[21], row[16];
	fix(false);
	{
		omcid_test_olt_row(&M, "ALCL", NULL);
	}
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "r6: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "r6: mapper 0x1102 -> GEM IW TP 0x8001");
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8005;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "r6: mapper 0x1103 -> GEM IW TP 0x8005");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "r6: bridge port 0x1102, port number 2, on mapper 0x1102");
	expect(port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "r6: bridge port 0x1103, port number 3, on mapper 0x1103");
	expect(filter84(0x1102, &f724, 1, 0x10) == 0, "r6: its filter {724}");
	expect(filter84(0x1103, second ? &f724 : &f12, 1, 0x10) == 0, "r6: the other port's filter");
	expect(ev171(0x0101, 2, 0x0101) == 0, "r6: P's ME 171");
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", row);   /* MEO's VID 10 -> 724 row, padding 2 */
	row[8] = (u8)(0x40 | ((pad >> 4) & 0x3f));
	row[9] = (u8)(((pad & 0xf) << 4) | 0x0f);
	expect(ev_row(0x0101, row) == 0, "r6: P's row VID 10 -> 724 with its padding");
}

static void t_place_r6(void)
{
	struct omcid_intent none;
	struct omcid_ev_rowinfo ri;
	u8 key[16], kept[16];
	struct me *f;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	expect(compile(&none) > 0, "r6: compiled");
	hexrow("f8 00 00 00 80 05 50 00 00 0f 00 00 00 0f 00 00", kept);
	memcpy(key, kept, 16);
	expect(omcid_ev_row_find(0x0101, key, &ri) && ri.ours && !memcmp(ri.data, kept, 16),
	       "r6: P's row keeps VID 10 (pure pass: the OLT's treatment copies the priority) — W966 casea's");
	expect(mib_me_find(&M, 171, 0xF010) && mib_me_find(&M, 171, 0xF010)->data[0] == 1 &&
	       get_be16(mib_me_find(&M, 171, 0xF010)->data + 24) == 0x1102 && omcid_overlay_is_local(171, 0xF010),
	       "r6: a LOCAL ME 171, association 1 on mapper 0x1102");
	{
		u8 dis[16];
		hexrow("f8 00 00 00 f8 00 00 00 c0 0f 00 00 00 0f 00 00", dis);
		expect(omcid_ev_row_find(0xF010, dis, &ri) && !memcmp(ri.data, dis, 16), "r6: ... its untagged default discards");
		hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", dis);
		expect(omcid_ev_row_find(0xF010, dis, &ri) && !memcmp(ri.data, dis, 16), "r6: ... and translates 10 -> 724");
	}
	f = mib_me_find(&M, 84, 0x1102);
	expect(f && f->data[25] == 2 && get_be16(f->data) == 10 && get_be16(f->data + 2) == 724,
	       "r6: the port's filter is {10, 724} (the egress filter tests the TREATED VID: W966 Q1a)");
	{
		u8 v[24];
		expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
		       "r6: the OLT reads its own filter {724}");
	}
	expect(!strcmp(omcid_place_map()->svc[0].delivered, "yes") || omcid_place_map()->nsvc >= 1, "r6: a service in the map");
	/* mutant: the OLT's filters steer 724 already (one port takes it) -> nothing placed, the OLT's provisioning stands */
	r6_line(2, false);
	/*@ (W1090: R9 gives the router's untagged frames the other port's VLAN 12 — the one VLAN no row sends the OLT) */
	expect(compile(&none) >= 0 && ov_rule_n(6) == 0, "r6 mutant: 724 reaches one port only -> no R6 entry");
	/* mutant: padding 0 (G.988's value) -> no R6 */
	r6_line(0, true);
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "r6 mutant: padding 0 -> nothing placed");
	/* mutant: padding naming no port -> unknown, not placed */
	r6_line(9, true);
	expect(compile(&none) == 0 && omcid_place_map()->nunk == 1, "r6 mutant: padding 9 names no port -> unknown[]");
}
OMCID_UTEST(t_place_r6);

/* the R6 conflicts whose text names the row beginning with `head` (the first four bytes, as the conflict prints them) */
static u32 r6_conf_n(const char *head)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_place_map()->nconf; i++)
		n += omcid_place_map()->conf[i].rule == 6 && strstr(omcid_place_map()->conf[i].text, head) != NULL;
	return n;
}

/* R6 and a TWO-tag row: outer VID 10 (any inner) -> the outer tag removed, VID 724 added with the outer's priority, the inner
 * tag kept, padding 2. The added tag is the outermost one the bridge port filters test, so with one port taking 724 the frame
 * reaches the port the padding names as the OLT made it: no conflict, nothing placed, the row left as the OLT's. With two ports
 * taking 724 the filters cannot steer it: still reported. A two-tag row that removes nothing (three tags out) is reported
 * whatever the filters say, as before. */
/*@ W895 (TASKS #895): the Türk Telekom rows of tersine / kytech (80005000 / 8011d000 / 8025d000 …, padding 2 / 3) */
static void t_place_r6_two_tag(void)
{
	struct omcid_intent none;
	struct omcid_ev_rowinfo ri;
	u8 two[16], three[16];
	memset(&none, 0, sizeof none);
	hexrow("80 05 50 00 88 00 00 00 40 2f 00 00 00 09 16 a3", two);     /* [10, X] -> [724, X], padding 2 */
	hexrow("80 05 50 00 88 00 00 00 00 2f 00 00 00 09 16 a3", three);   /* [10, X] -> [724, 10, X]: removes nothing */
	/* one taker: delivered as the OLT made it */
	r6_line(2, false);
	expect(ev_row(0x0101, two) == 0, "r6 two-tag: P's two-tag row with padding 2");
	(void)compile(&none);
	expect(r6_conf_n("row 80055000") == 0, "r6 two-tag: one port takes 724 -> no conflict");
	expect(ov_rule_n(6) == 0, "r6 two-tag: one port takes 724 -> nothing placed");
	expect(omcid_ev_row_find(0x0101, two, &ri) && !ri.ours && !memcmp(ri.data, two, 16),
	       "r6 two-tag: the row stays the OLT's, as sent");
	/* two takers: the filters cannot steer it -> reported, not realised */
	r6_line(2, true);
	expect(ev_row(0x0101, two) == 0, "r6 two-tag (two takers): P's two-tag row with padding 2");
	(void)compile(&none);
	expect(r6_conf_n("row 80055000") == 1, "r6 two-tag: two ports take 724 -> the row is reported (R6)");
	expect(omcid_ev_row_find(0x0101, two, &ri) && !ri.ours && !memcmp(ri.data, two, 16),
	       "r6 two-tag (two takers): the reported row stays the OLT's");
	/* removes nothing: three tags out, unchanged behaviour -> reported even with one taker */
	r6_line(2, false);
	expect(ev_row(0x0101, three) == 0, "r6 three-tag: P's two-tag row that removes nothing, padding 2");
	(void)compile(&none);
	expect(r6_conf_n("row 80055000") == 1, "r6 three-tag: a two-tag row that removes nothing stays reported (R6)");
	expect(ov_rule_n(6) == 0, "r6 three-tag: nothing placed");
	expect(omcid_ev_row_find(0x0101, three, &ri) && !ri.ours && !memcmp(ri.data, three, 16),
	       "r6 three-tag: the row stays the OLT's, as sent");
}
OMCID_UTEST(t_place_r6_two_tag);

/* the Türk Telekom shape without padding: mapper port 0x1102 takes VLAN 1219 (the router's VLAN 35 -> 1219), and, when `two`,
 * mapper port 0x1103 takes VLAN 75 (the router's untagged frames -> 75) */
static void tt_line(bool two)
{
	u16 itp[8], f1219 = 1219, f75 = 75;
	u8 c[21], row[16];
	fix(false);
	omcid_test_olt_row(&M, "ALCL", NULL);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "tt: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 335, 6);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "tt: mapper 0x1102 -> GEM IW TP 0x8001");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "tt: bridge port 0x1102 on mapper 0x1102");
	expect(filter84(0x1102, &f1219, 1, 0x10) == 0, "tt: its filter {1219}");
	if (two) {
		mk_gem_pair(&C, &M, &K, 0x8005, 336, 7);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8005;
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "tt: mapper 0x1103 -> GEM IW TP 0x8005");
		expect(port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "tt: bridge port 0x1103 on mapper 0x1103");
		expect(filter84(0x1103, &f75, 1, 0x10) == 0, "tt: its filter {75}");
	}
	expect(ev171(0x0101, 2, 0x0101) == 0, "tt: P's ME 171");
	hexrow("f8 00 00 00 80 11 d0 00 40 0f 00 00 00 08 26 1a", row);   /* VID 35 -> 1219, priority kept */
	expect(ev_row(0x0101, row) == 0, "tt: P's row 35 -> 1219");
	if (two) {
		hexrow("f8 00 00 00 f0 25 d0 00 00 0f 00 00 00 00 02 5a", row);   /* untagged -> VID 75, priority 0 */
		expect(ev_row(0x0101, row) == 0, "tt: P's row untagged -> 75");
	}
}

static const struct omcid_pl_svc *svc_by(u16 me47);

static bool us_has(const struct omcid_pl_svc *s, s32 rv, s32 ov)
{
	for (u8 k = 0; s && k < s->nus; k++)
		if (s->us[k].router_vid == rv && s->us[k].olt_vid == ov)
			return true;
	return false;
}

/* WHICH SERVICE IS THE INTERNET: the line's one delivered unicast service that no ME names; with two or more none is, whichever
 * of them takes the router's untagged frames — that says how the router reaches a service, not what it is. And a router form is
 * listed for a service only when a frame of that form reaches it, first match: the owner's untagged row ahead of the OLT's
 * takes every untagged frame, so the service the OLT's untagged row names lists no untagged form. */
/*@ TASKS #897 (W895 step 2): tersine / kytech r682 + r702 (the Türk Telekom lines); TV / voice / management by their ME stay as
 * t_place_hgu_* and the SIP / mgmt_vlan tests pin them */
static void t_place_purpose(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *a, *b;
	memset(&none, 0, sizeof none);
	/* one unnamed service -> the internet */
	tt_line(false);
	(void)compile(&none);
	a = svc_by(0x1102);
	expect(a && !strcmp(a->delivered, "yes") && !strcmp(a->purpose, "internet") && a->purpose_src &&
	       !strcmp(a->purpose_src, "only_service"), "purpose: the line's one unnamed service is the internet (only_service)");
	/* two unnamed services, one of them taking the router's untagged frames -> neither is the internet */
	tt_line(true);
	(void)compile(&none);
	a = svc_by(0x1102);
	b = svc_by(0x1103);
	expect(a && b && !strcmp(a->delivered, "yes") && !strcmp(b->delivered, "yes"), "purpose: both services delivered");
	expect(us_has(b, OMCID_PL_VID_UNTAGGED, 75) && us_has(a, 35, 1219), "purpose: 0x1103 takes the untagged frames, 0x1102 VLAN 35");
	expect(a && b && !strcmp(a->purpose, "unknown") && !a->purpose_src && !strcmp(b->purpose, "unknown") && !b->purpose_src,
	       "purpose: two unnamed services -> neither is the internet, the untagged one included");
	/* the r682 shape: the owner's uvlan 1219 puts an untagged row ahead of the OLT's untagged -> 75 */
	tt_line(true);
	expect(omcid_svc_intent_parse("1219", NULL, NULL, &in) == 0, "purpose: uvlan 1219 parsed");
	(void)compile(&in);
	a = svc_by(0x1102);
	b = svc_by(0x1103);
	expect(us_has(a, OMCID_PL_VID_UNTAGGED, 1219), "purpose (owner first): 0x1102 lists the untagged form (the owner's row takes it)");
	expect(b && !us_has(b, OMCID_PL_VID_UNTAGGED, 75),
	       "purpose (owner first): 0x1103 lists no untagged form — no untagged frame reaches it");
	expect(a && b && !strcmp(a->purpose, "unknown") && !strcmp(b->purpose, "unknown"),
	       "purpose (owner first): still two unnamed services -> neither is the internet");
}
OMCID_UTEST(t_place_purpose);

/*@ W986: an R6 row that strips the tag (padding 2, VID 10, one tag removed, none added) is reported, not realised — and its
 * service's OLT side is UNTAGGED: the Service Map writes olt_vid "untagged" (omcid_svc.c vid_json), which STATUS_SCHEMA §39
 * types int | "untagged" | null. The producer's own document for status_check.py: service_map.untagged_olt.json. */
static void t_svc_untagged_olt(void)
{
	struct omcid_intent none;
	static char doc[49152];
	const char *d;
	u8 row[16];
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 0f 00 00", row);   /* VID 10 -> untagged, padding 2 */
	expect(ev_row(0x0101, row) == 0, "svc untagged olt: P's row VID 10 -> untagged, padding 2");
	(void)compile(&none);
	d = omcid_svc_doc(doc, sizeof doc) ? doc : "";
	expect(strstr(d, "\"us\":[{\"router_vid\":10,\"olt_vid\":\"untagged\"") != NULL &&
	       strstr(d, "\"ds\":[{\"olt_vid\":\"untagged\",\"router_vid\":10}") != NULL,
	       "svc untagged olt: the service's us / ds read router 10 <-> OLT untagged");
	expect(omcid_place_map()->nconf >= 1 && omcid_place_map()->conf[0].rule == 6,
	       "svc untagged olt: the row is reported (R6), not realised");
#if !defined(__mips__)
	{
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			char path[512];
			FILE *f;
			snprintf(path, sizeof path, "%s/service_map", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/service_map/service_map.untagged_olt.json", dir);
			f = fopen(path, "wb");
			expect(f && fputs(d, f) >= 0, "svc untagged olt: document written for status_check.py");
			if (f)
				fclose(f);
		}
	}
#endif
}
OMCID_UTEST(t_svc_untagged_olt);

/* the OLT-visible stream (upload, Get, MIB data sync, AVC / notifications) is byte-equal with and without the overlay */
static u8 g_up[2][64][32];
static u32 g_nup[2];
static void snap(int k, bool with)
{
	struct omcid_intent in;
	(void)omcid_svc_intent_parse("2007", "6:47", "4015", &in);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R2 / R4 re-point) */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)port(0x5901, 1, 1, 1, 0x0101);
	(void)ev171(0x5901, 2, 0x0101);
	if (with)
		(void)compile(&in);
	(void)mib_copy_ex(&C, &M);
	g_nup[k] = 0;
	for (u32 i = 0; mib_copy_at(&M, i) && g_nup[k] < 64; i++)
		memcpy(g_up[k][g_nup[k]++], mib_copy_at(&M, i), 32);
}

static void t_place_olt_view(void)
{
	u8 a[2][4][24], ds[2], n1[2];
	memset(a, 0, sizeof a);
	for (int k = 0; k < 2; k++) {
		u32 tx0;
		snap(k, k == 1);
		tx0 = K.total;
		(void)olt_get(47, 0x5901, 3, a[k][0], 1);
		(void)olt_get(47, 0x5901, 4, a[k][1], 2);
		(void)olt_get(171, 0x5901, 1, a[k][2], 1);
		(void)olt_get(171, 0x5901, 7, a[k][3], 2);
		ds[k] = mib_data_sync_get(&M);
		n1[k] = (u8)omcid_overlay_count();
		(void)tx0;
	}
	expect(n1[0] == 0 && n1[1] > 5, "view: the overlay is empty without the compile and full with it");
	expect(g_nup[0] == g_nup[1] && !memcmp(g_up[0], g_up[1], sizeof g_up[0]), "view: the MIB upload is byte-equal");
	for (u32 i = 0; i < g_nup[0] && i < g_nup[1]; i++)
		if (memcmp(g_up[0][i], g_up[1][i], 32)) {
			const struct mib_copy_entry *x = (const void *)g_up[0][i], *y = (const void *)g_up[1][i];
			SAY("  view: upload entry %u differs: %u:%04x mask %04x n %u / %u:%04x mask %04x n %u\n", (unsigned)i,
			    x->class_id, x->instance, x->attr_mask, x->nvalues, y->class_id, y->instance, y->attr_mask, y->nvalues);
			break;
		}
	expect(!memcmp(a[0], a[1], sizeof a[0]), "view: every Get of an overridden attribute answers the same bytes");
	expect(ds[0] == ds[1], "view: the MIB data sync is equal");
	/* mutant: the upload without the OLT's view (an override leaks) differs */
	{
		struct me *bp = mib_me_find(&M, 47, 0x5901);
		u8 save = bp->data[3];
		bool leak = false;
		bp->data[3] = 11;   /* effective = the override; the copy reads the OLT's view through omcid_overlay_olt_image */
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			if (mib_copy_at(&M, i)->class_id == 47 && mib_copy_at(&M, i)->instance == 0x5901)
				leak = mib_copy_at(&M, i)->values[3] != 1;
		bp->data[3] = save;
		expect(!leak, "view: the upload reads the shadow, not me->data");
	}
}
OMCID_UTEST(t_place_olt_view);

/* the 802.1p mapper written before its GEM IW TPs exist: the compile re-runs its update once they do */
static void t_place_mapper_forward(void)
{
	u16 itp[8];
	u8 c[21];
	struct omcid_intent none;
	u32 pm = 0;
	memset(&none, 0, sizeof none);
	for (int mutant = 0; mutant < 2; mutant++) {
		fix(false);
		bridge(1);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8001;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "mapper: created first, pointing at 0x8001");
		mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
		(void)omci_map_index_get(&C, OMCI_MAP_DOT1PMAPPER, 0x1102, &pm);
		expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) != 6, "mapper: its row has no GEM yet (as stock2)");
		if (!mutant)
			(void)compile(&none);
		if (!mutant)
			expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) == 6 ||
			       rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 8, 0xffu) == 6 ||
			       rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 1, 0, 0xffu) == 6,
			       "mapper: the compile re-ran its update: gpix 6 in the row");
		else
			expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) != 6,
			       "mapper mutant: without the compile the row stays empty");
	}
}
OMCID_UTEST(t_place_mapper_forward);

/* the tick: a placement write, then 1 s of quiet, compiles; frames meanwhile push it back; intent_set compiles at once */
static void t_svc_tick(void)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	fix(true);
	omcid_svc_tick(&C, 100);
	expect(!omcid_place_map()->compiled, "tick: nothing written by the OLT yet: no compile");
	bridge(1);   /* a write to class 45 */
	omcid_svc_tick(&C, 200);
	omcid_svc_tick(&C, 1100);
	expect(!omcid_place_map()->compiled, "tick: 0.9 s after the OLT's write: no compile yet");
	(void)olt_get(47, 1, 3, NULL, 1);   /* any OLT frame pushes it back */
	omcid_svc_tick(&C, 1150);
	omcid_svc_tick(&C, 2100);
	expect(!omcid_place_map()->compiled, "tick: a frame at 1.15 s restarts the second");
	omcid_svc_tick(&C, 2200);
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms == 2200, "tick: 1 s of quiet -> one compile");
	omcid_svc_tick(&C, 9000);
	expect(omcid_place_map()->compiled_ms == 2200, "tick: never on a timer");
	(void)olt_get(47, 1, 3, NULL, 1);
	omcid_svc_tick(&C, 9100);
	omcid_svc_tick(&C, 11000);
	expect(omcid_place_map()->compiled_ms == 2200, "tick: a read alone compiles nothing");
	expect(omcid_svc_intent_set(&C, &none) == 0 && omcid_place_map()->compiled_ms == 0,
	       "tick: intent_set compiles at once (no clock in the test: compiled_ms 0)");
	{
		static char doc[16384];
		expect(omcid_svc_doc(doc, sizeof doc) > 0 && strstr(doc, "\"tool\":\"service_map\"") &&
		       strstr(doc, "\"router_point\":{\"class\":329,\"inst\":3585,\"source\":"), "tick: the document names P");
	}
	{
		/* the header — updated_s (the compile's monotonic second) LAST, a number once compiled; pid from the daemon */ /*@ W1007 */
		static char doc[16384];
		u32 n;
		omcid_svc_set_pid(4321);
		n = omcid_svc_doc(doc, sizeof doc);
		expect(n > 0 && strstr(doc, "{\"tool\":\"service_map\",\"v\":1,\"pid\":4321,") && strstr(doc, ",\"updated_s\":") &&
		       !strstr(doc, "\"updated_s\":null") && doc[n - 2] == '}' && strstr(doc, "\"updated_s\":") > strstr(doc, "\"unknown\":"),
		       "header: pid as set, updated_s a number and the last member once compiled");
		omcid_svc_set_pid(0);
	}
}
OMCID_UTEST(t_svc_tick);

/*@ the local ids: the range no corpus MIB uses (port_scoping/tester_logs, every mib.json: W973 scan — the max OLT ids per class
 * are below 0xe200 or at 0xfffe / 0xffff); the roles' ids inside it */
static void t_place_local_ids(void)
{
	expect(OMCID_OV_LOCAL_LO == 0xF000u && OMCID_OV_LOCAL_HI == 0xF0FFu, "local ids: [0xF000, 0xF0FF]");
	expect(OMCID_OV_LOCAL_HI < 0xfffd && OMCID_OV_LOCAL_LO > 0xe10b, "local ids: clear of every id the corpus OLTs use");
}
OMCID_UTEST(t_place_local_ids);

/*@ R4 / TASKS #665: an ext-VLAN ME naming a VEIP the module lacks binds to its only VEIP — while none is bound by its own pointer */
static void t_place_veip_fallback(void)
{
	u8 v[2];
	fix(true);   /* the module's VEIP is 0x0e01 */
	bridge(0x0e01);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	expect(ev171(0x0101, 10, 0x0101) == 0, "veip fallback: association 10 -> VEIP 0x0101 (absent) accepted");
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 3, 0, 0xffffffffu) != 0 ||
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 2, 0, 0xffffffffu) != 0, "veip fallback: the LAN port got its ext-VLAN");
	expect(olt_get(171, 0x0101, 7, v, 2) == 0 && get_be16(v) == 0x0101, "veip fallback: the OLT reads its own pointer");
	/* mutant: an exact binding first -> the second is refused (stock2's answer) */
	fix(true);
	bridge(0x0e01);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	expect(ev171(0x0e01, 10, 0x0e01) == 0, "veip fallback mutant: the exact one first");
	/*@ (stock2's answer 3 — the default policy answers it done and STORES it: TASKS #689, omcid_accept.c; nothing driven) */
	expect(ev171(0x0101, 10, 0x0101) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0101) &&
	       omcid_accept_kind(171, 0x0101, NULL) == 1, "veip fallback mutant: then the one naming 0x0101 is not bound (stored only)");
	/* mutant: two VEIPs -> no guess */
	fix(true);
	(void)mib_me_create(&M, 329, 0x0e02, NULL);
	expect(ev171(0x0101, 10, 0x0101) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0101) &&
	       omcid_accept_kind(171, 0x0101, NULL) == 1, "veip fallback mutant: two VEIPs -> not bound (stored only)");
}
OMCID_UTEST(t_place_veip_fallback);

/*@ R5 (not built, W970 D5): its condition is said in the map's conflicts */
static bool r5_said(u16 other_vid)
{
	struct omcid_intent none;
	u16 v500 = 500;
	memset(&none, 0, sizeof none);
	fix(true);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	bridge(0x0e01);
	bridge(0x0101);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	(void)port(0xe102, 0x0e01, 2, 5, 0x0107);
	(void)filter84(0xe102, &v500, 1, 0x10);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x0108, 0x108, 4);
	(void)port(0x1102, 0x0101, 2, 5, 0x0108);
	(void)filter84(0x1102, &other_vid, 1, 0x10);
	(void)compile(&none);
	for (u32 i = 0; i < omcid_place_map()->nconf; i++)
		if (omcid_place_map()->conf[i].rule == 5) {
			/* an R5 conflict is the OLT's provisioning */ /*@ TASKS #787 */
			expect(omcid_place_map()->conf[i].src == OMCID_PL_BY_OLT, "conflict source: an R5 conflict is the OLT's");
			return true;
		}
	return false;
}

static void t_place_r5(void)
{
	expect(r5_said(400), "r5: the UNI-1 bridge carries VID 400 the VEIP bridge lacks -> said (not built)");
	expect(!r5_said(500), "r5 mutant: the other bridge's VIDs are all in P's -> nothing said");
}
OMCID_UTEST(t_place_r5);

/*@ R7 on a Huawei OLT that makes no ME 171 (Micallan 10-28: bridge 0, port 4 on PPTP 0x0101, tvlan 307:307,3987:3987,3988:3988):
 * the LOCAL ME 171 at P carries the three rows (his unit's own read-back, made by the assistant's rule file, held them) */
static void t_place_r7_hwtc(void)
{
	struct omcid_intent in;
	u8 row[16];
	struct omcid_ev_rowinfo ri;
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' };
	fix(false);
	omcid_test_olt_row(&M, (const char *)hwtc, NULL);
	omcid_omcc_version_set(0x86);   /* his omcc_version 134 */
	bridge(0);
	expect(port(4, 0, 4, 1, 0x0101) == 0, "r7 hwtc: the port at P in bridge 0");
	(void)omcid_svc_intent_parse(NULL, "307:307,3987:3987,3988:3988", NULL, &in);
	expect(compile(&in) > 0, "r7 hwtc: compiled");
	for (u32 i = 0; i < omcid_place_map()->nconf; i++)
		SAY("  r7 hwtc conflict: %s\n", omcid_place_map()->conf[i].text);
	vi_row_tvlan(3988, 8, 3988, 8, row);
	expect(mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) &&
	       !memcmp(ri.data, row, 16), "r7 hwtc: the LOCAL ME 171 at P holds 3988:3988");
	/* ...but his OLT sets the PPTP's VLAN operation with ME 78 (association 10 -> PPTP 0x0101): its rows stand */
	fix(false);
	omcid_test_olt_row(&M, (const char *)hwtc, NULL);
	bridge(0);
	(void)port(4, 0, 4, 1, 0x0101);
	{
		u8 c[7] = { 0, 0, 0, 0, 10, 0x01, 0x01 };   /* US mode 0, TCI 0, DS mode 0, association 10, PPTP 0x0101 */
		expect(olt(OMCI_ACT_CREATE, 78, 0x0101, c, 7) == 0, "r7 me78: the OLT's ME 78 on the PPTP");
	}
	(void)compile(&in);
	/* its table takes the three pairs (one table: the OLT's operation + the owner's rows), no ME 171 beside it */ /*@ TASKS #730 (2) */
	{
		u32 nr = 0;
		int rc = -1;
		expect(!mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && omcid_overlay_count() == 0 && omcid_me78_merged(0x0101, &nr, &rc) &&
		       rc == 0 && nr == 3 && omcid_place_map()->tr_placed == 7u,
		       "r7 me78: no LOCAL ME 171 beside the OLT's ME 78; its own table holds the three pairs, in force");
	}
}
OMCID_UTEST(t_place_r7_hwtc);

/*@ ====================================================================== W979: what the OLT provisioned per GEM port */
/* attribute n of an ME's store (big-endian, the class's own layout) — a template-style record, as mk_gem_pair makes its QoS */
static void me_set(u16 cls, u16 inst, u8 n, u32 v)
{
	struct me *me = mib_me_find(&M, cls, inst);
	if (!me)
		me = mib_me_create(&M, cls, inst, NULL);
	for (u8 i = 0; me && me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n)
			for (u8 k = 0; k < me->cls->attrs[i].size; k++)
				me->data[me->cls->attrs[i].offset + k] = (u8)(v >> (8u * (me->cls->attrs[i].size - 1u - k)));
}

/*@ a mapper service whose p-bits 0-3 select GEM 312 (CTP 0x8001) and 4-7 GEM 313 (CTP 0x8002), both on T-CONT 1 (Alloc-ID
 * 1024), with a 10 / 20 Mbit/s descriptor on GEM 312; T-CONT 2 has an Alloc-ID (1025) and no service; T-CONT 3 has none. The
 * module runs the test base's traffic management option 1, so each GEM port is in the queue the allocator gave it (W1430 §4
 * (e)): 0x8000 (priority 3, on the weighted scheduler 0xff00), 0x8001, 0x8002 in the order the GEM ports are made — never the
 * queue the OLT's pointer names (GEM 312's: 0x8003) */
static void qos_line(void)
{
	u16 itp[8];
	u8 c[21];
	fix(false);
	bridge(0x0101);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	mk_gem_pair(&C, &M, &K, 0x8002, 313, 7);
	for (u32 i = 0; i < 8; i++)
		itp[i] = i < 4 ? 0x8001 : 0x8002;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "svc qos: mapper 0x1102");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "svc qos: bridge port 0x1102 on the mapper");
	mk_gem_pair(&C, &M, &K, 0x8004, 400, 8);
	expect(port(0x1104, 0x0101, 4, 5, 0x8004) == 0, "svc qos: bridge port 0x1104 on GEM IW TP 0x8004 (no mapper)");
	me_set(262, 1, 1, 1024);
	me_set(262, 2, 1, 1025);
	me_set(262, 3, 1, 0x00ff);
	me_set(278, 0xff00, 3, 2);
	me_set(277, 0x8000, 6, 0x00010003);
	me_set(277, 0x8000, 8, 7);
	me_set(280, 5, 1, 1250000);
	me_set(280, 5, 2, 2500000);
	set_be16(c, 0x1000);
	set_be16(c + 2, 0x8003);
	expect(olt(OMCI_ACT_SET, 268, 0x8001, c, 4) == 0, "svc qos: the OLT's Set of GEM 312's upstream pointer (0x8003)");
	me_set(268, 0x8001, 5, 5);
}

static const char *qos_doc(void)
{
	static char doc[49152];
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	memset(doc, 0, sizeof doc);
	(void)compile(&none);
	return omcid_svc_doc(doc, sizeof doc) ? doc : "";
}

static void t_svc_qos(void)
{
	const char *d;
	qos_line();
	d = qos_doc();
	if (getenv("SVC_QOS_SHOW"))
		SAY("%s\n", d);
	expect(strstr(d, "\"gems\":[312,313],\"gem_ports\":[{\"id\":312,\"ctp\":32769,\"direction\":\"both\","
			 "\"tcont\":{\"inst\":1,\"alloc_id\":1024,\"olt_inst\":null},\"pbits\":[0,1,2,3],"
			 "\"queue\":{\"inst\":32768,\"priority\":3,\"weight\":7,\"policy\":\"weighted\",\"olt_inst\":null},"
			 "\"rate_up\":{\"cir\":1250000,\"pir\":2500000,\"pir_kbps\":20000},"
			 "\"rate_down\":null}") != NULL,
	       "svc qos: GEM 312 — its T-CONT, p-bits, the allocator's queue (not the OLT's 0x8003) and upstream rates (as sent, and "
	       "the limit as programmed in kbit/s: W1457 UC)");
	expect(strstr(d, "\"not_run_more\":0,\"td_unit\":null,\"services\":") != NULL,
	       "svc qos: the map's td_unit is null while no descriptor update and no OLT-G Set has decided it (W1457 UC)");
	expect(strstr(d, "{\"id\":313,\"ctp\":32770,\"direction\":\"both\",\"tcont\":{\"inst\":1,\"alloc_id\":1024,\"olt_inst\":null},"
			 "\"pbits\":[4,5,6,7],\"queue\":{\"inst\":32769,\"priority\":0,\"weight\":0,\"policy\":\"weighted\",\"olt_inst\":null},"
			 "\"rate_up\":null,\"rate_down\":null}") != NULL,
	       "svc qos: GEM 313 — the allocator's second queue; no descriptor named: null");
	expect(strstr(d, "\"gems\":[400],\"gem_ports\":[{\"id\":400,\"ctp\":32772,\"direction\":\"both\","
			 "\"tcont\":{\"inst\":1,\"alloc_id\":1024,\"olt_inst\":null},\"pbits\":[],\"queue\":{\"inst\":32770,") != NULL,
	       "svc qos: a service on a GEM IW TP: its GEM port, p-bits [] (no mapper)");
	expect(strstr(d, "\"tconts\":[{\"inst\":2,\"alloc_id\":1025,\"gems\":[]}]") != NULL,
	       "svc qos: tconts[] = the Alloc-ID'd T-CONT no service uses (not T-CONT 1, not the unassigned 3)");
#if !defined(__mips__)
	{
		/*@ the producer's own document for status_check.py (make test-status-json, STATUS_SCHEMA §39): this line with a local
		 * intent too, so `local` carries every member */
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			static char doc[49152];
			struct omcid_intent in;
			char path[512];
			FILE *f;
			(void)omcid_svc_intent_parse("2007", "6@3:47,30:u", "4015", &in);
			(void)compile(&in);
			d = omcid_svc_doc(doc, sizeof doc) ? doc : "";
			expect(strstr(d, "\"untag\":{") && strstr(d, "\"tvlan\":[{") && strstr(d, "\"gem_ports\":[{"),
			       "svc qos: the status-json document carries the intent and the GEM ports");
			snprintf(path, sizeof path, "%s/service_map", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/service_map/service_map.json", dir);
			f = fopen(path, "wb");
			expect(f && fputs(d, f) >= 0, "svc qos: document written for status_check.py");
			if (f)
				fclose(f);
			snprintf(path, sizeof path, "%s/service_map/service_map.canaries", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs("CANARY-SERVICE-MAP-W979\n", f);   /* nothing secret is in the map: a value that must never appear */
				fclose(f);
			}
		}
	}
#endif
	/* what ONU-G attribute 4 presents (0, priority controlled) moves nothing — the module runs option 1 */ /*@ W1430 §4 (e) */
	qos_line();
	me_set(256, 0, 4, 0);
	expect(strstr(qos_doc(), "\"pbits\":[0,1,2,3],\"queue\":{\"inst\":32768,") != NULL,
	       "svc qos: attribute 4 presenting 0 -> GEM 312 still in the queue the module programs (0x8000)");
	/* mutant: T-CONT 1 loses its Alloc-ID -> alloc_id null, and it is not listed apart (it has no Alloc-ID) */
	qos_line();
	me_set(262, 1, 1, 0xffff);
	d = qos_doc();
	expect(strstr(d, "\"tcont\":{\"inst\":1,\"alloc_id\":null,\"olt_inst\":null}") && strstr(d, "\"tconts\":[{\"inst\":2,"),
	       "svc qos mutant: no Alloc-ID on T-CONT 1 -> alloc_id null");
	/* mutant: a GEM port on T-CONT 2 outside every service; p-bit 7 names no GEM IW TP */
	qos_line();
	me_set(268, 0x8009, 1, 401);
	me_set(268, 0x8009, 2, 2);
	me_set(130, 0x1102, 9, 0x7777);   /* p-bit 7: a GEM IW TP the MIB lacks */
	d = qos_doc();
	expect(strstr(d, "\"tconts\":[{\"inst\":2,\"alloc_id\":1025,\"gems\":[401]}]") != NULL,
	       "svc qos mutant: a GEM port outside every service is listed on its T-CONT");
	expect(strstr(d, "\"pbits\":[4,5,6]") != NULL, "svc qos mutant: p-bit 7 names nothing -> GEM 313 has p-bits 4-6");
	/* mutant: before the compile the document lists no T-CONT */
	fix(false);
	{
		static char doc[4096];
		expect(omcid_svc_doc(doc, sizeof doc) && strstr(doc, "\"tconts\":[]"), "svc qos: before the compile, tconts []");
	}
}
OMCID_UTEST(t_svc_qos);

/*@ ====================================================================== W995: the Service Map's measured gaps (W991) */
static const char *svc_doc_now(void)
{
	static char doc[49152];
	memset(doc, 0, sizeof doc);
	return omcid_svc_doc(doc, sizeof doc) ? doc : "";
}

static const struct omcid_pl_svc *svc_by(u16 me47)
{
	for (u32 i = 0; i < omcid_place_map()->nsvc; i++)
		if (!omcid_place_map()->svc[i].unbridged && omcid_place_map()->svc[i].me47 == me47)
			return &omcid_place_map()->svc[i];
	return NULL;
}

/* the Service Map names the upstream queue the module PROGRAMS. The module runs its template's traffic management
 * option (latched at the ONU-G init); what ONU-G attribute 4 presents to the OLT (a model's cell, here through the identity the
 * model gives) never moves it. The second reader's case: a bidirectional GEM port whose T-CONT pointer and upstream pointer are
 * EQUAL, under option 2 — gemctp_update hands the driver the T-CONT's first upstream queue ((0x8001 & 0x7fff) + 0x1000) << 3 =
 * 0x8008, which belongs to T-CONT 0x8001; the OLT's pointer 0x8001 is also the id of a queue of T-CONT 0x8000 */ /*@ W1430 §4 (e) */
static const struct omcid_pl_gem *usq_gem(u16 me47)
{
	const struct omcid_pl_svc *s = svc_by(me47);
	const struct omcid_pl_gem *gm = s && s->ngem ? &s->gem[0] : NULL;
	if (getenv("SVC_USQ_SHOW"))   /* what the map names against the US GEM port row's egress queue index */
		SAY("us queue: the map names %s%04x, the driver's upstream row 0x%02x\n", gm && gm->has_queue ? "0x" : "none ",
		    gm && gm->has_queue ? gm->queue : 0u, rowget(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EGRESS_QUEUE_INDEX));
	return gm;
}

static void usq_line(u8 tm_run, int tm_presented, u16 us_ptr, u8 dir)
{
	struct omcid_ident id;
	struct fake_row *us;
	struct me *g;
	u8 c[16];
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = tm_presented;
	id.product = id.omcc = -1;
	fix(false);
	g = mib_me_find(&M, 256, 0);
	g->data[26] = tm_run;            /* the template's option: the init latches it, then presents the identity's */
	omcid_ident_set(&id);
	omcid_onu_g_init(&M, g);
	omcid_ident_set(NULL);
	bridge(0x0101);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	me_set(262, 0x8000, 1, 1024);
	me_set(262, 0x8001, 1, 1025);
	if ((g = mib_me_create(&M, 278, 0xff01, NULL)) != NULL) {   /* option 1's allocator: a scheduler on T-CONT 0x8001 */
		g->data[0] = 0x80;
		g->data[1] = 0x01;
	}
	for (u16 q = 0; q < 16; q++) {   /* 8 upstream queues per T-CONT: 0x8000-0x8007 on 0x8000, 0x8008-0x800f on 0x8001 */
		me_set(277, (u16)(0x8000 + q), 6, (u32)(q < 8 ? 0x8000u : 0x8001u) << 16 | (q & 7u));
		if (q >= 8)
			me_set(277, (u16)(0x8000 + q), 7, 0xff01);
	}
	K.bind[K.nbind].gem_port_id = 500;
	K.bind[K.nbind].gpix = 9;
	K.nbind++;
	us = fake_row(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, true);
	us->data[1] |= 1u << 31;   /* USG_VALID */
	set_be16(c, 500); set_be16(c + 2, 0x8001); c[4] = dir;
	set_be16(c + 5, us_ptr); set_be16(c + 7, 0xffff); set_be16(c + 9, 0xffff); set_be16(c + 11, 0xffff);
	expect(olt(OMCI_ACT_CREATE, 268, 0x0500, c, 13) == 0, "us queue: the OLT's Create of the GEM port network CTP");
	set_be16(c, 0x0500); c[2] = 1; set_be16(c + 3, 1); set_be16(c + 5, 0); set_be16(c + 7, 0);
	expect(olt(OMCI_ACT_CREATE, 266, 0x0500, c, 9) == 0, "us queue: its GEM interworking TP");
	expect(port(0x1105, 0x0101, 5, 5, 0x0500) == 0, "us queue: a bridge port on it");
	(void)qos_doc();
}

static void t_svc_us_queue(void)
{
	const struct omcid_pl_gem *gm;
	u32 hw;
	/* no model: the module's own value is presented (2) */
	usq_line(2, -1, 0x8001, 3);
	gm = usq_gem(0x1105);
	hw = rowget(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EGRESS_QUEUE_INDEX);
	expect(omcid_traffic_management_opt(&C) == 2 && hw == 0x08, "us queue: option 2, pointers equal -> the driver's queue 0x8008");
	expect(gm && gm->has_queue && gm->queue == 0x8008 && strstr(svc_doc_now(), "\"queue\":{\"inst\":32776,"),
	       "us queue: no model -> the map names the queue handed to the driver (0x8008)");
	/* a model presenting 1 (rate controlled): the OLT reads 1, the module still runs 2 */
	usq_line(2, 1, 0x8001, 3);
	gm = usq_gem(0x1105);
	hw = rowget(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EGRESS_QUEUE_INDEX);
	expect(mib_me_find(&M, 256, 0)->data[26] == 1 && omcid_traffic_management_opt(&C) == 2 && hw == 0x08,
	       "us queue: a model presenting 1 -> the OLT reads 1, the driver is handed 0x8008 all the same");
	expect(gm && gm->has_queue && gm->queue == 0x8008 && gm->q_prio == 0 && strstr(svc_doc_now(), "\"queue\":{\"inst\":32776,"),
	       "us queue: a model presenting 1 -> the map names the queue handed to the driver (0x8008)");
	/* the module runs option 1: the allocator's queue (the first queue of the scheduler on the GEM port's T-CONT), whatever the
	 * OLT's pointer names and whatever attribute 4 presents */
	usq_line(1, 2, 0x8003, 3);
	gm = usq_gem(0x1105);
	hw = rowget(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EGRESS_QUEUE_INDEX);
	expect(hw == 0x08 && gm && gm->has_queue && gm->queue == 0x8008,
	       "us queue: option 1 presenting 2 -> the allocator's queue 0x8008, not the OLT's pointer 0x8003");
	/* pointers that differ under option 2: the OLT's queue, as stored and as handed */
	usq_line(2, 1, 0x800b, 3);
	gm = usq_gem(0x1105);
	hw = rowget(&K, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EGRESS_QUEUE_INDEX);
	expect(hw == 0x0b && gm && gm->has_queue && gm->queue == 0x800b && gm->q_prio == 3,
	       "us queue: option 2, the pointers differ -> the OLT's queue 0x800b, handed and named");
	/* a downstream-only GEM port carries no upstream traffic: the driver writes no upstream row, the map names no queue */
	usq_line(2, -1, 0x800b, 2);
	gm = usq_gem(0x1105);
	expect(gm && !gm->has_queue, "us queue: a downstream-only GEM port -> no upstream queue");
}
OMCID_UTEST(t_svc_us_queue);

static void svc_doc_write(const char *name, const char *d)
{
#if !defined(__mips__)
	const char *dir = getenv("OMCID_STATUS_JSON");
	if (dir && *dir) {
		char path[512];
		FILE *f;
		snprintf(path, sizeof path, "%s/service_map", dir);
		(void)mkdir(path, 0755);
		snprintf(path, sizeof path, "%s/service_map/%s", dir, name);
		f = fopen(path, "wb");
		expect(f && fputs(d, f) >= 0, "svc: document written for status_check.py");
		if (f)
			fclose(f);
	}
#else
	(void)name; (void)d;
#endif
}

/* a PPTP router point in bridge 0x0101 (its port 0x0101, port number 1) and a mapper port 0x1102 (port number 2) on GEM 312
 * whose filter lists `vids` (n 0 = no ME 84); P's ME 171 0x0101 with `row` (NULL = none) */
static void w995_line(const u16 *vids, u8 n, const u8 *row)
{
	u16 itp[8];
	u8 c[21];
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "w995: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "w995: mapper 0x1102");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "w995: bridge port 0x1102 on the mapper");
	if (n)
		expect(filter84(0x1102, vids, n, 0x10) == 0, "w995: its filter");
	if (row) {
		expect(ev171(0x0101, 2, 0x0101) == 0, "w995: P's ME 171");
		expect(ev_row(0x0101, row) == 0, "w995: P's row");
	}
}

/* G4: R6 runs its single-port test BEFORE its row-shape test. sudo CIG's row: untagged frames of ethertype 4 get VID 100
 * (priority from DSCP), padding 2 = the only unicast port, whose filter carries 100 -> delivered as the OLT made it, no
 * conflict. Mutant: a second unicast port takes 100 too -> the shape test runs and reports it (not a single-tag translation) */
static void t_place_r6_single_port_first(void)
{
	struct omcid_intent none;
	u16 v100 = 100;
	u8 row[16];
	memset(&none, 0, sizeof none);
	hexrow("f8 00 00 00 f0 32 50 04 00 2f 00 00 00 0a 03 22", row);   /* sudo_cig, its 10-24 recording #7480 burst */
	w995_line(&v100, 1, row);
	(void)compile(&none);
	expect(omcid_place_map()->nconf == 0 && omcid_overlay_count() == 0,
	       "g4: an untagged-by-ethertype row naming the only port that carries its VID -> no conflict, nothing placed");
	expect(svc_by(0x1102) && !strcmp(svc_by(0x1102)->delivered, "yes") && svc_by(0x1102)->nus == 2 &&
	       svc_by(0x1102)->us[0].router_vid == OMCID_PL_VID_UNTAGGED && svc_by(0x1102)->us[0].olt_vid == 100 &&
	       svc_by(0x1102)->us[1].router_vid == 100 && svc_by(0x1102)->us[1].olt_vid == 100 && svc_by(0x1102)->nds == 1,
	       "g4: ... its service carries untagged <-> 100 (and, W998 G7, tagged 100 upstream through P's default rule)");
	/* mutant: a second mapper port that takes 100 */
	w995_line(&v100, 1, row);
	{
		u16 itp[8];
		u8 c[21];
		mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8005;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21);
		(void)port(0x1103, 0x0101, 3, 3, 0x1103);
		(void)filter84(0x1103, &v100, 1, 0x10);
	}
	(void)compile(&none);
	expect(omcid_place_map()->nconf == 1 && omcid_place_map()->conf[0].rule == 6 && omcid_overlay_count() == 0,
	       "g4 mutant: 100 reaches two ports -> the shape test reports the row (R6, not realised)");
}
OMCID_UTEST(t_place_r6_single_port_first);

/*@ G3: a bridge whose only UNI-side port is on a PPTP the module lacks (anime4000's UNI-1 bridge on a VEIP layout): its service
 * is `no` with absent_uni; mutant: the module has that PPTP -> the plain "no port at the router point" */
static void absent_line(bool have_pptp)
{
	u16 v400 = 400;
	fix(true);
	if (have_pptp)
		(void)mib_me_create(&M, 11, 0x0101, NULL);
	bridge(0x0e01);
	bridge(0x0101);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	(void)port(0xe102, 0x0e01, 2, 5, 0x0107);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x0108, 0x108, 4);
	(void)port(0x1102, 0x0101, 2, 5, 0x0108);
	(void)filter84(0x1102, &v400, 1, 0x10);
}

static void t_svc_absent_uni(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	absent_line(false);
	(void)compile(&none);
	s = svc_by(0x1102);
	/*@ (W1334 part K2: its reason says why it does not reach the router — the router's bridge takes VLAN 400 already, its port
	 * 0xe102 admitting every VLAN — absent_uni still marks the point the module lacks) */
	expect(s && s->absent_uni && !strcmp(s->delivered, "no") && s->reason && !strcmp(s->reason, "same_vlan") &&
	       strstr(s->why, "VLAN 400") && strstr(s->why, "bridge port 0xe102"),
	       "g3: the service of UNI 0x0101 (no such PPTP) -> no, absent_uni, its VLAN the router's bridge's (same_vlan)");
	expect(svc_by(0xe102) && !svc_by(0xe102)->absent_uni, "g3: the router point's own service is not absent_uni");
	expect(strstr(svc_doc_now(), "\"absent_uni\":true") != NULL, "g3: the document carries absent_uni");
	absent_line(true);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && !s->absent_uni && !strcmp(s->delivered, "no") && s->reason && !strcmp(s->reason, "same_vlan"),
	       "g3 mutant: the module has PPTP 0x0101 -> not absent_uni, the same reason");
}
OMCID_UTEST(t_svc_absent_uni);

/* how many services of the document carry a `traffic` object */
static u32 traffic_objects(const char *d)
{
	u32 n = 0;
	for (const char *p = d; (p = strstr(p, "\"traffic\":{")) != NULL; p++)
		n++;
	return n;
}

/*@ W1180 (TASKS #754): a service placed nowhere (absent_uni, not delivered) — `traffic` counts the frames on its GEM ports since
 * the first read of the generation, read by the tick every 10 s. anime4000's r679 shape first (GEMs 263 / 284: 0 frames both ways
 * over 51 min, gpegtcg) -> not_seen 0 / 0, whatever the index counted before; mutants: one frame down -> seen (latched), one frame
 * up -> seen, totals that went down -> a new baseline (seen stays), a refused read -> read_failed, every read refused -> unknown,
 * the module having the PPTP (not absent_uni) -> null and no read; the delivered service beside it -> null */
static void t_svc_un_traffic(void)
{
	const char *d;
	u32 t = 1000;
	absent_line(false);
	g_gem_rx_f = 17734140ull;   /* the totals before the first read (the index's earlier life: not this map's) */
	g_gem_tx_f = 29487182ull;
	g_gemt_reads = 0;
	g_tot_refused = false;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	expect(omcid_place_map()->compiled && svc_by(0x1102) && svc_by(0x1102)->absent_uni && svc_by(0xe102) &&
	       !strcmp(svc_by(0xe102)->delivered, "yes"), "un traffic: compiled, 0x1102 placed nowhere, 0xe102 delivered");
	d = svc_doc_now();
	expect(g_gemt_reads == 0 && strstr(d, "\"traffic\":{\"state\":\"unknown\",\"reason\":\"not_read\",\"forwarded\":null,"
					  "\"arrived\":null,\"sent\":null,\"since_s\":null"),
	       "un traffic: before the first read -> unknown, not_read");
	omcid_svc_tick(&C, t += 100);
	d = svc_doc_now();
	expect(g_gemt_reads == 1 && strstr(d, "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,"
					  "\"sent\":0,\"since_s\":") && traffic_objects(d) == 1,
	       "un traffic: the first read (at once after the compile) is the baseline -> not_seen 0 / 0; the delivered one null");
	omcid_svc_tick(&C, t += 5000);
	expect(g_gemt_reads == 1, "un traffic: no read before 10 s");
	omcid_svc_tick(&C, t += 5000);
	d = svc_doc_now();
	expect(g_gemt_reads == 2 && strstr(d, "\"state\":\"not_seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":0"),
	       "un traffic (anime4000 r679): nothing on its GEM port both ways -> not_seen");
	svc_doc_write("service_map.absent_not_seen.json", d);
	/* mutant: one frame arrives from the OLT on its GEM port -> seen */
	g_gem_rx_f += 1;
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(strstr(d, "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":1,\"sent\":0") != NULL,
	       "un traffic mutant: one frame down -> seen");
	svc_doc_write("service_map.absent_seen.json", d);
	/* the totals went DOWN (the GEM port made again inside the generation): a new baseline, seen stays */
	g_gem_rx_f = 5;
	g_gem_tx_f = 5;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":0") != NULL,
	       "un traffic: totals that went down are a new baseline; seen is latched");
	/* the read refused: seen stays, the reason says the counts are old */
	g_tot_refused = true;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":\"read_failed\",\"forwarded\":null,\"arrived\":0") != NULL,
	       "un traffic mutant: a refused read after seen -> seen, read_failed, the last counts");
	/* every read refused -> unknown, read_failed (never "not seen") */
	absent_line(false);
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"read_failed\",\"forwarded\":null,"
				    "\"arrived\":null") != NULL,
	       "un traffic mutant: every read refused -> unknown, read_failed");
	/* one frame SENT on its GEM port -> seen */
	g_tot_refused = false;
	g_gem_rx_f = g_gem_tx_f = 0;
	absent_line(false);
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	g_gem_tx_f += 1;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":1") != NULL,
	       "un traffic mutant: one frame up -> seen");
	/* the module has PPTP 0x0101: the service is not absent_uni -> null, no read */
	absent_line(true);
	g_gemt_reads = 0;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(g_gemt_reads == 0 && traffic_objects(d) == 0, "un traffic: a service on a UNI the module has -> null, no read");
	g_gem_rx_f = g_gem_tx_f = 0;
}
OMCID_UTEST(t_svc_un_traffic);

/* G2: a downstream broadcast GEM port (GEM IW TP interworking option 6): no upstream; downstream the row VIDs its filter
 * admits. Mutant: its filter admits none of them -> no */
static void bcast_line(const u16 *bvid, u8 bn, bool no_row)
{
	u16 v100 = 100;
	u8 row[16];
	struct omcid_vid_map tv;
	memset(&tv, 0, sizeof tv);
	tv.from_vid = 100;
	tv.from_pcp = -1;
	tv.to_vid = 100;
	tv.to_pcp = -1;
	(void)omcid_place_row_tvlan(&tv, row);   /* VID 100 <-> 100, the priority copied */
	w995_line(&v100, 1, no_row ? NULL : row);
	if (no_row)   /*@ sudo's scrubbed reports: P's ME 171 with its default rows only (W998: no ME 171 at all is G6's case) */
		expect(ev171(0x0101, 2, 0x0101) == 0, "g2: P's ME 171, no OLT row");
	/* P's single-tagged default discards (as most OLTs set it): what reaches the port is P's rows only (G7 is
	 * t_svc_default's) */ /*@ W998 */
	hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	expect(ev_row(0x0101, row) == 0, "g2: P's single-tagged default discards");
	mk_gem_pair(&C, &M, &K, 0x8009, 4094, 9);
	me_set(266, 0x8009, 2, 6);               /* interworking option 6: downstream broadcast */
	expect(port(0x110b, 0x0101, 11, 5, 0x8009) == 0, "g2: bridge port 0x110b on the broadcast GEM IW TP");
	if (bn)
		(void)filter84(0x110b, bvid, bn, 0x10);
}

static void t_svc_broadcast(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	u16 v200 = 200;
	memset(&none, 0, sizeof none);
	bcast_line(NULL, 0, false);
	(void)compile(&none);
	s = svc_by(0x110b);
	if (getenv("W995_SHOW"))
		SAY("%s\n", svc_doc_now());
	expect(s && !strcmp(s->role, "broadcast") && s->nus == 0 && s->nds == 1 && s->ds[0].olt_vid == 100 &&
	       s->ds[0].router_vid == 100 && !strcmp(s->delivered, "yes"),
	       "g2: the broadcast port: us [], ds 100 -> 100, yes (judged downstream only)");
	expect(svc_by(0x1102) && svc_by(0x1102)->nus == 1 && !strcmp(svc_by(0x1102)->delivered, "yes") &&
	       strstr(svc_doc_now(), "\"absent_uni\":false,\"igmp\":null"),
	       "g2: the unicast service is unchanged (its igmp null)");
	bcast_line(&v200, 1, false);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && s->nus == 0 && s->nds == 0 && !strcmp(s->delivered, "no") && strstr(s->why, "admits none"),
	       "g2 mutant: its filter {200} admits none of P's VLANs -> no");
	/* (the management VLAN is 100 here, so R8 does not pass it either and P keeps no row) */
	bcast_line(NULL, 0, true);
	{
		struct omcid_intent mg;
		(void)omcid_svc_intent_parse(NULL, NULL, "100", &mg);
		(void)compile(&mg);
	}
	s = svc_by(0x110b);
	expect(s && s->nds == 0 && !strcmp(s->delivered, "unknown") && ov_rule_n(8) == 0 && ov_rule_n(9) == 0,
	       "g2 mutant: P has no VLAN row (sudo's scrubbed reports) -> unknown, never no");
	/*@ ... and without it R8 passes 100 as it is (W1131: no row is invented for the router's untagged frames): the broadcast
	 * port is judged by R8's row */
	bcast_line(NULL, 0, true);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && omcid_place_map()->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0 && ov_rule_n(8) >= 1 && s->nds >= 1 &&
	       !strcmp(s->delivered, "yes"), "g2 (R8): no row at P -> 100 passes as it is, the broadcast port yes; no untagged row");
}
OMCID_UTEST(t_svc_broadcast);

/* G1: multicast. ME 309 `prof` (IGMPv2, upstream control us, downstream control ds / TCI), its dynamic ACL one row on `acl_vid`
 * (< 0 = none), ME 310 on the router's bridge port 0x0101 (unless no_sub) naming `sub_prof`; the multicast GEM IW TP 0x0001 on
 * GEM 4095, on bridge port 0x01ff (port number 31) unless unbridged; the multicast port's filter `mvid` (0 = none) */
static void mc_add(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid);
static void r6_line(u8 pad, bool second);
static void mc_line(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid)
{
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "mc: the UNI port at P");
	mc_add(us, ds, ds_tci, acl_vid, no_sub, sub_prof, unbridged, mvid);
}

/* ... the multicast half of it, on a line already made (bridge 0x0101, P's port 0x0101) */
static void mc_add(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid)
{
	u8 c[32];
	mk_gem_pair(&C, &M, &K, 0x8010, 4095, 10);
	memset(c, 0, sizeof c);
	set_be16(c, 0x8010);                  /* 281: GEM port network CTP 0x8010, interworking option 0 */
	expect(olt(OMCI_ACT_CREATE, 281, 0x0001, c, 11) == 0, "mc: the multicast GEM IW TP 0x0001");
	if (!unbridged)
		expect(port(0x01ff, 0x0101, 31, 6, 0x0001) == 0, "mc: bridge port 0x01ff on it (TP type 6)");
	if (mvid)
		(void)filter84(0x01ff, &mvid, 1, 0x10);
	(void)omci_api_ani_exception_meter_create(&C);
	memset(c, 0, sizeof c);               /* 309 Create: attrs 1-6, 10-13, 16 in number order (26 B) */
	c[0] = 2;
	set_be16(c + 3, 0x0064);
	c[5] = us;
	c[10] = 2;
	c[23] = ds;
	set_be16(c + 24, ds_tci);
	expect(olt(OMCI_ACT_CREATE, 309, 0x0001, c, 26) == 0, "mc: ME 309 0x0001");
	if (acl_vid >= 0) {
		u8 r[26];
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);           /* attr 7 (dynamic ACL) */
		r[2] = 0x40; r[3] = 1;              /* write, key 1 */
		set_be16(r + 4, 4095);
		set_be16(r + 6, (u16)acl_vid);
		set_be32(r + 12, 0xe0000001u);
		set_be32(r + 16, 0xefffffffu);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "mc: one dynamic ACL row");
	}
	if (!no_sub) {
		memset(c, 0, sizeof c);           /* 310 Create: attrs 1-5 (10 B) */
		set_be16(c + 1, sub_prof);
		expect(olt(OMCI_ACT_CREATE, 310, 0x0101, c, 10) == 0, "mc: ME 310 on the router's bridge port");
	}
}

static const struct omcid_pl_svc *svc_mc(void)
{
	for (u32 i = 0; i < omcid_place_map()->nsvc; i++)
		if (omcid_place_map()->svc[i].mc)
			return &omcid_place_map()->svc[i];
	return NULL;
}

static void t_svc_multicast(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const char *d;
	memset(&none, 0, sizeof none);
	/* the household / CIG shape: downstream control 1 (strip), one ACL row on VID 99 */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->igmp.has_sub && s->igmp.sub == 0x0101 && s->igmp.has_prof &&
	       s->igmp.prof_cls == 309 && s->igmp.prof_inst == 1 && s->igmp.version == 2 && s->igmp.groups == 1,
	       "g1: a subscriber on the router's port with its profile -> yes, igmp described");
	expect(s && s->nds == 1 && s->ds[0].olt_vid == 99 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED && s->nus == 1 &&
	       s->us[0].router_vid == OMCID_PL_VID_ANY && s->us[0].olt_vid == OMCID_PL_VID_ANY,
	       "g1: downstream OLT 99 -> untagged (control 1); joins as sent (control 0)");
	d = svc_doc_now();
	if (getenv("W995_SHOW"))
		SAY("%s\n", d);
	expect(strstr(d, "\"igmp\":{\"subscriber\":257,\"profile\":{\"class\":309,\"inst\":1},\"version\":2,\"us_ctrl\":0,"
			 "\"ds_ctrl\":1,\"groups\":1}") && strstr(d, "\"ds\":[{\"olt_vid\":99,\"router_vid\":\"untagged\"}]") &&
	       strstr(d, "\"us\":[{\"router_vid\":\"any\",\"olt_vid\":\"any\",\"pcp\":null}]"),
	       "g1: the document: igmp{}, ds, us");
	svc_doc_write("service_map.multicast.json", d);
	/* the MEO shape: control 3 (replace TCI: PCP 5 VID 12), ACL VID 0 (untagged flow), the multicast port's filter {724} */
	mc_line(0, 3, 0xa00c, 0, false, 1, false, 724);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->nds == 2 && s->ds[0].olt_vid == OMCID_PL_VID_UNTAGGED &&
	       s->ds[0].router_vid == 12 && s->ds[1].olt_vid == 724 && s->ds[1].router_vid == 12,
	       "g1 meo: downstream untagged and 724 -> router VID 12 (control 3)");
	/* the joins tagged: upstream control 1 adds the TCI 0x0064 (VID 100, PCP 0) */
	mc_line(1, 0, 0, -1, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->nus == 1 && s->us[0].olt_vid == 100 && s->us[0].pcp == 0 && s->nds == 1 &&
	       s->ds[0].olt_vid == OMCID_PL_VID_ANY && s->ds[0].router_vid == OMCID_PL_VID_ANY,
	       "g1: upstream control 1 -> joins to VID 100; no ACL row, no filter -> downstream any -> any");
	/* G1b: control 6 is realised as control 3 — the map says what omcid does */
	mc_line(0, 6, 0x0020, 99, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->ds[0].router_vid == 32 && strstr(s->why, "control 6, realised as control 3"),
	       "g1b: downstream control 6 -> VID 32 as control 3, and said");
	/*@ no subscriber: the OLT set up no IGMP for this module (the ZTE / Daniil / CTC shape). TASKS #693: ONE rule with the
	 * multicast core — no ME 310 = the router's joins are not restricted (omcid_mcc.c rec_process; the core's own test:
	 * omcid_test_mcast.c "IGMPv2 join (no ME 310): processed and re-injected unchanged") -> delivered, said; downstream the
	 * frames leave as the OLT sends them (no profile sets a control) */
	mc_line(0, 1, 0, 99, true, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && !s->igmp.has_sub && strstr(s->why, "no multicast subscriber (ME 310)") &&
	       strstr(s->why, "does not restrict") && s->nds >= 1 && s->ds[0].router_vid == s->ds[0].olt_vid &&
	       !strcmp(s->purpose, "tv") && !strcmp(s->decision, "passed"),
	       "g1 (TASKS #693): no ME 310 on the router's port -> yes as the multicast core: joins not restricted, said");
	expect(strstr(svc_doc_now(), "\"igmp\":{\"subscriber\":null,\"profile\":null,\"version\":null,\"us_ctrl\":null,"
				     "\"ds_ctrl\":null,\"groups\":0}") != NULL, "g1 mutant: igmp members null");
	/* a subscriber naming a profile that does not exist */
	mc_line(0, 1, 0, 99, false, 7, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "no") && s->igmp.has_sub && !s->igmp.has_prof &&
	       strstr(s->why, "names no multicast operations profile"), "g1 mutant: its profile 7 does not exist -> no");
	/*@ W1060 (sudo r674, ALCL ISAM 6.2, OMCC 0xA0): the OLT Gets attribute 6, nulls attribute 2 and names the profile in a
	 * service package row (G.988 9.3.28) — the row Set must be accepted at 0xA0 and the row's profile is the subscriber's
	 * (OMCID-FIX(me310 a6 at any omcc)); r674 refused it with 9 and the service read "names no multicast operations profile" */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	{
		u8 r[22];
		memset(r, 0, sizeof r);
		set_be16(r, 0x4000);              /* attr 2 := null */
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 4) == 0, "g1 alcl: attribute 2 set to null");
		/* his three rows as his agent captured the frames (seq 560 / 562 / 564, TCIs 0x3f13-0x3f15 = the trace's): keys 0-2,
		 * VID UNI 100 / 0 (priority-tagged) / 4096 (untagged), max groups 0, max bandwidth 0, the profile */
		static const u16 vid[3] = { 100, 0, 4096 };
		for (u8 k = 0; k < 3; k++) {
			memset(r, 0, sizeof r);
			set_be16(r, 0x0400);      /* attr 6: one service package row */
			r[2] = 0x40; r[3] = k;    /* write, key k */
			set_be16(r + 4, vid[k]);  /* VID UNI */
			set_be16(r + 12, 0x0001); /* the profile (ME 309 0x0001) */
			expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "g1 alcl: a service package row at OMCC 0xA0 -> 0 (r674: 9)");
		}
		expect(omci_mcast_msc(0x0101) && omci_mcast_msc(0x0101)->n == 3, "g1 alcl: his three rows kept");
	}
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->igmp.has_prof && s->igmp.prof_cls == 309 && s->igmp.prof_inst == 1,
	       "g1 alcl: attribute 2 null, the row names profile 1 -> yes");
	/* a ZTE ME 65282 of the profile's id: the downstream tags are its */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)mib_me_create(&M, 65282, 0x0001, NULL);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->igmp.zte && s->igmp.ds_ctrl == 0 && s->ds[0].router_vid == OMCID_PL_VID_NULL && strstr(s->why, "65282"),
	       "g1: a ZTE ME 65282 of the profile's id sets the downstream tags (router VID not established)");
	/* the ALCL shape: the multicast GEM IW TP on no bridge port -> its own service mc:0x0001, unknown */
	mc_line(0, 1, 0, 99, false, 1, true, 0);
	(void)compile(&none);
	s = svc_mc();
	d = svc_doc_now();
	expect(s && s->unbridged && s->tp_inst == 1 && !strcmp(s->delivered, "unknown") && s->ngem == 1 && s->gem[0].id == 4095 &&
	       strstr(d, "{\"id\":\"mc:0x0001\",\"bridge\":null,\"ani\":{\"me47\":null,\"port_num\":null,\"class\":281,\"inst\":1}"),
	       "g1: a multicast GEM port on no bridge -> service mc:0x0001, unknown");
	svc_doc_write("service_map.mc_unbridged.json", d);
}
OMCID_UTEST(t_svc_multicast);

/*@ W1462 part A1 (TASKS #862): THE G-010G-R ON AN ISAM 4.0 FOLLOWS 65297 / 65305 AS ITS DAEMON DOES (omcid_alu.h) — the UNI's
 * 65297 sets the upstream IGMP control to pass, and the UNI's 65305 row for 65297's MCVid decides the downstream over 309.16 (tx
 * mode 1 strip, 2 replace TCI / VID / pass at MCVid 0x1000, 3 priority only); no row: 309.16 stands. What the multicast
 * ext-VLAN is handed (the subscriber's controls) and what the Service Map says (igmp, `by`), the Sets before and after the
 * standard MEs, a row cleared, a MIB build, and never under another release or identity. The expected values are the decode's
 * (MecMgr @0x4b3ca0, port_scoping/a4_specs/W1462_parts/A1.md), not this code's */
static char g_alu_kept[64];
static long alu_load(void *u, char *buf, u32 cap)
{
	size_t n = strlen(g_alu_kept);
	(void)u;
	if (!n)
		return -1;
	memcpy(buf, g_alu_kept, n < cap ? n : cap);
	return (long)n;
}
static int alu_store(void *u, const char *line, u32 len) { (void)u; (void)line; (void)len; return 0; }
static void alu_rereg(void *u, const char *line) { (void)u; (void)line; }
static u64 alu_now(void *u) { (void)u; return 0; }
static const struct omcid_olt_hooks ALU_H = { NULL, alu_load, alu_store, alu_rereg, alu_now };
#define ALU_ISAM40 "0602040000020000000000000000"   /*@ the OLT-G version bytes 4-5 = 00 02 (the tester's ISAM: W1137 §1) */
#define ALU_FTTU   "0407000000010000000000000000"   /* ... 00 01: an FTTU OLT (the Alu46 / Alu47 releases) */

/* the profile (device dev, family fam), the kept OLT (ALCL, version ver), the line (bridge 0x0101, P's port 0x0101 on PPTP
 * 0x0101) and the UNI's ALU MEs as the model's template makes them (ONU-created, libmib's defaults) — no multicast yet */
static bool alu_line(const char *dev, const char *fam, const char *ver)
{
	static const struct { u16 cls; u8 n, size; u16 v; } DEF[] = {
		{ 65297, 1, 1, 2 }, { 65297, 3, 2, 0x1000 }, { 65297, 4, 1, 8 }, { 65297, 7, 1, 8 }, { 65305, 1, 1, 2 } };
	snprintf(g_alu_kept, sizeof g_alu_kept, "414c434c%s olt_g", ver);
	omcid_olt_reset();
	omcid_olt_hooks_set(&ALU_H);
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(fam ? omcid_persona_family_named(fam) : NULL);
	omcid_test_persona_set(dev ? omcid_persona_find(dev) : NULL);
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "alu: the UNI port at P");
	if (!mib_me_create(&M, 65297, 0x0101, NULL) || !mib_me_create(&M, 65305, 0x0101, NULL))
		return false;
	for (u32 i = 0; i < ARRAY_LEN(DEF); i++) {
		struct me *m = mib_me_find(&M, DEF[i].cls, 0x0101);
		const struct me_attr *a = m ? omci_tbl_attr(m->cls, DEF[i].n) : NULL;
		if (!a || a->size != DEF[i].size)
			return false;
		if (a->size == 2)
			set_be16(m->data + a->offset, DEF[i].v);
		else
			m->data[a->offset] = (u8)DEF[i].v;
	}
	return true;
}

static void alu_end(void)
{
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_olt_hooks_set(NULL);
	omcid_olt_reset();
	g_alu_kept[0] = 0;
}

/* the OLT's Set of 65297 attributes 3 / 4 (MCVid, MCPbit) and of a 65305 attribute-2 row (flags: bit 7 add, bits 0-1 tx mode) */
static u8 alu_uni(u16 mcvid, u8 pbit)
{
	u8 c[5];
	set_be16(c, 0x3000);
	set_be16(c + 2, mcvid);
	c[4] = pbit;
	return olt(OMCI_ACT_SET, 65297, 0x0101, c, 5);
}
static u8 alu_row(u8 flags, u16 vid)
{
	u8 c[8] = { 0x40, 0x00, 0x00, flags, (u8)(vid >> 8), (u8)vid, 0, 0 };
	return olt(OMCI_ACT_SET, 65305, 0x0101, c, 8);
}

/* the router's subscriber's controls as msc_update handed them to the multicast ext-VLAN */
static bool alu_prog(u8 us, u8 ds, u16 tci)
{
	const struct omci_msc_inst *mi = omci_mcast_msc(0x0101);
	bool ok = mi && mi->tags && mi->rc == 0 && mi->us_ctrl == us && mi->ds_ctrl == ds && mi->ds_tci == tci;
	if (!ok)
		SAY("  alu: programmed %s us %u ds %u tci 0x%04x (want %u / %u / 0x%04x)\n", mi && mi->tags ? "" : "(none)",
		    mi ? mi->us_ctrl : 0, mi ? mi->ds_ctrl : 0, mi ? mi->ds_tci : 0, us, ds, tci);
	return ok;
}

static void t_alu40_mc(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const char *d;
	static const char BY2[] = "\"groups\":1,\"by\":{\"us\":{\"class\":65297,\"inst\":257},\"ds\":{\"class\":65305,\"inst\":257}}}";
	memset(&none, 0, sizeof none);
	/* THE TESTER'S LINE TODAY (his note, a synthetic VID): 309.16 strip, 309.5 pass; 65297 MCVid 100 P-bit 3; 65305 adds 100 with
	 * tx mode 1 — the ISAM's two descriptions agree: the programming is 309's, the map names who decided */
	if (!alu_line("g010g_r", "cig", ALU_ISAM40)) {
		expect(0, "alu: the G-010G-R's 65297 / 65305 instances are made with its classes");
		alu_end();
		return;
	}
	expect(omcid_alu40(), "alu: the G-010G-R (family cig) with an ISAM 4.0 kept -> the ALU 4.0 rule in force");
	mc_add(0, 1, 0, 99, false, 1, false, 0);
	expect(alu_prog(0, 1, 0), "alu: 309 alone (no ALU Set yet): us 0, ds 1 — the 65297's MCVid 0x1000 has no row");
	expect(alu_uni(100, 3) == 0 && alu_row(0x81, 100) == 0 && omcid_alu_tx_mode(&M, 0x0101, 100) == 1,
	       "alu agree: 65297 MCVid 100 P-bit 3, 65305 row add 100 tx mode 1 -> answered 0, the row kept");
	expect(alu_prog(0, 1, 0), "alu agree: the programming stays 309's (us pass, ds strip, TCI 0) — the tester's line does not move");
	(void)compile(&none);
	s = svc_mc();
	d = svc_doc_now();
	expect(s && s->igmp.us_ctrl == 0 && s->igmp.ds_ctrl == 1 && s->igmp.alu == (OMCID_ALU_US | OMCID_ALU_DS) &&
	       s->nds == 1 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED && strstr(d, BY2),
	       "alu agree: the map — us_ctrl 0, ds_ctrl 1, router untagged as before; igmp.by names 65297 / 65305 0x0101");
	svc_doc_write("service_map.alu40.json", d);   /* (igmp.by validated against the schema with every other document) */
	/* THEY DISAGREE: the row's tx mode 2 with MCPbit 5 -> replace the TCI (5 << 13) + 100 over 309.16's strip */
	expect(alu_uni(100, 5) == 0 && alu_row(0x82, 100) == 0 && alu_prog(0, 3, 0xa064),
	       "alu disagree: tx mode 2, MCPbit 5 -> ds 3 (replace TCI) with 0xa064 over 309.16's strip");
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->igmp.ds_ctrl == 3 && s->igmp.ds_tci == 0xa064 && s->nds == 1 && s->ds[0].router_vid == 100,
	       "alu disagree: the map follows — ds_ctrl 3, the router gets VID 100");
	expect(alu_uni(100, 8) == 0 && alu_prog(0, 4, 100), "alu disagree: MCPbit 8 -> ds 4 (replace VID) with VID 100");
	expect(alu_row(0x83, 100) == 0 && alu_prog(0, 4, 0), "alu disagree: tx mode 3, MCPbit 8 -> ds 4 with VID 0");
	expect(alu_uni(100, 5) == 0 && alu_prog(0, 3, 0xa000), "alu disagree: tx mode 3, MCPbit 5 -> ds 3 with TCI 0xa000");
	expect(alu_uni(0x1000, 5) == 0 && alu_row(0x82, 0x1000) == 0 && alu_prog(0, 0, 0),
	       "alu disagree: MCVid 0x1000 under tx mode 2 -> ds 0 (309.16's pass code), the TCI the profile's");
	/* A ROW CLEARED (the 65305 row's delete): 309.16 stands again; the upstream stays the 65297's */
	expect(alu_row(0x02, 0x1000) == 0 && omcid_alu_tx_mode(&M, 0x0101, 0x1000) == 0 && alu_prog(0, 1, 0),
	       "alu delete: the row for MCVid cleared -> 309.16's strip again");
	expect(alu_uni(0, 5) == 0 && alu_row(0x81, 0) == 0 && alu_prog(0, 1, 0),
	       "alu: MCVid 0 never matches a row (even one for VID 0)");
	alu_end();

	/* 65297 WITHOUT A ROW: 309.16 replace VID 103, 309.5 add (TCI 0x0064) -> ds stays 309's, the upstream goes to pass */
	if (alu_line("g010g_r", "cig", ALU_ISAM40)) {
		mc_add(1, 4, 0x0067, 99, false, 1, false, 0);
		expect(alu_prog(0, 4, 0x0067) && alu_uni(200, 5) == 0 && alu_prog(0, 4, 0x0067),
		       "alu no row: 309.5 add -> us 0 (the UNI's 65297), 309.16 replace VID 103 stands (no row for MCVid)");
	}
	alu_end();

	/* THE ORDER: the ALU Sets BEFORE the 309 / 310 Creates — the subscriber's first programming takes them */
	if (alu_line("g010g_r", "cig", ALU_ISAM40)) {
		expect(alu_uni(100, 5) == 0 && alu_row(0x82, 100) == 0, "alu order: 65297 / 65305 set first");
		mc_add(0, 1, 0, 99, false, 1, false, 0);
		expect(alu_prog(0, 3, 0xa064), "alu order: the 310 Create after them programs ds 3 / 0xa064 at once");
		/* A MIB BUILD: the rows go with the MIB (ours; the original keeps gAlu40DsRules until the OLT clears a row) */
		expect(omcid_alu_tx_mode(&M, 0x0101, 100) == 2, "alu mib: the row held in this build");
	}
	alu_end();
	if (alu_line("g010g_r", "cig", ALU_ISAM40)) {
		mc_add(0, 1, 0, 99, false, 1, false, 0);
		expect(omcid_alu_tx_mode(&M, 0x0101, 100) == 0 && alu_uni(100, 5) == 0 && alu_prog(0, 1, 0),
		       "alu mib: a new MIB build holds no row of the last -> 309.16 stands until the OLT adds it again");
	}
	alu_end();

	/* NEVER UNDER ANOTHER RELEASE OR IDENTITY: the same frames -> 309's controls, igmp.by absent */
	if (alu_line("g010g_r", "cig", ALU_FTTU)) {
		expect(!omcid_alu40(), "alu fttu: an FTTU OLT kept (version bytes 4-5 00 01) -> not in force");
		mc_add(1, 1, 0, 99, false, 1, false, 0);
		expect(alu_uni(100, 5) == 0 && alu_row(0x82, 100) == 0 && alu_prog(1, 1, 0) && omcid_alu_tx_mode(&M, 0x0101, 100) == 0,
		       "alu fttu: 65297 / 65305 answered and kept, the programming 309's (us 1, ds 1), no row taken");
		(void)compile(&none);
		s = svc_mc();
		expect(s && s->igmp.alu == 0 && !strstr(svc_doc_now(), "\"by\":{"), "alu fttu: the map as before (no igmp.by)");
	}
	alu_end();
	if (alu_line("g010g_r", NULL, ALU_ISAM40)) {
		expect(!omcid_alu40(), "alu: the G-010G-R's model with no family in force (CIG's MecMgr not named) -> not in force");
		mc_add(1, 1, 0, 99, false, 1, false, 0);
		expect(alu_uni(100, 5) == 0 && alu_row(0x82, 100) == 0 && alu_prog(1, 1, 0), "alu: no family -> 309's controls");
	}
	alu_end();
	if (alu_line("g010g_d", "nokia", ALU_ISAM40)) {
		expect(!omcid_alu40(), "alu: the G-010G-D (Nokia's own omciMgr) on the same ISAM -> not in force");
		mc_add(1, 1, 0, 99, false, 1, false, 0);
		expect(alu_uni(100, 5) == 0 && alu_row(0x82, 100) == 0 && alu_prog(1, 1, 0),
		       "alu: another identity's 65297 / 65305 Sets -> 309's controls");
	} else {
		expect(!mib_class_lookup(&M, 65297) || !mib_class_lookup(&M, 65305) || !omcid_alu40(),
		       "alu: the G-010G-D on the same ISAM — its MIB holds no 65297 / 65305 of the UNI, and the rule is not in force");
	}
	alu_end();
}
OMCID_UTEST(t_alu40_mc);

/* a multicast service's `traffic` — the frames its bridge port passed toward the router since the first read,
 * read by the tick every 10 s. sudo's r677 shape first: frames ARRIVE (28.8 M) and the port discards all but one -> not_seen
 * whatever the structural `delivered` says; mutants: 1000 passed -> seen (latched), the read refused -> unknown, a unicast
 * service -> null, the next MIB generation starts over */ /*@ TASKS #727 (W1136) */
static void t_svc_mc_traffic(void)
{
	const char *d;
	u32 t = 1000;
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	g_bp_good = 28798642ull;   /* the totals before the first read (the port's earlier life: not this map's) */
	g_bp_disc = 28798000ull;
	g_bp_reads = 0;
	g_bp_refused = false;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	expect(omcid_place_map()->compiled && svc_mc() && !strcmp(svc_mc()->delivered, "yes"), "mc traffic: compiled, delivered yes");
	expect(g_bp_reads == 0 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"not_read\",\"forwarded\":null"),
	       "mc traffic: before the first read -> unknown, not_read");
	omcid_svc_tick(&C, t += 100);
	expect(g_bp_reads == 1 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":0,\"arrived\":0"),
	       "mc traffic: the first read is the baseline -> not_seen, 0 / 0");
	omcid_svc_tick(&C, t += 5000);
	expect(g_bp_reads == 1, "mc traffic: no read before 10 s");
	/* sudo: 3398 more arrive, 3397 are discarded */
	g_bp_good += 3398;
	g_bp_disc += 3397;
	omcid_svc_tick(&C, t += 5000);
	d = svc_doc_now();
	expect(g_bp_reads == 2 && strstr(d, "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":1,\"arrived\":3398"),
	       "mc traffic (sudo r677): frames arrive, the port discards them -> not_seen, forwarded 1 of 3398");
	svc_doc_write("service_map.mc_not_seen.json", d);
	/* a channel plays: 1000 frames pass */
	g_bp_good += 1000;
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(strstr(d, "\"traffic\":{\"state\":\"seen\",\"reason\":null,\"forwarded\":1001,\"arrived\":4398") != NULL,
	       "mc traffic: 1000 frames passed toward the router -> seen");
	svc_doc_write("service_map.mc_seen.json", d);
	/* the channel stops, every later frame discarded: seen stays (it reached the router in this generation) */
	g_bp_good += 50;
	g_bp_disc += 50;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":1001,\"arrived\":4448") != NULL,
	       "mc traffic: seen is latched for the generation");
	/* the totals went DOWN (the port made again inside the generation): a new baseline, seen stays */
	g_bp_good = 10;
	g_bp_disc = 0;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":0,\"arrived\":0") != NULL,
	       "mc traffic: totals that went down are a new baseline; seen stays");
	/* the read refused: seen stays, the reason says the counts are old */
	g_bp_refused = true;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":\"read_failed\",\"forwarded\":0,\"arrived\":0") != NULL,
	       "mc traffic mutant: a refused read after seen -> seen, read_failed, the last counts");
	/* a unicast service carries null */
	expect(strstr(svc_doc_now(), "\"role\":\"unicast\"") == NULL || strstr(svc_doc_now(), "\"traffic\":null") != NULL,
	       "mc traffic: a unicast service -> null");
	/* never read successfully -> unknown, read_failed */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	g_bp_refused = true;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"read_failed\",\"forwarded\":null") != NULL,
	       "mc traffic mutant: every read refused -> unknown, read_failed");
	/* below the threshold: 999 passed -> not_seen */
	g_bp_refused = false;
	omcid_svc_tick(&C, t += 10000);
	g_bp_good += 999;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"not_seen\",\"reason\":null,\"forwarded\":999") != NULL,
	       "mc traffic mutant: 999 frames (under 1000) -> not_seen");
	/* an `mc:` service (no bridge port): unknown, no_bridge_port, never read */
	mc_line(0, 1, 0, 99, true, 1, true, 0);
	g_bp_reads = 0;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(g_bp_reads == 0 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"no_bridge_port\"") != NULL,
	       "mc traffic: an mc: service -> unknown, no_bridge_port, no read");
	g_bp_refused = false;
	g_bp_good = g_bp_disc = 0;
}
OMCID_UTEST(t_svc_mc_traffic);

/*@ ================================================================== W1150: the TV / multicast overview (omcid_tv.h) */
static const char *tv_doc_now(void)
{
	static char doc[OMCID_TV_DOC_CAP];
	memset(doc, 0, sizeof doc);
	return omcid_tv_doc(doc, sizeof doc) ? doc : "";
}

/* the producer's own document for `make test-status-json` (status_check.py tool `tv`) */
static void tv_doc_write(const char *name, const char *d)
{
#if !defined(__mips__)
	const char *dir = getenv("OMCID_STATUS_JSON");
	if (dir && *dir) {
		char path[512];
		FILE *f;
		snprintf(path, sizeof path, "%s/tv", dir);
		(void)mkdir(path, 0755);
		snprintf(path, sizeof path, "%s/tv/%s", dir, name);
		f = fopen(path, "wb");
		if (f) {
			fputs(d, f);
			fclose(f);
		}
		/* the tool's main document (status_check --all): the richest — the router's channels — with its canaries (nothing in
		 * the document is secret: a value that must never appear) */
		if (!strcmp(name, "tv.watching.json")) {
			snprintf(path, sizeof path, "%s/tv/tv.json", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs(d, f);
				fclose(f);
			}
			snprintf(path, sizeof path, "%s/tv/tv.canaries", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs("CANARY-TV-W1150\n", f);
				fclose(f);
			}
		}
	}
#else
	(void)name; (void)d;
#endif
	if (getenv("TV_SHOW"))
		SAY("%s: %s\n", name, d);
}

static u64 g_tv_now;
static u64 tv_now(void *user) { (void)user; return g_tv_now; }

/* the TV document's own start, over a fixture's compiled map: the multicast core up on a fake clock, the counters zero */
static void tv_start(void)
{
	struct omci_mcc_io io = { NULL, NULL, tv_now };
	g_tv_now = 500000;   /* (500 s: a join's since_s reads 500) */
	(void)omci_mcc_init(&C, &io);
	omci_mcc_stats_reset();
	omcid_tv_doc_at(NULL);
	omcid_tv_init(&C);
	g_gem_rx_f = g_gem_rx_b = g_lan_mc = 0;
	g_gemt_reads = g_lant_reads = 0;
	g_tot_refused = false;
}

/* a line with no multicast at all: present false, said plainly, nothing listed — and NO driver read, ever (a quiet line costs
 * nothing). Mutant: a multicast service -> present true */
static void t_tv_none(void)
{
	struct omcid_intent none;
	const char *d;
	u32 t = 1000;
	memset(&none, 0, sizeof none);
	qos_line();
	(void)compile(&none);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"tool\":\"tv\",\"v\":1,\"pid\":null,") && strstr(d, "\"services\":[],\"services_total\":0"),
	       "tv none: the document's header, no service");
	expect(omcid_place_map()->compiled && strstr(d, "\"present\":false,\"why\":\"the OLT set up no multicast service on this line\""),
	       "tv none: present false, said in plain words");
	expect(strstr(d, "\"watching\":{\"source\":\"router\",\"groups\":[],\"total\":0,\"channels\":0}") != NULL, "tv none: no channel");
	for (u32 i = 0; i < 20; i++)
		omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 0 && g_lant_reads == 0, "tv none: 10 minutes of ticks read no driver counter");
	tv_doc_write("tv.none.json", tv_doc_now());
	/* before the first compile: present null */
	mib_init(&M);
	omcid_place_reset();
	omcid_place_forget();
	expect(strstr(tv_doc_now(), "\"mib_gen\":null,\"present\":null,\"why\":\"the OLT's set-up has not been read yet\"") != NULL,
	       "tv none: before the first compile -> present null, said");
}
OMCID_UTEST(t_tv_none);

/* the household / CIG shape (mc_line): ME 309 IGMPv2 snooping, downstream control 1, one dynamic ACL row on VID 99 over
 * 224.0.0.1-239.255.255.255 on GEM 4095, ME 310 on the router's port. The OLT's set-up as the document words it */
static void t_tv_setup(void)
{
	struct omcid_intent none;
	const char *d;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"present\":true,\"why\":\"the OLT set up 1 multicast service\"") != NULL, "tv setup: present, said");
	expect(strstr(d, "{\"service\":\"bp:0x01ff\",\"source\":\"olt\",\"gems\":[4095],\"profile\":{") != NULL &&
	       strstr(d, "\"delivered\"") == NULL && strstr(d, "\"ds\":[") == NULL,
	       "tv setup: the service by its Service Map id, from the OLT, GEM 4095 — the map's delivery / VLAN pairs not repeated");
	expect(strstr(d, "\"profile\":{\"class\":309,\"inst\":1,\"version\":2,\"protocol\":\"IGMPv2\",\"function\":\"snooping\","
			 "\"immediate_leave\":false,") != NULL, "tv setup: the profile — IGMPv2 snooping");
	expect(strstr(d, "\"unauth_join\":\"drop\",\"up\":{\"ctrl\":0,\"action\":\"as_sent\",\"tci\":100,\"vid\":null,\"pcp\":null,"
			 "\"rate_pps\":null},\"down\":{\"ctrl\":1,\"action\":\"strip_tag\",\"realised\":null,\"tci\":0,"
			 "\"vid\":null,\"pcp\":null}}") != NULL, "tv setup: joins as sent, the TV's tag stripped toward the router");
	expect(strstr(d, "\"acl\":[{\"list\":\"dynamic\",\"gem\":4095,\"vid\":99,\"source\":null,\"first\":\"224.0.0.1\","
			 "\"last\":\"239.255.255.255\",\"imputed_bw\":0}],\"acl_total\":1") != NULL,
	       "tv setup: the ACL row — GEM, VID, any source, the range");
	expect(strstr(d, "\"subscriber\":{\"inst\":257,\"max_groups\":null,\"max_bw\":null,\"enforce\":false,") != NULL,
	       "tv setup: the subscriber, no limits");
	expect(strstr(d, "\"traffic\":{\"source\":\"measured\",\"gem_rx_packets\":null") != NULL &&
	       strstr(d, "\"arrived\"") == NULL, "tv setup: traffic measured, not read yet; the map's evidence not repeated");
	tv_doc_write("tv.setup.json", d);
	/* the MEO shape: downstream control 3 (replace the tag: VID 12 PCP 5), the multicast port's filter {724} */
	mc_line(0, 3, 0xa00c, 0, false, 1, false, 724);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"down\":{\"ctrl\":3,\"action\":\"replace_tag\",\"realised\":null,\"tci\":40972,\"vid\":12,\"pcp\":5}") != NULL,
	       "tv setup meo: replace the tag -> VID 12 PCP 5");
	/* G1b: control 6 is realised as replace_tag — said */
	mc_line(0, 6, 0x0020, 99, false, 1, false, 0);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "\"action\":\"replace_tag_uni_vid\",\"realised\":\"replace_tag\"") != NULL,
	       "tv setup: downstream control 6 -> what omcid realises said beside it");
	/* the joins tagged: upstream control 1 adds TCI 0x0064 */
	mc_line(1, 0, 0, -1, false, 1, false, 0);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"up\":{\"ctrl\":1,\"action\":\"add_tag\",\"tci\":100,\"vid\":100,\"pcp\":0,") &&
	       strstr(d, "\"acl\":[],\"acl_total\":0"), "tv setup: upstream add_tag VID 100; no ACL row -> []");
	/* no subscriber (the ZTE / CTC shape): profile null, subscriber null, still present */
	mc_line(0, 1, 0, 99, true, 1, false, 0);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"present\":true") && strstr(d, "\"profile\":null,\"acl\":[],\"acl_total\":0") &&
	       strstr(d, "\"subscriber\":null,\"monitor\":null"), "tv setup: no ME 310 -> no profile, no subscriber, present");
	/* an `mc:` service (no bridge port): listed by its ME 281 id */
	mc_line(0, 1, 0, 99, false, 1, true, 0);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "{\"service\":\"mc:0x0001\",\"source\":\"olt\",\"gems\":[4095]") != NULL,
	       "tv setup: an mc: service by its ME 281 id");
}
OMCID_UTEST(t_tv_setup);

#define TV_IP4(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

/* the owner's TV delivery, gpon.onu.mc_vlan — R7's TV arm (omcid_place.c place_tv / tv_realise, msc_update's
 * omcid_place_mc_tags). Expected controls re-derived from G.988 9.3.27's control table (attrs 5 / 16), never from the code under
 * test: downstream to untagged = 1 (strip), to VID T = 4 (replace the VID); upstream back to the OLT's join tag J = 0 / 1 add /
 * 2 replace the TCI / 3 replace the VID / 4 ours (strip). Each case has a mutant (another line, or the choice unset) */ /*@ TASKS #740 (W1160) */
static void tv_in(struct omcid_intent *in, const char *mc)
{
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, in);
	(void)omcid_svc_intent_parse_mc(mc, in);
}

/* byte k of 8-B word pair w2 of a stored ext-VLAN entry (the native-word model of omcid_api_mcast.c evb_set) */
static u8 ev_byte(const u8 *e, u32 off, u32 k)
{
	u32 w;
	memcpy(&w, e + off + (k >> 2) * 4u, 4);
	return (u8)(w >> ((3u - (k & 3u)) * 8u));
}

static bool tv_ctl(u8 us, u16 utci, u8 ds, u16 dtci)
{
	const struct omci_msc_inst *mi = omci_mcast_msc(0x0101);
	const struct omcid_pl_map *m = omcid_place_map();
	return mi && mi->tags && mi->owner && mi->rc == 0 && mi->us_ctrl == us && mi->us_tci == utci && mi->ds_ctrl == ds &&
	       mi->ds_tci == dtci && m->tv_placed && m->tv_us_ctrl == us && m->tv_ds_ctrl == ds;
}

static void t_svc_tv(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *s;
	const struct omci_msc_inst *mi;
	const char *d;
	u32 idx;
	memset(&none, 0, sizeof none);
	/* the household's shape (r605's recording): downstream control 1 (strip), joins as sent, no ACL VID — the router gets the
	 * TV untagged and joins untagged. Untagged = what the OLT already does: in force, the profile's controls realised as ours */
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(OMCID_MC_US_STRIP, 0, 1, 0) && omcid_place_map()->tv_join == OMCID_PL_VID_UNTAGGED &&
	       !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_IN_FORCE),
	       "tv household: untagged -> both multicast sets on: strip up (a no-op on an untagged join) / strip down, in force");
	/* ... VLAN 100: downstream replace the VID (4, VID 100, priority 0 — the OLT names none), upstream the tag taken off
	 * (ours, 4: the OLT expects them untagged) — the US set holds the strip template (priority 15 = no tag) */
	tv_in(&in, "100");
	(void)compile(&in);
	expect(tv_ctl(OMCID_MC_US_STRIP, 0, 4, 100), "tv household: VLAN 100 -> downstream 4 (VID 100), upstream strip");
	expect(omci_api_ext_vlan_idx_get(&C, 0x01350000u | 0x0101u, 0, &idx) == 0 && idx < OMCID_EXT_VLAN_ENTRIES &&
	       (ev_byte(g_ev[idx], 16u + 512u, 3) & 0x0fu) == 0x0fu, "tv household: the upstream set's treatment adds no tag (strip)");
	expect(omci_api_ext_vlan_idx_get(&C, 0x01350000u | 0x0101u, 1, &idx) == 0 && idx < OMCID_EXT_VLAN_ENTRIES &&
	       ev_byte(g_ev[idx], 16u + 512u + 8u, 2) == (100u >> 4) && (ev_byte(g_ev[idx], 16u + 512u + 8u, 3) >> 4) == (100u & 15u),
	       "tv household: the downstream set's tagged-frame treatment carries VID 100");
	s = svc_mc();
	expect(s && s->nds == 1 && s->ds[0].router_vid == 100 && s->nus == 1 && s->us[0].router_vid == 100 &&
	       s->us[0].olt_vid == OMCID_PL_VID_UNTAGGED && !strcmp(s->decision, "owner_override") && !strcmp(s->d_by, "owner") &&
	       !strcmp(s->d_choice, "vlan"), "tv household: the map — TV on 100, joins 100 -> untagged, the owner's choice");
	{
		const u8 *pd = mib_me_find(&M, 309, 1)->data;
		expect(pd[MOP_D_US_CTRL] == 0 && pd[MOP_D_DS_TCI] == 1, "tv household: the profile keeps the OLT's controls (its view)");
	}
	d = svc_doc_now();
	expect(strstr(d, "\"tv\":{\"router_vid\":100,\"placed\":true,\"join_vid\":\"untagged\",\"why\":\"in force: the router gets "
			 "the TV on VLAN 100; its channel requests leave the module untagged, as the OLT expects them\","
			 "\"reason\":\"in_force\",\"carried\":null}") != NULL, "tv household: local.tv in the document");
	svc_doc_write("service_map.tv_choice.json", d);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"choice\":{\"source\":\"owner\",\"router_vid\":100,\"in_force\":true,\"reason\":\"in_force\",") != NULL &&
	       strstr(d, "\"up\":{\"ctrl\":4,\"action\":\"strip_tag\",\"tci\":0,\"vid\":null,\"pcp\":null},\"down\":{\"ctrl\":4,"
			 "\"action\":\"replace_vid\",\"tci\":100,\"vid\":100,\"pcp\":0}}") != NULL &&
	       strstr(d, "\"realised\":\"replace_vid\"") != NULL, "tv household: tv.json says the choice and what it realises");
	tv_doc_write("tv.choice.json", d);
	/* the choice taken away: the profile's own controls come back, the documents lose the member */
	(void)compile(&none);
	mi = omci_mcast_msc(0x0101);
	expect(mi && mi->tags && !mi->owner && mi->us_ctrl == 0 && mi->ds_ctrl == 1 && !omcid_place_map()->tv_placed &&
	       strstr(svc_doc_now(), "\"tv\":") == NULL && strstr(tv_doc_now(), "\"choice\":null,") != NULL,
	       "tv household mutant: unset -> the OLT's controls 0 / 1 back, no local.tv, no choice");
	/* a tagged TV: ACL VID 724, the OLT passes both ways (0 / 0) — R = J = 724 */
	mc_line(0, 0, 0, 724, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 724, 1, 0), "tv 724: untagged -> downstream strip, upstream add 724 (priority 0)");
	tv_in(&in, "50");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 50), "tv 724: VLAN 50 -> downstream VID 50, upstream the VID back to 724 (the router's priority)");
	tv_in(&in, "724");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 724), "tv 724: VLAN 724 = as the operator sends it -> the VID kept both ways, the sets on");
	/* the MEO shape: downstream 3 (VID 12 PCP 5) over untagged + 724, upstream 2 (TCI PCP 5 VID 100) — J = 100 @5 */
	mc_line(2, 3, 0xa00c, 0, false, 1, false, 724);
	{
		u8 c[6];
		set_be16(c, 0x1800);          /* attrs 4 + 5: the upstream TCI 0xa064, control 2 */
		set_be16(c + 2, 0xa064);
		c[4] = 2;
		expect(olt(OMCI_ACT_SET, 309, 0x0001, c, 5) == 0, "tv meo: upstream control 2, TCI 0xa064");
	}
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 0xa064, 1, 0), "tv meo: untagged -> strip down; add 100 @5 up");
	tv_in(&in, "12");
	(void)compile(&in);
	expect(tv_ctl(2, 0xa064, 4, 0xa00c), "tv meo: VLAN 12 -> VID 12 (the OLT's priority 5) down; the OLT's TCI up");
	/*@ the plain path (MEO's own shape at its upstream side, W1160 corpus walk): no IGMP tag control (0 / 0), the TV on 724, and
	 * P's ME 171 row router 12 -> operator 724 — the OLT's design has the router get 12 (the inverse) and join on 12, which P's
	 * row sends as 724: J = 724, not 12 */
	mc_line(0, 0, 0, 724, false, 1, false, 0);
	{
		u8 row[16];
		expect(ev171(0x0101, 2, 0x0101) == 0, "tv plain: P's ME 171");
		vi_row_tvlan(12, 8, 724, 8, row);
		expect(ev_row(0x0101, row) == 0, "tv plain: P's row 12 -> 724");
		hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);   /* (MEO's: the single-tagged default discards) */
		expect(ev_row(0x0101, row) == 0, "tv plain: P's single-tagged default discards");
	}
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 724, 1, 0) && omcid_place_map()->tv_join == 724, "tv plain: untagged -> the joins leave on 724, as P's row sent 12");
	tv_in(&in, "50");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 50), "tv plain: VLAN 50 -> the VID back to 724 up, 50 down");
	/* ... and R6's shape (MEO's line as realised, r6_line): P's row 10 -> 724 whose padding names mapper port 2, a second
	 * unicast port, so R6 keeps 10 at P and the mapper's own per-GEM rule sends 724; the TV reaches the router on 10 (control
	 * 3) — a join tagged 10 leaves P's plain set as 10 (the rows R6 left), not 724 */
	r6_line(2, true);
	mc_add(0, 3, 0xa00a, 724, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(ov_rule_n(6) >= 1 && tv_ctl(1, 10, 1, 0) && omcid_place_map()->tv_join == 10,
	       "tv r6: R6 keeps 10 at P -> the joins leave P on 10 (the mapper sends 724), not 724");
	/* REFUSED, each with its code; nothing realised (the profile's controls stand) */
	mc_line(1, 0, 0, 724, false, 1, false, 0);   /* the OLT adds a tag over the router's 724: two tags */
	tv_in(&in, "u");
	(void)compile(&in);
	mi = omci_mcast_msc(0x0101);
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_TWO_TAGS) && mi && !mi->owner,
	       "tv refused: joins with two tags -> two_tags, not in force");
	mc_line(0, 0, 0, -1, false, 1, false, 0);    /* passes both ways, no VLAN named: J unknown */
	(void)compile(&in);
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_JOIN_VLAN_UNKNOWN),
	       "tv refused: no VLAN named and joins as sent -> join_vlan_unknown");
	mc_line(0, 1, 0, 99, true, 1, false, 0);     /*@ a profile, no ME 310 on the router's port (TASKS #841: refused) */
	(void)compile(&in);
	d = svc_doc_now();
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_PROFILE_NO_SUBSCRIBER) &&
	       strstr(d, "\"tv\":{\"router_vid\":\"untagged\",\"placed\":false,\"join_vid\":null,") != NULL,
	       "tv refused: a profile with no subscriber -> profile_no_subscriber, said in the document");
	mc_line(0, 1, 0, 99, false, 7, false, 0);    /* the subscriber's profile does not exist */
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_NO_TV), "tv refused: a subscriber with no profile -> no_tv");
	mc_line(0, 1, 0, 99, false, 1, true, 0);     /*@ the multicast port on no bridge (anime4000's ALCL shape) */
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_NO_TV), "tv refused: no TV at the router's port -> no_tv");
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)mib_me_create(&M, 65282, 0x0001, NULL);
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_ZTE_TAGS), "tv refused: a ZTE ME 65282 -> zte_tags");
}
OMCID_UTEST(t_svc_tv);

/* mc_vlan A[@P]:M with tvlan A:B@Q when OLT ME 309 passes upstream IGMP transparently (us_ctrl 0):
 * lan_mc_ingress replaces lan_ingress for IGMP, so it must carry tvlan's upstream VID and PCP (us_ctrl 2)
 * instead of stripping PCP back to the router's default (us_ctrl 3). */
static void t_svc_tv_am_tvlan_pcp(void)
{
	struct omcid_intent in;
	mc_line(0, 1, 0, -1, false, 1, false, 0);   /* Huawei shape: us_ctrl 0, ds_ctrl 1 (strip), no OLT DACL */
	/* Case 1: tvlan 43:43@5 + mc_vlan 43@4:40 -> DS 43@4 (ctrl 3), US 43@5 (ctrl 2) */
	(void)omcid_svc_intent_parse(NULL, "43:43@5,11:11", NULL, &in);
	(void)omcid_svc_intent_parse_mc("43@4:40", &in);
	(void)compile(&in);
	expect(tv_ctl(2, (5u << 13) | 43u, 3, (4u << 13) | 43u) && omcid_place_map()->tv_join == 43,
	       "tv A:M + tvlan 43:43@5: DS 43@4 (ctrl 3), US IGMP inherits tvlan PCP 5 -> 43@5 (ctrl 2)");
	/* Case 2: tvlan 85:43@5 + mc_vlan 85@4:40 -> DS 85@4 (ctrl 3), US 43@5 (ctrl 2) */
	(void)omcid_svc_intent_parse(NULL, "85:43@5", NULL, &in);
	(void)omcid_svc_intent_parse_mc("85@4:40", &in);
	(void)compile(&in);
	expect(tv_ctl(2, (5u << 13) | 43u, 3, (4u << 13) | 85u) && omcid_place_map()->tv_join == 43,
	       "tv A:M + tvlan 85:43@5: DS 85@4 (ctrl 3), US IGMP translates to 43@5 (ctrl 2)");
	/* Case 3: no tvlan PCP (43:43) + mc_vlan 43@4:40 -> DS 43@4 (ctrl 3), US 43 copy PCP (ctrl 3) */
	(void)omcid_svc_intent_parse(NULL, "43:43", NULL, &in);
	(void)omcid_svc_intent_parse_mc("43@4:40", &in);
	(void)compile(&in);
	expect(tv_ctl(3, 43u, 3, (4u << 13) | 43u) && omcid_place_map()->tv_join == 43,
	       "tv A:M + tvlan 43:43 (no PCP): US IGMP keeps ctrl 3 (copy PCP), does not force DS PCP 4");
	/* Case 4: without :M (mc_vlan 43) on OLT ds_ctrl 0 / VID 43 + tvlan 43:43@5 -> US 43@5 (ctrl 2) */
	mc_line(0, 0, 0, 43, false, 1, false, 0);
	(void)omcid_svc_intent_parse(NULL, "43:43@5", NULL, &in);
	(void)omcid_svc_intent_parse_mc("43", &in);
	(void)compile(&in);
	expect(tv_ctl(2, (5u << 13) | 43u, 4, 43u) && omcid_place_map()->tv_join == 43,
	       "tv without :M + tvlan 43:43@5: US IGMP inherits tvlan PCP 5 -> 43@5 (ctrl 2)");
}
OMCID_UTEST(t_svc_tv_am_tvlan_pcp);

/*@ TASKS #740 follow-up (W1160): the DRY evaluation (tv.json `choosable`) — with NO choice set it must say what a choice WOULD
 * meet: ok exactly where a choice is then in force, else the very reason the choice is refused with; `now` = what the router gets
 * as the OLT set it. Every shape of t_svc_tv's, plus no bridge yet. Mutants: the checks run only with a choice; ok inverted */
static void tv_dry_line(int k)
{
	switch (k) {
	case 0: mc_line(0, 1, 0, -1, false, 1, false, 0); break;      /* household: in force, now untagged */
	case 1: mc_line(0, 0, 0, 724, false, 1, false, 0); break;     /* a tagged TV: in force, now 724 */
	case 2: mc_line(0, 3, 0xa00c, 0, false, 1, false, 724); break;/* MEO's: in force, now 12 */
	case 3: mc_line(1, 0, 0, 724, false, 1, false, 0); break;     /* two_tags */
	case 4: mc_line(0, 0, 0, -1, false, 1, false, 0); break;      /* join_vlan_unknown */
	case 5: mc_line(0, 1, 0, 99, true, 1, false, 0); break;       /* profile_no_subscriber (no ME 310) */
	case 6: mc_line(0, 1, 0, 99, false, 7, false, 0); break;      /* no_tv (the subscriber's profile missing) */
	case 7: mc_line(0, 1, 0, 99, false, 1, true, 0); break;       /* no_tv */
	case 8: mc_line(0, 1, 0, 99, false, 1, false, 0); (void)mib_me_create(&M, 65282, 0x0001, NULL); break;   /* zte_tags */
	default: fix(false); break;                                   /* no_bridge */
	}
}

static void t_svc_tv_dry(void)
{
	static const char *const want[10] = { NULL, NULL, NULL, OMCID_PL_R_TWO_TAGS, OMCID_PL_R_JOIN_VLAN_UNKNOWN,
					      OMCID_PL_R_PROFILE_NO_SUBSCRIBER, OMCID_PL_R_NO_TV, OMCID_PL_R_NO_TV, OMCID_PL_R_ZTE_TAGS,
					      OMCID_PL_R_NO_BRIDGE };
	static const s32 now[3] = { OMCID_PL_VID_UNTAGGED, 724, 12 };
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	tv_in(&in, "u");
	for (int k = 0; k < 10; k++) {
		bool ok;
		const char *r;
		char lab[48];
		tv_dry_line(k);
		(void)compile(&none);
		ok = m->tv_can_ok;
		r = m->tv_can.reason;
		snprintf(lab, sizeof lab, "tv dry %d", k);
		expect(ok == !want[k] && (want[k] ? r && !strcmp(r, want[k]) : !r) && m->tv_can.why[0],
		       "tv dry: no choice set -> ok / the reason a choice would meet");
		if (k < 3)
			expect(m->tv_now == now[k], "tv dry: now = what the router gets as the OLT set it");
		if (!getenv("TV_SHOW"))
			(void)lab;
		else
			SAY("%s: ok %d reason %s now %d why %s\n", lab, ok, r ? r : "-", m->tv_now, m->tv_can.why);
		/* ... and a choice on the same line agrees: in force exactly where ok, else refused with that reason */
		tv_dry_line(k);
		(void)compile(&in);
		expect(m->tv_placed == ok && (ok ? !strcmp(m->tv_st.reason, OMCID_PL_R_IN_FORCE) : !strcmp(m->tv_st.reason, r)),
		       "tv dry: the choice set on the same line agrees with the dry evaluation");
	}
	/* the document: always present, the same state */
	tv_dry_line(2);
	(void)compile(&none);
	tv_start();
	expect(strstr(tv_doc_now(), "\"choice\":null,\"choosable\":{\"ok\":true,\"off\":true,\"reason\":null,\"why\":\"the module can deliver "
				    "the TV untagged or on a VLAN of the owner's choice, its channel requests going back as the OLT "
				    "expects them\",\"now\":{\"untagged\":false,\"vid\":12}}") != NULL,
	       "tv dry: tv.json choosable — ok, now VID 12 (MEO's shape)");
	tv_doc_write("tv.choosable.json", tv_doc_now());
	tv_dry_line(5);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "\"choosable\":{\"ok\":false,\"off\":true,\"reason\":\"profile_no_subscriber\",\"why\":\"the OLT set up a "
				    "multicast profile (ME 309) but no subscriber for the router's port") != NULL &&
	       strstr(tv_doc_now(), "\"now\":null}") != NULL, "tv dry: tv.json choosable — a profile, no ME 310 -> its reason, now null");
	/* before any compile: null */
	mib_init(&M);
	omcid_place_reset();
	omcid_place_forget();
	expect(strstr(tv_doc_now(), "\"choosable\":null") != NULL, "tv dry: before the first compile -> choosable null");
}
OMCID_UTEST(t_svc_tv_dry);

/*@ TASKS #842 (four filed PT Inovação runs, 2026-11) — OMCID-FIX(a non-router subscriber binds nothing): ONE owner of the LAN port's
 * multicast pair. The recorded shape: a MIB with a VEIP (the persona's: P0 until a compile names the router port); the OLT's
 * bridge 0x0101 = the router's port on the PPTP + a unicast service + the multicast GEM, its subscriber 310 0x0101 on profile
 * 309/1 (upstream 3, downstream 4 / VID 12); a second bridge 0x0201 = the VEIP's port with its OWN subscriber 310 0x0201 on
 * profile 309/2, controls 0 / 0 — created in the OLT's order 309/1, 310 0x0101, 309/2, 310 0x0201. Before the fix that second
 * subscriber wrote the router's pair off at its Create, at each refresh of the profile timer (instance order: it runs last) and
 * at its Delete, while a TV choice read "in force". Every check reads the fake's HARDWARE (the LAN row, the entries); each is
 * named "mc owner ..." (the mutants of test/cli_mutants.py: the owner test, the holder's teardown, the re-run after a compile,
 * the read-back judge — each removed in turn) */
static void pair_line(void)
{
	u8 c[26];
	fix(false);
	(void)mib_me_create(&M, 329, 0x0101, NULL);
	(void)omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, 0x0101, 0);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "mc owner: the router's port on the PPTP");
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	expect(port(0x1102, 0x0101, 2, 5, 0x0107) == 0, "mc owner: a unicast service in the router's bridge");
	mc_add(3, 4, 0x000c, -1, false, 1, false, 0);      /* ME 281 + its port, 309/1 (us 3, ds 4 / VID 12), 310 0x0101 */
	bridge(0x0201);
	expect(port(0x0201, 0x0201, 1, 11, 0x0101) == 0, "mc owner: the VEIP's port in a second bridge");
	memset(c, 0, sizeof c);
	c[0] = 2;
	c[10] = 2;
	expect(olt(OMCI_ACT_CREATE, 309, 0x0002, c, 26) == 0, "mc owner: the second bridge's profile 309/2, controls 0 / 0");
	memset(c, 0, sizeof c);
	set_be16(c + 1, 0x0002);
	expect(olt(OMCI_ACT_CREATE, 310, 0x0201, c, 10) == 0, "mc owner: its own subscriber 310 0x0201");
}

/* the LAN port's multicast pair as the fake's row and entries hold it: both directions on, the egress entry's tagged-frame
 * treatment carrying VID dsvid (what a downstream control 4 to dsvid programs) */
static bool pair_on(u16 dsvid)
{
	u32 eg = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_INDEX_EGRESS);
	return rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_EGRESS) == 1 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_INGRESS) == 1 && eg < OMCID_EXT_VLAN_ENTRIES &&
	       ev_byte(g_ev[eg], 16u + 512u + 8u, 2) == (dsvid >> 4) && (ev_byte(g_ev[eg], 16u + 512u + 8u, 3) >> 4) == (dsvid & 15u);
}

static void row_clear(u32 w, u32 shift, u32 mask)
{
	struct fake_row *r = fake_row(&K, OMCID_GPE_TBL_LAN_PORT, 0, false);
	if (r)
		r->data[w] &= ~(mask << shift);
}

static void t_mc_pair_owner(void)
{
	struct omcid_intent none, in;
	u8 c[4];
	memset(&none, 0, sizeof none);
	pair_line();
	(void)compile(&none);
	expect(pair_on(12), "mc owner: after the compile the router's subscriber holds the LAN's multicast pair (VID 12)");
	/* the OLT's Set of the router's profile arms its refresh: every ME 310 runs again, in instance order */
	set_be16(c, 0x1000);
	set_be16(c + 2, 0x0065);                           /* attribute 4, the upstream TCI: VID 101 */
	expect(olt(OMCI_ACT_SET, 309, 0x0001, c, 4) == 0, "mc owner: the OLT sets the router profile's attribute 4");
	omci_mcast_timers_run(&C, ~(u64)0 >> 1);
	expect(pair_on(12), "mc owner: the profile timer's re-run leaves the router's pair on");
	/* the owner's TV choice (VLAN 50): in force = the router subscriber's pair, read back */
	tv_in(&in, "50");
	(void)compile(&in);
	expect(omcid_place_map()->tv_placed && pair_on(50), "mc owner: a TV choice in force is the router subscriber's pair");
	set_be16(c + 2, 0x0066);
	expect(olt(OMCI_ACT_SET, 309, 0x0001, c, 4) == 0, "mc owner: the OLT sets attribute 4 again");
	omci_mcast_timers_run(&C, ~(u64)0 >> 1);
	expect(pair_on(50), "mc owner: the profile timer's re-run leaves the choice's pair on (before any compile)");
	(void)compile(&in);
	expect(omcid_place_map()->tv_placed && pair_on(50), "mc owner: the choice survives the profile timer's re-run");
	/* the hardware loses the pair (another writer) and the row's write does not take: NOT in force — judged by reading the
	 * row back, never by the record of what was written */
	row_clear(LP_EXT_VLAN_MC_EN_EGRESS);
	row_clear(LP_EXT_VLAN_MC_EN_INGRESS);
	g_drop_lan_row = true;
	(void)compile(&in);
	expect(!omcid_place_map()->tv_placed && omcid_place_map()->tv_st.reason &&
	       !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_WRITE_FAILED),
	       "mc owner: a pair the hardware lost is not in force (the row read back)");
	g_drop_lan_row = false;
	(void)compile(&in);
	expect(omcid_place_map()->tv_placed && pair_on(50), "mc owner: written again once the row takes it");
	/* the choice unset; then the second bridge's subscriber deleted: the router's pair stays */
	(void)compile(&none);
	expect(pair_on(12), "mc owner: the choice unset -> the router profile's own program");
	expect(olt(OMCI_ACT_DELETE, 310, 0x0201, NULL, 0) == 0 && pair_on(12),
	       "mc owner: deleting the second bridge's subscriber leaves the router's pair");
	/* the router's own deleted: the pair it held goes */
	expect(olt(OMCI_ACT_DELETE, 310, 0x0101, NULL, 0) == 0 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_EGRESS) == 0 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_INGRESS) == 0,
	       "mc owner: deleting the router's subscriber clears the pair it held");
}
OMCID_UTEST(t_mc_pair_owner);

/*@ TASKS #841: the owner's TV choice on a line whose OLT sets no multicast profile — the two recorded shapes of the reseller's line
 * (a multicast GEM port in the router's bridge, no ME 309 / 310 at all): b = the OLT's ME 171 at P (untagged -> 2001, the
 * internet) + the owner's tvlan 131:41; a = the owner's uvlan 41 alone. Each check reads the fake's HARDWARE. The cases: the
 * choice accepted (the LAN port's multicast EGRESS set alone, ingress off); P6 (P's plain sets and their entries exactly as
 * without the choice: unicast and unjoined multicast meet them — the bench, 2026-11-29); the refusals (no plain egress set at
 * P; the joins dropped); the Service Map's TV lane through P's rows; unset and a MIB reset leave nothing */
static void nosub_line(bool olt171, bool filt)
{
	u16 f[2] = { 41, 2001 };
	u8 c[16];
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "tv nosub: the router's port on the PPTP");
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	expect(port(0x1102, 0x0101, 2, 5, 0x0107) == 0, "tv nosub: the unicast service");
	if (filt)
		(void)filter84(0x1102, f, 2, 0x10);
	mk_gem_pair(&C, &M, &K, 0x8010, 4095, 10);
	memset(c, 0, sizeof c);
	set_be16(c, 0x8010);
	expect(olt(OMCI_ACT_CREATE, 281, 0x0001, c, 11) == 0 && port(0x01ff, 0x0101, 31, 6, 0x0001) == 0,
	       "tv nosub: the multicast GEM IW TP and its bridge port, no ME 309 / 310");
	if (olt171) {
		u8 row[16];
		expect(ev171(0x0101, 2, 0x0101) == 0, "tv nosub: the OLT's ME 171 at P");
		vi_row_untag(2001, row);
		expect(ev_row(0x0101, row) == 0, "tv nosub: its row untagged -> 2001");
	}
}

/* the LAN port's multicast egress set as the fake holds it: on, the ingress set off, at the entry mapped under the router's
 * bridge port's key — its tagged-frame treatment carrying VID vid (0 = the strip template: no VID checked) */
static bool nosub_set(u16 vid)
{
	u32 eg = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_INDEX_EGRESS), idx;
	return rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_EGRESS) == 1 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_INGRESS) == 0 &&
	       omci_api_ext_vlan_idx_lookup(0x01350000u | 0x0101u, 1, &idx) == 0 && idx == eg && eg < OMCID_EXT_VLAN_ENTRIES &&
	       omci_api_ext_vlan_idx_lookup(0x01350000u | 0x0101u, 0, &idx) != 0 &&
	       (!vid || (ev_byte(g_ev[eg], 16u + 512u + 8u, 2) == (vid >> 4) && (ev_byte(g_ev[eg], 16u + 512u + 8u, 3) >> 4) == (vid & 15u)));
}

static bool nosub_none(void)
{
	u32 idx;
	return rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_EGRESS) == 0 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_INGRESS) == 0 &&
	       omci_api_ext_vlan_idx_lookup(0x01350000u | 0x0101u, 1, &idx) != 0;
}

/* P's plain sets as the hardware holds them: the LAN row's four plain fields and the two entries' bytes */
struct plain_snap { u32 en_in, ix_in, en_eg, ix_eg; u8 in[OMCID_EXT_VLAN_BUF], eg[OMCID_EXT_VLAN_BUF]; };
static void plain_snap(struct plain_snap *s)
{
	s->en_in = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_INGRESS);
	s->ix_in = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_INDEX_INGRESS);
	s->en_eg = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_EGRESS);
	s->ix_eg = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_INDEX_EGRESS);
	memcpy(s->in, g_ev[s->ix_in < OMCID_EXT_VLAN_ENTRIES ? s->ix_in : 0], sizeof s->in);
	memcpy(s->eg, g_ev[s->ix_eg < OMCID_EXT_VLAN_ENTRIES ? s->ix_eg : 0], sizeof s->eg);
}

/* the TV lane's router form for OLT VID v (OMCID_PL_VID_NULL: no entry) */
static s32 lane_of(const struct omcid_pl_svc *s, s32 v)
{
	for (u8 k = 0; k < s->nds; k++)
		if (s->ds[k].olt_vid == v)
			return s->ds[k].router_vid;
	return OMCID_PL_VID_NULL;
}

static void t_svc_tv_nosub(void)
{
	static struct plain_snap s0, s1;
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	/* shape b, no choice: ok to choose; the TV lane through P's rows (no VID named: every VID, and those P's rows send) */
	nosub_line(true, true);
	(void)omcid_svc_intent_parse(NULL, "131:41", NULL, &none);
	(void)compile(&none);
	plain_snap(&s0);
	s = svc_mc();
	expect(m->tv_can_ok && m->tv_nosub && s0.en_eg == 1 && s && s->nds == 3 && s->ds[0].olt_vid == OMCID_PL_VID_ANY &&
	       s->ds[0].router_vid == OMCID_PL_VID_ANY && lane_of(s, 41) == 131 && lane_of(s, 2001) == OMCID_PL_VID_UNTAGGED &&
	       nosub_none(),
	       "tv nosub b: choosable, the TV lane [any -> any, 41 -> 131, 2001 -> untagged], nothing programmed");
	/* ... the choice untagged: in force, the joins leave as P's untagged rule sends them (2001); P6: P's plain sets unchanged */
	in = none;
	(void)omcid_svc_intent_parse_mc("u", &in);
	(void)compile(&in);
	plain_snap(&s1);
	s = svc_mc();
	expect(m->tv_placed && !strcmp(m->tv_st.reason, OMCID_PL_R_IN_FORCE) && m->tv_join == 2001 && nosub_set(0) &&
	       !memcmp(&s0, &s1, sizeof s0) && s && lane_of(s, 41) == OMCID_PL_VID_UNTAGGED &&
	       mib_me_next(&M, 309, NULL) == NULL && mib_me_next(&M, 310, NULL) == NULL,
	       "tv nosub b: untagged -> in force, the multicast egress set alone, joins on 2001, P's plain sets as before, no ME made");
	/* ... VLAN 100: the router's channel requests on 100 leave as 100, which no service takes -> refused, nothing held */
	in = none;
	(void)omcid_svc_intent_parse_mc("100", &in);
	(void)compile(&in);
	expect(!m->tv_placed && !strcmp(m->tv_st.reason, OMCID_PL_R_JOINS_DROPPED) && nosub_none(),
	       "tv nosub b: VLAN 100, its joins taken by no service -> joins_dropped, the set released");
	/* ... unset, and a set then a MIB reset: nothing left */
	(void)compile(&none);
	expect(!m->tv_placed && nosub_none(), "tv nosub b: unset -> nothing programmed");
	in = none;
	(void)omcid_svc_intent_parse_mc("u", &in);
	(void)compile(&in);
	(void)mib_destroy_ex(&C, &M);
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_MC_EN_EGRESS) == 0, "tv nosub b: a MIB reset clears the set");
	/* shape a (the owner's uvlan 41 alone), VLAN 100: in force, the TV re-tagged to 100, its joins on 100 cross as sent */
	nosub_line(false, false);
	(void)omcid_svc_intent_parse("41", NULL, NULL, &in);
	(void)omcid_svc_intent_parse_mc("100", &in);
	(void)compile(&in);
	expect(m->tv_placed && m->tv_join == 100 && nosub_set(100), "tv nosub a: VLAN 100 -> in force, joins on 100");
	/* the guard: no VLAN handling of P's own (no ME 171, no owner row) -> refused, nothing programmed (every frame would take it) */
	nosub_line(false, false);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(!m->tv_placed && !m->tv_can_ok && !strcmp(m->tv_st.reason, OMCID_PL_R_NO_PORT_VLAN_SET) && nosub_none(),
	       "tv nosub: no plain egress set at P -> no_port_vlan_set, nothing programmed");
}
OMCID_UTEST(t_svc_tv_nosub);

/* the joins' client VID mapped back to the OLT's (a service package row on VID UNI 724, the TV on 724): with the
 * owner's untagged choice an untagged join is matched as 724 and taken; mutant — the choice unset — the same join matches no
 * row and is not taken */ /*@ TASKS #740 */
static void t_svc_tv_cvid(void)
{
	struct omcid_intent none, in;
	static u8 f[2048];
	u8 r[22], v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
	u32 n;
	memset(&none, 0, sizeof none);
	for (int pass = 0; pass < 2; pass++) {
		mc_line(0, 0, 0, 724, false, 1, false, 0);
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);          /* attr 6: one service package row, VID UNI 724, profile 1 */
		r[2] = 0x40; r[3] = 0;
		set_be16(r + 4, 724);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv cvid: the package row on VID UNI 724");
		tv_in(&in, "u");
		(void)compile(pass ? &none : &in);
		tv_start();
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 5), v2, 8);
		(void)omci_mcc_rx(&C, f, n);
		if (!pass)
			expect(strstr(tv_doc_now(), "\"group\":\"239.10.0.5\"") != NULL,
			       "tv cvid: the owner's untagged join matched as 724 -> the channel taken");
		else
			expect(strstr(tv_doc_now(), "\"group\":\"239.10.0.5\"") == NULL,
			       "tv cvid mutant: no choice -> the untagged join matches no package row, not taken");
	}
}
OMCID_UTEST(t_svc_tv_cvid);


/* the measured half: the GEM port's received totals and the LAN port's multicast frames, read at the first tick, then every
 * 60 s — every 10 s while a reader asked (`ubus call omcid tv`) in the last 60 s; rates from two reads. Mutants: a refused
 * read -> null, not 0; a total that went down -> no rate */
static void t_tv_traffic(void)
{
	struct omcid_intent none;
	const char *d;
	u32 t = 1000;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	tv_start();
	g_gem_rx_f = 1105525ull;          /*@ the live unit's GEM 4095 (W1149 §0.1): 1,105,525 frames, 1,449,568,952 bytes */
	g_gem_rx_b = 1449568952ull;
	g_lan_mc = 2;
	omcid_tv_tick(&C, t);
	expect(g_gemt_reads == 1 && g_lant_reads == 1, "tv traffic: the first tick reads the GEM total and the LAN total once");
	d = tv_doc_now();
	expect(strstr(d, "\"gem_rx_packets\":1105525,\"gem_rx_bytes\":1449568952,\"rx_kbps\":null,\"rx_pps\":null,\"lan\":0,"
			 "\"to_router_packets\":2,\"to_router_pps\":null,\"window_s\":null,") != NULL,
	       "tv traffic: the totals after one read, no rate yet");
	omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 1, "tv traffic: nobody watching -> no read before 60 s");
	g_gem_rx_f += 23040;              /* 60 s of ~3 Mbit/s: 384 frames/s of 1,316 B */
	g_gem_rx_b += 30320640ull;
	g_lan_mc += 23040;
	omcid_tv_tick(&C, t += 30000);
	d = tv_doc_now();
	expect(g_gemt_reads == 2 && strstr(d, "\"rx_kbps\":4042,\"rx_pps\":384,\"lan\":0,\"to_router_packets\":23042,"
						  "\"to_router_pps\":384,\"window_s\":60,") != NULL,
	       "tv traffic: two reads 60 s apart -> 4042 kbit/s, 384 frames/s, to the router 384/s");
	tv_doc_write("tv.traffic.json", d);
	/* a reader: the next read 10 s after the last */
	{
		static char ub[OMCID_TV_DOC_CAP];
		strbuf sb;
		struct omcid_rbjson j;
		sb_init(&sb, ub, sizeof ub);
		sb_putc(&sb, '{');
		omcid_tv_ubus(omcid_rbjson_init(&j, &sb, false));
		sb_puts(&sb, "}\n");
		expect(!sb.overflow && strstr(ub, "\"tool\":\"tv\"") != NULL, "tv traffic: the ubus method answers the document");
	}
	omcid_tv_tick(&C, t += 5000);
	expect(g_gemt_reads == 2, "tv traffic: watched -> still no read 5 s after the last");
	omcid_tv_tick(&C, t += 5000);
	expect(g_gemt_reads == 3, "tv traffic: watched -> a read 10 s after the last");
	/* 60 s after the reader's call (at t = 61 s) the cadence falls back to 60 s: reads at 81, 91, 101, 111 s, none at 121 */
	for (u32 i = 0; i < 6; i++)
		omcid_tv_tick(&C, t += 10000);
	expect(g_gemt_reads == 7, "tv traffic: watched -> a read every 10 s until a minute after the call (4 more)");
	omcid_tv_tick(&C, t += 10000);
	omcid_tv_tick(&C, t += 10000);
	expect(g_gemt_reads == 7, "tv traffic: the reader gone -> back to one read a minute");
	omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 8, "tv traffic: ... the next 60 s after the last");
	/* a total that went down (the GEM port made again): no rate from that pair */
	g_gem_rx_f = 10;
	g_gem_rx_b = 13000;
	omcid_tv_tick(&C, t += 60000);
	expect(strstr(tv_doc_now(), "\"gem_rx_packets\":10,\"gem_rx_bytes\":13000,\"rx_kbps\":null,\"rx_pps\":null") != NULL,
	       "tv traffic mutant: totals that went down -> the new totals, no rate");
	/* the read refused: null, never 0 */
	g_tot_refused = true;
	omcid_tv_tick(&C, t += 60000);
	expect(strstr(tv_doc_now(), "\"gem_rx_packets\":null,\"gem_rx_bytes\":null,\"rx_kbps\":null,\"rx_pps\":null,\"lan\":null,"
				    "\"to_router_packets\":null") != NULL, "tv traffic mutant: a refused read -> null");
	g_tot_refused = false;
}
OMCID_UTEST(t_tv_traffic);

/* the router's channels: an IGMPv3 INCLUDE {2 sources} join and an IGMPv2 join from the router on LAN 0, then a leave; the
 * frame counts; a join changes the document at once (the change counter). Mutants: a leave removes the channel; a report
 * from the OLT's side (blocked) is not counted as a report */
static void t_tv_watching(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	u8 ig[24];
	const char *d;
	u32 n, t = 1000, chg;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, true, 1, false, 0);   /* (no ME 310: the router's joins unrestricted — the core's rule) */
	(void)compile(&none);
	tv_start();
	omcid_tv_tick(&C, t);
	chg = omci_mcc_change();
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22; set_be16(ig + 6, 1);
	ig[8] = 1; set_be16(ig + 10, 2);          /* MODE_IS_INCLUDE {S1, S2} */
	set_be32(ig + 12, TV_IP4(232, 1, 1, 1)); set_be32(ig + 16, TV_IP4(10, 1, 1, 1)); set_be32(ig + 20, TV_IP4(10, 1, 1, 2));
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: an IGMPv3 INCLUDE {2 sources} join taken");
	g_tv_now += 2000;
	{
		u8 v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 5), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: an IGMPv2 join taken");
	}
	expect(omci_mcc_change() != chg, "tv watching: the joins moved the change counter");
	g_tv_now += 2000;   /* the router's next report of the IGMPv3 channel: report_s moves, since_s does not */
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: the IGMPv3 channel reported again");
	d = tv_doc_now();
	expect(strstr(d, "{\"port\":0,\"vid\":null,\"group\":\"232.1.1.1\",\"tv\":true,\"not_tv\":null,\"mode\":\"include\",\"sources\":[\"10.1.1.1\",\"10.1.1.2\"],"
			 "\"sources_total\":2,\"clients\":[\"192.168.1.20\"],\"clients_total\":1,\"imputed_bw\":null,"
			 "\"since_s\":500,\"report_s\":504,\"expires_s\":null,\"static\":false}") != NULL,
	       "tv watching: the IGMPv3 channel — group, its two sources, the router, since the join, the last report");
	expect(strstr(d, "{\"port\":0,\"vid\":null,\"group\":\"239.10.0.5\",\"tv\":true,\"not_tv\":null,\"mode\":\"exclude\",\"sources\":[],\"sources_total\":0,"
			 "\"clients\":[\"192.168.1.20\"],\"clients_total\":1,\"imputed_bw\":null,\"since_s\":502,\"report_s\":502") != NULL &&
	       strstr(d, "\"total\":2,\"channels\":2}") != NULL,
	       "tv watching: the IGMPv2 channel — any source (exclude {}), since 502; two channels");
	expect(strstr(d, "\"igmp\":{\"source\":\"module\",\"reports\":3,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,"
			 "\"malformed\":0,\"malformed_why\":{\"exception\":0,\"tagging\":0,\"checksum\":0,\"not_igmp\":0,\"short\":0,\"type\":0,\"direction\":0},\"malformed_type\":null,\"own\":0,\"failed\":0,"
			 "\"failed_why\":{\"subscriber\":0,\"list\":0,\"bridge\":0,\"table\":0,\"memory\":0,\"forward\":0,\"query\":0},\"outside_table\":0,"
			 "\"query_vids\":[],\"query_vids_other\":0,\"failed_last\":null}") != NULL,
	       "tv watching: three reports counted");
	tv_doc_write("tv.watching.json", d);
	/* the document follows at once (the next tick, a second after the last write) */
	omcid_tv_tick(&C, t += 1000);
	/* a leave of the IGMPv2 channel */
	{
		u8 lv[8] = { 0x17, 0, 0, 0, 0, 0, 0, 0 };
		set_be32(lv + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 2), lv, 8);
		(void)omci_mcc_rx(&C, f, n);
	}
	d = tv_doc_now();
	expect(strstr(d, "\"group\":\"239.10.0.5\"") == NULL && strstr(d, "\"total\":1,\"channels\":1}") &&
	       strstr(d, "\"reports\":4,\"leaves\":1,"),
	       "tv watching: the leave removed the channel and was counted");
	/* a malformed frame (a bad IPv4 checksum) */
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	f[8 + 14 + 10] ^= 0xff;
	expect(omci_mcc_rx(&C, f, n) == 0 && strstr(tv_doc_now(), "\"malformed\":1,\"malformed_why\":{\"exception\":0,\"tagging\":0,"
							   "\"checksum\":1,") != NULL,
	       "tv watching mutant: a frame with a bad checksum -> malformed 1 (a checksum), nothing joined");
	/* the OLT's ME 281 address table (one row 239.1.0.0-239.1.0.255 on GEM port 4095) — a join outside it is sent on
	 * and never held (stock2's "no MC table match"), counted as outside_table; one inside it is held */ /*@ TASKS #759 */
	{
		u8 r[16], v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 8);
		set_be16(r + 2, 4095);
		set_be32(r + 6, TV_IP4(239, 1, 0, 0));
		set_be32(r + 10, TV_IP4(239, 1, 0, 255));
		expect(olt(OMCI_ACT_SET, 281, 0x0001, r, 14) == 0, "tv watching: the OLT's address row 239.1.0.0-239.1.0.255");
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 7));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 7), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: a join outside the OLT's address table still sent on");
		d = tv_doc_now();
		expect(strstr(d, "\"group\":\"239.10.0.7\"") == NULL && strstr(d, "\"failed\":0,") != NULL &&
		       strstr(d, "\"outside_table\":1,") != NULL,
		       "tv watching: the join outside the table not held, counted as outside_table 1, not as failed");
		set_be32(v2 + 4, TV_IP4(239, 1, 0, 1));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 1, 0, 1), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1 && strstr(tv_doc_now(), "\"group\":\"239.1.0.1\"") != NULL &&
		       strstr(tv_doc_now(), "\"outside_table\":1,") != NULL,
		       "tv watching: a join inside the table held; outside_table unchanged");
		/* a second multicast bridge port whose ME 281 does not exist: the chain breaks (-11) on a join the first port's table
		 * does not match -> failed, at the table step */
		expect(port(0x01fe, 0x0101, 30, 6, 0x0099) == 0, "tv watching: bridge port 0x01fe, TP type 6 -> a missing ME 281");
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 8));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 8), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 0 && strstr(tv_doc_now(), "\"failed\":1,\"failed_why\":{\"subscriber\":0,\"list\":0,"
							   "\"bridge\":0,\"table\":1,") != NULL,
		       "tv watching: a broken chain to ME 281 -> failed 1, at the table step");
	}
}
OMCID_UTEST(t_tv_watching);

/*@ TASKS #750: which groups the core holds are TV channels (omcid_tv_not_tv). Expected classes from the address registries, never
 * from the code under test: RFC 5771 §3 (224.0.0.0/24 the Local Network Control Block) / §4 (224.0.1.0/24 the Internetwork
 * Control Block, IANA's protocol groups) / §5 (224.0.2.0-224.0.255.255 AD-HOC block I: sudo's operator's 224.0.39.N
 * channels), 239.255.255.250 (IANA: SSDP), 232/8 (RFC 4607 SSM); RFC 4291 §2.7 (IPv6: flags T bit 0x10 of byte 1, scope its low
 * nibble — 1 interface-local, 2 link-local, 5 site-local, e global). Then with the OLT's list: a row 224.0.39.1-224.0.39.2.
 * Mutants: each rule off (cli_mutants tv_*) */
static void t_tv_not_tv(void)
{
	static const struct { u8 a[16]; const char *want; const char *what; } C4[] = {
		{ { 224, 0, 0, 22 }, "link_local", "224.0.0.22 (IGMPv3 reports)" },
		{ { 224, 0, 0, 251 }, "link_local", "224.0.0.251 (mDNS)" },
		{ { 224, 0, 0, 252 }, "link_local", "224.0.0.252 (LLMNR)" },
		{ { 224, 0, 1, 1 }, "protocol", "224.0.1.1 (NTP)" },
		{ { 239, 255, 255, 250 }, "protocol", "239.255.255.250 (SSDP)" },
		{ { 224, 0, 39, 1 }, NULL, "224.0.39.1 (AD-HOC block I: sudo's channel)" },
		{ { 224, 0, 2, 0 }, NULL, "224.0.2.0 (the first AD-HOC address)" },
		{ { 232, 1, 1, 1 }, NULL, "232.1.1.1 (SSM)" },
		{ { 239, 255, 255, 249 }, NULL, "239.255.255.249 (beside SSDP)" },
		{ { 239, 1, 2, 3 }, NULL, "239.1.2.3 (administratively scoped)" },
	};
	static const struct { u8 a[16]; const char *want; const char *what; } C6[] = {
		{ { 0xff, 0x02, [15] = 0x02 }, "link_local", "ff02::2" },
		{ { 0xff, 0x02, [15] = 0x16 }, "link_local", "ff02::16" },
		{ { 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x12, [14] = 0x34, [15] = 0x56 }, "link_local", "ff02::1:ff12:3456" },
		{ { 0xff, 0x01, [15] = 0x01 }, "link_local", "ff01::1 (interface-local)" },
		{ { 0xff, 0x12, [15] = 0x42 }, "link_local", "ff12::42 (transient, link-local)" },
		{ { 0xff, 0x05, [15] = 0x02 }, "protocol", "ff05::2 (site-local routers)" },
		{ { 0xff, 0x05, [13] = 0x01, [15] = 0x03 }, "protocol", "ff05::1:3 (DHCP servers)" },
		{ { 0xff, 0x0e, [14] = 0x01, [15] = 0x01 }, "protocol", "ff0e::101 (NTP)" },
		{ { 0xff, 0x3e, [12] = 0x80, [15] = 0x01 }, NULL, "ff3e::8000:1 (SSM, global)" },
		{ { 0xff, 0x15, [15] = 0x42 }, NULL, "ff15::42 (transient, site-local)" },
		{ { 0xff, 0x1e, [15] = 0x42 }, NULL, "ff1e::42 (transient, global)" },
	};
	struct omcid_intent none;
	u8 r[26];
	char lab[96];
	memset(&none, 0, sizeof none);
	for (u32 i = 0; i < sizeof C4 / sizeof C4[0]; i++) {
		const char *got = omcid_tv_not_tv(NULL, C4[i].a);
		snprintf(lab, sizeof lab, "tv not_tv (no list): %s -> %s", C4[i].what, C4[i].want ? C4[i].want : "a channel");
		expect(C4[i].want ? got && !strcmp(got, C4[i].want) : !got, lab);
	}
	for (u32 i = 0; i < sizeof C6 / sizeof C6[0]; i++) {
		const char *got = omcid_tv_not_tv(NULL, C6[i].a);
		snprintf(lab, sizeof lab, "tv not_tv (no list): %s -> %s", C6[i].what, C6[i].want ? C6[i].want : "a channel");
		expect(C6[i].want ? got && !strcmp(got, C6[i].want) : !got, lab);
	}
	/* the OLT's list: ME 310 on the router's port, its profile's one dynamic row 224.0.39.1-224.0.39.2 */
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	memset(r, 0, sizeof r);
	set_be16(r, 0x8000 >> 6);
	r[2] = 0x40; r[3] = 1;
	set_be16(r + 4, 4095);
	set_be16(r + 6, 99);
	set_be32(r + 12, TV_IP4(224, 0, 39, 1));
	set_be32(r + 16, TV_IP4(224, 0, 39, 2));
	set_be32(r + 20, 6630000u);
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv not_tv: the OLT's one ACL row");
	memset(r, 0, sizeof r);              /* ... and one STATIC row (attr 8): 224.0.40.1 */
	set_be16(r, 0x8000 >> 7);
	r[2] = 0x40; r[3] = 2;
	set_be16(r + 4, 4095);
	set_be16(r + 6, 99);
	set_be32(r + 12, TV_IP4(224, 0, 40, 1));
	set_be32(r + 16, TV_IP4(224, 0, 40, 1));
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv not_tv: the OLT's one static ACL row");
	(void)compile(&none);
	{
		static const u8 in[16] = { 224, 0, 39, 2 }, out[16] = { 224, 0, 39, 3 }, ssdp[16] = { 239, 255, 255, 250 },
				 v6[16] = { 0xff, 0x3e, [12] = 0x80, [15] = 0x01 }, ll[16] = { 0xff, 0x02, [15] = 0x02 };
		const char *g;
		static const u8 sacl[16] = { 224, 0, 40, 1 };
		expect(!omcid_tv_not_tv(&M, in), "tv not_tv (a list): 224.0.39.2, inside the row -> a channel");
		expect(!omcid_tv_not_tv(&M, sacl), "tv not_tv (a list): 224.0.40.1, the static row -> a channel");
		g = omcid_tv_not_tv(&M, out);
		expect(g && !strcmp(g, "outside_list"), "tv not_tv (a list): 224.0.39.3, outside every row -> outside_list");
		g = omcid_tv_not_tv(&M, v6);
		expect(g && !strcmp(g, "outside_list"), "tv not_tv (a list): an IPv6 channel, the rows IPv4 -> outside_list");
		g = omcid_tv_not_tv(&M, ssdp);
		expect(g && !strcmp(g, "protocol"), "tv not_tv (a list): SSDP -> protocol (the address class first)");
		g = omcid_tv_not_tv(&M, ll);
		expect(g && !strcmp(g, "link_local"), "tv not_tv (a list): ff02::2 -> link_local");
		/* the same row, its profile reached only through a service package (attr 6, VID 100, profile 1) */
		(void)olt(OMCI_ACT_DELETE, 310, 0x0101, NULL, 0);
		{
			u8 c[10];
			memset(c, 0, sizeof c);
			set_be16(c + 1, 7);   /* (attr 2: a profile that does not exist — only the package names the real one) */
			expect(olt(OMCI_ACT_CREATE, 310, 0x0101, c, 10) == 0, "tv not_tv: ME 310 again, its default profile absent");
		}
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = 0;
		set_be16(r + 4, 100);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv not_tv: a service package naming profile 1");
		/* a SECOND package on VID 200 naming a second profile (ME 309 0x0002) whose one row is 224.0.41.1: the place map
		 * takes the first package's profile as the service's, so only the package walk sees this list */
		{
			u8 c[32];
			memset(c, 0, sizeof c);
			c[0] = 3;
			set_be16(c + 3, 0x0064);
			c[10] = 2;
			c[23] = 1;
			expect(olt(OMCI_ACT_CREATE, 309, 0x0002, c, 26) == 0, "tv not_tv: a second ME 309");
		}
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = 0x40; r[3] = 1;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 200);
		set_be32(r + 12, TV_IP4(224, 0, 41, 1));
		set_be32(r + 16, TV_IP4(224, 0, 41, 1));
		expect(olt(OMCI_ACT_SET, 309, 0x0002, r, 26) == 0, "tv not_tv: the second profile's row");
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = 1;
		set_be16(r + 4, 200);
		set_be16(r + 12, 0x0002);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv not_tv: a second service package naming profile 2");
		(void)compile(&none);
		g = omcid_tv_not_tv(&M, out);
		expect(!omcid_tv_not_tv(&M, in) && g && !strcmp(g, "outside_list"),
		       "tv not_tv (a package's list): 224.0.39.2 a channel, 224.0.39.3 outside_list");
		{
			static const u8 pk2[16] = { 224, 0, 41, 1 };
			expect(omcid_place_map()->nsvc && !omcid_tv_not_tv(&M, pk2),
			       "tv not_tv (the second package's list): 224.0.41.1 -> a channel");
		}
	}
}
OMCID_UTEST(t_tv_not_tv);

/* an IGMPv3 report of nrec records, each TO_EXCLUDE {} (a plain join — Linux's IP_ADD_MEMBERSHIP) of grp[k] */
static u32 tv_igmp3_join(u8 *f, u16 tag, u32 client, const u32 *grp, u32 nrec)
{
	u8 ig[8 + 8 * 4];
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22;
	set_be16(ig + 6, (u16)nrec);
	for (u32 k = 0; k < nrec && k < 4; k++) {
		ig[8 + 8 * k] = 4;
		set_be32(ig + 8 + 8 * k + 4, grp[k]);
	}
	return omcid_test_igmp_frame(f, 0, true, 0, tag, client, TV_IP4(224, 0, 0, 22), ig, 8 + 8 * nrec);
}

/* an MLDv2 report of nrec records, each CHANGE_TO_EXCLUDE {} of grp[k] (the router's own IPv6 groups) */
static u32 tv_mld2_join(u8 *f, const u8 (*grp)[16], u32 nrec, bool unspecified)
{
	static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
	u8 m[8 + 20 * 8];
	u32 n;
	memset(m, 0, sizeof m);
	m[0] = 143;
	set_be16(m + 6, (u16)nrec);
	for (u32 k = 0; k < nrec && k < 8; k++) {
		m[8 + 20 * k] = 4;
		memcpy(m + 8 + 20 * k + 4, grp[k], 16);
	}
	n = omcid_test_mld_frame(f, 0, true, dst, m, 8 + 20 * nrec);
	if (unspecified)
		memset(f + 8 + 14 + 8, 0, 16);   /*@ (the source ::, a report sent during duplicate address detection, RFC 3810 §5.2.13) */
	return n;
}

/*@ TASKS #750, Laz's r678 line (Huawei OLT; tester_logs/2026-11-08_r678_laz): ONE multicast service on GEM 4095 with no ME 310
 * (profile null, no list), unbridged (`mc:0x0001`); the router joined ff02::2 (an MLDv2 report from ::) and 239.255.255.250
 * (SSDP, two clients). His tv.json listed both as "channels" (total 2) and the Connection page said "the router asked for 2
 * channels, but no TV is passing to it yet". Now: both held (the core is stock2's), listed as groups that are NOT TV, with the
 * reason; 0 channels. Mutant: without the address rules both are channels again */
static void t_tv_laz(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	static const u8 ll[1][16] = { { 0xff, 0x02, [15] = 0x02 } };
	const u32 ssdp = TV_IP4(239, 255, 255, 250);
	const char *d;
	u32 n;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, -1, true, 1, true, 0);
	(void)compile(&none);
	tv_start();
	n = tv_mld2_join(f, ll, 1, true);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: the router's MLDv2 report for ff02::2 (from ::) taken, as stock2");
	g_tv_now += 14000;
	n = tv_igmp3_join(f, 0, TV_IP4(198, 51, 100, 7), &ssdp, 1);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: an SSDP join taken, as stock2");
	g_tv_now += 6000;
	n = tv_igmp3_join(f, 0, TV_IP4(192, 168, 1, 2), &ssdp, 1);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: the same SSDP join from a second client");
	d = tv_doc_now();
	expect(strstr(d, "\"group\":\"ff02::2\",\"tv\":false,\"not_tv\":\"link_local\",\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"::\"],\"clients_total\":1,") != NULL,
	       "tv laz: ff02::2 held, NOT a TV channel — link_local");
	expect(strstr(d, "\"group\":\"239.255.255.250\",\"tv\":false,\"not_tv\":\"protocol\",\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"198.51.100.7\",\"192.168.1.2\"],\"clients_total\":2,") != NULL,
	       "tv laz: 239.255.255.250 held, NOT a TV channel — protocol (SSDP), its two clients");
	expect(strstr(d, "\"total\":2,\"channels\":0}") != NULL, "tv laz: two groups the router joined, no TV channel");
	expect(strstr(d, "\"reports\":3,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,\"malformed\":0,") != NULL,
	       "tv laz: three reports, none malformed");
	/* the module's own frames on the interface (Laz's exc: 2 sent before any exception arrived, igmp.malformed 2) */
	omci_mcc_own_frame();
	omci_mcc_own_frame();
	d = tv_doc_now();
	expect(strstr(d, "\"malformed\":0,") && strstr(d, "\"own\":2,"), "tv laz: the module's own 2 frames -> own 2, not malformed");
	tv_doc_write("tv.laz.json", d);
}
OMCID_UTEST(t_tv_laz);

/*@ TASKS #750, sudo's r678 line (Nokia ISAM; tester_logs/2026-11-08_r678_sudo_tv §1): ME 310 + an IGMPv3 profile whose dynamic ACL
 * lists the channels one per row (224.0.39.N, 6,630,000 B/s each), the router's joins on VLAN 100. BEFORE any channel: the
 * router's own IPv6 groups — ff02::16, ff02::2, three ff02::1:ffXX:XXXX, ff05::2 (one MLDv2 report of six records; this OMCC
 * version carries no MLD restriction, so the core takes them unrestricted, as stock2) — were six "channels", and mc.tv warned
 * "the module holds 6 channels for the router, yet none passes" (the Service Map's traffic.channels 6). Now 0. Then his test's
 * join: 224.0.39.1 in ONE IGMPv3 report with an SSDP record (a multi-record report — his question: none lands in malformed);
 * the ACL refuses SSDP (not held), takes 224.0.39.1: 1 channel. Then what malformed counts, reason by reason. Mutant: the
 * Service Map counts every group again */
static void t_tv_sudo(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	static const u8 own6[6][16] = {
		{ 0xff, 0x02, [15] = 0x16 }, { 0xff, 0x02, [15] = 0x02 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0x01 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0x02 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0xfe },
		{ 0xff, 0x05, [15] = 0x02 },
	};
	const u32 join[2] = { TV_IP4(224, 0, 39, 1), TV_IP4(239, 255, 255, 250) };
	u8 r[26];
	const char *d;
	u32 n, t = 1000;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	memset(r, 0, 2);
	set_be16(r, 0x8000);                 /* attr 1: IGMPv3 */
	r[2] = 3;
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 3) == 0, "tv sudo: the profile IGMPv3");
	for (u32 k = 1; k <= 2; k++) {       /* the dynamic ACL: one channel per row */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = 0x40; r[3] = (u8)k;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 99);
		set_be32(r + 12, TV_IP4(224, 0, 39, k));
		set_be32(r + 16, TV_IP4(224, 0, 39, k));
		set_be32(r + 20, 6630000u);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv sudo: an ACL row (one channel)");
	}
	(void)compile(&none);
	tv_start();
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	n = tv_mld2_join(f, own6, 6, false);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv sudo: the router's MLDv2 report of its six own groups taken (unrestricted, as stock2)");
	omcid_svc_tick(&C, t += 10000);
	d = tv_doc_now();
	expect(strstr(d, "\"total\":6,\"channels\":0}") != NULL && strstr(d, "\"tv\":true") == NULL,
	       "tv sudo: before any join — six groups held, none a TV channel");
	expect(strstr(d, "\"group\":\"ff05::2\",\"tv\":false,\"not_tv\":\"protocol\"") != NULL &&
	       strstr(d, "\"group\":\"ff02::1:ff00:fe\",\"tv\":false,\"not_tv\":\"link_local\"") != NULL,
	       "tv sudo: ff05::2 a protocol's group, ff02::1:ff00:fe link-local");
	expect(strstr(svc_doc_now(), "\"checked_s\":") && strstr(svc_doc_now(), "\"channels\":0}") != NULL,
	       "tv sudo: the Service Map's traffic.channels 0 (mc.tv: no channel held -> no warning)");
	tv_doc_write("tv.sudo_before.json", d);
	/* his test: one IGMPv3 report, two records — the channel and SSDP */
	g_tv_now += 140000;
	n = tv_igmp3_join(f, 100, TV_IP4(192, 168, 1, 254), join, 2);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv sudo: the IGMPv3 report of two records taken (one record allowed: sent on)");
	omcid_svc_tick(&C, t += 10000);
	d = tv_doc_now();
	expect(strstr(d, "{\"port\":0,\"vid\":100,\"group\":\"224.0.39.1\",\"tv\":true,\"not_tv\":null,\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"192.168.1.254\"],\"clients_total\":1,\"imputed_bw\":6630000,") != NULL,
	       "tv sudo: 224.0.39.1 — a TV channel, the router its client, 6,630,000 B/s");
	expect(strstr(d, "239.255.255.250") == NULL && strstr(d, "\"total\":7,\"channels\":1}") != NULL,
	       "tv sudo: SSDP refused by the ACL (not held); seven groups, one TV channel");
	expect(strstr(d, "\"reports\":2,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,\"malformed\":0,") != NULL,
	       "tv sudo: the multi-record IGMPv3 report and the MLDv2 report counted as reports, none malformed");
	expect(strstr(svc_doc_now(), "\"channels\":1}") != NULL, "tv sudo: the Service Map's traffic.channels 1");
	tv_doc_write("tv.sudo_watching.json", d);
	/* what malformed counts: one frame per reason the router's side can send */
	{
		u8 q[8] = { 0x11, 100, 0, 0, 0, 0, 0, 0 }, rs[8] = { 133, 0, 0, 0, 0, 0, 0, 0 };
		static const u8 all_routers[16] = { 0xff, 0x02, [15] = 0x02 };
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 254), TV_IP4(224, 0, 0, 1), q, 8);
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: an IGMP query from the router's side not taken");
		n = omcid_test_mld_frame(f, 0, true, all_routers, rs, 8);
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: an ICMPv6 Router Solicitation not taken");
		f[3] = (u8)(f[3] & ~31u);   /* (exception index 0: no IGMP / MLD exception) */
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: a frame without the IGMP exception header not taken");
		omci_mcc_own_frame();
	}
	d = tv_doc_now();
	expect(strstr(d, "\"malformed\":3,\"malformed_why\":{\"exception\":1,\"tagging\":0,\"checksum\":0,\"not_igmp\":0,\"short\":0,"
			 "\"type\":1,\"direction\":1},\"malformed_type\":133,\"own\":1,\"failed\":0,") != NULL,
	       "tv sudo: malformed 3 by reason (a query the wrong way, an RS = type 133, no exception header); own frames apart");
}
OMCID_UTEST(t_tv_sudo);

/* the document's bound: one multicast service with every list past its bound (40 ACL rows of the longest IPv4 text, 20 IPv6
 * address rows on the ME 281, 10 service packages) and 65 MLDv2 channels of 8 sources from 4 clients (the longest IPv6
 * texts) — each list cut at its bound with its total beside it, and the document with FOUR such services (OMCID_TV_SVC_MAX)
 * fits OMCID_TV_DOC_CAP. Mutant: a bound past the buffer is caught (the four-service size is computed, not assumed) */
static void t_tv_doc_bound(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	u8 r[32], m[160];
	const char *d, *a, *b;
	u32 len, svc;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	for (u32 k = 2; k < 41; k++) {   /* + 39 dynamic ACL rows (mc_line made key 1) */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = (u8)(0x40 | (k >> 8)); r[3] = (u8)k;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 4095);
		set_be32(r + 8, 0xffffff00u | k);
		set_be32(r + 12, 0xefff0000u | k);
		set_be32(r + 16, 0xefffff00u | k);
		set_be32(r + 20, 0xffffffffu);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv bound: an ACL row");
	}
	for (u32 k = 0; k < 20; k++) {   /* ME 281 attribute 9: IPv4 address rows (IPv6 rows ride the extended set only) */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 8);
		set_be16(r + 2, 4095);
		set_be16(r + 4, (u16)k);
		set_be32(r + 6, 0xefff0000u | k);
		set_be32(r + 10, 0xefffff00u | k);
		expect(olt(OMCI_ACT_SET, 281, 0x0001, r, 14) == 0, "tv bound: an address row");
	}
	for (u32 k = 0; k < 10; k++) {   /* ME 310 attribute 6: service packages */
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = (u8)k;
		set_be16(r + 4, (u16)(4000 + k));
		set_be16(r + 6, 65535);
		set_be32(r + 8, 0xffffffffu);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv bound: a service package row");
	}
	(void)compile(&none);
	tv_start();
	for (u32 g = 0; g < 65; g++)
		for (u32 c = 0; c < 4; c++) {
			static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
			u32 n;
			memset(m, 0, sizeof m);
			m[0] = 143; set_be16(m + 6, 1);
			m[8] = 1; set_be16(m + 10, 8);       /* MODE_IS_INCLUDE, 8 sources */
			memset(m + 12, 0xfd, 16);
			m[12] = 0xff; m[13] = 0x3e; m[26] = (u8)(g >> 8); m[27] = (u8)(g + 1u);
			for (u32 k = 0; k < 8; k++) {
				memset(m + 28 + 16 * k, 0xfc, 16);
				m[28 + 16 * k + 15] = (u8)(k + 1);
			}
			n = omcid_test_mld_frame(f, 0, true, dst, m, 28 + 128);
			memset(f + 8 + 14 + 8, 0xfb, 16);   /* the client: a long IPv6 source */
			f[8 + 14 + 8 + 15] = (u8)(c + 1);
			if (omci_mcc_rx(&C, f, n) != 1) {
				expect(false, "tv bound: an MLDv2 join taken");
				g = 65;
				break;
			}
		}
	d = tv_doc_now();
	len = (u32)strlen(d);
	tv_doc_write("tv.bound.json", d);
	expect(strstr(d, "\"acl_total\":40") && strstr(d, "\"ranges_total\":20") && strstr(d, "\"packages_total\":10") &&
	       strstr(d, "\"total\":65,\"channels\":0}"), "tv bound: every list's total past its bound (IPv6 groups, IPv4 rows: no channel)");
	{
		u32 nacl = 0, nrange = 0, nchan = 0;
		for (a = strstr(d, "\"list\":\"dynamic\""); a; a = strstr(a + 1, "\"list\":\"dynamic\""))
			nacl++;
		for (a = strstr(d, "\"ranges\":["); a && (a = strstr(a, "{\"gem\":4095,\"first\":")); a++)
			nrange++;
		for (a = strstr(d, "{\"port\":0,"); a; a = strstr(a + 1, "{\"port\":0,"))
			nchan++;
		expect(nacl == OMCID_TV_ACL_MAX && nrange == OMCID_TV_RANGE_MAX && nchan == OMCID_TV_CHAN_MAX,
		       "tv bound: each list cut at its bound (32 ACL rows, 16 ranges, 64 channels)");
		expect(strstr(d, "\"sources_total\":8,\"clients\":[") && strstr(d, "\"clients_total\":4,"),
		       "tv bound: a channel's 8 sources and 4 clients");
	}
	a = strstr(d, "\"services\":[");
	b = a ? strstr(a, "],\"services_total\":") : NULL;
	svc = a && b ? (u32)(b - a) : 0;
	if (getenv("TV_SHOW"))
		SAY("tv bound: document %u B, one service %u B, four services %u B of %u\n", (unsigned)len, (unsigned)svc,
		    (unsigned)(len + 3u * svc), (unsigned)OMCID_TV_DOC_CAP);
	/* (the rows here are IPv4: an IPv6 ACL row or ME 281 row prints up to 24 more characters per address — 3 per ACL row, 2
	 * per range — so the four-service size adds that for every row shown) */
	expect(len > 0 && svc > 1000 &&
	       len + 3u * svc + 4u * (OMCID_TV_ACL_MAX * 3u * 24u + OMCID_TV_RANGE_MAX * 2u * 24u) + 64u < OMCID_TV_DOC_CAP,
	       "tv bound: the document with four such services (IPv6 rows) fits OMCID_TV_DOC_CAP");
}
OMCID_UTEST(t_tv_doc_bound);

/* G8: a placed management VLAN is delivered only when an ANI port of P's bridge carries it. Mutants: the filter lists it ->
 * true; no ME 134 (not placed) -> null */
static void t_place_mgmt_delivered(void)
{
	struct omcid_intent in;
	u16 f[2] = { 47, 4015 };
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	w995_line(f, 1, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_placed && omcid_place_map()->mgmt_delivered == 0 &&
	       strstr(svc_doc_now(), "\"mgmt_vid\":4015,\"mgmt_delivered\":false"),
	       "g8: placed, but the only ANI port's filter {47} lacks 4015 -> mgmt_delivered false");
	w995_line(f, 2, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_delivered == 1, "g8 mutant: the filter {47, 4015} carries it -> true");
	w995_line(f, 0, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_delivered == 1, "g8 mutant: no filter (every VID) -> true");
	w995_line(f, 1, NULL);
	(void)mib_me_delete(&M, 134, 0);
	(void)compile(&in);
	expect(!omcid_place_map()->mgmt_placed && omcid_place_map()->mgmt_delivered == -1 &&
	       strstr(svc_doc_now(), "\"mgmt_delivered\":null"), "g8 mutant: not placed (no ME 134) -> null (conflicts[] says why)");
}
OMCID_UTEST(t_place_mgmt_delivered);

/* G9: a write of a class only the GEM ports' description reads (T-CONT 262, traffic descriptor 280, …) compiles again;
 * mutant: a class the compile does not read (ONU data 2) does not */
static void t_svc_trigger_classes(void)
{
	u8 c[4];
	static const u16 cls[] = { 256, 262, 277, 278, 280, 65282, 65531 };
	fix(false);
	bridge(0x0101);
	omcid_svc_tick(&C, 100);
	omcid_svc_tick(&C, 1200);
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms == 1200, "g9: the first compile");
	set_be16(c, 0x8000);
	set_be16(c + 2, 1025);
	(void)olt(OMCI_ACT_SET, 262, 1, c, 4);   /* T-CONT 1's Alloc-ID */
	omcid_svc_tick(&C, 1300);
	omcid_svc_tick(&C, 2400);
	expect(omcid_place_map()->compiled_ms == 2400, "g9: an OLT Set of ME 262 -> a compile after 1 s of quiet");
	c[2] = 1;
	(void)olt(OMCI_ACT_SET, 2, 0, c, 3);      /* ONU data: MIB data sync */
	omcid_svc_tick(&C, 2500);
	omcid_svc_tick(&C, 3600);
	expect(omcid_place_map()->compiled_ms == 2400, "g9 mutant: a Set of ME 2 compiles nothing");
	for (u32 i = 0; i < ARRAY_LEN(cls); i++) {
		u32 t = 4000u + 2000u * i;
		omcid_svc_olt_frame(cls[i], OMCI_ACT_SET);
		omcid_svc_tick(&C, t);
		omcid_svc_tick(&C, t + 1100);
		expect(omcid_place_map()->compiled_ms == t + 1100, "g9: every class the description reads is a trigger");
	}
}
OMCID_UTEST(t_svc_trigger_classes);

/*@ ======================================================================================= W998: W991 G6 G7 G11 G5 G10 */
/*@ Micallan-stable's shape (its Huawei OLT, 10-28): a PPTP router point whose bridge port 0x0004 (port number 4) filters
 * `lan` (n 0 = no ME 84), three GEM IW TP ports 0x0001-0x0003 (GEM 397 / 909 / 1165) each filtering its own VID of `ani`
 * (nani 0 = no ME 84 on them), forward operation `op`; no ME 171 */
static void open_line(const u16 *lan, u8 nlan, const u16 *ani, u8 nani, u8 op)
{
	static const u16 gem[3] = { 397, 909, 1165 };
	fix(false);
	bridge(0x0000);
	for (u16 i = 0; i < 3; i++) {
		mk_gem_pair(&C, &M, &K, (u16)(i + 1u), gem[i], 20u + i);
		expect(port((u16)(i + 1u), 0x0000, (u8)(i + 1u), 5, (u16)(i + 1u)) == 0, "w998: a GEM IW TP bridge port");
		if (i < nani)
			(void)filter84((u16)(i + 1u), &ani[i], 1, op);
	}
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "w998: the router point's bridge port");
	if (nlan)
		(void)filter84(0x0004, lan, nlan, op);
}

/* G6: no VLAN operation at the router point (no ME 171, no ME 78: LAN 0's ext-VLAN slot free) -> frames cross P unchanged:
 * each port's VID that P's own bridge port also admits, {v -> v}, yes. Mutants: P's port admits none of a port's VID -> no;
 * nothing filters -> "any" and untagged both ways; two unfiltered ports -> a duplicate upstream, no; a ME 171 at P with no
 * row for the VID -> the rows decide again (unknown) */
static void t_svc_open(void)
{
	static const u16 three[3] = { 307, 3987, 3988 };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	open_line(three, 3, three, 3, 4);
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("%s\n", svc_doc_now());
	for (u16 i = 0; i < 3; i++) {
		s = svc_by((u16)(i + 1u));
		expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == three[i] &&
		       s->us[0].olt_vid == three[i] && s->nds == 1 && s->ds[0].olt_vid == three[i] && s->ds[0].router_vid == three[i] &&
		       strstr(s->why, "no VLAN operation at the router point"),
		       "g6: a transparent router point: each port's own VID both ways, yes");
	}
	expect(omcid_place_map()->nconf == 0 && omcid_overlay_count() == 0, "g6: nothing placed, no conflict");
	/*@ P's port admits only 307: the exit rule (R8, W1334 part V2) adds 3987 and 3988 to its list — each port's own VID both
	 * ways, decision admitted */
	open_line(three, 1, three, 3, 4);
	(void)compile(&none);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == 3987 && s->us[0].olt_vid == 3987 &&
	       s->decision && !strcmp(s->decision, "admitted"),
	       "g6 exit: P's port admits only 307 -> 3987 admitted at P's port, port 0x0002 yes (decision admitted)");
	/*@ mutant: P's port lists 12 VLANs, 307 among them, 3987 not: it cannot take one more — 3987 stays out (W1131: and the
	 * router's untagged frames are given no VLAN — the OLT set no VLAN operation at P, so they cross unchanged) */
	{
		static const u16 full[12] = { 307, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111 };
		open_line(full, 12, three, 3, 4);
	}
	(void)compile(&none);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "no") && s->nus == 0 && strstr(s->why, "no VLAN passes both its filter") &&
	       s->reason && !strcmp(s->reason, "router_filter") && s->decision && !strcmp(s->decision, "not_delivered"),
	       "g6 mutant: P's port lists 12 and not 3987 -> port 0x0002 no (reason router_filter)");
	expect(omcid_place_map()->ut.source == OMCID_PL_UT_OLT && omcid_place_map()->ut.vid == OMCID_PL_VID_UNTAGGED &&
	       omcid_overlay_count() == 0, "g6 mutant: no VLAN operation at P -> untagged frames cross unchanged, nothing placed (W1131)");
	expect(svc_by(0x0001) && !strcmp(svc_by(0x0001)->delivered, "yes"), "g6 mutant: ... 307 still yes");
	/* mutant: no filter anywhere, one GEM port only (the other two filtered on VIDs nobody sends... none: remove them) */
	open_line(NULL, 0, three, 0, 4);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "no") && strstr(s->why, "duplicate upstream"),
	       "g6 mutant: three unfiltered ports -> every VLAN reaches them all: a duplicate upstream, no");
	open_line(NULL, 0, three + 1, 0, 4);
	(void)mib_me_delete(&M, 47, 0x0002);
	(void)mib_me_delete(&M, 47, 0x0003);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_ANY &&
	       s->us[0].olt_vid == OMCID_PL_VID_ANY && s->us[1].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[1].olt_vid == OMCID_PL_VID_UNTAGGED && strstr(svc_doc_now(), "\"router_vid\":\"any\""),
	       "g6 mutant: one port and no filter -> any and untagged, yes");
	/* mutant: an OLT ME 171 at P (its default rows only) -> the rows decide: no row reaches the port */
	open_line(three, 3, three, 3, 4);
	expect(ev171(0x0101, 2, 0x0101) == 0, "g6 mutant: P's ME 171");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strstr(s->why, "no VLAN operation") && strstr(s->why, "default rule") && s->nus == 1 &&
	       s->us[0].router_vid == 307 && s->us[0].olt_vid == 307,
	       "g6 mutant: a ME 171 at P -> not transparent: its default rule decides (G7)");
}
OMCID_UTEST(t_svc_open);

/*@ G7: P's default rule for single-tagged frames PASSES them (tester2 / Daniil's row f8000000e8000000000f0000000f0000, which
 * the OLT writes before its untagged -> 2007 row): a router frame tagged with a VID no other row takes crosses P unchanged.
 * Daniil's shape: the mapper port 0x1102 filters {2007, 300}, a second mapper port 0x1103 filters {300}; P's rows untagged ->
 * 2007 and the pass default. Upstream: u > 2007 and (G7) 2007 > 2007 — 300 left out (it reaches 0x1103 too); downstream only
 * 2007 > untagged (the untagged row's inverse takes 2007 back). Mutants: the default discards -> no G7 pair; the second port
 * gone -> 300 too; nothing filters -> "any"; an R6-bound port -> none behind its LOCAL ME 171; a broadcast port -> ds */
static void dflt_line(bool discard, bool second, bool nofilter)
{
	u16 f[2] = { 2007, 300 }, itp[8];
	u8 row[16], c[21];
	w995_line(f, nofilter ? 0 : 2, NULL);
	if (second) {
		mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8005;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21);
		(void)port(0x1103, 0x0101, 3, 3, 0x1103);
		(void)filter84(0x1103, f + 1, 1, 0x10);
	}
	expect(ev171(0x0101, 2, 0x0101) == 0, "g7: P's ME 171");
	hexrow(discard ? "f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00" : "f8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00", row);
	expect(ev_row(0x0101, row) == 0, "g7: P's single-tagged default");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 00 3e bc", row);   /*@ Daniil 10-15 #504: untagged -> 2007, priority 0 */
	expect(ev_row(0x0101, row) == 0, "g7: P's untagged -> 2007");
}

static void t_svc_default(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	dflt_line(false, true, false);
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("G7 %s\n", svc_doc_now());
	s = svc_by(0x1102);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 2007 && s->us[1].router_vid == 2007 && s->us[1].olt_vid == 2007 && s->nds == 1 &&
	       s->ds[0].olt_vid == 2007 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED,
	       "g7: u > 2007 and 2007 > 2007 upstream (300 is ambiguous), 2007 > untagged downstream");
	expect(svc_by(0x1103) && svc_by(0x1103)->nus == 0, "g7: 300 reaches two ports -> neither gets it from the default");
	dflt_line(true, true, false);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 1 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED, "g7 mutant: the default discards -> u > 2007 only");
	dflt_line(false, false, false);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 3 && s->us[2].router_vid == 300 && s->us[2].olt_vid == 300 && s->nds == 2,
	       "g7 mutant: one port -> 300 > 300 too, both ways");
	dflt_line(false, false, true);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 2 && s->us[1].router_vid == OMCID_PL_VID_ANY && s->us[1].olt_vid == OMCID_PL_VID_ANY &&
	       !strcmp(s->delivered, "yes"), "g7 mutant: nothing filters -> any > any (the bridge's one unicast port)");
	/* a broadcast port beside it, no filter: downstream every tagged VID the rows do not take back */
	dflt_line(false, false, false);
	mk_gem_pair(&C, &M, &K, 0x8009, 4094, 9);
	me_set(266, 0x8009, 2, 6);
	(void)port(0x110b, 0x0101, 11, 5, 0x8009);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && s->nus == 0 && s->nds == 2 && s->ds[0].olt_vid == 2007 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->ds[1].olt_vid == OMCID_PL_VID_ANY && s->ds[1].router_vid == OMCID_PL_VID_ANY && !strcmp(s->delivered, "yes"),
	       "g7: a broadcast port with no filter -> ds 2007 > untagged (the row) and any > any (the default), yes");
	/* R6: the port R6 binds (its LOCAL ME 171 discards every other frame) gets nothing from P's default */
	{
		u16 f2[2] = { 724, 99 };
		u8 c[27];
		r6_line(2, true);
		memset(c, 0, sizeof c);
		set_be16(c, 0xa000);
		for (u32 i = 0; i < 2; i++)
			set_be16(c + 2 + 2 * i, f2[i]);
		c[2 + 24] = 2;
		(void)olt(OMCI_ACT_SET, 84, 0x1102, c, 2 + 24 + 1);
		(void)compile(&none);
		s = svc_by(0x1102);
		expect(s && (s->rules & (1u << 5)) && s->nus == 1 && s->us[0].router_vid == 10,
		       "g7: the R6-bound port's own VID 99 is not passed by P's default (its LOCAL ME 171 drops it)");
	}
}
OMCID_UTEST(t_svc_default);

/*@ G11 (a) + (b): a ME 78 holds the router point's VLAN operation (Micallan-stable: the replay's body is all zero — DATA,
 * corpus run ioctl.log `be85440a004e0101` + zeros; the OLT's own body is unrecorded, G11 (c) stays open). Modes decoded as
 * its handler realises them; P's own bridge port and the GEM port see the TREATED frame (G.988 9.3.12: tagging farther from
 * the bridge than filtering) */
static u8 me78(u16 inst, u8 us, u16 tci, u8 ds, u8 assoc, u16 ptr)
{
	u8 c[7] = { us, (u8)(tci >> 8), (u8)tci, ds, assoc, (u8)(ptr >> 8), (u8)ptr };
	return olt(OMCI_ACT_CREATE, 78, inst, c, 7);
}

static void t_svc_me78(void)
{
	static const u16 three[3] = { 307, 3987, 3988 };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	/* the replay's zero body: association 0 (the PPTP of its own id, 0x0101 = P), both modes "as is" */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0, "g11: ME 78 0x0101 (the replay's zero body) accepted");
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("G11 %s\n", svc_doc_now());
	for (u16 i = 0; i < 3; i++) {
		s = svc_by((u16)(i + 1u));
		expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == three[i] &&
		       s->us[0].olt_vid == three[i] && s->nds == 1 && s->ds[0].router_vid == three[i] &&
		       strstr(s->why, "ME 78 0x0101") && strstr(s->why, "frames pass as sent"),
		       "g11: modes 0 / 0 -> each port's own VID unchanged both ways, yes, the why names ME 78");
	}
	expect(omcid_place_map()->nconf == 0, "g11: no conflict (no local intent)");
	/* upstream 1 (tag / overwrite with VID 3987, priority 5), downstream 1 (strip): only the 3987 port carries it */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 1, (u16)(5u << 13 | 3987u), 1, 10, 0x0101) == 0, "g11: ME 78 tagging with 3987");
	(void)compile(&none);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 3987 && s->us[0].pcp == 5 && s->us[1].router_vid == OMCID_PL_VID_ANY && s->us[1].olt_vid == 3987 &&
	       s->nds == 1 && s->ds[0].olt_vid == 3987 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       strstr(s->why, "tagged with VID 3987") && strstr(s->why, "outer tag removed"),
	       "g11: mode 1 / 1 -> untagged and any > 3987 (priority 5) up, 3987 > untagged down");
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "no") && s->nus == 0 && strstr(s->why, "leaves no VLAN"),
	       "g11: ... the 307 port gets nothing: no");
	/* upstream 2 (add VID 307), downstream 0 */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 2, 307, 0, 10, 0x0101) == 0, "g11: ME 78 adding 307");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 307 && s->nds == 1 && s->ds[0].router_vid == 307 && strstr(s->why, "second tag"),
	       "g11: mode 2 / 0 -> untagged > 307 (a tagged frame double-tagged: said), 307 > 307 down");
	/* (b) P's own bridge port does not admit the treated VID and cannot take it (12 listed) -> no; with room the exit rule
	 * admits it -> yes */ /*@ W1334 part V2 */
	{
		static const u16 full[12] = { 307, 3987, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111 };
		open_line(full, 12, three, 3, 4);
	}
	expect(me78(0x0101, 1, 3988, 1, 10, 0x0101) == 0, "g11 mutant: ME 78 tagging with 3988");
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no"), "g11 mutant: P's bridge port {307, 3987, … 12} does not admit 3988 -> no");
	open_line(three, 2, three, 3, 4);
	expect(me78(0x0101, 1, 3988, 1, 10, 0x0101) == 0, "g11 exit: ME 78 tagging with 3988");
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && !strcmp(s->decision, "admitted"),
	       "g11 exit: P's bridge port {307, 3987} with room -> 3988 admitted, yes");
	/* a ME 78 its handler binds elsewhere (association 10 by its OWN id 0x0102, no such PPTP: omcid's update misses the map
	 * and the Create is refused) -> P's slot is free: transparent (G6) */
	open_line(three, 3, three, 3, 4);
	/*@ (the class refuses it; the default policy answers it done, stored only — TASKS #689) */
	expect(me78(0x0102, 1, 3987, 1, 10, 0x0101) == 0 && !mib_me_find(&M, 78, 0x0102),
	       "g11 mutant: ME 78 0x0102 (association 10 -> 0x0101) not made (stored only)");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && strstr(s->why, "no VLAN operation"), "g11 mutant: ... P stays transparent");
}
OMCID_UTEST(t_svc_me78);

/*@ G5: the placement reader honours ME 84's forward operation from the driver path's own table (omcid_tf_op_mask). The table
 * words are re-read here from stock2's .rodata as omcid_api_vlan.c cites it (@0x48fc24 for OMCC versions with bit 0x380,
 * @0x48fcac for the others), not from the code under test */
static u8 set84_op(u16 inst, u8 op)
{
	u8 c[3] = { 0x40, 0x00, op };
	return olt(OMCI_ACT_SET, 84, inst, c, 3);
}

static void t_place_tf_op(void)
{
	struct omcid_intent none;
	static const u16 three[3] = { 307, 3987, 3988 };
	const struct omcid_pl_svc *s;
	u8 fl;
	memset(&none, 0, sizeof none);
	expect(omcid_tf_op_mask(0x10, 0x80, &fl) == 0x0fff && fl == 0x38 && omcid_tf_op_mask(0x10, 0x01, &fl) == 0x0fff && fl == 0x30,
	       "g5: op 0x10 -> mask 0x0fff, flags 0x38 (bit 0x380 set) / 0x30 (not)");
	expect(omcid_tf_op_mask(0x07, 0x80, &fl) == 0xe000 && fl == 0x3c && omcid_tf_op_mask(0x01, 0x80, &fl) == 0 && fl == 0x5c &&
	       omcid_tf_op_mask(0x00, 0x80, &fl) == 0 && fl == 0xa4 && omcid_tf_op_mask(40, 0x80, NULL) == 0,
	       "g5: op 0x07 -> priority only; 0x01 -> mask 0, tagged dropped; 0x00 -> mask 0, everything passes; op 40 -> as op 0");
	/* R6's takers: MEO's two mapper ports both list 724 — but the second's op 0x01 drops tagged frames -> 724 reaches one
	 * port: nothing placed (before G5 the list alone made it two: R6 placed) */
	r6_line(2, true);
	expect(set84_op(0x1103, 0x01) == 0, "g5: port 0x1103's forward operation 0x01");
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "g5: op 0x01 drops 724 at 0x1103 -> one taker, R6 not placed");
	r6_line(2, true);
	expect(set84_op(0x1103, 0x10) == 0, "g5 control: op 0x10");
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5 control: op 0x10 -> two takers, R6 placed");
	/*@ a priority-only op (0x07) takes every VID: the anime4000 shape (the second port lists 12, not 724) becomes two takers */
	r6_line(2, false);
	expect(compile(&none) >= 0 && ov_rule_n(6) == 0, "g5: 12 at 0x1103 under op 0x10 -> one taker, no R6 entry");
	r6_line(2, false);
	expect(set84_op(0x1103, 0x07) == 0, "g5: port 0x1103's forward operation 0x07 (priority only)");
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5: op 0x07 -> 0x1103 takes every VID -> two takers, R6 placed");
	/* ... and with priority entries only (VID 0, priority 5: G.988's user-priority filtering) the list names no VID at all */
	r6_line(2, false);
	{
		u8 c[27];
		memset(c, 0, sizeof c);
		set_be16(c, 0xa000);
		set_be16(c + 2, 0xa000);   /* TCI: priority 5, VID 0 */
		c[26] = 1;
		expect(olt(OMCI_ACT_SET, 84, 0x1103, c, 27) == 0 && set84_op(0x1103, 0x07) == 0,
		       "g5: port 0x1103 lists priority 5 only, op 0x07");
	}
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5: a priority-only filter takes every VID -> R6 placed");
	/* negative filtering (op 0x05: a listed VID is discarded, the others pass): the second port listing 724 does NOT take it */
	r6_line(2, true);
	expect(set84_op(0x1103, 0x05) == 0, "g5: port 0x1103's forward operation 0x05 (negative filtering)");
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "g5: op 0x05 discards 724 at 0x1103 -> one taker, nothing placed");
	/*@ untagged frames: flag 2. Op 0x03 (positive VID filtering, untagged frames forwarded) on every port of Micallan's shape
	 * with no VLAN operation -> each service carries untagged both ways too; op 0x04 (untagged discarded) does not */
	open_line(three, 3, three, 3, 0x03);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && s->nus == 2 && s->us[1].router_vid == OMCID_PL_VID_UNTAGGED && !strcmp(s->delivered, "no") &&
	       strstr(s->why, "untagged frames also reach"),
	       "g5: op 0x03 passes untagged frames on all three ports -> untagged both ways, a duplicate upstream: no");
	open_line(three, 3, three, 3, 0x04);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && s->nus == 1 && !strcmp(s->delivered, "yes"), "g5 control: op 0x04 discards untagged frames -> 307 only, yes");
}
OMCID_UTEST(t_place_tf_op);

/* G10: rows that filter on an Ethertype (sudo CIG 10-24: untagged IPoE / PPPoE / ARP / IPv6 frames each get VID 100, priority
 * from DSCP) are one entry each, `ethertype` naming the filter; an entry whose row does not filter on one has no member.
 * + an EAPOL (code 5, G.988 3/2020) row, named `eapol`. Mutant: one Ethertype row only -> one such entry */ /*@ TASKS #703 */
static void t_svc_ethertype(void)
{
	static const char *const nm[5] = { "\"ethertype\":\"ipv4\"", "\"ethertype\":\"pppoe\"", "\"ethertype\":\"arp\"",
					   "\"ethertype\":\"ipv6\"", "\"ethertype\":\"eapol\"" };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const char *doc;
	u16 v100 = 100;
	u8 row[16];
	memset(&none, 0, sizeof none);
	hexrow("f8 00 00 00 f0 32 50 01 00 2f 00 00 00 0a 03 22", row);
	w995_line(&v100, 1, row);
	for (u8 e = 2; e <= 5; e++) {
		row[7] = e;
		expect(ev_row(0x0101, row) == 0, "g10: P's Ethertype row");
	}
	(void)compile(&none);
	doc = svc_doc_now();
	if (getenv("W998_SHOW"))
		SAY("G10 %s\n", doc);
	s = svc_by(0x1102);
	{
		u8 n = 0;
		for (u8 k = 0; s && k < s->nus; k++)
			if (s->us[k].router_vid == OMCID_PL_VID_UNTAGGED && s->us[k].olt_vid == 100 && s->us[k].ety >= 1 && s->us[k].ety <= 5)
				n++;
		expect(s && n == 5 && !strcmp(s->delivered, "yes"), "g10: five entries untagged > 100, one per Ethertype, yes");
	}
	for (u32 i = 0; i < 5; i++)
		expect(strstr(doc, nm[i]) != NULL, "g10: the document names each Ethertype");
	expect(strstr(doc, "{\"router_vid\":100,\"olt_vid\":100,\"pcp\":null}") != NULL,
	       "g10: an entry whose row filters on no Ethertype carries no member");
	svc_doc_write("service_map.ethertype.json", doc);   /* status_check.py validates the member (test-status-json) */
	hexrow("f8 00 00 00 f0 32 50 02 00 2f 00 00 00 0a 03 22", row);
	w995_line(&v100, 1, row);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->us[0].ety == 2 && strstr(svc_doc_now(), nm[1]) && !strstr(svc_doc_now(), nm[0]),
	       "g10 mutant: one PPPoE row -> one pppoe entry");
}
OMCID_UTEST(t_svc_ethertype);

/* where each local setting stands — `placed` = IN FORCE (the handler's row), its `why`, and `carried` (a service of
 * the OLT passes the VID it sends); the LOCAL ME 171's untagged default with and without a PVID; the parse's refusals */ /*@ W1010 */
static void t_place_local_state(void)
{
	struct omcid_intent in;
	struct omcid_ev_rowinfo ri;
	u8 row[16], pass[16];
	const struct omcid_pl_map *m;
	u16 f47[1] = { 47 }, f472007[2] = { 47, 2007 }, f474015[2] = { 47, 4015 };
	char many[200];
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", pass);
	/* A: tvlan alone where the OLT made no ME 171 at P: a LOCAL one, its untagged default PASSES (G.988 9.3.13), the pair in
	 * force and carried by the mapper port whose filter takes 47 */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse(NULL, "6:47", NULL, &in);
	(void)compile(&in);
	m = omcid_place_map();
	expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, pass, 16),
	       "local: tvlan alone -> the LOCAL ME 171's untagged row passes (no PVID: untagged frames cross as before)");
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 1 && strstr(m->tr_st[0].why, "bp:0x1102") &&
	       strstr(svc_doc_now(), "\"placed\":true,\"why\":\"in force; service bp:0x1102 carries VLAN 47 to the OLT\","
				     "\"reason\":\"in_force\",\"carried\":\"yes\""),
	       "local: tvlan 6:47 in force, carried by bp:0x1102 (its filter takes 47), reason in_force");
	expect(strstr(svc_doc_now(), "\"mgmt_placed\":null,\"mgmt_why\":null,\"mgmt_reason\":null,\"refused\":[]") != NULL,
	       "local: no management VLAN -> mgmt_placed / mgmt_why / mgmt_reason null, nothing refused");
	/* a second compile with the same intent (an OLT burst, a reload): still in force — the module's own LOCAL ME 171 of the
	 * first compile holds the LAN's VLAN slot and must not read as the OLT's */
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 1 && m->nconf == 0 &&
	       omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, pass, 16),
	       "local: compiled again -> still in force, no conflict (its own LOCAL ME 171 holds the slot)");
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->nconf == 0, "local: and a third time");
	/* mutant: the filter lacks 47 -> in force, carried no */
	w995_line(f472007 + 1, 1, NULL);
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 0 && strstr(m->tr_st[0].why, "no service of the OLT carries VLAN 47") &&
	       strstr(svc_doc_now(), "\"reason\":\"not_carried\",\"carried\":\"no\""),
	       "local mutant: the only ANI filter {2007} lacks 47 -> carried no, reason not_carried");
	/* B: a PVID too -> its row replaces the untagged default (the PVID rule applies), and is judged on its own VID */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	vi_row_untag(2007, row);
	expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, row, 16),
	       "local: PVID 2007 set -> the untagged row is the PVID's (tag 2007)");
	expect(m->untag_placed && m->untag_st.carried == 0 && (m->tr_placed & 1u) && m->tr_st[0].carried == 1,
	       "local: PVID 2007 in force but no filter takes 2007 (carried no); tvlan 6:47 carried");
	w995_line(f472007, 2, NULL);
	(void)compile(&in);
	expect(m->untag_placed && m->untag_st.carried == 1, "local mutant: the filter {47, 2007} -> the PVID carried");
	/*@ C: two pairs with the same router VLAN: the later one is in force, the earlier one says so */
	w995_line(f472007, 2, NULL);
	(void)omcid_svc_intent_parse(NULL, "6:47,6:2007", NULL, &in);
	(void)compile(&in);
	expect(!(m->tr_placed & 1u) && (m->tr_placed & 2u) && m->tr_st[0].carried == -1 && strstr(m->tr_st[0].why, "pair 2") &&
	       m->tr_st[1].carried == 1 && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, OMCID_PL_R_PAIR_REPLACED),
	       "local: 6:47 then 6:2007 -> pair 1 not in force (pair 2 replaces it, reason pair_replaced), pair 2 carried");
	/*@ D: the OLT runs P's VLAN operation with ME 78 -> TASKS #730 (2): both merged into its table, in force, judged as any */
	w995_line(f47, 1, NULL);
	expect(me78(0x0101, 0, 0, 0, 10, 0x0101) == 0, "local: ME 78 at P (association 10 -> PPTP 0x0101)");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->untag_st.carried == 0 && m->tr_st[0].carried == 1 &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE) && !strcmp(m->untag_st.reason, OMCID_PL_R_NOT_CARRIED),
	       "local: ME 78 at P -> PVID and pair merged into its table: in force, 6:47 carried, 2007 not (no filter takes it)");
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_EGRESS) == 1 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_INGRESS) == 1,
	       "local: the ME 78's modes are 0 / 0 (it programs no set): the LAN port's sets enabled for the owner's rows");
	/* E: no bridge yet -> waiting */
	fix(false);
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	(void)compile(&in);
	expect(!(m->tr_placed & 1u) && strstr(m->tr_st[0].why, "waiting") && !m->mgmt_placed && strstr(m->mgmt_st.why, "waiting") &&
	       strstr(svc_doc_now(), "\"mgmt_placed\":false,\"mgmt_why\":\"waiting:") &&
	       strstr(svc_doc_now(), "\"reason\":\"no_bridge\"") && strstr(svc_doc_now(), "\"mgmt_reason\":\"no_bridge\""),
	       "local: no bridge -> both waiting, said, reason no_bridge");
	/* F: the management VLAN placed: carried / not carried in plain words */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(m->mgmt_placed && m->mgmt_delivered == 0 && strstr(m->mgmt_st.why, "no service of the OLT carries VLAN 4015"),
	       "local: mgmt 4015 in force, the filter {47} lacks it -> why says so");
	expect(strstr(svc_doc_now(), "\"mgmt_reason\":\"not_carried\"") != NULL, "local: ... mgmt_reason not_carried");
	w995_line(f474015, 2, NULL);
	(void)compile(&in);
	expect(m->mgmt_placed && m->mgmt_delivered == 1 && strstr(m->mgmt_st.why, "in force; a port towards the OLT") &&
	       strstr(svc_doc_now(), "\"mgmt_placed\":true,\"mgmt_why\":\"in force;") &&
	       strstr(svc_doc_now(), "\"mgmt_reason\":\"in_force\""), "local mutant: {47, 4015} -> carried, said, mgmt_reason in_force");
	/* G: the parse's refusals reach the document: a 17th pair (the first 16 kept), a bad PVID, a bad management VLAN */
	many[0] = 0;
	for (u32 i = 1; i <= 17; i++)
		snprintf(many + strlen(many), sizeof many - strlen(many), "%s%u:%u", i > 1 ? "," : "", (unsigned)i, (unsigned)(i + 100u));
	expect(omcid_svc_intent_parse("x1", many, "0", &in) < 0 && in.n_tr == 16 && in.n_ref == 3 &&
	       !strcmp(in.ref[1].opt, "tvlan") && !strcmp(in.ref[1].text, "17:117") && strstr(in.ref[1].why, "more than 16") &&
	       !strcmp(in.ref[0].opt, "uvlan") && !strcmp(in.ref[2].opt, "mgmt_vlan"),
	       "local: 17 pairs -> 16 kept, the 17th refused and said; PVID 'x1' and management VLAN 0 refused and said");
	w995_line(f47, 1, NULL);
	(void)compile(&in);
	expect(strstr(svc_doc_now(), "\"refused\":[{\"option\":\"uvlan\",\"text\":\"x1\"") &&
	       strstr(svc_doc_now(), "{\"option\":\"tvlan\",\"text\":\"17:117\",\"why\":\"more than 16 pairs"),
	       "local: refused[] in the document");
	(void)omcid_svc_intent_parse(NULL, "6:47", NULL, &in);
	(void)compile(&in);
	svc_doc_write("local_state.json", svc_doc_now());
}
OMCID_UTEST(t_place_local_state);

/*@ TASKS #730 (W1147): the Huawei OLTs' ME 78 — DATA: Laz's r677 consent report (tester_logs/2026-11-06_r677_laz
 * run-omci_trace:730-735) Create ME 78 0x0101 US mode 15, TCI 1, DS mode 15, association 0, pointer 0; Micallan's r674 and Laz's
 * r674 recordings the same bytes; thaad's r674 Create masked, answered 3 (parameter error) there. Modes G.988 9.3.12 does not
 * define: the class refuses it (attribute 1 in 0..2, 3 in 0..1, stock2's value table), the default policy answers it done and
 * STORES it (the OLT reads back what it set), the driver hears nothing — the router port's VLAN handling slot stays free and the
 * owner's PVID and pair are placed. A G.988-valid ME 78 at the same point (the corpus replay's zero body: modes "as is",
 * association 0 = the PPTP of its own id) IS realised and holds the slot: the owner's settings stay not in force,
 * reason lan_slot_held — today's behaviour, unchanged (the owner over a real ME 78 is TASKS #730's open design) */
static void t_place_me78_undefined_modes(void)
{
	struct omcid_intent in;
	const struct omcid_pl_map *m = omcid_place_map();
	u16 f47[1] = { 47 }, f472007[2] = { 47, 2007 };
	u8 v[2];
	u32 n0, key = 0;
	w995_line(f472007, 2, NULL);
	n0 = g_issued;
	expect(me78(0x0101, 15, 1, 15, 0, 0) == 0, "me78 undefined: the Huawei OLT's ME 78 (modes 15 / 15) answered done");
	expect(g_issued == n0 && !mib_me_find(&M, 78, 0x0101) && omcid_accept_kind(78, 0x0101, NULL) == 1,
	       "me78 undefined: stored only — not in the MIB, no driver request");
	expect(olt_get(78, 0x0101, 1, v, 1) == 0 && v[0] == 15 && olt_get(78, 0x0101, 3, v, 1) == 0 && v[0] == 15 &&
	       olt_get(78, 0x0101, 2, v, 2) == 0 && v[0] == 0 && v[1] == 1,
	       "me78 undefined: the OLT reads back what it set (US 15, TCI 1, DS 15)");
	expect(!omcid_ev_lan_held(0, &key), "me78 undefined: LAN 0's VLAN handling slot is free");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->untag_st.carried == 1 && m->tr_st[0].carried == 1 &&
	       !strcmp(m->untag_st.reason, OMCID_PL_R_IN_FORCE) && !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE) &&
	       omcid_ev_lan_held(0, &key) && key / 65536u == 171u && omcid_overlay_is_local(171, (u16)(key % 65536u)),
	       "me78 undefined: uvlan 2007 + tvlan 6:47 placed and carried; the slot is the module's own LOCAL ME 171's");
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->nconf == 0, "me78 undefined: compiled again -> still in force");
	/*@ the same point with a G.988-valid ME 78: realised, it holds the slot -> TASKS #730 (2): the owner's settings join its
	 * table (association 0, G.988's implicit one: the slot it holds says it runs P) */
	w995_line(f47, 1, NULL);
	n0 = g_issued;
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0 && mib_me_find(&M, 78, 0x0101) && g_issued > n0 &&
	       omcid_ev_lan_held(0, &key) && key / 65536u == 78u,
	       "me78 valid: the zero body (modes as is, association 0) made and realised: it holds LAN 0's slot");
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && omcid_ev_lan_held(0, &key) && key / 65536u == 78u &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE), "me78 valid: uvlan / tvlan merged into its table, in force");
	/*@ a slot key whose ME is no longer in the MIB (a refused ME 78 of the OLT's leaves its key: Micallan 10-28) -> no table to
	 * merge into: not in force, reason lan_slot_held */
	expect(olt(OMCI_ACT_DELETE, 78, 0x0101, NULL, 0) == 0, "me78 valid: the OLT deletes it");
	expect(omci_api_vlan_tagging_operation_conf_data_update(&C, 0x0303, 0, 0, 0, 3, 0x0101) == 0 && omcid_ev_lan_held(0, &key) &&
	       key == 0x004e0303u && !mib_me_find(&M, 78, 0x0303), "me78 valid: LAN 0's slot held by the key of a ME 78 the MIB lacks");
	(void)compile(&in);
	expect(!m->untag_placed && !(m->tr_placed & 1u) && !strcmp(m->untag_st.reason, OMCID_PL_R_LAN_SLOT_HELD) &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_LAN_SLOT_HELD) && strstr(m->untag_st.why, "already taken by ME 78 0x0303") &&
	       strstr(svc_doc_now(), "\"placed\":false,\"why\":\"not in force: the VLAN handling of the router's port (LAN 0) is "
				     "already taken by ME 78 0x0303 of the OLT's\",\"reason\":\"lan_slot_held\",\"carried\":null"),
	       "me78 valid: its key left without its ME -> uvlan / tvlan not in force, reason lan_slot_held");
}
OMCID_UTEST(t_place_me78_undefined_modes);

/*@ TASKS #730 (2) (W1160) OMCID-FIX(me78 merge): ONE table for a router port the OLT runs with a real ME 78 (US mode 1 TCI 100 =
 * every frame tagged 100, DS mode 1 = the tag stripped). Properties, not encodings: the merged sets END with the ME 78's own
 * rules byte for byte (as its handler makes them alone), the owner's rules come FIRST (tvlan 6:47's router VID 6 in a head rule's
 * outer filter), the LAN port's sets are those entries; an OLT Set of the ME 78 rebuilds the same table (the owner's rows off
 * and back: never ORed into by stock2's builders); the choice taken away leaves the ME 78's rules alone. Mutants: no merge
 * named -> the ME 78 alone (cli_mutants me78_merge_*) */
static void ev_rules(u32 idx, u16 *num, u32 rule[][2], u32 treat[][2])
{
	u32 w[2];
	memcpy(num, g_ev[idx] + 16u + 1024u, 2);
	for (u32 i = 0; i < OMCID_EXT_VLAN_RULES; i++) {
		memcpy(w, g_ev[idx] + 16u + i * 8u, 8);
		rule[i][0] = w[0];
		rule[i][1] = w[1];
		memcpy(w, g_ev[idx] + 16u + 512u + i * 8u, 8);
		treat[i][0] = w[0];
		treat[i][1] = w[1];
	}
}

static void t_place_me78_merge(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	u16 f47[2] = { 47, 100 };
	static u32 r0[64][2], t0[64][2], r1[64][2], t1[64][2], d0r[64][2], d0t[64][2];
	u16 n0, n1, d0;
	u32 us = 0, ds = 0, nr = 0;
	int rc = -1;
	bool head6 = false;
	memset(&none, 0, sizeof none);
	w995_line(f47, 2, NULL);
	expect(me78(0x0101, 1, 100, 1, 10, 0x0101) == 0, "me78 merge: the OLT's ME 78 (tag 100 up, strip down) on P");
	(void)compile(&none);
	expect(omci_api_ext_vlan_idx_get(&C, 0x004e0101u, 0, &us) == 0 && omci_api_ext_vlan_idx_get(&C, 0x004e0101u, 1, &ds) == 0,
	       "me78 merge: its US and DS sets");
	ev_rules(us, &n0, r0, t0);
	ev_rules(ds, &d0, d0r, d0t);
	expect(n0 == 1 && d0 == 3 && !omcid_me78_merged(0x0101, &nr, &rc), "me78 merge: alone, its own 1 / 3 rules, no merge");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	ev_rules(us, &n1, r1, t1);
	expect(omcid_me78_merged(0x0101, &nr, &rc) && rc == 0 && nr == 2 && n1 > n0 &&
	       !memcmp(r1[n1 - n0], r0[0], 8) && !memcmp(t1[n1 - n0], t0[0], 8),
	       "me78 merge: the US set ends with the ME 78's own rule, byte for byte, the owner's rules before it");
	for (u32 i = 0; i < (u32)(n1 - n0); i++)
		head6 |= ((r1[i][0] >> 13) & 0xfffu) == 6u && ((r1[i][0] >> 12) & 1u);
	expect(head6, "me78 merge: a head rule filters the router's VLAN 6 (tvlan 6:47)");
	{
		u16 dn;
		static u32 dr[64][2], dt[64][2];
		ev_rules(ds, &dn, dr, dt);
		expect(dn > d0 && !memcmp(dr[dn - d0], d0r[0], 8 * 3) && !memcmp(dt[dn - d0], d0t[0], 8 * 3),
		       "me78 merge: the DS set ends with the ME 78's three strip rules, the owner's inverse rows before them");
	}
	expect(m->untag_placed && (m->tr_placed & 1u) && !mib_me_find(&M, 171, OMCID_OV_LOCAL_LO),
	       "me78 merge: uvlan and tvlan in force, no ME 171 of the module's");
	{
		const struct omcid_pl_svc *s = svc_by(0x1102);
		bool p6 = false;
		for (u8 k = 0; s && k < s->nus; k++)
			p6 |= s->us[k].router_vid == 6 && s->us[k].olt_vid == 47;
		expect(s && p6 && !strcmp(s->decision, "owner_override"), "me78 merge: the service's pair 6 -> 47, the owner's");
	}
	/* an OLT Set of the ME 78 (its TCI 100 -> 200): the owner's head rules as they were, the ME 78's own rule rebuilt (stock2's
	 * builders OR into rules 0..n-1: the owner's rows must be off the head while they run) */
	{
		u8 c[4] = { 0x40, 0, 0, 200 };   /* attr 2 := TCI 200 */
		u16 n2;
		static u32 r2[64][2], t2[64][2];
		expect(olt(OMCI_ACT_SET, 78, 0x0101, c, 4) == 0, "me78 merge: the OLT sets its ME 78's TCI to 200");
		ev_rules(us, &n2, r2, t2);
		expect(n2 == n1 && !memcmp(r2, r1, 8u * (u32)(n1 - n0)) && !memcmp(t2, t1, 8u * (u32)(n1 - n0)) &&
		       ((t2[n1 - n0][1] >> 4) & 0xfffu) == 200u && !memcmp(r2[n1 - n0], r0[0], 8),
		       "me78 merge: after the OLT's Set the owner's rules are as they were, the ME 78's rule tags 200");
	}
	/* the choice taken away: the ME 78's rules alone again */
	(void)compile(&none);
	{
		u16 n3;
		static u32 r3[64][2], t3[64][2];
		ev_rules(us, &n3, r3, t3);
		expect(n3 == n0 && ((t3[0][1] >> 4) & 0xfffu) == 200u && !omcid_me78_merged(0x0101, &nr, &rc),
		       "me78 merge mutant: unset -> the ME 78's own rule alone, no merge");
	}
}
OMCID_UTEST(t_place_me78_merge);

/*@ ============================================================ W1035: the r671 review of the overlay (W1030 F1-F4, F6) */
/* one of P's rows on MEO's R6 line: VID `vid` (inner priority 8, TPID 5) -> 724 with priority from the inner tag, padding pad */
static void r6_row_vid(u16 vid, u8 pad, u8 row[16])
{
	u32 w = 0x80000000u | ((u32)vid << 15) | (5u << 12);
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", row);
	row[4] = (u8)(w >> 24);
	row[5] = (u8)(w >> 16);
	row[6] = (u8)(w >> 8);
	row[7] = (u8)w;
	row[8] = (u8)(0x40 | ((pad >> 4) & 0x3f));
	row[9] = (u8)(((pad & 0xf) << 4) | 0x0f);
}

static bool f84_has(u16 inst, u16 vid)
{
	const struct me *f = mib_me_find(&M, 84, inst);
	for (u8 i = 0; f && i < f->data[25] && i < 12; i++)
		if ((get_be16(f->data + 2 * i) & 0x0fff) == vid)
			return true;
	return false;
}

/* the LOCAL ME 171s with association 1 on mapper `pm`: how many, the first one's id in *id */
static u32 r6_locals_on(u16 pm, u16 *id)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		const struct me *ev = e->op == OMCID_OV_LOCAL && e->cls == 171 ? mib_me_find(&M, 171, e->inst) : NULL;
		if (ev && ev->data[0] == 1 && get_be16(ev->data + 24) == pm) {
			if (!n && id)
				*id = e->inst;
			n++;
		}
	}
	return n;
}

/* F1: two of P's rows name ONE port (VID 10 -> 724 and VID 11 -> 724, padding 2): the port's filter admits both kept VIDs and
 * ONE LOCAL ME 171 on its mapper translates both; a second compile writes nothing. Before the fix the filter list was built from
 * the OLT's alone for each row (the port admitted VID 11 only) and each row had its own LOCAL ME 171 on the mapper (the GEM
 * ports bound to the second, whose DISCARD defaults dropped VID 10) */
static void t_place_r6_one_port(void)
{
	struct omcid_intent none;
	struct omcid_ev_rowinfo ri;
	u8 row10[16], row11[16], v[24];
	u16 id = 0;
	u32 n0;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	r6_row_vid(11, 2, row11);
	expect(ev_row(0x0101, row11) == 0, "w1035 r6: P's second row, VID 11 -> 724, padding 2");
	expect(compile(&none) > 0, "w1035 r6: compiled");
	expect(f84_has(0x1102, 10) && f84_has(0x1102, 11) && f84_has(0x1102, 724) && mib_me_find(&M, 84, 0x1102)->data[25] == 3,
	       "w1035 r6: the port's filter admits 10, 11 and the OLT's 724 (count 3)");
	expect(r6_locals_on(0x1102, &id) == 1, "w1035 r6: ONE LOCAL ME 171 on the port's mapper");
	expect(ov_find(OMCID_OV_LOCAL, 171, id, 0) &&
	       !strcmp(ov_find(OMCID_OV_LOCAL, 171, id, 0)->note, "association 1 on p-mapper 0x1102: 2 translations, DISCARD defaults"),
	       "w1035 r6: ... its note counts both translations");
	r6_row_vid(10, 2, row10);
	expect(omcid_ev_row_find(id, row10, &ri) && !memcmp(ri.data, row10, 16) && omcid_ev_row_find(id, row11, &ri) &&
	       !memcmp(ri.data, row11, 16), "w1035 r6: ... translating both rows");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 r6: the OLT reads its own filter {724}");
	n0 = g_issued;
	expect(compile(&none) > 0 && g_issued == n0, "w1035 r6: compiling again issues no driver request");
	/* mutant: the two rows on different ports (MEO's own shape) -> one LOCAL per mapper, each filter its row's VID */
	r6_line(2, true);
	r6_row_vid(11, 3, row11);
	(void)ev_row(0x0101, row11);
	(void)compile(&none);
	expect(r6_locals_on(0x1102, NULL) == 1 && r6_locals_on(0x1103, NULL) == 1 && f84_has(0x1102, 10) && !f84_has(0x1102, 11) &&
	       f84_has(0x1103, 11) && !f84_has(0x1103, 10), "w1035 r6 mutant: rows on two ports -> a LOCAL and a VID each");
}
OMCID_UTEST(t_place_r6_one_port);

/* the identity of a LOCAL instance: the OLT adds a row that sorts before P's R6 rows (their indices move up): each LOCAL ME 171
 * keeps its id and its mapper — the id came from the row's index, so a row's LOCAL took the id of the next row's (bound to the
 * other mapper: its create skipped, the translation landed on the wrong GEM ports) */
static void t_place_r6_ids_follow_mapper(void)
{
	struct omcid_intent none;
	u8 row[16];
	u16 a = 0, b = 0, a2 = 0, b2 = 0;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	r6_row_vid(12, 3, row);
	expect(ev_row(0x0101, row) == 0, "w1035 ids: P's row VID 12 -> 724 on port 3");
	(void)compile(&none);
	expect(r6_locals_on(0x1102, &a) == 1 && r6_locals_on(0x1103, &b) == 1 && a != b, "w1035 ids: a LOCAL per mapper");
	r6_row_vid(5, 0, row);   /* VID 5: sorts before both; padding 0 (not R6's) */
	expect(ev_row(0x0101, row) == 0, "w1035 ids: the OLT adds a row VID 5 (no padding)");
	(void)compile(&none);
	expect(r6_locals_on(0x1102, &a2) == 1 && r6_locals_on(0x1103, &b2) == 1, "w1035 ids: still one LOCAL on each mapper");
	expect(a2 == a && b2 == b, "w1035 ids: ... each with the id it had");
	{
		struct omcid_ev_rowinfo ri;
		u8 r10[16], r12[16];
		r6_row_vid(10, 2, r10);
		r6_row_vid(12, 3, r12);
		expect(omcid_ev_row_find(a2, r10, &ri) && !omcid_ev_row_find(a2, r12, &ri) && omcid_ev_row_find(b2, r12, &ri) &&
		       !omcid_ev_row_find(b2, r10, &ri), "w1035 ids: each mapper's LOCAL translates its own port's row only");
		/* the OLT deletes port 2's row: port 3's LOCAL keeps its id and its mapper, port 2's goes */
		{
			static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
			u8 del[16];
			memcpy(del, r10, 8);
			memcpy(del + 8, d8, 8);
			expect(ev_row(0x0101, del) == 0, "w1035 ids: the OLT deletes its VID 10 row");
			(void)compile(&none);
			expect(r6_locals_on(0x1102, NULL) == 0 && r6_locals_on(0x1103, &b2) == 1 && b2 == b &&
			       omcid_ev_row_find(b2, r12, &ri), "w1035 ids: port 3's LOCAL stays itself, port 2's is gone");
		}
	}
}
OMCID_UTEST(t_place_r6_ids_follow_mapper);


/* F2: the driver refuses a re-write of attributes in force (the OLT moved P's row from VID 10 to 12; the filter write fails):
 * what the OLT reads stays its own (Get, upload, the next compile's view) and the entries stay in force with what me->data
 * holds, so the next compile writes again; the same for a refused undo. Before the fix the refused entries were dropped with
 * their shadows: the OLT read {10, 724} with count 1, and after the next compile {10, 724, 0} for good */
static void t_place_overlay_refused(void)
{
	static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	struct omcid_intent none;
	u8 row[16], del[16], v[24], n = 0;
	const struct omcid_ov *e;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	expect(compile(&none) > 0 && f84_has(0x1102, 10), "w1035 refused: R6 in force, the port admits {10, 724}");
	r6_row_vid(10, 2, row);
	memcpy(del, row, 8);
	memcpy(del + 8, d8, 8);
	expect(ev_row(0x0101, del) == 0, "w1035 refused: the OLT deletes its VID 10 row");
	r6_row_vid(12, 2, row);
	expect(ev_row(0x0101, row) == 0, "w1035 refused: ... and adds VID 12 -> 724 (ME 84 untouched)");
	g_fail_tf = true;
	expect(compile(&none) < 0, "w1035 refused: the compile's filter write is refused");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 refused: the OLT's Get of the list answers its own {724}");
	expect(olt_get(84, 0x1102, 3, &n, 1) == 0 && n == 1, "w1035 refused: ... and its own count 1");
	e = ov_find(OMCID_OV_ATTR, 84, 0x1102, 1);
	expect(e && get_be16(e->val) == 10 && f84_has(0x1102, 10), "w1035 refused: the list in force ({10, 724}) is listed");
	{
		bool leak = false;
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			if (mib_copy_at(&M, i)->class_id == 84 && mib_copy_at(&M, i)->instance == 0x1102)
				leak = leak || get_be16(mib_copy_at(&M, i)->values) != 724;
		expect(!leak, "w1035 refused: the MIB upload carries the OLT's list");
	}
	g_fail_tf = false;
	expect(compile(&none) > 0 && f84_has(0x1102, 12) && !f84_has(0x1102, 10), "w1035 refused: the next compile writes {12, 724}");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 refused: the OLT still reads {724}");
	/* a refused UNDO: the OLT deletes its VID 12 row (R6 no longer needed); the shadow write back is refused */
	memcpy(del, row, 8);
	(void)ev_row(0x0101, del);
	g_fail_tf = true;
	(void)compile(&none);
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0 && f84_has(0x1102, 12),
	       "w1035 refused undo: me->data keeps {12, 724}, the OLT reads {724}");
	expect(ov_find(OMCID_OV_ATTR, 84, 0x1102, 1) != NULL, "w1035 refused undo: the entry stays in force");
	g_fail_tf = false;
	(void)compile(&none);
	expect(!ov_find(OMCID_OV_ATTR, 84, 0x1102, 1) && !f84_has(0x1102, 12) && f84_has(0x1102, 724),
	       "w1035 refused undo: the next compile undoes it");
}
OMCID_UTEST(t_place_overlay_refused);

/* F3: the OLT creates the id of the LOCAL management port: ours goes with its ME 84 (they share the id), the OLT's own ME 84 of
 * that id is created, and the next compile puts the management port at another id. A ME 84 Create at the id of the LOCAL port
 * at P (R3, no ME 84 of ours) answers as stock2's with no such port (3); a Create of a class the OLT cannot create leaves ours */
static void t_place_yield_family(void)
{
	struct omcid_intent in;
	u16 f100 = 100, id;
	u8 v[24];
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "w1035 yield: the port at P");
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	expect(compile(&in) > 0 && omcid_overlay_is_local(47, 0xF001) && omcid_overlay_is_local(84, 0xF001),
	       "w1035 yield: mgmt_vlan's LOCAL port 0xF001 and its ME 84");
	expect(olt(OMCI_ACT_CREATE, 79, 0xF001, NULL, 0) != OMCI_MR_OK && mib_me_find(&M, 47, 0xF001) &&
	       omcid_overlay_is_local(47, 0xF001), "w1035 yield: a Create of ME 79 (not the OLT's to create) leaves ours");
	expect(port(0xF001, 1, 7, 5, 0x0105) == 0, "w1035 yield: the OLT's Create of ME 47 0xF001");
	expect(!mib_me_find(&M, 84, 0xF001) && !omcid_overlay_is_local(84, 0xF001), "w1035 yield: our ME 84 went with our port");
	memset(v, 0xff, 24);
	expect(olt_get(84, 0xF001, 1, v, 24) == OMCI_MR_OK && v[0] == 0 && v[1] == 0,
	       "w1035 yield: the OLT's Get of ME 84 0xF001: none of ours (W1079: answered as a never-created one, no VID)");
	expect(filter84(0xF001, &f100, 1, 0x10) == 0 && f84_has(0xF001, 100), "w1035 yield: the OLT's own ME 84 0xF001 is created");
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_placed && !omcid_overlay_is_local(47, 0xF001) && mib_me_find(&M, 47, 0xF002) &&
	       omcid_overlay_is_local(84, 0xF002) && f84_has(0xF001, 100) && get_be16(mib_me_find(&M, 84, 0xF002)->data) == 4015,
	       "w1035 yield: the next compile puts the management port at 0xF002; the OLT's ME 84 0xF001 is its own");
	/* R3's LOCAL port at P (no ME 84 of ours): the OLT's ME 84 Create at its id answers as with no such port */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)port(0x0101, 1, 1, 5, 0x0105);
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	id = omcid_place_map()->lan_port;
	expect(omcid_place_map()->lan_rule == 3 && omcid_overlay_is_local(47, id), "w1035 yield: R3's LOCAL port");
	/*@ (stock2's answer 3, no ME 47 — the default policy answers it done and stores it, TASKS #689: nothing is made) */
	expect(filter84(id, &f100, 1, 0x10) == OMCI_MR_OK && !mib_me_find(&M, 84, id) && !mib_me_find(&M, 47, id) &&
	       omcid_accept_kind(84, id, NULL) == 1,
	       "w1035 yield: the OLT's ME 84 Create at its id: ours went, the class refuses it (no ME 47), stored only");
}
OMCID_UTEST(t_place_yield_family);

/* F3 (the same compile): with the OLT holding a LOCAL role's id, the next free id goes to ONE role — the router point's ext-VLAN
 * and the management one each get their own ME 171 (both took 0xF001), R3's port and the management port their own ME 47 (the
 * management VLAN was refused for "no free LOCAL id") */
static void t_place_local_id_unique(void)
{
	struct omcid_intent in;
	const struct me *p171, *m171;
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "w1035 ids: the port at P");
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0x1102, 1, 2, 5, 0x0105) == 0, "w1035 ids: an ANI port");
	expect(ev171(0xF000, 0, 0x1102) == 0, "w1035 ids: the OLT's ME 171 0xF000 on the ANI port");
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	(void)compile(&in);
	p171 = mib_me_find(&M, 171, 0xF001);
	m171 = mib_me_find(&M, 171, 0xF002);
	expect(p171 && omcid_overlay_is_local(171, 0xF001) && p171->data[0] == 2 && get_be16(p171->data + 24) == 0x0101,
	       "w1035 ids: the router point's LOCAL ME 171 at 0xF001 (association 2 -> PPTP 0x0101)");
	expect(m171 && omcid_overlay_is_local(171, 0xF002) && m171->data[0] == 3, "w1035 ids: the management one at 0xF002 (3)");
	expect(omcid_place_map()->mgmt_placed && (omcid_place_map()->tr_placed & 1u), "w1035 ids: both in force");
	/* the translation cleared: the management ext-VLAN keeps its id (the router point's goes) */
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(!mib_me_find(&M, 171, 0xF001) && mib_me_find(&M, 171, 0xF002) && mib_me_find(&M, 171, 0xF002)->data[0] == 3,
	       "w1035 ids: tvlan cleared -> the management ME 171 stays at 0xF002, the router point's is gone");
	/* ME 47: the OLT's ANI port at 0xF000, no UNI-side port -> R3 at 0xF001, the management port at 0xF002 */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0xF000, 1, 1, 5, 0x0105) == 0, "w1035 ids: the OLT's only port, at 0xF000");
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(omcid_place_map()->lan_rule == 3 && omcid_place_map()->lan_port == 0xF001 && omcid_place_map()->mgmt_placed &&
	       mib_me_find(&M, 47, 0xF002) && mib_me_find(&M, 47, 0xF002)->data[3] == 4,
	       "w1035 ids: R3's port at 0xF001, the management port (TP 4) at 0xF002");
}
OMCID_UTEST(t_place_local_id_unique);

/*@ F4: on a Huawei OLT (REPLACE: its own rows to the head) uvlan over the OLT's untagged default row, then cleared: the OLT's
 * table reads back as it wrote it while uvlan is in force and after (the overlay row takes the default's place and flag), and
 * an OLT delete of the untagged key still leaves the default (a default row is never deleted, stock2 @0x415aee). Before the
 * fix the overlay row went to the head as a non-default and its undo put the default back there, no longer a default */
static void t_place_hwtc_rows(void)
{
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' };
	static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	struct omcid_intent in;
	u8 row[16], del[16], before[8][16], now[8][16];
	u32 nb, nn;
	fix(true);
	omcid_test_olt_row(&M, (const char *)hwtc, NULL);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0 && ev171(0x5901, 10, 0x0e01) == 0, "w1035 hwtc: the OLT's port and ME 171 at P");
	hexrow("f8 00 00 00 f8 00 00 01 00 0f 80 00 00 00 03 20", row);   /* untagged IPv4 -> VID 100 */
	expect(ev_row(0x5901, row) == 0, "w1035 hwtc: the OLT's untagged-IPv4 row (at the head)");
	nb = omcid_ev_olt_rows(0x5901, before, 8);
	expect(nb == 4 && !memcmp(before[0], row, 16), "w1035 hwtc: 4 rows, the OLT's first, its 3 defaults after");
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) > 0, "w1035 hwtc: uvlan in force");
	nn = omcid_ev_olt_rows(0x5901, now, 8);
	expect(nn == nb && !memcmp(now, before, nb * 16u), "w1035 hwtc: the OLT reads its table in its order while uvlan is in force");
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	nn = omcid_ev_olt_rows(0x5901, now, 8);
	expect(nn == nb && !memcmp(now, before, nb * 16u) && omcid_overlay_count() == 0, "w1035 hwtc: uvlan cleared: the table as before");
	memcpy(del, "\xf8\0\0\0\xf8\0\0\0", 8);
	memcpy(del + 8, d8, 8);
	(void)ev_row(0x5901, del);
	expect(omcid_ev_olt_rows(0x5901, now, 8) == 4, "w1035 hwtc: the OLT's delete of the untagged key leaves its default row");
}
OMCID_UTEST(t_place_hwtc_rows);

/* F6: an OLT Set naming an attribute the overlay overrides runs on the OLT's image (R2's port re-pointed to the VEIP; the OLT
 * re-sends attr 4 alone, its own PPTP pointer: stock2 answers 0 — ours refused it, the update seeing the overlay's TP type 11
 * with the OLT's pointer); the overrides wait for the compile. A Set naming none runs on the effective image (the port stays at P) */
static void t_place_set_olt_view(void)
{
	struct omcid_intent none;
	struct me *bp;
	u8 c[5], v[2];
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R2 re-points it) */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	expect(port(0x5901, 1, 1, 1, 0x0101) == 0 && compile(&none) > 0, "w1035 set: R2 in force (port at P)");
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp && bp->data[3] == 11, "w1035 set: the handlers see TP type 11");
	set_be16(c, 0x0008);
	c[2] = 4;
	expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 3) == 0 && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01,
	       "w1035 set: a Set of attr 13 (not overridden) runs on the effective image: the port stays at P");
	set_be16(c, 0x1000);
	set_be16(c + 2, 0x0101);
	expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 4) == 0, "w1035 set: the OLT re-sends attr 4 alone (its own pointer): 0, as stock2");
	expect(bp->data[3] == 1 && get_be16(bp->data + 4) == 0x0101, "w1035 set: ... the OLT's values in force until the compile");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "w1035 set: the OLT reads its TP type 1");
	expect(compile(&none) >= 0 && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01, "w1035 set: the compile re-applies R2");
	expect(olt_get(47, 0x5901, 4, v, 2) == 0 && get_be16(v) == 0x0101, "w1035 set: ... and the OLT reads its own pointer");
}
OMCID_UTEST(t_place_set_olt_view);

/* F6: R4's candidate is R2's: a ME 171 on a bridge port whose PPTP the module lacks stays where the OLT put it. Mutant: the
 * module has that PPTP -> re-pointed to P */
static void t_place_r4_absent_uni(void)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	for (int have = 0; have < 2; have++) {
		fix(true);
		bridge(1);
		if (have) {
			(void)mib_me_create(&M, 11, 0x0102, NULL);
			(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0102, 1);
		}
		expect(port(0x0102, 1, 1, 1, 0x0102) == 0, "w1035 r4: a port on PPTP 0x0102");
		expect(ev171(0x0102, 0, 0x0102) == 0, "w1035 r4: the OLT's ME 171 on it (association 0)");
		(void)compile(&none);
		if (!have)
			expect(!ov_find(OMCID_OV_ATTR, 171, 0x0102, 1) && !ov_find(OMCID_OV_ATTR, 171, 0x0102, 7),
			       "w1035 r4: PPTP 0x0102 absent -> the ME 171 is not re-pointed");
		else
			expect(ov_find(OMCID_OV_ATTR, 171, 0x0102, 1) && ov_find(OMCID_OV_ATTR, 171, 0x0102, 7),
			       "w1035 r4 mutant: the module has PPTP 0x0102 -> re-pointed to P");
	}
}
OMCID_UTEST(t_place_r4_absent_uni);

/* F6: the Service Map's document with every bound of the model filled (24 services of 8 GEM ports, 8 VIDs each way, every text
 * at its length, 16 T-CONTs, 8 conflicts / unknowns, 16 translation pairs, a full overlay store) fits the daemon's buffer: the
 * 48 KiB one did not — a map that large was silently not written, its predecessor left standing */
static void t_svc_doc_bound(void)
{
	static char doc[OMCID_SVC_DOC_CAP + 1];
	struct omcid_pl_map *m;
	char note[OMCID_OV_NOTE], one[256];
	u32 n, ov;
	fix(true);
	m = (struct omcid_pl_map *)(uintptr_t)omcid_place_map();   /* the model the compile fills, filled to its bounds */
	memset(m, 0, sizeof *m);
	m->compiled = m->has_p = m->has_lan = true;
	m->mib_gen = m->compiled_ms = 0xffffffffu;
	m->p_cls = m->p_inst = m->lan_bridge = m->lan_port = 0xffff;
	m->lan_rule = 255;
	m->p_src = OMCID_PL_SRC_ROUTED;   /* the router point's why and its plan, at their bounds */ /*@ TASKS #696 */
	memset(m->p_why, 'x', sizeof m->p_why - 1u);
	m->nplan = OMCID_PL_PLAN_MAX;
	for (u32 i = 0; i < OMCID_PL_PLAN_MAX; i++) {
		m->plan[i].port = m->plan[i].bridge = m->plan[i].cls = m->plan[i].inst = 0xffff;
		m->plan[i].services = 255;
	}
	m->nsvc = OMCID_PL_SVC_MAX;
	for (u32 i = 0; i < OMCID_PL_SVC_MAX; i++) {
		struct omcid_pl_svc *s = &m->svc[i];
		s->me47 = s->bridge = s->tp_cls = s->tp_inst = 0xffff;
		s->port_num = 255;
		s->ngem = OMCID_PL_GEMS;
		s->nus = s->nds = OMCID_PL_VIDS;
		s->mc = s->absent_uni = true;
		s->igmp.has_sub = s->igmp.has_prof = true;
		s->igmp.sub = s->igmp.prof_cls = s->igmp.prof_inst = 0xffff;
		s->igmp.version = s->igmp.us_ctrl = s->igmp.ds_ctrl = 255;
		s->igmp.groups = 0xffffffffu;
		for (u32 k = 0; k < OMCID_PL_GEMS; k++) {
			struct omcid_pl_gem *g = &s->gem[k];
			g->id = g->ctp = g->tcont = g->alloc = g->queue = g->q_prio = 0xffff;
			g->dir = 3;
			g->pbits = 0xff;
			g->has_pbits = g->has_tcont = g->has_alloc = g->has_queue = g->has_up = g->has_down = true;
			g->q_weight = 255;
			g->q_policy = 2;
			g->up.cir = g->up.pir = g->down.cir = g->down.pir = 0xffffffffu;
		}
		for (u32 k = 0; k < OMCID_PL_VIDS; k++) {
			s->us[k].router_vid = s->us[k].olt_vid = s->ds[k].router_vid = s->ds[k].olt_vid = 4095;
			s->us[k].pcp = 7;
			s->us[k].ety = 255;
		}
		s->role = "broadcast";
		s->delivered = "unknown";
		memset(s->why, 'x', sizeof s->why - 1u);
		s->rules = 0x1ff;
		/* the three columns at their widest — every us entry keyed on a router priority, the plan's VIDs
		 * and the OLT's pairs full, the longest codes */ /*@ W1090 (TASKS #700) */
		for (u32 k = 0; k < OMCID_PL_VIDS; k++)
			s->us[k].rpcp = 7;
		s->plan.has_point = s->plan.point_present = true;
		s->plan.point_cls = s->plan.point_inst = 0xffff;
		s->plan.nvids = 12;
		for (u32 k = 0; k < 12; k++)
			s->plan.vids[k] = 4095;
		s->plan.nolt = OMCID_PL_VIDS;
		for (u32 k = 0; k < OMCID_PL_VIDS; k++)
			s->plan.olt[k].router_vid = s->plan.olt[k].olt_vid = 4095;
		s->decision = "owner_override";
		s->reason = "duplicate_upstream";
		s->purpose = "management";
		s->purpose_src = "only_service";
		s->r_vid = 4095;
		s->r_pcp = 7;
	}
	m->ut.source = OMCID_PL_UT_OWNER;   /* the untagged member at its widest */ /*@ W1090 */
	m->ut.vid = 4095;
	m->ut.pcp = 7;
	memset(m->ut.why, 'x', sizeof m->ut.why - 1u);
	omcid_ut_reset();
	omcid_svc_line_restarted(NULL);   /* (an armed check; armed_by at its widest, "reregistration") */
	m->untag_placed = m->mgmt_placed = true;
	m->tr_placed = 0xffff;
	m->mgmt_delivered = 1;
	m->intent.has_untag = 1;
	m->intent.untag.to_vid = 4094;
	m->intent.n_tr = OMCID_INTENT_TR_MAX;
	for (u32 i = 0; i < OMCID_INTENT_TR_MAX; i++) {
		m->intent.tr[i].from_vid = m->intent.tr[i].to_vid = 4094;
		m->intent.tr[i].from_pcp = m->intent.tr[i].to_pcp = 7;
		memset(m->tr_st[i].why, 'x', sizeof m->tr_st[i].why - 1u);
		m->tr_st[i].carried = 2;
	}
	memset(m->untag_st.why, 'x', sizeof m->untag_st.why - 1u);
	memset(m->mgmt_st.why, 'x', sizeof m->mgmt_st.why - 1u);
	m->untag_st.carried = m->mgmt_st.carried = 2;
	m->intent.mgmt_vid = 4094;
	m->intent.n_ref = OMCID_INTENT_REF_MAX;
	for (u32 i = 0; i < OMCID_INTENT_REF_MAX; i++) {
		memset(m->intent.ref[i].opt, 'x', sizeof m->intent.ref[i].opt - 1u);
		memset(m->intent.ref[i].text, 'x', sizeof m->intent.ref[i].text - 1u);
		memset(m->intent.ref[i].why, 'x', sizeof m->intent.ref[i].why - 1u);
	}
	m->nconf = OMCID_PL_CONF_MAX;
	for (u32 i = 0; i < OMCID_PL_CONF_MAX; i++) {
		m->conf[i].rule = 255;
		m->conf[i].src = OMCID_PL_BY_MODULE;   /* the longest source word */
		memset(m->conf[i].text, 'x', sizeof m->conf[i].text - 1u);
	}
	m->nunk = OMCID_PL_UNK_MAX;
	for (u32 i = 0; i < OMCID_PL_UNK_MAX; i++) {
		m->unk[i].cls = m->unk[i].inst = 0xffff;
		m->unk[i].raw = 0xffffffffu;
		memset(m->unk[i].field, 'x', sizeof m->unk[i].field - 1u);
	}
	m->ntc = OMCID_PL_TC_MAX;
	for (u32 i = 0; i < OMCID_PL_TC_MAX; i++) {
		m->tc[i].inst = m->tc[i].alloc = 0xffff;
		m->tc[i].ngem = OMCID_PL_GEMS;
		for (u32 k = 0; k < OMCID_PL_GEMS; k++)
			m->tc[i].gems[k] = 0xffff;
	}
	omcid_svc_set_pid(0xffffffffu);
	n = omcid_svc_doc(doc, sizeof doc);
	/* the overlay store's entries, each at its widest (the renderer's members: op, class, inst, attr, rule "R%u" in 4 B, note) */
	memset(note, 'x', sizeof note - 1u);
	note[sizeof note - 1u] = 0;
	ov = (u32)snprintf(one, sizeof one, "{\"op\":\"local\",\"class\":65535,\"inst\":65535,\"attr\":null,\"rule\":\"R25\",\"note\":\"%s\"},",
			   note) * OMCID_OV_MAX;
	/* each service's traffic member with every count at its widest (the model above renders it before any read:
	 * nulls), counted in full on top — an over-estimate */ /*@ TASKS #727 */
	ov += (u32)snprintf(one, sizeof one, "\"traffic\":{\"state\":\"not_seen\",\"reason\":\"no_bridge_port\",\"forwarded\":%llu,"
			    "\"arrived\":%llu,\"since_s\":%u,\"checked_s\":%u,\"channels\":%u},", ~0ull, ~0ull, ~0u, ~0u, ~0u) *
	      OMCID_PL_SVC_MAX;
	SAY("  svc doc bound: the model at its bounds %u B + the overlay and the traffic members at their bounds %u B, buffer %u B\n",
	    (unsigned)n, (unsigned)ov, (unsigned)OMCID_SVC_DOC_CAP);
	expect(n > 0 && n + ov <= OMCID_SVC_DOC_CAP, "w1035 svc doc: the model with every bound filled fits the daemon's buffer");
	expect(n > 49152u, "w1035 svc doc: ... which the 48 KiB buffer did not hold");
	omcid_svc_set_pid(0);
	omcid_place_reset();
}
OMCID_UTEST(t_svc_doc_bound);

/* F6: an OLT that never leaves 1 s of quiet: its reads alone (a frame every 0.5 s) hold the compile back 10 s after its last
 * placement write at most — it waited for good; writes that keep coming (the OLT still provisioning) still hold it back */
static void t_svc_tick_max(void)
{
	u32 t = 100;
	fix(true);
	bridge(1);   /* a write to class 45 */
	omcid_svc_tick(&C, t);
	for (t = 600; t < 30000; t += 500) {   /* the OLT keeps writing: a Set of ME 45 every 0.5 s */
		omcid_svc_olt_frame(45, OMCI_ACT_SET);
		omcid_svc_tick(&C, t);
	}
	expect(!omcid_place_map()->compiled, "w1035 tick: writes every 0.5 s for 30 s: no compile (still provisioning)");
	for (; t < 39500; t += 500) {
		omcid_svc_olt_frame(256, OMCI_ACT_GET);
		omcid_svc_tick(&C, t);
	}
	expect(!omcid_place_map()->compiled, "w1035 tick: then reads every 0.5 s: no compile within 10 s of the last write");
	for (; t <= 41000 && !omcid_place_map()->compiled; t += 500) {
		omcid_svc_olt_frame(256, OMCI_ACT_GET);
		omcid_svc_tick(&C, t);
	}
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms >= 39500 && omcid_place_map()->compiled_ms <= 40000,
	       "w1035 tick: ... the compile runs 10 s after the last write, the reads going on");
	{
		u32 c0 = omcid_place_map()->compiled_ms;
		for (t += 500; t < 80000; t += 500) {
			omcid_svc_olt_frame(256, OMCI_ACT_GET);
			omcid_svc_tick(&C, t);
		}
		expect(omcid_place_map()->compiled_ms == c0, "w1035 tick: reads alone, however many, compile nothing more");
	}
}
OMCID_UTEST(t_svc_tick_max);

/*@ ======================================================= TASKS #696: the router point from the OLT's own plan (W1089) */
/* one unicast service on bridge br: a GEM IW TP port (ME 47 inst, TP 5) whose GEM port is CTP ctp (GEM id gid, gpix), VID vid */
static void svc_on(u16 br, u16 inst, u8 pn, u16 ctp, u16 gid, u32 gpix, u16 vid)
{
	mk_gem_pair(&C, &M, &K, ctp, gid, gpix);
	expect(port(inst, br, pn, 5, ctp) == 0, "plan: an ANI port on a GEM IW TP");
	expect(filter84(inst, &vid, 1, 0x10) == 0, "plan: its VID filter");
}

static const struct omcid_pl_plan *plan_of(u16 port47)
{
	for (u32 i = 0; i < omcid_place_map()->nplan; i++)
		if (omcid_place_map()->plan[i].port == port47)
			return &omcid_place_map()->plan[i];
	return NULL;
}

/* P follows the OLT's services: two of the module's points (a VEIP template's VEIP 0x0e01 and its PPTP 0x0101, both on LAN 0),
 * one bridge each — the bridge with more unicast services holds the LAN, whatever the template's order. Mutants: the other
 * bridge with more -> the other point; a tie -> the module's own point P0 (the VEIP) */
static void plan_two(u8 on_pptp, u8 on_veip)
{
	fix(true);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "plan: the UNI-1 bridge's port on PPTP 0x0101");
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "plan: the VEIP bridge's port");
	for (u8 i = 0; i < on_pptp; i++)
		svc_on(0x0101, (u16)(0x1102 + i), (u8)(2 + i), (u16)(0x0107 + i), (u16)(0x107 + i), 3u + i, (u16)(500 + i));
	for (u8 i = 0; i < on_veip; i++)
		svc_on(0x0e01, (u16)(0xe102 + i), (u8)(2 + i), (u16)(0x0207 + i), (u16)(0x207 + i), 13u + i, (u16)(600 + i));
}

static void t_place_plan_point(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	plan_two(2, 1);
	expect(compile(&none) >= 0 && m->p_cls == 11 && m->p_inst == 0x0101 && m->lan_port == 0x0101 && m->lan_rule == 1,
	       "plan: 2 services on the PPTP's bridge, 1 on the VEIP's -> P = PPTP 0x0101, its port, R1");
	expect(m->p_src == OMCID_PL_SRC_PLAN && !m->p_held && omcid_overlay_count() == 0, "plan: source plan, no overlay");
	expect(plan_of(0x0101) && plan_of(0x0101)->services == 2 && plan_of(0x0101)->present &&
	       plan_of(0x0e01) && plan_of(0x0e01)->services == 1, "plan: the map lists both points with their services");
	expect(omcid_place_lan_owner(&C, 0x0101) && !omcid_place_lan_owner(&C, 0x0e01), "plan: only the chosen port owns the LAN");
	expect(strstr(svc_doc_now(), "\"source\":\"plan\"") != NULL, "plan: the document says how P was chosen");
	plan_two(1, 2);
	expect(compile(&none) >= 0 && m->p_cls == 329 && m->p_inst == 0x0e01 && m->lan_port == 0x0e01,
	       "plan mutant: more services on the VEIP's bridge -> P = the VEIP");
	plan_two(1, 1);
	expect(compile(&none) >= 0 && m->p_cls == 329 && m->lan_port == 0x0e01, "plan mutant: a tie -> the module's own point");
	fix(true);
	expect(compile(&none) >= 0 && m->p_src == OMCID_PL_SRC_MODULE && !m->has_lan && m->p_why[0],
	       "plan: no bridge yet -> source module, said why");
}
OMCID_UTEST(t_place_plan_point);

/* R1 names ONE port: the LAN port's own row is the chosen one's, whichever port the OLT wrote last — the compile re-runs the
 * chosen port's update when another holds the LAN, and a later write of the other port does not take it back */
static void t_place_plan_owner(void)
{
	struct omcid_intent none;
	u32 n1, n2, n3;
	u8 c[3] = { 0x00, 0x08, 4 };   /* a Set of attr 13: the port's update runs again */
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(0x0001);
	bridge(0x0002);
	expect(port(0x0001, 0x0001, 1, 1, 0x0101) == 0, "owner: port A on P (bridge 1)");
	svc_on(0x0001, 0x1101, 2, 0x0107, 0x107, 3, 500);
	svc_on(0x0001, 0x1102, 3, 0x0108, 0x108, 4, 501);
	expect(port(0x0002, 0x0002, 1, 1, 0x0101) == 0, "owner: port B on P too (bridge 2), written last");
	svc_on(0x0002, 0x1201, 2, 0x0109, 0x109, 5, 600);
	expect(omcid_place_lan_owner(&C, 0x0001) && omcid_place_lan_owner(&C, 0x0002),
	       "owner: before a compile every port at P may take the LAN (the last one written holds it)");
	n1 = g_issued;
	expect(compile(&none) >= 0 && omcid_place_map()->lan_port == 0x0001, "owner: the compile names A (2 services)");
	n1 = g_issued - n1;
	n2 = g_issued;
	(void)compile(&none);
	n2 = g_issued - n2;
	/*@ (W1334 part K2: the owner's bind reads every bridge's row for the LAN's slot, so "more requests" no longer tells a re-run
	 * from none — the second compile issues none at all) */
	expect(n1 > n2 && n2 == 0, "owner: the first compile re-ran A's update (B held the LAN), the second did not (A holds it)");
	expect(omcid_place_lan_owner(&C, 0x0001) && !omcid_place_lan_owner(&C, 0x0002), "owner: after it, A alone");
	expect(olt(OMCI_ACT_SET, 47, 0x0002, c, 3) == 0, "owner: a later OLT write of B (its update runs again)");
	n3 = g_issued;
	(void)compile(&none);
	n3 = g_issued - n3;
	expect(n3 == n2 && omcid_place_map()->lan_port == 0x0001, "owner: ... did not take the LAN from A (nothing to re-run)");
}
OMCID_UTEST(t_place_plan_owner);

/*@ R5: the OLT's services on a point the module lacks (a PPTP-template module, the OLT's plan built on a VEIP: Daniil's and
 * tester2's VEIP lines replayed with the identity only) reach the router — a LOCAL port at P in that bridge and a LOCAL copy of
 * the VLAN operation the OLT made for that point (the default policy stored it: its Create named an absent VEIP), its later
 * row of the same filter replacing the earlier one and a delete row removing one. The OLT reads nothing of ours. Mutants: no
 * ME 171 for the point -> the port only; no service in its bridge -> nothing */
static void route_line(bool with_ev)
{
	u8 row[16];
	fix(false);   /* PPTP 0x0101, LAN 0 */
	bridge(1);
	expect(port(0x5e01, 1, 1, 11, 0x0e01) == 0, "route: the OLT's port on VEIP 0x0e01 (the module has none)");
	svc_on(1, 0x1801, 2, 0x0107, 0x107, 3, 2007);
	if (!with_ev)
		return;
	expect(ev171(0x5e01, 10, 0x0e01) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x5e01) && omcid_accept_kind(171, 0x5e01, NULL) == 1,
	       "route: its ME 171 on that VEIP: answered done, stored (not in the MIB)");
	vi_row_untag(2006, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: a row (untagged -> 2006)");
	vi_row_untag(2007, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: the same filter again (untagged -> 2007): the later one stands");
	vi_row_tvlan(10, 8, 20, 8, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: a translation 10 -> 20");
	memset(row + 8, 0xff, 8);
	row[8] = 0xc0; row[9] = 0x0f; row[12] = 0x00; row[13] = 0x0f;
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: ... deleted again");
}

static void t_place_route(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct omcid_ev_rowinfo ri;
	u8 row[16], ds0;
	u16 p47, p171 = 0;
	memset(&none, 0, sizeof none);
	route_line(true);
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0 && m->has_lan && m->lan_rule == 5 && m->lan_bridge == 1 && m->p_cls == 11 && m->p_inst == 0x0101,
	       "route: compiled — R5, the LAN in bridge 1, P = the module's PPTP");
	p47 = m->lan_port;
	expect(omcid_overlay_is_local(47, p47) && mib_me_find(&M, 47, p47) && mib_me_find(&M, 47, p47)->data[3] == 1,
	       "route: the LAN port is a LOCAL one at P");
	expect(m->p_src == OMCID_PL_SRC_ROUTED && strstr(m->p_why, "VEIP 0x0e01, which this module does not have"),
	       "route: source routed, the why names the VEIP");
	expect(plan_of(0x5e01) && !plan_of(0x5e01)->present && plan_of(0x5e01)->services == 1, "route: the plan lists it, absent");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		if (omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171)
			p171 = omcid_overlay_at(i)->inst;
	expect(p171 && mib_me_find(&M, 171, p171) && mib_me_find(&M, 171, p171)->data[0] == 2 &&
	       get_be16(mib_me_find(&M, 171, p171)->data + 24) == 0x0101, "route: a LOCAL ME 171 at P (association 2 -> 0x0101)");
	vi_row_untag(2007, row);
	expect(p171 && omcid_ev_row_find(p171, row, &ri) && !memcmp(ri.data, row, 16),
	       "route: ... with the stored row (untagged -> 2007)");
	vi_row_tvlan(10, 8, 20, 8, row);
	expect(p171 && !omcid_ev_row_find(p171, row, &ri), "route: ... and not the row the OLT deleted");
	s = svc_by(0x1801);
	if (s && strcmp(s->delivered, "yes"))
		SAY("  route: bp:0x1801 delivered %s: %s\n", s->delivered, s->why);
	expect(s && !s->absent_uni && !strcmp(s->delivered, "yes"), "route: the service is delivered (not absent_uni)");
	expect(mib_data_sync_get(&M) == ds0, "route: the MIB data sync did not move");
	{
		/*@ W970 rule 2 under W1079's rule: our LOCAL port answers exactly as an id nobody created (present, defaults) — never
		 * with our values (TP type 1, pointer 0x0101), and never otherwise than its neighbour id that holds nothing */
		u8 a[3] = { 0xff, 0xff, 0xff }, b[3] = { 0xee, 0xee, 0xee };
		u8 ra = olt_get(47, p47, 3, a, 1), rb = olt_get(47, 0xF0FEu, 3, b, 1);
		u8 pa = olt_get(47, p47, 4, a + 1, 2), pb = olt_get(47, 0xF0FEu, 4, b + 1, 2);
		expect(!mib_me_find(&M, 47, 0xF0FEu) && ra == rb && pa == pb && !memcmp(a, b, 3) && a[0] != 1 && get_be16(a + 1) != 0x0101,
		       "route: the OLT's Get of our port answers as an id nobody created, not with our port's values");
	}
	expect(compile(&none) >= 0 && m->lan_port == p47 && omcid_overlay_count() > 0, "route: compiling again keeps it");
	/* a row the OLT adds later to the STORED ME 171 is a write to a placement class: it asks for a compile, which copies it */
	omcid_svc_tick(&C, 100);
	omcid_svc_tick(&C, 2000);
	vi_row_tvlan(30, 8, 40, 8, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: the OLT adds a row (30 -> 40) to its stored ME 171");
	omcid_svc_tick(&C, 3000);
	omcid_svc_tick(&C, 4100);
	expect(m->compiled_ms == 4100 && p171 && omcid_ev_row_find(p171, row, &ri) && !memcmp(ri.data, row, 16),
	       "route: ... the tick compiled 1 s later and the copy holds it");
	/* mutants */
	route_line(false);
	p171 = 0;
	expect(compile(&none) > 0 && m->lan_rule == 5, "route mutant: no ME 171 for the point -> still routed");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		if (omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171)
			p171 = omcid_overlay_at(i)->inst;
	/* no VLAN operation of the OLT's for the point — no R5 copy (the OLT made no operation to copy), and the module
	 * invents no row for the router's untagged frames either: they cross unchanged */ /*@ W1131 */
	expect(!p171 && ov_rule_n(9) == 0 && m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == OMCID_PL_VID_UNTAGGED,
	       "route mutant: ... no copy and no invented row: no LOCAL ME 171, untagged frames unchanged");
	fix(false);
	bridge(1);
	expect(port(0x5e01, 1, 1, 11, 0x0e01) == 0 && compile(&none) >= 0 && !m->has_lan && omcid_overlay_count() == 0,
	       "route mutant: the point's bridge has no service -> nothing placed");
}
OMCID_UTEST(t_place_route);

/*@ W1030 F6's class, with R5: the OLT provisions a UNI the module lacks first (anime4000's UNI-1 bridge on PPTP 0x0101, the
 * module a prx126 VEIP 0x0e01), a compile runs between its bursts and routes it; then the OLT builds the VEIP bridge and makes
 * its own ME 171 on the VEIP — the LOCAL copy holding the LAN's ext-VLAN slot gives it up, the OLT's Create is carried out, and
 * the next compile puts the LAN on the OLT's own port at P (the bridge with more services) */
static void t_place_route_then_own(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	u8 row[16];
	u32 key = 0;
	memset(&none, 0, sizeof none);
	fix(true);   /* VEIP 0x0e01, LAN 0 */
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "then-own: UNI-1's port on PPTP 0x0101 (absent)");
	svc_on(0x0101, 0x1102, 2, 0x0107, 0x107, 3, 500);
	expect(ev171(0x0101, 2, 0x0101) == OMCI_MR_OK && omcid_accept_kind(171, 0x0101, NULL) == 1, "then-own: its ME 171 (stored)");
	vi_row_untag(500, row);
	(void)ev_row(0x0101, row);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0101, "then-own: burst 1 compiled: UNI-1 routed (R5)");
	expect(omcid_ev_lan_held(0, &key) && omcid_overlay_is_local((u16)(key >> 16), (u16)key), "then-own: our copy holds LAN 0");
	/* burst 2: the VEIP bridge */
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "then-own: the VEIP bridge's port");
	svc_on(0x0e01, 0xe102, 2, 0x0207, 0x207, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 0x208, 14, 400);
	expect(ev171(0x0e01, 10, 0x0e01) == OMCI_MR_OK && mib_me_find(&M, 171, 0x0e01), "then-own: the OLT's ME 171 on the VEIP");
	expect(omcid_ev_lan_held(0, &key) && key == (171u << 16 | 0x0e01u), "then-own: ... it holds LAN 0's slot (ours yielded)");
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0e01 && m->p_cls == 329 && m->p_src == OMCID_PL_SRC_PLAN,
	       "then-own: the next compile: R1 on the VEIP's own port");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		expect(omcid_overlay_at(i)->op != OMCID_OV_LOCAL, "then-own: no LOCAL instance is left");
	expect(m->has_lan && m->lan_bridge == 0x0e01 && svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes"),
	       "then-own: the VEIP bridge's services are the router's");
}
OMCID_UTEST(t_place_route_then_own);

/*@ the services decide over presence (anime4000 10-16 replayed with the identity only: its UNI-1 bridge on the module's PPTP with
 * 2 services, its VEIP bridge — a VEIP the module lacks — with 3, the line's internet among them): the VEIP's bridge is routed
 * to P — also when an OLT VLAN operation on P (its ME 171 on the PPTP) holds P's slot (W1334 part K1: the choice does not fall
 * back for a holder whose rows change none of the routed services' VLANs) */
static void two_points(bool own_ev)
{
	fix(false);   /* PPTP 0x0101, LAN 0 */
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "two points: UNI-1's port on the module's PPTP");
	svc_on(0x0101, 0x1102, 2, 0x0107, 0x107, 3, 500);
	svc_on(0x0101, 0x1103, 3, 0x0108, 0x108, 4, 209);
	if (own_ev)
		expect(ev171(0x0101, 2, 0x0101) == 0, "two points: UNI-1's ME 171 on the PPTP (P's slot)");
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "two points: the VEIP bridge's port (the module has no VEIP)");
	svc_on(0x0e01, 0xe102, 2, 0x0207, 0x207, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 0x208, 14, 400);
	svc_on(0x0e01, 0xe104, 4, 0x0209, 0x209, 15, 209);
}

static bool k_conflict(u8 rule, const char *needle);   /*@ below (W1334 part K1) */
static void t_place_route_most(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	two_points(false);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && m->p_src == OMCID_PL_SRC_ROUTED,
	       "two points: 3 services on the VEIP the module lacks, 2 on its PPTP -> the VEIP's bridge routed (R5)");
	expect(svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes") && !omcid_place_lan_owner(&C, 0x0101),
	       "two points: its VLAN 400 service delivered, UNI-1's port does not own the LAN");
	/* P's slot held by an OLT ME 171 on the module's PPTP (its three defaults: every frame unchanged) — no
	 * fallback any more: the VEIP's bridge (no VLAN operation of its own) is still the router's, nothing laid over the holder,
	 * whose rows change none of its VLANs (t_place_k1_* for a holder with rows) */ /*@ W1334 part K1 */
	two_points(true);
	expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && ov_rule_n(5) == 1,
	       "two points: P's slot held by the OLT's ME 171 (defaults only) -> the VEIP's bridge still routed, its LOCAL port alone");
	expect(!k_conflict(5, "not routed") && svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes"),
	       "two points: ... no fallback said, its VLAN 400 service delivered");
}
OMCID_UTEST(t_place_route_most);

/* the hysteresis: once traffic has passed on the chosen bridge's services, a later plan that puts more services on another
 * bridge does not move the LAN (the map says held); with no traffic it moves; the choice goes when its bridge loses them */
static void held_line(u32 tx)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(0x0001);
	expect(port(0x0001, 0x0001, 1, 1, 0x0101) == 0, "held: port A on P");
	svc_on(0x0001, 0x1101, 2, 0x0107, 0x107, 3, 500);
	expect(compile(&none) >= 0 && omcid_place_map()->lan_port == 0x0001 && !omcid_place_map()->p_held && !g_gem_reads,
	       "held: A chosen, no counter read for a first choice");
	g_gem_tx = tx;
	bridge(0x0002);
	expect(port(0x0002, 0x0002, 1, 1, 0x0101) == 0, "held: the OLT adds port B on P");
	svc_on(0x0002, 0x1201, 2, 0x0109, 0x109, 5, 600);
	svc_on(0x0002, 0x1202, 3, 0x010a, 0x10a, 6, 601);
	(void)compile(&none);
}

static void t_place_plan_held(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	held_line(25);
	expect(m->lan_port == 0x0001 && m->p_held && g_gem_reads && strstr(m->p_why, "traffic has passed"),
	       "held: B has more services, traffic passed on A -> A kept, held, said");
	expect(strstr(svc_doc_now(), "\"held\":true") != NULL, "held: the document says held");
	expect(olt(OMCI_ACT_DELETE, 47, 0x1101, NULL, 0) == 0 && compile(&none) >= 0 && m->lan_port == 0x0002 && !m->p_held,
	       "held: A's bridge loses its service -> the choice moves");
	held_line(0);
	expect(m->lan_port == 0x0002 && !m->p_held && g_gem_reads, "held mutant: no traffic on A -> B (the counters were read)");
}
OMCID_UTEST(t_place_plan_held);

/*@ ============================================================================== W1090 (TASKS #692 / #693 / #700) */
/*@ the router's frames as the "exc" socket delivers them: the 8-byte exception header (byte 3: bit 5 = an 8-byte header, bits
 * 4..0 the exception index, bits 7..6 the direction — 0 from the UNI, 1 from the ANI; byte 7 the Ethertype's offset in the
 * Ethernet frame), then the frame. DATA (the formats): RFC 2516 §5 (PPPoE discovery), RFC 2131 §2-§3 (DHCP), the multicast
 * core's own parse of the header (omcid_mcc.c pkt_parse). No capture of a router's LAN side exists in the corpus (the reports
 * carry OMCI and counters only): these are built to the RFCs, as a router sends them (INFERENCE about a given router) */
static const u8 R_MAC[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 }, BNG_MAC[6] = { 0x00, 0xe0, 0xfc, 0x01, 0x02, 0x03 };
static u32 fr_eth(u8 *b, u8 idx, bool up, const u8 *dst, const u8 *src, s32 vid, u16 et)
{
	u32 n = 8;
	memset(b, 0, 8);
	b[3] = (u8)(0x20u | idx | (up ? 0u : 0x40u));
	b[7] = vid >= 0 ? 16 : 12;
	memcpy(b + n, dst, 6);
	memcpy(b + n + 6, src, 6);
	n += 12;
	if (vid >= 0) {
		set_be16(b + n, 0x8100);
		set_be16(b + n + 2, (u16)vid);
		n += 4;
	}
	set_be16(b + n, et);
	return n + 2;
}

/* a PPPoE discovery frame: code (0x09 PADI, 0x07 PADO, 0x19 PADR, 0x65 PADS), the Service-Name tag */
static u32 fr_pppoe(u8 *b, bool up, u8 code, s32 vid)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	static const u8 body[10] = { 0x11, 0, 0, 0, 0, 4, 0x01, 0x01, 0, 0 };
	u8 idx = up && code == 0x09 ? 13 : 26;   /* PADI is broadcast: the PPPoE-discovery broadcast exception */
	u32 n = fr_eth(b, idx, up, up ? (code == 0x09 ? bc : BNG_MAC) : R_MAC, up ? R_MAC : BNG_MAC, vid, 0x8863);
	memcpy(b + n, body, sizeof body);
	b[n + 1] = code;
	return n + (u32)sizeof body;
}

/* a DHCP message (type 1 DISCOVER, 2 OFFER, 3 REQUEST, 5 ACK): IPv4 / UDP 68 -> 67 (or back), BOOTP with the router's chaddr,
 * the cookie, option 53. An OFFER to a broadcast-flag client goes to ff:..:ff (its chaddr names the router) */
static u32 fr_dhcp(u8 *b, bool up, u8 type, s32 vid, bool bcast)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	u32 n = fr_eth(b, 20, up, up || bcast ? bc : R_MAC, up ? R_MAC : BNG_MAC, vid, 0x0800);
	u8 *ip = b + n, *u = ip + 20, *bt = u + 8;
	memset(ip, 0, 20 + 8 + 244);
	ip[0] = 0x45;
	ip[9] = 17;
	set_be16(ip + 2, 20 + 8 + 244);
	set_be16(u, up ? 68 : 67);
	set_be16(u + 2, up ? 67 : 68);
	bt[0] = up ? 1 : 2;
	memcpy(bt + 28, R_MAC, 6);
	bt[236] = 99;
	bt[237] = 130;
	bt[238] = 83;
	bt[239] = 99;
	bt[240] = 53;
	bt[241] = 1;
	bt[242] = type;
	bt[243] = 255;
	return n + 20 + 8 + 244;
}

static void feed(const u8 *b, u32 n, u32 now)
{
	struct omcid_ut_frame f;
	if (omcid_ut_parse(b, n, &f) == 0)
		omcid_ut_observe(&f, now);
}

/* the classifier on each kind, and what it must refuse */
static void t_untag_parse(void)
{
	u8 b[400];
	struct omcid_ut_frame f;
	u32 n;
	n = fr_pppoe(b, true, 0x09, -1);
	expect(omcid_ut_index(b, n) && omcid_ut_parse(b, n, &f) == 0 && f.up && f.vid == -1 && f.kind == OMCID_UT_K_REQUEST &&
	       f.proto == OMCID_UT_P_PPPOE && !memcmp(f.client, R_MAC, 6), "untag: an untagged PADI from the router = a request");
	n = fr_pppoe(b, false, 0x07, 47);
	expect(omcid_ut_parse(b, n, &f) == 0 && !f.up && f.vid == 47 && f.kind == OMCID_UT_K_ANSWER && !memcmp(f.client, R_MAC, 6),
	       "untag: a PADO on VLAN 47 to the router = an answer");
	n = fr_dhcp(b, true, 1, -1, false);
	expect(omcid_ut_parse(b, n, &f) == 0 && f.kind == OMCID_UT_K_REQUEST && f.proto == OMCID_UT_P_DHCP && f.msg == 1,
	       "untag: a DHCP DISCOVER = a request");
	n = fr_dhcp(b, false, 2, 2007, true);
	expect(omcid_ut_parse(b, n, &f) == 0 && f.kind == OMCID_UT_K_ANSWER && f.vid == 2007 && !memcmp(f.client, R_MAC, 6),
	       "untag: a broadcast DHCP OFFER names the router by its chaddr");
	n = fr_dhcp(b, true, 2, -1, false);
	expect(omcid_ut_parse(b, n, &f) < 0, "untag: an OFFER from the router's side is neither");
	n = fr_pppoe(b, true, 0x09, -1);
	b[3] = (u8)(0x20u | 23u);
	expect(!omcid_ut_index(b, n) && omcid_ut_parse(b, n, &f) < 0, "untag: an IGMP exception (index 23) is the multicast core's");
	n = fr_dhcp(b, true, 1, -1, false);
	{
		bool refused = true;
		/* each cut before the message type's byte (the last byte is the end option, not needed) in a buffer of exactly its
		 * size (ASan: no read past what arrived) */
		for (u32 cut = 1; cut < n - 1u; cut++) {
			u8 *h = malloc(cut);
			if (!h)
				break;
			memcpy(h, b, cut);
			refused = refused && omcid_ut_parse(h, cut, &f) < 0;
			free(h);
		}
		expect(refused, "untag: a DHCP DISCOVER cut short anywhere is refused, with no read past its end");
	}
}
OMCID_UTEST(t_untag_parse);

/*@ the CU line (W1068, 2026-11-03_r674_daniil_friend_cu): one bridge, the UNI port, four mappers filtered on 887 / 45 / 47 / 46,
 * P's ME 171 discards every tagged frame and adds VID 1 (in no filter) to untagged ones */
static void cu_line(void)
{
	static const u16 vid[4] = { 887, 45, 47, 46 };
	u16 itp[8];
	u8 c[21], row[16];
	fix(false);
	bridge(1);
	expect(port(0x0001, 1, 1, 1, 0x0101) == 0, "cu: the UNI port at P");
	for (u16 k = 0; k < 4; k++) {
		mk_gem_pair(&C, &M, &K, (u16)(0x8001 + k), (u16)(131 + 256 * k), (u32)(6 + k));
		for (u32 i = 0; i < 8; i++)
			itp[i] = (u16)(0x8001 + k);
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, (u16)(1 + k), c, 21);
		(void)port((u16)(2 + k), 1, (u8)(2 + k), 3, (u16)(1 + k));
		(void)filter84((u16)(2 + k), &vid[k], 1, 0x10);
	}
	expect(ev171(0x0001, 2, 0x0101) == 0, "cu: P's ME 171");
	hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x0001, row);
	hexrow("e8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x0001, row);
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 00 0c", row);   /*@ trace #647: untagged -> VID 1 */
	(void)ev_row(0x0001, row);
}

/* is V's identity row (R8: vi_core.c vt_row V:V) at P? */
static bool pass_row(u16 inst, u16 v)
{
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	vi_row_tvlan(v, 8, v, 8, row);
	return omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

static bool untag_row(u16 inst, u16 v)
{
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	vi_row_untag(v, row);
	return omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

/*@ R8 + R9 on the CU line: every service VLAN passes tagged; the router's untagged frames keep the OLT's own rule (untagged ->
 * VID 1, trace #647) though it reaches no service — W1131: the module chooses no VLAN for them, and no exception bit goes on */
static void t_place_hgu_cu(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	static const u16 vid[4] = { 887, 45, 47, 46 };
	bool all = true;
	memset(&none, 0, sizeof none);
	cu_line();
	expect(compile(&none) > 0, "hgu cu: compiled");
	for (u32 k = 0; k < 4; k++)
		all = all && pass_row(0x0001, vid[k]) && svc_by((u16)(2 + k)) && !strcmp(svc_by((u16)(2 + k))->delivered, "yes") &&
		      svc_by((u16)(2 + k))->us[0].router_vid == vid[k] && svc_by((u16)(2 + k))->us[0].olt_vid == vid[k];
	expect(all, "hgu cu (R8): 887 / 45 / 47 / 46 each pass to the router as they are, each service yes");
	expect(ov_rule_n(8) == 4 && !strcmp(svc_by(2)->decision, "passed") && svc_by(2)->plan.nvids == 1 && svc_by(2)->plan.vids[0] == 887 &&
	       svc_by(2)->plan.nolt == 0 && svc_by(2)->plan.has_point && svc_by(2)->plan.point_cls == 11 && svc_by(2)->plan.point_present,
	       "hgu cu: four R8 rows; bp 0x0002's plan: VLAN 887, the OLT's rows give it nothing, its point the module's PPTP");
	all = true;
	for (u32 k = 0; k < 4; k++)
		all = all && !untag_row(0x0001, vid[k]);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == 1 && ov_rule_n(9) == 0 && all && strstr(m->ut.why, "reaches no service"),
	       "hgu cu (R9): the OLT's own rule (untagged -> 1) stands though it reaches no service: no VLAN chosen, none tried");
	expect(strstr(svc_doc_now(), "\"untagged\":{\"source\":\"olt\",\"olt_vid\":1,\"pcp\":null,\"why\":") != NULL &&
	       !strstr(svc_doc_now(), "\"candidates\"") && !strstr(svc_doc_now(), "\"trial\""),
	       "hgu cu: the document says so (no candidates, no trial)");
	omcid_svc_tick(&C, 1500);
	omcid_svc_tick(&C, 600000);
	expect(!omcid_ut_exc_on() && !(g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK) && ov_rule_n(9) == 0,
	       "hgu cu: ten minutes on -> the packet engine untouched, still nothing chosen");
	/* the owner's settings win: uvlan 47 -> 47 untagged; tvlan 900:887 -> 887 is not passed as it is; mgmt 46 -> 46 is not */
	cu_line();
	(void)omcid_svc_intent_parse("47", "900:887", "46", &in);
	(void)compile(&in);
	expect(m->ut.source == OMCID_PL_UT_OWNER && untag_row(0x0001, 47) && !pass_row(0x0001, 47) && !pass_row(0x0001, 887) &&
	       !pass_row(0x0001, 46) && pass_row(0x0001, 45),
	       "hgu cu: the owner's uvlan / tvlan / mgmt_vlan win -> 47 untagged; 47 / 887 / 46 not passed, 45 is");
	expect(svc_by(4) && svc_by(4)->decision && !strcmp(svc_by(4)->decision, "owner_override") && !svc_by(4)->purpose_src &&
	       !strcmp(svc_by(4)->purpose, "unknown"),
	       "hgu cu: bp 0x0004 decision owner_override; the owner's PVID names no purpose (several unnamed services: none is the internet)");
}
OMCID_UTEST(t_place_hgu_cu);

/*@ the VEIP line (Daniil / tester2, 2026-10-23_r660_daniil_veip: trace #971-#976): the VEIP's ME 171 has only the single-tagged
 * default (pass); the mapper takes 2007 — W1131: 2007 reaches the router tagged, as the OLT set it (the untagged default passes
 * untagged frames unchanged; no service takes them) */
static void veip_line(bool explicit_2007)
{
	u16 f2007 = 2007, itp[8];
	u8 c[21], row[16];
	fix(true);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0, "veip: the VEIP port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 540, 6);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	(void)olt(OMCI_ACT_CREATE, 130, 0x0001, c, 21);
	(void)port(0x1801, 1, 4, 3, 0x0001);
	(void)filter84(0x1801, &f2007, 1, 0x10);
	mk_gem_pair(&C, &M, &K, 0x8020, 4094, 9);
	me_set(266, 0x8020, 2, 6);
	(void)port(0x2820, 1, 2, 5, 0x8020);
	expect(ev171(0x5901, 10, 0x0e01) == 0, "veip: the VEIP's ME 171");
	hexrow("f8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x5901, row);
	if (explicit_2007) {
		vi_row_tvlan(100, 8, 2007, 8, row);   /* a row of the OLT's sends 2007 already (router VID 100) */
		(void)ev_row(0x5901, row);
	}
}

static void t_place_hgu_veip(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	veip_line(false);
	expect(compile(&none) >= 0, "hgu veip: compiled");
	s = svc_by(0x1801);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == OMCID_PL_VID_UNTAGGED && !untag_row(0x5901, 2007) && ov_rule_n(8) == 0 &&
	       ov_rule_n(9) == 0, "hgu veip (R9): the OLT's rule stands (untagged unchanged), no row invented; R8 nothing (2007 passes)");
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == 2007 && s->us[0].olt_vid == 2007 &&
	       s->r_vid == 2007 && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->plan.point_cls == 329,
	       "hgu veip: the service yes — 2007 > 2007, tagged, as the OLT set the VEIP");
	/*@ the owner's choice on it: uvlan 2007 = the row W1090 placed by itself (byte for byte the setting's) */
	{
		struct omcid_intent u;
		(void)omcid_svc_intent_parse("2007", NULL, NULL, &u);
		(void)compile(&u);
		s = svc_by(0x1801);
		expect(m->ut.source == OMCID_PL_UT_OWNER && untag_row(0x5901, 2007) && s && s->r_vid == OMCID_PL_VID_UNTAGGED &&
		       !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "owner") && s->purpose_src &&
		       !strcmp(s->purpose_src, "only_service"),
		       "hgu veip: uvlan 2007 -> untagged > 2007, by the owner (the internet as the line's only service, not by the PVID)");
	}
}
OMCID_UTEST(t_place_hgu_veip);

/*@ the CTC line (2026-11-03_r674_daniil_friend_ctc: trace #455, #457): the GEM IW port takes every VID (ME 84, no entry), P's
 * ME 171 adds 2001 to untagged frames and DISCARDS every single-tagged one — the OLT's untagged rule reaches the service (kept),
 * R8 turns the any-VID discard into a pass (a router's IPTV VLANs get through) */
static void t_place_hgu_ctc(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct omcid_ev_rowinfo ri;
	u8 row[16], pass[16];
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 1, 1, 0x0101) == 0, "ctc: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x0108, 264, 6);
	(void)port(0x0101, 1, 2, 5, 0x0108);
	(void)filter84(0x0101, NULL, 0, 0);
	expect(ev171(0xf201, 2, 0x0101) == 0, "ctc: P's ME 171 (the OLT's id 0xf201)");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 3e 88", row);
	(void)ev_row(0xf201, row);
	hexrow("f8 00 00 00 88 00 00 00 c0 0f 80 00 00 0f 80 00", row);
	(void)ev_row(0xf201, row);
	expect(compile(&none) > 0, "hgu ctc: compiled");
	s = svc_by(0x0101);
	hexrow("f8 00 00 00 88 00 00 00 00 0f 00 00 00 0f 00 00", pass);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == 2001 && ov_rule_n(9) == 0,
	       "hgu ctc (R9): the OLT's untagged rule (-> 2001) reaches the service -> kept");
	expect(omcid_ev_row_find(0xf201, pass, &ri) && !memcmp(ri.data, pass, 16) && ov_rule_n(8) == 1,
	       "hgu ctc (R8): the any-VID DISCARD becomes a pass (its filter kept)");
	expect(s && !strcmp(s->delivered, "yes") && s->plan.any && s->plan.nolt == 1 && s->plan.olt[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->plan.olt[0].olt_vid == 2001 && !strcmp(s->purpose, "internet") && s->purpose_src &&
	       !strcmp(s->purpose_src, "only_service") && s->decision && !strcmp(s->decision, "translated"),
	       "hgu ctc: the service yes; its plan: every VID, the OLT's untagged > 2001; the internet as the line's only service (translated)");
	{
		bool any = false;
		for (u8 k = 0; s && k < s->nus; k++)
			any = any || (s->us[k].router_vid == OMCID_PL_VID_ANY && s->us[k].olt_vid == OMCID_PL_VID_ANY);
		expect(any, "hgu ctc: ... and any > any for the router's tagged VLANs");
	}
	expect(strstr(svc_doc_now(), "\"plan\":{\"point\":{\"class\":11,\"inst\":257,\"present\":true},\"any\":true,\"vids\":[],"
				     "\"olt\":[{\"router_vid\":\"untagged\",\"olt_vid\":2001}]}") != NULL, "hgu ctc: the document's plan member");
}
OMCID_UTEST(t_place_hgu_ctc);

/*@ TASKS #700 (W1090): an RF video output the OLT set up (MEO's slot-3 video card, tester log 2026-10-28) is a service the
 * module cannot deliver — `video:0x0301`, role rf, reason needs_rf, tv — whether its Set unlocked the PPTP video UNI or wrote no
 * administrative state; a locked one (the OLT switched it off) is none. The module has no ME 82: the default policy stores the
 * Sets. Mutants rf_never / rf_locked_counts */
static const struct omcid_pl_svc *svc_video_of(u16 inst)
{
	const struct omcid_pl_map *m = omcid_place_map();
	for (u32 i = 0; i < m->nsvc; i++)
		if (m->svc[i].video && m->svc[i].tp_inst == inst)
			return &m->svc[i];
	return NULL;
}

static void t_place_rf_video(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const u8 unlock[3] = { 0x80, 0x00, 0x00 }, lock[3] = { 0x80, 0x00, 0x01 }, arc[3] = { 0x20, 0x00, 0x00 };
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 1, 1, 0x0101) == 0, "rf: the UNI port at P");
	expect(olt(OMCI_ACT_SET, 82, 0x0301, unlock, 3) == OMCI_MR_OK && omcid_accept_kind(82, 0x0301, NULL) == 2,
	       "rf: the OLT unlocks PPTP video UNI 0x0301 the module lacks: answered done, stored");
	expect(olt(OMCI_ACT_SET, 82, 0x0302, lock, 3) == OMCI_MR_OK, "rf: ... and locks 0x0302");
	expect(olt(OMCI_ACT_SET, 82, 0x0303, arc, 3) == OMCI_MR_OK, "rf: ... and writes 0x0303's ARC only");
	expect(compile(&none) >= 0, "rf: compiled");
	s = svc_video_of(0x0301);
	expect(s && !strcmp(s->role, "rf") && !strcmp(s->delivered, "no") && s->absent_uni && s->reason &&
	       !strcmp(s->reason, "needs_rf") && s->decision && !strcmp(s->decision, "not_delivered") && !strcmp(s->purpose, "tv") &&
	       s->purpose_src && !strcmp(s->purpose_src, "rf_video") && s->plan.has_point && s->plan.point_cls == 82 &&
	       s->plan.point_inst == 0x0301 && !s->plan.point_present && s->r_vid == OMCID_PL_VID_NULL,
	       "rf: unlocked -> a tv service, not delivered: needs_rf (its point ME 82 0x0301, not present)");
	expect(!svc_video_of(0x0302), "rf: locked -> no service");
	expect(svc_video_of(0x0303) != NULL, "rf: no administrative state written -> set up");
	expect(strstr(svc_doc_now(), "{\"id\":\"video:0x0301\",\"bridge\":null,\"ani\":null,\"gems\":[],\"gem_ports\":[],\"mc\":false,"
				     "\"us\":[],\"ds\":[],\"stacked\":[],\"role\":\"rf\",\"delivered\":\"no\"") != NULL,
	       "rf: the document's entry (no bridge, no ANI side, no GEM port)");
	expect(olt(OMCI_ACT_SET, 82, 0x0301, lock, 3) == OMCI_MR_OK && compile(&none) >= 0 && !svc_video_of(0x0301),
	       "rf: the OLT locks 0x0301 later -> the service goes");
}
OMCID_UTEST(t_place_rf_video);

/*@ ============================================================== TASKS #717 (W1123): R8's IP-host arm, defects A / B, delivery */
/*@ thaad's line (tester_logs/2026-11-05_r674_fs_thaad, W1121 §1 — DATA, the recording's Create bodies): one bridge 0; GEM IW TP
 * ports 0x0001-0x0003 (GEM 1418 / 2698 / 3997) filtering 10 / 20 / 30; the router's PPTP port 0x0004 filtering 10 with
 * forward operation `lan_op` (4 on the line); the OLT's IP-host port 0x0005 (TP type 4 -> ME 134 0) filtering 30 — every other
 * filter forward operation 4; no ME 171 (the OLT's ME 78 0x0101 left out: t_place_host_me78 adds it). `host` false: no IP-host
 * port (defect B's line) */
static void thaad_prov(bool host, u8 lan_op)
{
	static const u16 gem[3] = { 1418, 2698, 3997 }, vid[3] = { 10, 20, 30 };
	bridge(0x0000);
	for (u16 i = 0; i < 3; i++) {
		mk_gem_pair(&C, &M, &K, (u16)(i + 1u), gem[i], 20u + i);
		expect(port((u16)(i + 1u), 0x0000, (u8)(i + 1u), 5, (u16)(i + 1u)) == 0, "host: a GEM IW TP bridge port");
		(void)filter84((u16)(i + 1u), &vid[i], 1, 4);
	}
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "host: the router's bridge port");
	(void)filter84(0x0004, &vid[0], 1, lan_op);
	if (host) {
		expect(port(0x0005, 0x0000, 5, 4, 0x0000) == 0, "host: the OLT's IP-host bridge port (TP type 4 -> ME 134 0)");
		(void)filter84(0x0005, &vid[2], 1, 4);
	}
}

static void thaad_line(bool host, u8 lan_op)
{
	fix(false);
	thaad_prov(host, lan_op);
}

/* the router's port's ME 84 list as the overlay wants it in force: the VIDs of its attribute 1 up to attribute 3's count */
static u8 lan_list(u16 *v, u8 max)
{
	const struct omcid_ov *l = ov_find(OMCID_OV_ATTR, 84, 0x0004, 1), *c = ov_find(OMCID_OV_ATTR, 84, 0x0004, 3);
	u8 n = 0;
	if (!l || !c)
		return 0;
	for (u8 i = 0; i < c->val[0] && i < 12 && n < max; i++)
		v[n++] = (u16)(((u32)l->val[2 * i] << 8 | l->val[2 * i + 1]) & 0x0fffu);
	return n;
}

static bool svc_pair(const struct omcid_pl_svc *s, bool up, s32 router, s32 olt_vid)
{
	const struct omcid_pl_vid *a = up ? s->us : s->ds;
	u8 n = up ? s->nus : s->nds;
	for (u8 k = 0; s && k < n; k++)
		if (a[k].router_vid == router && a[k].olt_vid == olt_vid)
			return true;
	return false;
}

/* the module's conflict naming VLAN v of the exit rule (cannot be done), whose text holds `why` -> it, or NULL */
static const char *exit_conflict(u16 v, const char *why)
{
	const struct omcid_pl_map *m = omcid_place_map();
	char head[24];
	snprintf(head, sizeof head, "VLAN %u of bridge port", (unsigned)v);
	for (u32 i = 0; i < m->nconf; i++)
		if (m->conf[i].rule == 8 && m->conf[i].src == OMCID_PL_BY_MODULE && strstr(m->conf[i].text, head) &&
		    strstr(m->conf[i].text, "is not admitted at the router's port 0x0004") && strstr(m->conf[i].text, why))
			return m->conf[i].text;
	return NULL;
}

/*@ THE EXIT RULE (R8) on thaad's shape, the IP-host case one of its cases: with no setting, every VLAN a unicast service of the
 * router's bridge carries leaves at the router's port — 20 (no port of the subscriber side at all: the operator's gateway ends
 * it inside itself) and 30 (the OLT's IP host) are added to its list (an overlay: the OLT reads back its own list); R9 still
 * gives the router's untagged frames nothing; defect A (the shared bridge recognised, reported); the document's delivery /
 * ip_host members; the held-back cases (the owner's management VLAN, the OLT's own addressing) and the ones that cannot be
 * done (two takers, a TCI list) each said */
static void t_place_host(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	const struct omcid_ov *e;
	u16 v[12];
	u8 b[24];
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	{
		/* the IP host's MAC as the OLT last read it (attr 2 at offset 1; a locally administered stand-in) */
		static const u8 mac[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x01 };
		struct me *h = mib_me_find(&M, 134, 0);
		if (h)
			memcpy(h->data + 1, mac, 6);
	}
	expect(compile(&none) > 0, "host: compiled");
	e = ov_find(OMCID_OV_ATTR, 84, 0x0004, 1);
	expect(lan_list(v, 12) == 3 && v[0] == 10 && v[1] == 20 && v[2] == 30 && e && e->rule == 8 &&
	       strstr(e->note, "the VLANs the OLT gave no port there"),
	       "host: the router's port admits 10 (the OLT's), 20 and 30 (the exit rule: one overlay of its ME 84, R8)");
	expect(olt_get(84, 0x0004, 1, b, 24) == 0 && b[0] == 0 && b[1] == 10 && !b[2] && !b[3],
	       "host: the OLT reads back its own list (10 alone)");
	expect(m->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0,
	       "host r9: the OLT's handling of the router's port stands: no VLAN given to its untagged frames (W1131)");
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 30, 30) && svc_pair(s, false, 30, 30) && s->host.has &&
	       s->host.port == 0x0005 && s->host.cls == 134 && s->host.inst == 0 && s->host.vid == 30 && s->host.passed &&
	       !s->host.kept && !s->host.sip && !s->host.address && (s->rules & (1u << 7)) && !strcmp(s->decision, "admitted"),
	       "host: bp 0x0003 (30) delivered both ways 30 <-> 30, its IP host 0x0005 -> 134 0 reported, passed, R8, decision admitted");
	expect(s && !strcmp(s->purpose, "unknown") && !s->purpose_src && !s->reason && s->r_vid == 30 &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->d_olt_vid == 30,
	       "host: no SIP from the OLT -> purpose unknown (never guessed); the router sends 30; delivery tagged by the engine");
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && !strcmp(s->purpose, "internet") && !strcmp(s->purpose_src, "only_service") &&
	       !s->host.has && !strcmp(s->decision, "passed") && !(s->rules & (1u << 7)) && !strcmp(s->d_choice, "tagged") &&
	       !strcmp(s->d_by, "engine") && s->d_olt_vid == 10,
	       "host: bp 0x0001 (10) the internet (the one service whose exit the OLT made), tagged as the OLT set the router's port");
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 20, 20) && svc_pair(s, false, 20, 20) && !s->host.has &&
	       !s->reason && !strcmp(s->decision, "admitted") && (s->rules & (1u << 7)) && !strcmp(s->purpose, "unknown") &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->d_olt_vid == 20,
	       "host: bp 0x0002 (20: no endpoint at all) delivered both ways, tagged, decision admitted (the module's exit)");
	expect(strstr(svc_doc_now(), "\"delivery\":{\"choice\":\"tagged\",\"by\":\"engine\",\"olt_vid\":30,\"outer\":null},\"ip_host\":{\"port\":5,"
				     "\"class\":134,\"inst\":0,\"vid\":30,\"passed\":true,\"kept\":null,\"address\":null,\"sip\":false,"
				     "\"mac\":\"02:00:5e:10:00:01\"}") != NULL, "host: the document's delivery and ip_host members (the MAC)");
	expect(strstr(svc_doc_now(), "\"delivery\":{\"choice\":\"tagged\",\"by\":\"engine\",\"olt_vid\":20,\"outer\":null},\"ip_host\":null") != NULL &&
	       strstr(svc_doc_now(), "\"decision\":\"admitted\"") != NULL, "host: ... and bp 0x0002's, decision admitted");
	svc_doc_write("service_map.ip_host.json", svc_doc_now());   /* status_check.py: the schema, ip_host.mac personal */
	/* the owner's choices on the service (uvlan / tvlan naming its VLAN, applied through R7; the router's port still admits 30) */
	(void)omcid_svc_intent_parse("30", NULL, NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 30) && !strcmp(s->d_choice, "untagged") &&
	       !strcmp(s->d_by, "owner") && !strcmp(s->purpose, "unknown") && lan_list(v, 12) == 3,
	       "host owner: uvlan 30 -> the router's untagged frames to 30, by the owner; never named the internet");
	expect(svc_by(0x0001) && !strcmp(svc_by(0x0001)->delivered, "yes") && !strcmp(svc_by(0x0001)->d_choice, "tagged") &&
	       !strcmp(svc_by(0x0001)->purpose, "internet") && !strcmp(svc_by(0x0001)->purpose_src, "only_service"),
	       "host owner: ... 10 then reaches the router tagged (the internet: the one unnamed service the OLT gave an exit)");
	(void)omcid_svc_intent_parse(NULL, "100:30", NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 100, 30) && s->r_vid == 100 && !strcmp(s->d_choice, "vlan") &&
	       !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override") && m->tr_st[0].carried == 1,
	       "host owner: tvlan 100:30 -> the router sends 100, delivery vlan by the owner, the setting carried");
	(void)omcid_svc_intent_parse(NULL, "30:30", NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner"), "host owner: tvlan 30:30 -> tagged, by the owner");
	/* HELD BACK (clause 3): the owner's management VLAN, the OLT's own addressing of the IP host — kept on the module and said;
	 * the other services' VLANs still leave at the router's port */
	(void)omcid_svc_intent_parse(NULL, NULL, "30", &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && s->host.has && !s->host.passed && s->host.kept &&
	       !strcmp(s->host.kept, "mgmt_vlan") && !strcmp(s->reason, "module_ip_host") && !strcmp(s->purpose, "management") &&
	       lan_list(v, 12) == 2 && v[1] == 20 && !exit_conflict(30, ""),
	       "host mgmt: mgmt_vlan 30 keeps it on the module (held back, no conflict); 20 still admitted");
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	{
		u8 c[3] = { 0x80, 0x00, 0x01 };   /* IP options: DHCP enabled */
		expect(olt(OMCI_ACT_SET, 134, 0, c, 3) == 0, "host addr: the OLT enables DHCP on ME 134 0");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "olt_address") &&
	       s->host.address && !strcmp(s->host.address, "dhcp") && !strcmp(s->reason, "module_ip_host") && lan_list(v, 12) == 2 &&
	       v[1] == 20 && ov_rule_n(9) == 0, "host addr: the OLT addresses the IP host itself -> kept on the module, address dhcp");
	{
		u8 c[3] = { 0x80, 0x00, 0x00 };   /* DHCP off, no address */
		(void)olt(OMCI_ACT_SET, 134, 0, c, 3);
	}
	(void)compile(&none);
	expect(svc_by(0x0003) && svc_by(0x0003)->host.passed && !svc_by(0x0003)->host.address && lan_list(v, 12) == 3,
	       "host addr: the OLT takes its addressing back -> passed again");
	/* CANNOT BE DONE (clause 4): two takers, a filter not by the VID alone — each said by name, a conflict of the module's */
	thaad_line(true, 4);
	{
		u16 thirty = 30;
		mk_gem_pair(&C, &M, &K, 0x0006, 4000, 30);
		expect(port(0x0006, 0x0000, 6, 5, 0x0006) == 0, "host dup: a second GEM IW TP port");
		(void)filter84(0x0006, &thirty, 1, 4);
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "two_services") && lan_list(v, 12) == 2 && v[1] == 20 &&
	       svc_by(0x0006) && svc_by(0x0006)->host.has && svc_by(0x0006)->host.kept && !strcmp(svc_by(0x0006)->host.kept, "two_services") &&
	       !strcmp(svc_by(0x0006)->reason, "module_ip_host") && exit_conflict(30, "two services of the router's bridge take it"),
	       "host dup: two services take 30 -> not passed (it would go up both), each one says so, a conflict names it");
	thaad_line(true, 0x0c);   /* the router's port filters on the whole TCI (VID + priority) */
	(void)compile(&none);
	s = svc_by(0x0003);
	{
		bool module = true;
		for (u32 i = 0; i < m->nconf; i++)
			if (m->conf[i].rule == 8)
				module = module && m->conf[i].src == OMCID_PL_BY_MODULE;
		expect(s && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "router_filter") &&
		       exit_conflict(30, "it does not select by the VLAN alone") && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1),
		       "host filter: a TCI list (30 at one priority only) -> not passed, a conflict says why");
		expect(svc_by(0x0002) && !strcmp(svc_by(0x0002)->delivered, "no") && !strcmp(svc_by(0x0002)->reason, "router_filter") &&
		       exit_conflict(20, "it does not select by the VLAN alone"),
		       "host filter: ... and 20 (no endpoint): not delivered, reason router_filter, its own conflict");
		/* R8 passes the OLT's VLANs to the router by the module's own rule — in the model and the document */ /*@ TASKS #787 (W1399) */
		expect(module, "conflict source: the R8 conflict is the module's");
		expect(strstr(svc_doc_now(), "\"rule\":\"R8\",\"source\":\"module\"") != NULL,
		       "conflict source: the document says source module for R8");
	}
	/* SIP from the OLT (stored by the default policy: omcid models no ME 150) -> voice; kept by the owner -> needs_phone */
	thaad_line(true, 4);
	{
		u8 c[2] = { 0, 0 };
		(void)olt(OMCI_ACT_CREATE, 150, 0x0001, c, 2);
		expect(omcid_accept_kind(150, 0x0001, NULL) == 1 && omcid_accept_class_held(150), "host sip: the OLT's SIP agent stored");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && s->host.sip && !strcmp(s->purpose, "voice") && !strcmp(s->purpose_src, "sip") && !strcmp(s->delivered, "yes"),
	       "host sip: the OLT set up SIP -> voice, and delivered to the router");
	(void)omcid_svc_intent_parse(NULL, NULL, "30", &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !strcmp(s->reason, "needs_phone"), "host sip: kept on the module -> needs_phone");
	/* who else the OLT gave the VLAN to decides nothing: with no IP-host port at all 30 leaves at the router's port the same */
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && !s->host.has && svc_pair(s, true, 30, 30) && svc_pair(s, false, 30, 30) &&
	       !strcmp(s->decision, "admitted") && lan_list(v, 12) == 3,
	       "exit: no IP-host port -> 30 admitted all the same (no endpoint on the subscriber side), delivered both ways");
}
OMCID_UTEST(t_place_host);

/* one unicast service whose filter takes VLAN 10 — which the router's port admits by the OLT's own list, so its exit is the
 * OLT's — and, when `on_svc`, also VLAN 30, the VLAN of the OLT's IP host (bridge port 0x0005 -> ME 134 0), which the OLT
 * addresses itself (DHCP on), so 30 is held back on the module */
static void ht_line(bool on_svc)
{
	static const u16 both[2] = { 10, 30 }, ten = 10, thirty = 30;
	u8 c[3] = { 0x80, 0x00, 0x01 };   /* IP options: DHCP enabled */
	fix(false);
	bridge(0x0000);
	mk_gem_pair(&C, &M, &K, 0x0001, 1418, 20);
	expect(port(0x0001, 0x0000, 1, 5, 0x0001) == 0, "host named: the service's GEM IW TP bridge port");
	(void)filter84(0x0001, on_svc ? both : &ten, on_svc ? 2 : 1, 4);
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "host named: the router's bridge port");
	(void)filter84(0x0004, &ten, 1, 4);
	expect(port(0x0005, 0x0000, 5, 4, 0x0000) == 0, "host named: the OLT's IP-host bridge port (TP type 4 -> ME 134 0)");
	(void)filter84(0x0005, &thirty, 1, 4);
	expect(olt(OMCI_ACT_SET, 134, 0, c, 3) == 0, "host named: the OLT enables DHCP on ME 134 0");
}

/* "The line's one unnamed service is the internet" never counts a service the module's own IP host sits on. The `!host` term
 * guards exactly this: a delivered unicast service whose exit is the OLT's (no VLAN of it admitted by the module) and whose
 * filter also takes a VLAN the module holds back at its IP host (here the OLT addresses the host). Where the host's VLAN is
 * passed to the router instead, the module made that exit and `!exit_by` already excludes the service; a host that makes the
 * service voice or management is excluded by its purpose. The twin without the IP host's VLAN on the service is the
 * internet. */
/*@ the mutant cli_mutants.py host_named_internet (the `!host` term, omcid_place.c svc_columns) — survived until this test:
 * no other test has an IP host on a service whose exit the OLT made (W895 / TASKS #897 follow-up) */
static void t_place_host_named(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	ht_line(true);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && s->host.has && s->host.port == 0x0005 && !s->host.passed && s->host.kept &&
	       !strcmp(s->host.kept, "olt_address") && !(s->rules & (1u << 7)) && s->decision && strcmp(s->decision, "admitted"),
	       "host owner (named): the service is delivered by the OLT's own exit (10) and carries the IP host's VLAN 30, held back");
	expect(s && !strcmp(s->purpose, "unknown") && !s->purpose_src,
	       "host owner (named): the one unnamed service the module's IP host sits on is NOT the internet");
	ht_line(false);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && !s->host.has && !strcmp(s->purpose, "internet") && s->purpose_src &&
	       !strcmp(s->purpose_src, "only_service"),
	       "host owner (named): the same line, the service without the IP host's VLAN -> the internet (only_service)");
}
OMCID_UTEST(t_place_host_named);

/* THE IPv6 IP HOST (r684 RV2, the review's LATER-4): the IP-host port names a ME 347 (no ME 134 has its id: host_me) — its VLAN
 * is held back on ME 134's terms: the OLT's Set of IP options (attr 1) or the IPv6 address (attr 5) leaving an addressing netifd
 * is handed (the enable bit with DHCPv6, or static with an address); taken back (IP options 0) -> passed again */
static void t_place_host_ipv6(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	u16 v[12], thirty = 30;
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	(void)mib_me_create(&M, 347, 0x0001, NULL);
	expect(port(0x0005, 0x0000, 5, 4, 0x0001) == 0, "host6: the OLT's IP-host bridge port (TP type 4 -> ME 347 1, no ME 134 1)");
	(void)filter84(0x0005, &thirty, 1, 4);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && s->host.has && s->host.cls == 347 && s->host.inst == 1 && s->host.passed && !s->host.kept && !s->host.address &&
	       lan_list(v, 12) == 3, "host6: ME 347 the OLT has not addressed -> 30 passed to the router (admitted), class 347");
	{
		u8 c[3] = { 0x80, 0x00, 0x03 };   /* IP options: the IPv6 stack enabled, DHCPv6 */
		expect(olt(OMCI_ACT_SET, 347, 1, c, 3) == 0, "host6 addr: the OLT enables DHCPv6 on ME 347 1");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "olt_address") &&
	       s->host.address && !strcmp(s->host.address, "dhcp") && !strcmp(s->reason, "module_ip_host") && lan_list(v, 12) == 2 &&
	       v[1] == 20, "host6 addr: the OLT addresses the IPv6 host itself (DHCPv6) -> held back (olt_address), address dhcp");
	{
		u8 c[19] = { 0x88, 0x00, 0x01, 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x05 };   /* static, 2001:db8::5 */
		expect(olt(OMCI_ACT_SET, 347, 1, c, 19) == 0, "host6 addr: the OLT sets ME 347 1 static with an address");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "olt_address") && s->host.address &&
	       !strcmp(s->host.address, "static") && lan_list(v, 12) == 2,
	       "host6 addr: a static IPv6 address the OLT set -> held back (olt_address), address static");
	{
		u8 c[3] = { 0x80, 0x00, 0x00 };   /* the IPv6 stack off: no interface */
		(void)olt(OMCI_ACT_SET, 347, 1, c, 3);
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && s->host.passed && !s->host.kept && !s->host.address && lan_list(v, 12) == 3,
	       "host6 addr: the OLT takes its addressing back -> passed again");
}
OMCID_UTEST(t_place_host_ipv6);

/*@ W1131 (thaad r677, 2026-11-06; the user: "We should deliver the traffic as the OLT requests unless we cannot do it physically
 * because the hardware is not capable"): thaad's own shape — the router's bridge port 0x0004 on PPTP 0x0101 with ME 84 VLAN 10,
 * forward operation 4 (tagged by VID, untagged discarded), no ME 171, no ME 78 (his OLT's Create was refused on the unit,
 * result 3: the r674 recording) — delivers VLAN 10 TAGGED both ways, as his OLT asked and as r674 did; no row is invented for
 * the router's untagged frames. The owner's one-step changes (the Connection page's Change…, connection.js deliveryEdit:
 * untagged = uvlan V, tagged = tvlan "V:V") do what they say. DATA (W1131): the r674 recording replayed through r677's omcid,
 * ME 78 left out, gave the tester's r677 map (untagged -> 10, 10 -> untagged downstream) — the shape the first check refuses */
static void t_place_r9_delivery(void)
{
	struct omcid_intent in;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	memset(&in, 0, sizeof in);
	thaad_line(true, 4);
	expect(compile(&in) > 0, "r9 delivery: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0 && ov_rule_n(7) == 0 && s &&
	       svc_pair(s, true, 10, 10) && svc_pair(s, false, 10, 10) && !svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       !svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") &&
	       s->r_vid == 10 && !strcmp(s->decision, "passed"),
	       "r9 delivery olt: as the OLT set the router's port -> VLAN 10 tagged both ways, no untagged row invented (r677's regression)");
	expect(strstr(m->ut.why, "no service") != NULL && m->ut.vid == OMCID_PL_VID_UNTAGGED,
	       "r9 delivery olt: untagged frames cross P unchanged and no service takes them: said");
	(void)omcid_svc_intent_parse(NULL, "10:10", NULL, &in);
	expect(compile(&in) > 0, "r9 delivery tvlan: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OLT && s && svc_pair(s, true, 10, 10) && svc_pair(s, false, 10, 10) &&
	       !svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override"),
	       "r9 delivery tvlan: tvlan 10:10 (Change… -> tagged) -> VLAN 10 tagged both ways, by the owner");
	(void)omcid_svc_intent_parse("10", NULL, NULL, &in);
	expect(compile(&in) > 0, "r9 delivery uvlan: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OWNER && m->ut.vid == 10 && s && svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !svc_pair(s, false, 10, 10) && !strcmp(s->d_choice, "untagged") &&
	       !strcmp(s->d_by, "owner") && s->purpose_src && !strcmp(s->purpose_src, "only_service"),
	       "r9 delivery uvlan: uvlan 10 (Change… -> untagged) -> VLAN 10 untagged both ways, by the owner (downstream never 10 -> 10)");
}
OMCID_UTEST(t_place_r9_delivery);

/*@ defect B (W1121 §3): a translation whose VID the router's own bridge port drops reaches no service — the map said `yes` /
 * owner_override for thaad's tvlan 30:30 while the GPE dropped 30 at the router's port (the line without its IP-host port, so
 * no arm of R8 admitted 30 there). The exit rule now admits 30 whatever the owner sets (t_place_host); a TCI list on the
 * router's port cannot take it, so the setting is NOT in force there, and the service is still not delivered */
static void t_place_host_defect_b(void)
{
	struct omcid_intent in;
	const struct omcid_pl_svc *s;
	thaad_line(false, 0x0c);
	(void)omcid_svc_intent_parse(NULL, "30:30", NULL, &in);
	(void)compile(&in);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !svc_pair(s, true, 30, 30) && omcid_place_map()->tr_st[0].carried == -1 &&
	       !(omcid_place_map()->tr_placed & 1u) && strstr(omcid_place_map()->tr_st[0].why, "does not admit VLAN 30") &&
	       !strcmp(omcid_place_map()->tr_st[0].reason, OMCID_PL_R_FILTER_REFUSES) && !strcmp(s->d_by, "engine"),
	       "defect b: tvlan 30:30, the router's port drops 30 and cannot take it -> not in force, bp 0x0003 not delivered");
}
OMCID_UTEST(t_place_host_defect_b);

/* the router's port's ME 84 set by the OLT to `n` VIDs (attributes 1 / 3; its forward operation as it was) */
static void lan_filter_set(const u16 *vid, u8 n)
{
	u8 c[2 + 24 + 1];
	memset(c, 0, sizeof c);
	set_be16(c, 0xa000);
	for (u8 i = 0; i < n; i++)
		set_be16(c + 2 + 2 * i, vid[i]);
	c[26] = n;
	expect(olt(OMCI_ACT_SET, 84, 0x0004, c, sizeof c) == 0, "exit: the OLT sets the router's port's VLAN list");
}

/* the owner's entry for operator VLAN v in the map (tvlan i), or uvlan when i < 0 */
static const struct omcid_pl_local *own_st(s32 i)
{
	return i < 0 ? &omcid_place_map()->untag_st : &omcid_place_map()->tr_st[i];
}

/*@ THE EXIT RULE WITH THE OWNER'S SETTINGS (thaad's r682 line: tvlan 10:10,20:20,30:30 — tester_logs/2026-11-21_r682_thaad_huawei;
 * the router's port 0x0004 filters VLAN 10, forward operation 4; VLAN 30 ends at the OLT's IP-host port; VLAN 20's port 0x0002
 * has no other way to the subscriber side): 20 and 30 leave at the router's port by the exit rule (the module's entry, R8),
 * the owner's entries choose their form and are in force with no "but"; the entries removed leave the services delivered,
 * tagged as the OLT sends them (no setting is needed for a VLAN to reach the router) */
static void t_place_exit_owner(void)
{
	struct omcid_intent in;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	const struct omcid_ov *e;
	u16 v[12];
	u8 b[24];
	thaad_line(true, 4);
	(void)omcid_svc_intent_parse(NULL, "10:10,20:20,30:30", NULL, &in);
	expect(compile(&in) > 0, "exit owner: compiled");
	e = ov_find(OMCID_OV_ATTR, 84, 0x0004, 1);
	expect(lan_list(v, 12) == 3 && v[0] == 10 && v[1] == 20 && v[2] == 30 && e && e->rule == 8,
	       "exit owner: the router's port admits 10, 20 and 30 (the module's entry: none of them is held back)");
	expect(olt_get(84, 0x0004, 1, b, 24) == 0 && b[0] == 0 && b[1] == 10 && !b[2] && !b[3],
	       "exit owner: the OLT reads back its own list (10 alone)");
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 20, 20) && svc_pair(s, false, 20, 20) && s->r_vid == 20 &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override") && !s->reason &&
	       (s->rules & (1u << 6)) && (s->rules & (1u << 7)),
	       "exit owner: bp 0x0002 (20) delivered both ways 20 <-> 20, tagged by the owner (R7), its exit the module's (R8)");
	expect((m->tr_placed & 7u) == 7u && own_st(1)->carried == 1 && !strcmp(own_st(1)->reason, OMCID_PL_R_IN_FORCE) &&
	       !strstr(own_st(1)->why, "but") && strstr(own_st(1)->why, "bp:0x0002"),
	       "exit owner: tvlan 20:20 in force, carried by bp 0x0002, no \"but\"");
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && s->host.passed && (s->rules & (1u << 7)) && svc_pair(s, true, 30, 30),
	       "exit owner: the IP host's 30 passed");
	expect(svc_by(0x0001) && !strcmp(svc_by(0x0001)->delivered, "yes") && svc_pair(svc_by(0x0001), false, 10, 10),
	       "exit owner: bp 0x0001 (10) as before");
	/* the other forms of the choice: untagged (uvlan 20) and another VLAN (tvlan 3001:20) — the bridge sees 20 both times */
	(void)omcid_svc_intent_parse("20", NULL, NULL, &in);
	(void)compile(&in);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 20) && !strcmp(s->d_choice, "untagged") &&
	       !strcmp(s->d_by, "owner") && m->untag_placed && lan_list(v, 12) == 3 && v[1] == 20,
	       "exit owner: uvlan 20 -> the router's untagged frames to 20, by the owner");
	(void)omcid_svc_intent_parse(NULL, "3001:20", NULL, &in);
	(void)compile(&in);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 3001, 20) && s->r_vid == 3001 && !strcmp(s->d_choice, "vlan") &&
	       !strcmp(s->d_by, "owner") && (m->tr_placed & 1u), "exit owner: tvlan 3001:20 -> the router sends 3001");
	/* THE ENTRIES REMOVED: the exit stands (the module's), the services delivered as the OLT sends them */
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	s = svc_by(0x0002);
	expect(lan_list(v, 12) == 3 && v[1] == 20 && ov_find(OMCID_OV_ATTR, 84, 0x0004, 1)->rule == 8 && s &&
	       !strcmp(s->delivered, "yes") && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") &&
	       !strcmp(s->decision, "admitted"),
	       "exit owner removed: 20 still leaves at the router's port, tagged as the OLT sends it, by the engine");
}
OMCID_UTEST(t_place_exit_owner);

/*@ clause 1 (the OLT's provisioning stands) and the forward operations the corpus shows at the router's port (ME 84 attribute 2
 * in every recorded session: 0x10, 4, 0, 3 — W1334 part V1 §2), with NO setting: a positive VID list (0x10 / 4 / 3) takes 20 and
 * 30 by the list; op 0 passes every tagged frame (nothing to add: the OLT's exit); a TCI list (0x0c) or a tagged-frame drop (1)
 * cannot take a VID by the VID alone: not delivered, reason router_filter, a conflict */
static void t_place_exit_ops(void)
{
	static const u8 ops[] = { 0x10, 4, 3, 0, 0x0c, 1 };
	static const u16 all3[3] = { 10, 20, 30 };
	struct omcid_intent in;
	const struct omcid_pl_svc *s;
	u16 v[12];
	memset(&in, 0, sizeof in);
	for (u32 k = 0; k < sizeof ops; k++) {
		bool list = ops[k] == 0x10 || ops[k] == 4 || ops[k] == 3, all = ops[k] == 0;
		thaad_line(false, ops[k]);
		(void)compile(&in);
		s = svc_by(0x0002);
		if (list)
			expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 20, 20) && svc_pair(s, false, 20, 20) &&
			       !strcmp(s->d_by, "engine") && !strcmp(s->decision, "admitted") && lan_list(v, 12) == 3 && v[1] == 20 &&
			       v[2] == 30, "exit ops: a positive VID list -> 20 and 30 added, delivered both ways, decision admitted");
		else if (all)
			expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 20, 20) && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) &&
			       !strcmp(s->decision, "passed") && !(s->rules & (1u << 7)),
			       "exit ops: op 0 passes every tagged frame -> nothing added, the OLT's exit (decision passed)");
		else
			expect(s && !strcmp(s->delivered, "no") && !strcmp(s->reason, "router_filter") &&
			       !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) && exit_conflict(20, "it does not select by the VLAN alone"),
			       "exit ops: a filter not by the VID alone -> nothing added, reason router_filter, said by name");
	}
	/* clause 1: the OLT's own list admits every service's VLAN -> no overlay; every exit the OLT's. Reached from a compile that
	 * admitted 20 and 30: the overlay of the router's port is undone (its cause has left) */
	thaad_line(false, 4);
	(void)compile(&in);
	expect(lan_list(v, 12) == 3, "exit olt: first the OLT's list holds 10 alone -> 20 and 30 admitted");
	lan_filter_set(all3, 3);
	(void)compile(&in);
	expect(!ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 3) && svc_by(0x0002) &&
	       !strcmp(svc_by(0x0002)->delivered, "yes") && !strcmp(svc_by(0x0002)->decision, "passed") && svc_by(0x0003) &&
	       !strcmp(svc_by(0x0003)->decision, "passed") && !(svc_by(0x0003)->rules & (1u << 7)),
	       "exit olt: the OLT's list admits 10, 20 and 30 -> nothing added, the OLT's exits (decision passed, no R8)");
	/*@ the owner's tvlan on a filter that cannot take it: not in force, said (W1334 part V1's verdict, now by the one set) */
	thaad_line(false, 0x0c);
	(void)omcid_svc_intent_parse(NULL, "20:20", NULL, &in);
	(void)compile(&in);
	expect(!(omcid_place_map()->tr_placed & 1u) && own_st(0)->carried == -1 &&
	       !strcmp(own_st(0)->reason, OMCID_PL_R_FILTER_REFUSES) && strstr(own_st(0)->why, "not in force") &&
	       strstr(own_st(0)->why, "it does not select by the VLAN alone") && !strcmp(svc_by(0x0002)->d_by, "engine"),
	       "exit ops: tvlan 20:20 on a TCI list -> not in force, its why names the filter");
}
OMCID_UTEST(t_place_exit_ops);

/* clause 3 (held back by default, the owner's entry lifts it) and clause 4 (cannot be done: the list full — never a partial
 * entry —, two services taking the VLAN); a VLAN no service carries; a replaced pair lifts nothing */
static void t_place_exit_limits(void)
{
	static const u16 eleven[11] = { 10, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110 };
	static const u16 twelve[12] = { 10, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111 };
	struct omcid_intent in;
	const struct omcid_pl_svc *s;
	u16 v[12];
	u8 b[24];
	memset(&in, 0, sizeof in);
	/* the list full: 20 and 30 have no room, the OLT's list as written */
	thaad_line(false, 4);
	lan_filter_set(twelve, 12);
	(void)compile(&in);
	expect(!ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) && svc_by(0x0002) && !strcmp(svc_by(0x0002)->delivered, "no") &&
	       !strcmp(svc_by(0x0002)->reason, "router_filter") && !strcmp(svc_by(0x0003)->reason, "router_filter") &&
	       exit_conflict(20, "it already lists 12 VLANs") && exit_conflict(30, "it already lists 12 VLANs") &&
	       olt_get(84, 0x0004, 1, b, 24) == 0 && b[23] == 111,
	       "exit full: the router's port lists 12 VLANs -> 20 and 30 not added, router_filter, said by name; the OLT's list as written");
	(void)omcid_svc_intent_parse(NULL, "20:20", NULL, &in);
	(void)compile(&in);
	expect(!(omcid_place_map()->tr_placed & 1u) && own_st(0)->carried == -1 &&
	       !strcmp(own_st(0)->reason, OMCID_PL_R_FILTER_REFUSES) && strstr(own_st(0)->why, "already lists 12 VLANs") &&
	       !strcmp(svc_by(0x0002)->d_by, "engine"), "exit full: tvlan 20:20 -> not in force, said by name");
	/* eleven of the OLT's: one place left — the first service's VLAN takes it (20), the next (the IP host's 30) is refused whole */
	memset(&in, 0, sizeof in);
	thaad_line(true, 4);
	lan_filter_set(eleven, 11);
	(void)compile(&in);
	s = svc_by(0x0003);
	expect(lan_list(v, 12) == 12 && v[11] == 20 && svc_by(0x0002) && !strcmp(svc_by(0x0002)->delivered, "yes") && s &&
	       !strcmp(s->delivered, "no") && s->host.kept && !strcmp(s->host.kept, "router_filter") &&
	       exit_conflict(30, "it already lists 12 VLANs"),
	       "exit full: 11 + 20 fill the list -> the IP host's 30 refused by name (router_filter), never a partial entry");
	/* two services take 20: not added (the other would receive it); 30 still admitted */
	thaad_line(false, 4);
	{
		u16 twenty = 20;
		mk_gem_pair(&C, &M, &K, 0x0006, 4000, 30);
		expect(port(0x0006, 0x0000, 6, 5, 0x0006) == 0, "exit dup: a second GEM IW TP port");
		(void)filter84(0x0006, &twenty, 1, 4);
	}
	(void)compile(&in);
	expect(lan_list(v, 12) == 2 && v[1] == 30 && !strcmp(svc_by(0x0002)->delivered, "no") &&
	       !strcmp(svc_by(0x0002)->reason, "duplicate_upstream") && !strcmp(svc_by(0x0006)->reason, "duplicate_upstream") &&
	       exit_conflict(20, "two services of the router's bridge take it"),
	       "exit dup: two services take 20 -> not added, each one duplicate_upstream, a conflict names it; 30 admitted");
	(void)omcid_svc_intent_parse(NULL, "20:20", NULL, &in);
	(void)compile(&in);
	expect(!(omcid_place_map()->tr_placed & 1u) && strstr(own_st(0)->why, "two services of the router's bridge take it") &&
	       lan_list(v, 12) == 2, "exit dup: tvlan 20:20 cannot lift it (it cannot be done) -> not in force, said");
	/* HELD BACK: the owner's management VLAN; the owner's entry for it lifts it */
	memset(&in, 0, sizeof in);
	thaad_line(false, 4);
	(void)omcid_svc_intent_parse(NULL, NULL, "20", &in);
	(void)compile(&in);
	s = svc_by(0x0002);
	expect(lan_list(v, 12) == 2 && v[1] == 30 && s && !strcmp(s->delivered, "no") && !strcmp(s->reason, "mgmt_vlan") &&
	       !strcmp(s->purpose, "management") && !exit_conflict(20, ""),
	       "exit mgmt: mgmt_vlan 20 -> held back (the module ends it), reason mgmt_vlan, no conflict; 30 admitted");
	(void)omcid_svc_intent_parse(NULL, "20:20", "20", &in);
	(void)compile(&in);
	s = svc_by(0x0002);
	expect(lan_list(v, 12) == 3 && v[1] == 20 && ov_find(OMCID_OV_ATTR, 84, 0x0004, 1)->rule == 7 &&
	       strstr(ov_find(OMCID_OV_ATTR, 84, 0x0004, 1)->note, "the owner's uvlan / tvlan") && s &&
	       !strcmp(s->delivered, "yes") && !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override") &&
	       !(s->rules & (1u << 7)) && (omcid_place_map()->tr_placed & 1u),
	       "exit mgmt lifted: tvlan 20:20 with mgmt_vlan 20 -> 20 admitted by the owner (R7's entry), delivered, in force");
	/* a replaced pair names nothing: 20:20 then 20:10 (the same router VLAN) leaves 20 held */
	(void)omcid_svc_intent_parse(NULL, "20:20,20:10", "20", &in);
	(void)compile(&in);
	expect(lan_list(v, 12) == 2 && v[1] == 30 && !strcmp(own_st(0)->reason, OMCID_PL_R_PAIR_REPLACED) &&
	       !strcmp(svc_by(0x0002)->reason, "mgmt_vlan"), "exit replaced: a replaced pair lifts nothing (20 held)");
	/* HELD BACK: an IP host the OLT addressed itself; the owner's tvlan 30:30 lifts it — the IP host keeps it too */
	memset(&in, 0, sizeof in);
	thaad_line(true, 4);
	{
		u8 c[3] = { 0x80, 0x00, 0x01 };   /* IP options: DHCP enabled */
		expect(olt(OMCI_ACT_SET, 134, 0, c, 3) == 0, "exit addr: the OLT enables DHCP on ME 134 0");
	}
	(void)compile(&in);
	expect(lan_list(v, 12) == 2 && v[1] == 20 && svc_by(0x0003) && !strcmp(svc_by(0x0003)->reason, "module_ip_host") &&
	       !strcmp(svc_by(0x0003)->host.kept, "olt_address"), "exit addr: held back (olt_address), 20 admitted");
	(void)omcid_svc_intent_parse(NULL, "30:30", NULL, &in);
	(void)compile(&in);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && s->host.passed && !s->host.kept && !strcmp(s->d_by, "owner") &&
	       lan_list(v, 12) == 3 && v[2] == 30 && ov_find(OMCID_OV_ATTR, 84, 0x0004, 1)->rule == 7 &&
	       mib_me_find(&M, 47, 0x0005) != NULL,
	       "exit addr lifted: tvlan 30:30 over an IP host the OLT addressed -> 30 admitted by the owner; the IP host's port stays");
	/* a VLAN no service of the OLT's carries: nothing added for it; in force, not carried */
	thaad_line(false, 4);
	(void)omcid_svc_intent_parse(NULL, "99:99", NULL, &in);
	(void)compile(&in);
	expect(lan_list(v, 12) == 3 && (omcid_place_map()->tr_placed & 1u) && own_st(0)->carried == 0 &&
	       !strcmp(own_st(0)->reason, OMCID_PL_R_NOT_CARRIED) && strstr(own_st(0)->why, "no service of the OLT carries VLAN 99"),
	       "exit none: tvlan 99:99 (no service carries 99) -> nothing added for it; no service of the OLT carries it");
}
OMCID_UTEST(t_place_exit_limits);

/* THE LIFE OF THE SET: compiling twice changes nothing (no write); a Save & Apply is a live re-programming (omcid's reload hands
 * the intent over and the compile runs at once — no MIB reset, no re-registration; the router's port's filter re-made in the
 * driver: its DELETE + CREATE); the cause leaving undoes it (the owner's management VLAN held back, the OLT deleting the
 * service); the OLT re-creating the router's port's ME 84 (what a re-registration does) and a MIB rebuilt get it back at the
 * next compile, with no setting */
static void t_place_exit_live(void)
{
	struct omcid_intent in, none;
	u16 v[12], w[12], ten = 10;
	u32 gen, tf, n0;
	u8 b[24];
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	omcid_svc_init(&C);
	(void)omcid_svc_intent_set(&C, &none);
	expect(lan_list(v, 12) == 3 && v[1] == 20 && v[2] == 30, "exit live: no setting -> 20 and 30 admitted at once");
	/* compiling twice changes nothing: the same entries, the same list, no filter re-made in the driver */
	n0 = omcid_overlay_count();
	tf = g_tf_next;
	(void)compile(&none);
	expect(omcid_overlay_count() == n0 && lan_list(w, 12) == 3 && !memcmp(v, w, 3 * sizeof v[0]) && g_tf_next == tf,
	       "exit live: a second compile -> the same overlay, no write to the driver");
	gen = M.gen;
	(void)omcid_svc_intent_parse(NULL, NULL, "20", &in);
	expect(omcid_svc_intent_set(&C, &in) == 0 && lan_list(v, 12) == 2 && v[1] == 30 && M.gen == gen && g_tf_next > tf &&
	       !strcmp(svc_by(0x0002)->delivered, "no"),
	       "exit live: mgmt_vlan 20 applied -> 20 leaves the router's port at once, the filter re-made in the driver, the same MIB");
	tf = g_tf_next;
	expect(omcid_svc_intent_set(&C, &none) == 0 && lan_list(v, 12) == 3 && v[1] == 20 && g_tf_next > tf &&
	       !strcmp(svc_by(0x0002)->delivered, "yes"), "exit live: the setting removed -> 20 admitted again at once");
	/* the OLT deletes and re-creates the router's port's filter, as at a re-registration: back at the next compile */
	expect(olt(OMCI_ACT_DELETE, 84, 0x0004, NULL, 0) == 0 && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1),
	       "exit live: the OLT deletes ME 84 0x0004 -> the overlay goes with it");
	(void)filter84(0x0004, &ten, 1, 4);
	omcid_svc_tick(&C, 5000);
	omcid_svc_tick(&C, 7000);
	expect(lan_list(v, 12) == 3 && olt_get(84, 0x0004, 1, b, 24) == 0 && b[1] == 10 && !b[3] &&
	       !strcmp(svc_by(0x0002)->delivered, "yes"),
	       "exit live: the OLT's new filter (10) -> 20 and 30 admitted again at the next compile; the OLT reads its own list");
	/* the cause leaves: the OLT deletes the service's bridge port -> its VLAN leaves the router's port */
	expect(olt(OMCI_ACT_DELETE, 47, 0x0002, NULL, 0) == 0, "exit live: the OLT deletes bp 0x0002");
	omcid_svc_tick(&C, 9000);
	omcid_svc_tick(&C, 11000);
	expect(lan_list(v, 12) == 2 && v[1] == 30 && !svc_by(0x0002), "exit live: bp 0x0002 gone -> 20 leaves the router's port");
	/* the OLT's MIB reset and its provisioning again (the template's PPTP and IP host made as fix() makes them): nothing of the
	 * overlay is left, the next compile places it again with no setting */
	expect(olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0) == 0 && M.gen != gen && !mib_me_find(&M, 84, 0x0004) &&
	       !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1), "exit live: the OLT resets the MIB -> nothing of the overlay left");
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);   /* (the template's PPTP on LAN 0, as fix() maps it) */
	(void)mib_me_create(&M, 134, 0, NULL);
	omcid_iphost_settle(NULL, &M);   /* (the build's end: THE IP host bound) */
	thaad_prov(false, 4);
	omcid_svc_tick(&C, 13000);
	omcid_svc_tick(&C, 15000);
	expect(lan_list(v, 12) == 3 && v[1] == 20 && v[2] == 30 && !strcmp(svc_by(0x0002)->delivered, "yes"),
	       "exit live: the OLT provisions the line again -> 20 and 30 admitted again, with no setting");
}
OMCID_UTEST(t_place_exit_live);

/*@ THE BRIDGE-PORT ROW'S VLAN FILTER AND A LATER ME 47 UPDATE: the ME 47 update starts from a fresh, zeroed bridge-port row
 * (omci_api_mac_bridge_port_config_data_update -> bridge_port_add, stock2 @0x445504), while the port's ME 84 wrote its filter
 * index, its enables and the untagged-drop pair into that row. Every path that re-runs a port's ME 47 update must leave the
 * row's filter state as the ME 84 has it: the OLT's Set of ME 47, the refresh the compile runs for R1 (another port held the
 * LAN), a refresh of the port. A probe of the row the fake driver holds after each */
struct bp_tf { u32 eg_en, eg_idx, in_en, in_idx, eg_ud, in_ud; };
static struct bp_tf bp_tf_of(u16 me47)
{
	struct bp_tf t;
	u32 bp = 0xffffu;
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, me47, &bp);
	t.eg_en = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TAGGING_EGRESS_EN);
	t.eg_idx = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TAGGING_FILTER_EGRESS);
	t.in_en = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TAGGING_INGRESS_EN);
	t.in_idx = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TAGGING_FILTER_INGRESS);
	t.eg_ud = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_EGRESS_UNTAGGED_DROP);
	t.in_ud = rowget(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_INGRESS_UNTAGGED_DROP);
	return t;
}
static bool bp_tf_same(struct bp_tf a, struct bp_tf b)
{
	return a.eg_en == b.eg_en && a.eg_idx == b.eg_idx && a.in_en == b.in_en && a.in_idx == b.in_idx && a.eg_ud == b.eg_ud &&
	       a.in_ud == b.in_ud;
}

static void t_place_bp_filter_kept(void)
{
	struct omcid_intent none;
	struct bp_tf r0, a0, r;
	u8 prio[4] = { 0x08, 0x00, 0x00, 0x05 };   /* attribute 5 (port priority) = 5 */
	u8 depth[3] = { 0x00, 0x08, 0x00 };         /*@ attribute 13 (MAC learning depth) = 0: the Huawei OLT's Set after its ME 84
						     * (thaad #3278, Micallan #49560 — tester_logs, run-omci_trace) */
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	(void)compile(&none);
	r0 = bp_tf_of(0x0004);
	a0 = bp_tf_of(0x0002);
	expect(r0.eg_en == 1 && r0.eg_idx != 0 && r0.eg_ud == 1 && a0.in_en == 1 && a0.in_idx != 0,
	       "bp filter: the router's port row filters (egress, the exit rule's list) and the ANI port's (ingress), as programmed");
	expect(olt(OMCI_ACT_SET, 47, 0x0004, depth, sizeof depth) == 0 && bp_tf_same(bp_tf_of(0x0004), r0),
	       "bp filter: the Huawei OLT's Set of the router's ME 47 (learning depth 0, after its ME 84) -> its filter state unchanged");
	expect(olt(OMCI_ACT_SET, 47, 0x0004, prio, sizeof prio) == 0, "bp filter: the OLT sets ME 47 0x0004's port priority");
	r = bp_tf_of(0x0004);
	expect(bp_tf_same(r, r0), "bp filter: the OLT's Set of the router's ME 47 -> its row's filter state unchanged");
	expect(olt(OMCI_ACT_SET, 47, 0x0002, prio, sizeof prio) == 0 && bp_tf_same(bp_tf_of(0x0002), a0),
	       "bp filter: the OLT's Set of an ANI port's ME 47 -> its row's filter state unchanged");
	expect(omcid_me_refresh(&C, &M, mib_me_find(&M, 47, 0x0004)) == OMCI_MR_OK && bp_tf_same(bp_tf_of(0x0004), r0),
	       "bp filter: a refresh of the router's ME 47 -> its row's filter state unchanged");
	/* R1's re-run: another port wrote the LAN port's own row last — the compile runs the named port's update again */
	omcid_place_lan_bound(&C, 0x0005);
	(void)compile(&none);
	expect(bp_tf_same(bp_tf_of(0x0004), r0), "bp filter: the compile's R1 refresh of the router's port -> its filter state unchanged");
	/* a compile twice: the same */
	(void)compile(&none);
	expect(bp_tf_same(bp_tf_of(0x0004), r0) && bp_tf_same(bp_tf_of(0x0002), a0), "bp filter: compiled again -> unchanged");
}
OMCID_UTEST(t_place_bp_filter_kept);

/* WHO OWNS A FIELD CLEARS IT (r684 RV2, the review's LATER-2): the ME 47 update keeps every field another ME owns
 * (t_place_bp_filter_kept), so the OLT's Delete of a ME 84 must give back what it set — both indexes, both enables and the
 * untagged-drop pair; else a filter whose operation dropped untagged frames (op 4: flags bit 2 clear) left the port dropping
 * them for good. The router's port (UNI side: egress) and an ANI port (ingress): each port's whole row after the Delete equals
 * its row before its ME 84 existed, and stays so across a later ME 47 Set */
static bool bp_row_eq(u16 me47, const u32 *want)
{
	u32 bp = 0xffffu;
	const struct fake_row *fr;
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, me47, &bp);
	fr = fake_row(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, false);
	return fr && !memcmp(fr->data, want, sizeof fr->data);
}

static void t_place_bp_filter84_gone(void)
{
	static const u16 ten = 10, twenty = 20;
	u8 prio[4] = { 0x08, 0x00, 0x00, 0x05 };   /* attribute 5 (port priority) = 5 */
	u32 r0[8], a0[8], bp = 0xffffu;
	const struct fake_row *fr;
	fix(false);
	bridge(0x0000);
	mk_gem_pair(&C, &M, &K, 0x0002, 2698, 21);
	expect(port(0x0002, 0x0000, 2, 5, 0x0002) == 0 && port(0x0004, 0x0000, 4, 1, 0x0101) == 0,
	       "bp filter gone: an ANI port (GEM IW TP) and the router's port, no ME 84");
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, 0x0004, &bp);
	fr = fake_row(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, false);
	expect(fr != NULL, "bp filter gone: the router's port has its bridge-port row");
	if (fr)
		memcpy(r0, fr->data, sizeof r0);
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, 0x0002, &bp);
	fr = fake_row(&K, OMCID_GPE_TBL_BRIDGE_PORT, bp, false);
	if (fr)
		memcpy(a0, fr->data, sizeof a0);
	expect(filter84(0x0004, &ten, 1, 4) == 0 && filter84(0x0002, &twenty, 1, 4) == 0,
	       "bp filter gone: the OLT's ME 84 on both, op 4 (untagged frames dropped)");
	expect(bp_tf_of(0x0004).eg_en == 1 && bp_tf_of(0x0004).eg_ud == 1 && bp_tf_of(0x0004).in_ud == 1 &&
	       bp_tf_of(0x0002).in_en == 1 && bp_tf_of(0x0002).in_ud == 1 && !bp_row_eq(0x0004, r0) && !bp_row_eq(0x0002, a0),
	       "bp filter gone: both rows filter and drop untagged frames, as the ME 84 set them");
	expect(olt(OMCI_ACT_DELETE, 84, 0x0004, NULL, 0) == 0 && olt(OMCI_ACT_DELETE, 84, 0x0002, NULL, 0) == 0,
	       "bp filter gone: the OLT deletes both ME 84");
	expect(bp_row_eq(0x0004, r0) && bp_row_eq(0x0002, a0),
	       "bp filter gone: each port's whole row is its row before the ME 84 (no index, no enable, no untagged drop)");
	expect(olt(OMCI_ACT_SET, 47, 0x0004, prio, sizeof prio) == 0 && bp_tf_of(0x0004).eg_ud == 0 &&
	       bp_tf_of(0x0004).in_ud == 0 && bp_tf_of(0x0004).eg_en == 0,
	       "bp filter gone: a later Set of the router's ME 47 (the update keeps other MEs' fields) -> still no untagged drop");
}
OMCID_UTEST(t_place_bp_filter84_gone);

/* the same line with the OLT's ME 78 holding the router point's slot (the corpus replay's zero body: modes "as is") — the
 * pass-through needs only the router's port to admit 30 */
static void t_place_host_me78(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0, "host 78: ME 78 0x0101 (the zero body) accepted");
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 30, 30) && svc_pair(s, false, 30, 30) && s->host.passed &&
	       strstr(s->why, "ME 78 0x0101"), "host 78: a ME 78 at the router point (as is) -> 30 delivered both ways");
}
OMCID_UTEST(t_place_host_me78);

/* defect A in another bridge: an IP host alone on its bridge with an ANI port (no UNI-side port of the OLT's) — the
 * service ends at the module's IP host, kept (no port of the router's is there) */ /*@ W1121 §2 */
static void t_place_host_other_bridge(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	u16 fifty = 50;
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	bridge(0x0001);
	mk_gem_pair(&C, &M, &K, 0x0007, 4001, 31);
	expect(port(0x0007, 0x0001, 1, 5, 0x0007) == 0 && port(0x0008, 0x0001, 2, 4, 0x0000) == 0, "host bridge: bridge 1's ports");
	(void)filter84(0x0007, &fifty, 1, 4);
	(void)compile(&none);
	s = svc_by(0x0007);
	expect(s && !strcmp(s->delivered, "no") && s->host.has && s->host.port == 0x0008 && s->host.vid == 50 && !s->host.passed &&
	       s->host.kept && !strcmp(s->host.kept, "other_bridge") && !strcmp(s->reason, "module_ip_host") &&
	       !strcmp(s->d_choice, "none") && s->d_olt_vid == OMCID_PL_VID_NULL,
	       "host bridge: its own bridge -> ends at the module's IP host, kept (other_bridge), not choosable");
}
OMCID_UTEST(t_place_host_other_bridge);

/*@ the service-level check: armed at the start, after a re-registration (W1440 TI) and by a router-side change after the start
 * (armed_by says which), answered / unanswered / no_request — what the agent's revert timer reads and a bounded trial collects */
static void t_untag_check(void)
{
	struct omcid_intent a, b;
	const struct omcid_ut_state *t = omcid_ut_state();
	u8 f[400];
	u32 n;
	veip_line(false);
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &a);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &b);
	omcid_svc_init(&C);
	expect(t->check == OMCID_UT_C_OFF, "check: before the start nothing is armed");
	(void)omcid_svc_intent_set(&C, &b);
	expect(t->check == OMCID_UT_C_WATCHING && strstr(svc_doc_now(), "\"state\":\"watching\",") &&
	       strstr(svc_doc_now(), ",\"armed_by\":\"start\","), "check: the start arms it (armed_by start: a boot can come up without service)");
	omcid_svc_tick(&C, OMCID_UT_CHECK_MS);
	expect(t->check == OMCID_UT_C_NO_REQUEST, "check: ... and its window ends (the router asked nothing: no_request)");
	(void)omcid_svc_intent_set(&C, &b);
	expect(t->check == OMCID_UT_C_NO_REQUEST, "check: the same settings again arm nothing");
	omcid_svc_line_restarted(&C);
	expect(t->check == OMCID_UT_C_WATCHING && !t->check_requests && strstr(svc_doc_now(), ",\"armed_by\":\"reregistration\","),
	       "check: a re-registration arms it (armed_by reregistration: an identity change lands through one)");
	omcid_svc_tick(&C, OMCID_UT_CHECK_MS);
	(void)omcid_svc_intent_set(&C, &a);
	expect(t->check == OMCID_UT_C_WATCHING && strstr(svc_doc_now(), ",\"armed_by\":\"router_setting\","),
	       "check: uvlan cleared on a reload -> watching (armed_by router_setting)");
	omcid_svc_tick(&C, 1000);
	expect(omcid_ut_exc_on(), "check: ... with the exception bits set");
	n = fr_dhcp(f, true, 1, -1, false);
	feed(f, n, 1100);
	n = fr_dhcp(f, false, 2, 2007, true);
	f[n - 244 + 28 + 5] ^= 0x01;   /* the OFFER's chaddr: another host's */
	feed(f, n, 1150);
	omcid_svc_tick(&C, 1160);
	expect(t->check == OMCID_UT_C_WATCHING && !t->check_answers, "check: an answer to another host's MAC is none of the router's");
	f[n - 244 + 28 + 5] ^= 0x01;
	feed(f, n, 1200);
	omcid_svc_tick(&C, 1300);
	expect(t->check == OMCID_UT_C_ANSWERED && t->check_vid == 2007 && t->check_proto == OMCID_UT_P_DHCP && !omcid_ut_exc_on() &&
	       strstr(svc_doc_now(), "\"service_check\":{\"state\":\"answered\",\"proto\":\"dhcp\",\"vid\":2007,"),
	       "check: the router's DISCOVER answered on 2007 -> answered, said; the bits cleared");
	(void)omcid_svc_intent_set(&C, &b);
	n = fr_dhcp(f, true, 1, -1, false);
	feed(f, n, 2000);
	feed(f, n, 6000);
	omcid_svc_tick(&C, 2000 + OMCID_UT_CHECK_MS);
	expect(t->check == OMCID_UT_C_UNANSWERED && t->check_requests == 2, "check: two requests, no answer in the window -> unanswered");
	(void)omcid_svc_intent_set(&C, &a);
	omcid_svc_tick(&C, 10000 + OMCID_UT_CHECK_MS);
	expect(t->check == OMCID_UT_C_NO_REQUEST, "check: the router asked nothing -> no_request (nothing to judge)");
	/* the daemon's exit while a check watches: the bits cleared (no one would hand the frames on) */
	(void)omcid_svc_intent_set(&C, &b);   /* (armed at the test context's time 0) */
	omcid_svc_tick(&C, 5000);
	expect(omcid_ut_exc_on() && (g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK), "check: watching again, bits set");
	expect(omcid_ut_stop(&C) == 0 && !omcid_ut_exc_on() && !(g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK) &&
	       !(g_exc_in[OMCID_UT_GEM_PROFILE] & OMCID_UT_EXC_MASK), "check: the exit clears the bits on both profiles");
}
OMCID_UTEST(t_untag_check);

/* the observer's precondition — no exception bit goes on unless each of the three redirection rows
 * COPIES (snooping 1) to a queue the exc netdev reads (176..183), and the bits go on the profile the router's port is bound to.
 * Unsafe: the check ends `unavailable`, a trial `offered` at once, both with the reason; nothing is written to the engine */ /*@ W1112 (TASKS #692 safety) */
static bool any_exc_bit(void)
{
	for (u32 p = 0; p < 8; p++)
		if (g_exc_in[p] & OMCID_UT_EXC_MASK)
			return true;
	return false;
}

/* a check armed on the VEIP line (uvlan changed after the start), then one tick: did it arm? */
static bool check_arms(void)
{
	struct omcid_intent a, b;
	veip_line(false);
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &a);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &b);
	omcid_svc_init(&C);
	(void)omcid_svc_intent_set(&C, &b);
	(void)omcid_svc_intent_set(&C, &a);
	return omcid_ut_state()->check == OMCID_UT_C_WATCHING;
}

static void t_untag_unavailable(void)
{
	const struct omcid_ut_state *t = omcid_ut_state();
	static const struct { u32 q, snoop; const char *what; } bad[] = {
		{ 0xff, 0, "the driver's init (queue 255, snooping 0: the bench's r676 rows)" },
		{ 0xff, 1, "copying to queue 255 (no egress port)" },
		{ OMCID_UT_EXC_QUEUE_LO, 0, "queue 176 but redirected (snooping 0)" },
		{ OMCID_UT_EXC_QUEUE_LO - 1u, 1, "copying to queue 175 (another CPU port's)" },
		{ OMCID_UT_EXC_QUEUE_HI + 1u, 1, "copying to queue 184 (another CPU port's)" },
	};
	for (u32 k = 0; k < sizeof bad / sizeof bad[0]; k++) {
		bool armed = check_arms();
		char name[160];
		u32 sets;
		obs_rows(bad[k].q, bad[k].snoop);
		sets = g_exc_sets;
		omcid_svc_tick(&C, 1000);
		omcid_svc_tick(&C, 1000 + OMCID_UT_CHECK_MS);
		snprintf(name, sizeof name, "unavailable: %s -> the check ends unavailable, nothing written to the engine", bad[k].what);
		expect(armed && t->check == OMCID_UT_C_UNAVAILABLE && t->check_reason == OMCID_UT_REASON_OBSERVER &&
		       g_exc_sets == sets && !any_exc_bit() && !omcid_ut_exc_on() && g_row_reads > 0, name);
	}
	expect(strstr(svc_doc_now(), "\"service_check\":{\"state\":\"unavailable\",") &&
	       strstr(svc_doc_now(), "\"watch_on\":false,\"reason\":\"observer_unavailable\"}"),
	       "unavailable: the document says unavailable, with the reason (never no_request)");
	svc_doc_write("service_map.check_unavailable.json", svc_doc_now());   /* status_check.py validates it (test-status-json) */
	/* one row of the three unsafe (26), the others copying: still unavailable */
	(void)check_arms();
	g_row_q[OMCID_UT_EXC_PPPOE] = 0xff;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: one row of three unsafe -> unavailable");
	/* the row read refused */
	(void)check_arms();
	g_row_refused = true;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: the row read refused -> unavailable");
	/* a GEM port bound to another downstream profile than the one the bits go on */
	(void)check_arms();
	for (u32 i = 0; i < 256; i++)
		if (g_ani_ds[i] == OMCID_UT_GEM_PROFILE)
			g_ani_ds[i] = 3;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: a GEM port on another profile -> unavailable");
	/* the rows copy: the check arms as before — on the profile the router's port is BOUND to (the LCT's 1, as on the bench) */
	expect(check_arms(), "observer ok: armed");
	g_lan_prof[OMCID_UT_LAN_PORT] = 1;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_WATCHING && t->check_reason == OMCID_UT_REASON_NONE && omcid_ut_exc_on() &&
	       (g_exc_in[1] & OMCID_UT_EXC_MASK) == OMCID_UT_EXC_MASK && !(g_exc_in[0] & OMCID_UT_EXC_MASK) &&
	       (g_exc_in[OMCID_UT_GEM_PROFILE] & OMCID_UT_EXC_MASK) == OMCID_UT_EXC_MASK,
	       "observer ok: the bits on the router port's bound profile (1) and the GEM profile, never on profile 0");
	expect(strstr(svc_doc_now(), "\"watch_on\":true,\"reason\":null}") != NULL, "observer ok: the document's reason null");
	expect(omcid_ut_stop(&C) == 0 && !any_exc_bit(), "observer ok: the exit clears the bound profile's bits");
}
OMCID_UTEST(t_untag_unavailable);

/*@ W1108 F2: before the OLT bridges anything, the Service Map's untagged.why is a plain string (the schema's `str`), never null */
static void t_svc_untagged_pre_bridge(void)
{
	struct omcid_intent none;
	const char *d;
	memset(&none, 0, sizeof none);
	fix(false);
	(void)compile(&none);
	d = svc_doc_now();
	expect(strstr(d, "\"untagged\":{\"source\":\"none\",") && strstr(d, "\"why\":\"the OLT has set up no bridge yet\""),
	       "pre-bridge: untagged.why says the OLT has set up no bridge yet");
	svc_doc_write("service_map.pre_bridge.json", d);   /* status_check.py validates it (test-status-json) */
}
OMCID_UTEST(t_svc_untagged_pre_bridge);

/*@ ==================================================================================================================
 * TASKS #717 (W1187): THE OWNER'S DELIVERY CHOICE, JUDGED BY WHAT THE ROUTER RECEIVES. kytech's line (Nokia ISAM, OLT vendor
 * ALCL; the r679 report of 2026-11-09, port_scoping/a4_specs/W1187_owner_delivery_first_match.md): the OLT's ME 171 on the
 * router's PPTP maps the router's priority-tagged (VID 0), VID 1 and untagged frames all to 2132, and 103 to 103 — and ALCL's arm
 * SORTS the table by its filter bytes. On r679 the owner's "Tagged" (tvlan 2132:2132) was written and reported in force while
 * the GPE's LAN egress set held the OLT's 2132 -> VID 0 rule first (first match): his router's VLAN 2132 received nothing.
 * The judge here is INDEPENDENT of omcid's own walk: the fake driver's ext-VLAN buffers (what the program left in the GPE's
 * sets) decoded with action_add's bit layout and walked first match, non-default rules first (frame_walk H-EXT-ORDER). */
struct dw_frame { u8 n; u16 vid[2]; u8 pcp[2]; };

/* the ext-VLAN buffer of (171, inst, dir) and its rule count — false = no such entry */
static bool dw_entry(u16 inst, u8 ds, const u8 **buf, u32 *n)
{
	u32 idx = 0;
	u16 nv;
	if (omci_api_ext_vlan_idx_get(&C, omci_ext_vlan_key(171, inst), ds, &idx) != 0 || idx >= OMCID_EXT_VLAN_ENTRIES)
		return false;
	*buf = g_ev[idx];
	memcpy(&nv, g_ev[idx] + 1040, 2);
	*n = nv;
	return true;
}

static u32 dw_w(const u8 *b, u32 off)
{
	u32 w;
	memcpy(&w, b + off, 4);
	return w;
}

/* -1 discard, 0 no rule matched (unchanged), 1 matched (*o); -9 no entry */
static int dw_walk(u16 inst, u8 ds, const struct dw_frame *f, struct dw_frame *o)
{
	const u8 *b;
	u32 n;
	if (!dw_entry(inst, ds, &b, &n))
		return -9;
	for (u32 pass = 0; pass < 2; pass++)
		for (u32 i = 0; i < n && i < OMCID_EXT_VLAN_RULES; i++) {
			u32 r0 = dw_w(b, 16 + 8 * i), r1 = dw_w(b, 20 + 8 * i), t0 = dw_w(b, 16 + 512 + 8 * i), t1 = dw_w(b, 20 + 512 + 8 * i);
			struct dw_frame x;
			if (!(r1 >> 31) || ((r1 >> 29) & 1u) != pass)
				continue;
			if (((r1 >> 21) & 0x1fu) && !((r1 >> 21) & 1u))   /* an Ethertype filter other than IPoE (the frame is IPoE) */
				continue;
			if (f->n == 0 ? !(r0 & 1u) : f->n == 1 ? !(r0 & 2u) : !(r0 & 4u))
				continue;
			if (f->n >= 1 && ((r0 >> 12) & 1u) && ((r0 >> 13) & 0xfffu) != f->vid[0])
				continue;
			if (f->n >= 1 && ((r0 >> 8) & 1u) && ((r0 >> 9) & 7u) != f->pcp[0])
				continue;
			if (f->n >= 2 && ((r1 >> 4) & 1u) && ((r1 >> 5) & 0xfffu) != f->vid[1])
				continue;
			if ((t1 >> 24) & 1u)
				return -1;
			memset(&x, 0, sizeof x);
			for (u32 t = 0; t < 2; t++) {   /* tag A (treatment word 1), then tag B (word 0) */
				u32 w = t ? t0 : t1, tr = w & 15u, vc = (w >> 4) & 0x1fffu;
				if (tr > 10)
					continue;
				x.vid[x.n] = (u16)(vc <= 4094 ? vc : vc == 4097 && f->n ? f->vid[0] : 0xffff);
				x.pcp[x.n++] = (u8)(tr <= 7 ? tr : tr == 9 && f->n ? f->pcp[0] : 0);
			}
			if (f->n >= 1 && !((t1 >> 25) & 1u) && x.n < 2) {
				x.vid[x.n] = f->vid[0];
				x.pcp[x.n++] = f->pcp[0];
			}
			if (f->n >= 2 && !((t1 >> 26) & 1u) && x.n < 2) {
				x.vid[x.n] = f->vid[1];
				x.pcp[x.n++] = f->pcp[1];
			}
			*o = x;
			return 1;
		}
	*o = *f;
	return 0;
}

/* what the router receives for an OLT frame of VID v: the VID, -1 untagged (or priority-tagged when prio_ok), -2 dropped,
 * -3 another form */
static int dw_rx(u16 inst, u16 v, bool prio_ok)
{
	struct dw_frame f = { 1, { v, 0 }, { 0, 0 } }, o;
	int r = dw_walk(inst, 1, &f, &o);
	if (r < 0)
		return r == -1 ? -2 : -3;
	if (o.n == 0 || (prio_ok && o.n == 1 && o.vid[0] == 0))
		return -1;
	return o.n == 1 ? (int)o.vid[0] : -3;
}

/* what the OLT receives for the router's frame (r = a VID, -1 untagged) */
static int dw_tx(u16 inst, int r)
{
	struct dw_frame f = { (u8)(r < 0 ? 0 : 1), { (u16)(r < 0 ? 0 : r), 0 }, { 0, 0 } }, o;
	int k = dw_walk(inst, 0, &f, &o);
	if (k < 0)
		return k == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

static void kytech_line(void)
{
	static const char *const rows[] = {   /*@ his OLT's attribute-6 writes, in order (r679 omci_trace #470 - #558) */
		"f8 00 00 00 e8 00 50 00 c0 0f 00 00 00 0f 80 02", "e8 00 50 00 e8 00 00 00 c0 0f 00 00 00 0f 80 03",
		"f8 00 00 00 f0 00 d0 00 c0 0f 00 00 00 0f 00 0a", "f8 00 00 00 80 00 50 00 ff ff ff ff ff ff ff ff",
		"80 00 50 00 88 00 00 00 ff ff ff ff ff ff ff ff", "f8 00 00 00 80 00 d0 00 40 2f 00 00 00 08 42 a2",
		"80 00 d0 00 88 00 00 00 40 2f 00 00 00 09 42 a3", "f8 00 00 00 f0 00 d0 00 00 2f 00 00 00 00 42 a2",
		"f8 00 00 00 80 00 50 00 40 2f 00 00 00 08 42 a2", "80 00 50 00 88 00 00 00 40 2f 00 00 00 09 42 a3",
		"f8 00 00 00 80 33 d0 00 40 3f 00 00 00 08 03 3a",
	};
	static const u8 alcl[4] = { 'A', 'L', 'C', 'L' };
	u16 itp[8], f2132 = 2132, f103 = 103;
	u8 c[21], row[16];
	fix(false);
	omcid_test_olt_row(&M, (const char *)alcl, NULL);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "kytech: the router's port on PPTP 0x0101");
	mk_gem_pair(&C, &M, &K, 0x8001, 274, 6);
	mk_gem_pair(&C, &M, &K, 0x8005, 315, 7);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "kytech: mapper 0x1102 (the internet)");
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8005;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "kytech: mapper 0x1103 (VLAN 103)");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0 && port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "kytech: the two ANI ports");
	(void)filter84(0x1102, &f2132, 1, 0x10);
	(void)filter84(0x1103, &f103, 1, 0x10);
	expect(ev171(0x0101, 2, 0x0101) == 0, "kytech: the OLT's ME 171 on the router's PPTP");
	for (u32 i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		hexrow(rows[i], row);
		(void)ev_row(0x0101, row);
	}
}

/* the owner's choice (uvlan / tvlan texts; NULL none) compiled — twice: a second quiet tick moves nothing */
static void kytech_choice(const char *uv, const char *tv)
{
	struct omcid_intent in;
	memset(&in, 0, sizeof in);
	(void)omcid_svc_intent_parse(uv, tv, NULL, &in);
	(void)compile(&in);
	(void)compile(&in);
}

/*@ ==================================================================================================================
 * W1451 QQ3 (TASKS #822, OMCID-FIX(owner outer tag)): THE OWNER'S OUTER TAG — tvlan 200.2132:2132 on kytech's line, judged on the
 * fake driver's buffers by dw_walk (not omcid's walk): the router receives 2132 inside 200 and its [200, 2132] reaches the OLT as
 * EXACTLY the frame the "tagged" choice (2132:2132) sends — VID and priority, each priority —; the push comes first against the OLT's
 * own downstream rules of 2132 (its 2132 -> VID 0 inverses on this ALCL line); the upstream rule is stock2's rule 64; the router's
 * single-tagged 2132 meets the OLT's own rule (as under an R:V choice); the map says stacked / owner / outer 200. */
static bool dw_frame_eq(const struct dw_frame *a, const struct dw_frame *b)
{
	return a->n == b->n && (a->n < 1 || (a->vid[0] == b->vid[0] && a->pcp[0] == b->pcp[0])) &&
	       (a->n < 2 || (a->vid[1] == b->vid[1] && a->pcp[1] == b->pcp[1]));
}

/* the rule of (171, 0x0101, ds) that is the push of s over a one-tag v (ds) or the pop of outer s over inner v (us), with every
 * field the action carries checked: its index, -1 none */
static int dw_outer_rule(u8 ds, u16 s, u16 v)
{
	const u8 *b;
	u32 n;
	if (!dw_entry(0x0101, ds, &b, &n))
		return -1;
	for (u32 i = 0; i < n && i < OMCID_EXT_VLAN_RULES; i++) {
		u32 r0 = dw_w(b, 16 + 8 * i), r1 = dw_w(b, 20 + 8 * i), t0 = dw_w(b, 16 + 512 + 8 * i), t1 = dw_w(b, 20 + 512 + 8 * i);
		bool kind = ds ? (r0 & 7u) == 2u : (r0 & 7u) == 4u;
		if (!(r1 >> 31) || ((r1 >> 29) & 1u) || !kind || !((r0 >> 12) & 1u) || ((r0 >> 8) & 1u) || ((t1 >> 24) & 1u))
			continue;   /* (valid, non-default, its tag count alone, an outer VID filter, no priority filter, not a discard) */
		if (ds && ((r0 >> 13) & 0xfffu) == v && (t1 & 15u) == 15u && (t0 & 15u) == 9u && ((t0 >> 4) & 0x1fffu) == s &&
		    ((t0 >> 17) & 7u) == 4u && !((t1 >> 25) & 1u) && ((t1 >> 26) & 1u) && !((r1 >> 4) & 1u))
			return (int)i;   /* tag B = s, priority copied (9), TPID code 4 = 0x8100; the received tag kept */
		if (!ds && ((r0 >> 13) & 0xfffu) == s && ((r1 >> 4) & 1u) && ((r1 >> 5) & 0xfffu) == v && !(r1 & 1u) &&
		    (t1 & 15u) == 15u && (t0 & 15u) == 15u && ((t1 >> 25) & 1u) && !((t1 >> 26) & 1u))
			return (int)i;   /* no tag added; the outer not generated, the inner kept */
	}
	return -1;
}

static void owner_outer_checks(void)
{
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct dw_frame up_t[2], dn_t[2], single_nc, o;
	static const u8 pr[2] = { 0, 5 };
	const char *d;
	bool ok;
	int rc_nc;
	/* the references: the "tagged" choice's frames both ways, and the OLT's own rule for the router's single-tagged 2132 (on
	 * this line: dropped — the OLT's rows take the router's untagged / priority-tagged / VID 1 frames to 2132) */
	kytech_choice(NULL, NULL);
	{
		struct dw_frame f = { 1, { 2132, 0 }, { 0, 0 } };
		rc_nc = dw_walk(0x0101, 0, &f, &single_nc);
	}
	kytech_choice(NULL, "2132:2132");
	for (u32 k = 0; k < 2; k++) {
		struct dw_frame u = { 1, { 2132, 0 }, { pr[k], 0 } }, dd = { 1, { 2132, 0 }, { pr[k], 0 } };
		expect(dw_walk(0x0101, 0, &u, &up_t[k]) == 1 && dw_walk(0x0101, 1, &dd, &dn_t[k]) == 1 && up_t[k].n == 1 && dn_t[k].n == 1,
		       "outer: the tagged choice's frames of 2132 both ways (reference)");
	}
	/* the outer tag */
	kytech_choice(NULL, "200.2132:2132");
	s = svc_by(0x1102);
	ok = true;
	for (u32 k = 0; k < 2; k++) {
		struct dw_frame u = { 2, { 200, 2132 }, { 3, pr[k] } }, dd = { 1, { 2132, 0 }, { pr[k], 0 } }, du;
		ok = ok && dw_walk(0x0101, 0, &u, &o) == 1 && dw_frame_eq(&o, &up_t[k]);
		ok = ok && dw_walk(0x0101, 1, &dd, &du) == 1 && du.n == 2 && du.vid[0] == 200 && du.pcp[0] == pr[k] &&
		     du.vid[1] == dn_t[k].vid[0] && du.pcp[1] == dn_t[k].pcp[0];
	}
	expect(ok, "outer: the router's [200, 2132] reaches the OLT as the tagged choice's [2132] (VID and priority, p0 and p5); the "
	       "OLT's 2132 reaches the router inside 200 (the priority copied), the inner as the tagged choice delivers it");
	expect(dw_outer_rule(1, 200, 2132) >= 0 && dw_outer_rule(0, 200, 2132) >= 0,
	       "outer: the driver holds the push (one tag 2132 -> tag B 200, priority copied, TPID 0x8100, the tag kept; non-default) "
	       "and the pop (two tags 200 / 2132 -> outer not generated)");
	{
		/* the first match against the OLT's own rows of the same frames: the OLT's downstream rules keyed on 2132 are not
		 * programmed, its upstream rules stand — the router's single-tagged 2132 takes the OLT's own rule */ /*@ W1187 */
		struct dw_frame f = { 1, { 2132, 0 }, { 0, 0 } };
		int rc = dw_walk(0x0101, 0, &f, &o);
		expect(rc == rc_nc && (rc < 0 || dw_frame_eq(&o, &single_nc)),
		       "outer: the router's single-tagged 2132 goes up as the OLT's own rule sends it (the unchosen form, as under R:V)");
		expect(dw_rx(0x0101, 2132, true) == -3, "outer: downstream 2132 reaches the router in the owner's form only (two tags)");
	}
	{
		struct dw_frame f = { 2, { 200, 103 }, { 0, 0 } };
		expect(dw_walk(0x0101, 0, &f, &o) == -1 && dw_rx(0x0101, 103, false) == 103 && dw_tx(0x0101, 103) == 103,
		       "outer: other frames untouched — [200, 103] meets the OLT's double-tag default (dropped), 103 both ways as before");
	}
	{
		/* the row is G.988's "two tags S and C -> remove the outer", stock2's rule 64 */
		struct omcid_vid_map vm = { 2132, 2132, -1, -1, 200, 0 };
		struct omcid_ev_fields ef;
		u8 row[16];
		u32 f[EVF_NUM];
		expect(omcid_place_row_tvlan(&vm, row), "outer: the pair has a row");
		omcid_ev_row_decode(row, &ef);
		f[EVF_O_PRIO] = ef.f_o_prio; f[EVF_O_VID] = ef.f_o_vid; f[EVF_O_TPID] = ef.f_o_tpid; f[EVF_I_PRIO] = ef.f_i_prio;
		f[EVF_I_VID] = ef.f_i_vid; f[EVF_I_TPID] = ef.f_i_tpid; f[EVF_ETYPE] = ef.f_ety; f[EVF_T_REMOVE] = ef.t_remove;
		f[EVF_T_O_PRIO] = ef.t_o_prio; f[EVF_T_O_VID] = ef.t_o_vid; f[EVF_T_O_TPID] = ef.t_o_tpid; f[EVF_T_I_PRIO] = ef.t_i_prio;
		f[EVF_T_I_VID] = ef.t_i_vid; f[EVF_T_I_TPID] = ef.t_i_tpid;
		expect(omci_api_ext_vlan_find_rule(f) == 64 && ef.f_o_vid == 200 && ef.f_i_vid == 2132 && ef.t_remove == 1,
		       "outer: the row matches stock2's rule 64 alone (outer 200, inner 2132, remove one tag)");
	}
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && m->tr_st[0].carried == 1,
	       "outer: the setting in force (walked both ways), and the ANI port's ME 84 admits the treated VID 2132 (carried)");
	expect(s && s->d_choice && !strcmp(s->d_choice, "stacked") && !strcmp(s->d_by, "owner") && s->d_outer == 200 &&
	       s->r_vid == 2132 && !strcmp(s->decision, "owner_override") && (s->rules & (1u << 6)) && s->nstk >= 1 && s->stk[0].router_outer == 200 &&
	       s->stk[0].olt_outer == OMCID_PL_VID_NULL && s->stk[0].inner == 2132 && s->stk[0].tpid == 0x8100,
	       "outer: delivery stacked by the owner, outer 200, router.vid 2132; stacked[] led by the owner's form");
	d = svc_doc_now();
	expect(strstr(d, "\"delivery\":{\"choice\":\"stacked\",\"by\":\"owner\",\"olt_vid\":2132,\"outer\":200}") &&
	       strstr(d, "\"stacked\":[{\"router_outer\":200,\"olt_outer\":null,\"inner\":2132,\"tpid\":33024}") &&
	       strstr(d, "\"router_vid\":2132,\"router_outer\":200,"), "outer: the document's delivery, stacked[] and local.tvlan[]");
	svc_doc_write("service_map.outer.json", d);   /* status_check.py validates it (test-status-json) */
	/* back to none: the OLT's program again, the router's [200, 2132] meets its double-tag default */
	kytech_choice(NULL, NULL);
	{
		struct dw_frame f = { 2, { 200, 2132 }, { 0, 0 } };
		expect(dw_walk(0x0101, 0, &f, &o) == -1 && dw_rx(0x0101, 2132, true) == -1 && dw_outer_rule(1, 200, 2132) < 0,
		       "outer: removed -> no push, [200, 2132] dropped by the OLT's default, 2132 arrives as the OLT sets it");
	}
}

static void t_place_owner_delivery(void)
{
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	kytech_line();
	/* no choice: as the OLT set it up — his r678 / r679 map and his router's untagged WAN (2132 arrives priority-tagged) */
	kytech_choice(NULL, NULL);
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, true) == -1 && dw_tx(0x0101, -1) == 2132 && dw_tx(0x0101, 0) == 2132,
	       "deliver none: 2132 reaches the router untagged (priority-tagged VID 0: the OLT's own first rule), untagged frames 2132");
	expect(s && s->d_olt_vid == 2132 && s->d_choice && !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "engine") &&
	       s->r_vid == OMCID_PL_VID_UNTAGGED, "deliver none: delivery untagged, by the engine; the router sends untagged");
	/* Tagged (Change… -> tvlan V:V): downstream 2132 tagged ONLY, upstream 2132 -> 2132; the OLT's other forms still go up */
	kytech_choice(NULL, "2132:2132");
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == 2132, "deliver tagged: the router RECEIVES 2132 tagged (r679: VID 0 — the bug)");
	expect(dw_tx(0x0101, 2132) == 2132 && dw_tx(0x0101, -1) == 2132 && dw_tx(0x0101, 0) == 2132 && dw_tx(0x0101, 103) == 103,
	       "deliver tagged: 2132 -> 2132 upstream; untagged / priority-tagged frames still reach 2132; 103 untouched");
	expect(dw_rx(0x0101, 103, false) == 103, "deliver tagged: 103 still reaches the router tagged");
	{
		/* (the OLT's other downstream treatments of 2132 dropped, not only shadowed: a double-tagged 2132 frame no longer gets
		 * its outer tag turned into VID 0 by the OLT's double-tag rows' inverses — it meets the default, as it is) */
		struct dw_frame f = { 2, { 2132, 10 }, { 0, 0 } }, o;
		int r = dw_walk(0x0101, 1, &f, &o);
		expect(r >= 0 && o.n == 2 && o.vid[0] == 2132 && o.vid[1] == 10,
		       "deliver tagged: a double-tagged 2132 frame keeps 2132 outside (the OLT's 2132 -> 0 rules not programmed)");
	}
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && m->tr_st[0].carried == 1,
	       "deliver tagged: the setting in force (and it IS what the router receives)");
	expect(s && s->d_choice && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner") && s->r_vid == 2132 &&
	       !strcmp(s->decision, "owner_override"), "deliver tagged: delivery tagged by the owner, router.vid 2132 (r679: untagged)");
	{
		bool only = s && s->nds > 0;
		for (u8 k = 0; s && k < s->nds; k++)
			only = only && (s->ds[k].olt_vid != 2132 || s->ds[k].router_vid == 2132);
		expect(only, "deliver tagged: the map's downstream pairs of 2132 say 2132 alone");
	}
	/* Untagged (uvlan V): downstream untagged — not priority-tagged — upstream untagged -> 2132 */
	kytech_choice("2132", NULL);
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == -1 && dw_tx(0x0101, -1) == 2132, "deliver untagged: 2132 reaches the router UNTAGGED");
	expect(m->untag_placed && m->untag_st.reason && !strcmp(m->untag_st.reason, "in_force") && s && s->d_choice &&
	       !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "owner"), "deliver untagged: in force, delivery untagged by the owner");
	/* Another VLAN (tvlan R:V) */
	kytech_choice(NULL, "3001:2132");
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == 3001 && dw_tx(0x0101, 3001) == 2132, "deliver vlan: 2132 <-> 3001 at the router");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && s && s->d_choice &&
	       !strcmp(s->d_choice, "vlan") && !strcmp(s->d_by, "owner") && s->r_vid == 3001,
	       "deliver vlan: in force, delivery vlan 3001 by the owner");
	owner_outer_checks();   /*@ W1451 QQ3: the fourth choice, "S.V:V" (leaves the line with no choice) */
	/* two settings for one operator VLAN: the one the router receives is in force, the other says why it is not */
	kytech_choice("2132", "3001:2132");
	expect(dw_rx(0x0101, 2132, false) == 3001 && (m->tr_placed & 1u) && !m->untag_placed && m->untag_st.reason &&
	       !strcmp(m->untag_st.reason, "not_received") && strstr(m->untag_st.why, "receives VLAN 2132 as VLAN 3001") != NULL,
	       "deliver two: uvlan and tvlan both name 2132 -> the router receives 3001; uvlan NOT in force, said");
	/* back to none: the program is the OLT's again */
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1 && dw_rx(0x0101, 2132, false) == 0,
	       "deliver back: none -> the OLT's own first rule again (VID 0)");
	/* the owner's row FIRST upstream too: an OLT row that sends the router's priority-0 frames of any VID to VLAN 4000 sorts
	 * before the owner's 2132 row (filter bytes 08… < 84…) and would take the router's 2132 frames first */
	{
		u8 row[16];
		hexrow("f8 00 00 00 08 00 00 00 40 0f 00 00 00 00 7d 00", row);
		(void)ev_row(0x0101, row);
	}
	kytech_choice(NULL, NULL);
	expect(dw_tx(0x0101, 2132) == 4000, "deliver first: no choice -> the OLT's priority-0 any-VID row takes 2132 to 4000");
	kytech_choice(NULL, "2132:2132");
	expect(dw_tx(0x0101, 2132) == 2132 && dw_rx(0x0101, 2132, false) == 2132 && (m->tr_placed & 1u),
	       "deliver first: an OLT row taking priority-0 frames of any VID sorts first -> the owner's row still first both ways");
	/* the owner's row already in the OLT's table byte for byte (nothing written): the program still puts it first */
	kytech_line();
	{
		u8 row[16];
		hexrow("f8 00 00 00 84 2a 00 00 40 0f 00 00 00 08 42 a0", row);   /* vt_row 2132:2132, the OLT's own */
		(void)ev_row(0x0101, row);
	}
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1, "deliver held: no choice -> the OLT's VID 0 rule first (its 2132 row sorts later)");
	kytech_choice(NULL, "2132:2132");
	expect(dw_rx(0x0101, 2132, false) == 2132 && (m->tr_placed & 1u) && !strcmp(m->tr_st[0].reason, "in_force"),
	       "deliver held: tvlan 2132:2132 equal to the OLT's own row (no write) -> re-programmed with it first, in force");
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1, "deliver held: the choice removed -> the OLT's program again (re-programmed)");
}
OMCID_UTEST(t_place_owner_delivery);

/* ==================================================================================================================
 * THE ROUTER'S VLAN INSIDE THE OPERATOR'S — tvlan "R:S.R": the router sends and receives VLAN R alone, the operator gets and
 * sends [S, R]. Judged on the fake driver's buffers by dw_walk (not omcid's own walk). Two lines: a Huawei line where the OLT
 * gave the router's port no VLAN operation (three GEM interworking ports filtering 101 / 1001 / 99: the module's own ME 171 at
 * the router's port), and an ALCL line whose OLT made the router port's ME 171 (sorted rows) for the order against the OLT's own
 * rows. */
/*@ W1451 R5 (TASKS #822 option 1, #889 (b); OMCID-FIX(owner nested tag)): the ALCL line is kytech_line(); the Huawei line is the tester's r702 MIB
 * (port_scoping/tester_logs/2026-12-07_r702_sa_huawei_qinq_b run-mib: ME 47 1-3 on ME 266 1-3, ME 84 1-3 = 101 / 1001 / 99 op 4,
 * ME 47 4 on PPTP 0x0101 with no ME 84, no ME 171 of the OLT's) */
static void sa_line(void)
{
	static const u16 gem[3] = { 2957, 1805, 1549 }, vid[3] = { 101, 1001, 99 };
	fix(false);
	omcid_test_olt_row(&M, "HWTC", NULL);
	bridge(0x0000);
	for (u16 i = 0; i < 3; i++) {
		mk_gem_pair(&C, &M, &K, (u16)(i + 1u), gem[i], 20u + i);
		expect(port((u16)(i + 1u), 0x0000, (u8)(i + 1u), 5, (u16)(i + 1u)) == 0, "nested: a GEM IW TP bridge port");
		(void)filter84((u16)(i + 1u), &vid[i], 1, 4);
	}
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "nested: the router's bridge port (no VLAN filter)");
}

/* the module's own ME 171 (an overlay LOCAL instance) — 0 none */
static u16 local171(void)
{
	for (u32 i = 0; i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		if (e->op == OMCID_OV_LOCAL && e->cls == 171)
			return e->inst;
	}
	return 0;
}

/*@ the rule of (171, inst, ds) that is the owner's "R:S.R" — upstream: one tag, VID filter r, no priority filter, tag B = s with
 * the priority copied (9) and TPID code 4 (0x8100), the received tag kept, nothing removed; downstream: two tags, outer VID s and
 * inner VID r, no priority filter, nothing added, the outer not generated, the inner kept. Every field checked; its index (-1
 * none), its four words into w[] (rule 0 / 1, treatment 0 / 1) */
static int dw_nested_rule(u16 inst, u8 ds, u16 s, u16 r, u32 w[4])
{
	const u8 *b;
	u32 n;
	if (!dw_entry(inst, ds, &b, &n))
		return -1;
	for (u32 i = 0; i < n && i < OMCID_EXT_VLAN_RULES; i++) {
		u32 r0 = dw_w(b, 16 + 8 * i), r1 = dw_w(b, 20 + 8 * i), t0 = dw_w(b, 16 + 512 + 8 * i), t1 = dw_w(b, 20 + 512 + 8 * i);
		bool kind = ds ? (r0 & 7u) == 4u : (r0 & 7u) == 2u;
		if (!(r1 >> 31) || ((r1 >> 29) & 1u) || !kind || !((r0 >> 12) & 1u) || ((r0 >> 8) & 1u) || (r1 & 1u) || ((t1 >> 24) & 1u))
			continue;   /* (valid, non-default, its tag count alone, an outer VID filter, no priority filter, not a discard) */
		if (!ds && ((r0 >> 13) & 0xfffu) == r && !((r1 >> 4) & 1u) && (t1 & 15u) == 15u && (t0 & 15u) == 9u &&
		    ((t0 >> 4) & 0x1fffu) == s && ((t0 >> 17) & 7u) == 4u && !((t1 >> 25) & 1u) && ((t1 >> 26) & 1u)) {
			w[0] = r0; w[1] = r1; w[2] = t0; w[3] = t1;
			return (int)i;
		}
		if (ds && ((r0 >> 13) & 0xfffu) == s && ((r1 >> 4) & 1u) && ((r1 >> 5) & 0xfffu) == r && (t1 & 15u) == 15u &&
		    (t0 & 15u) == 15u && ((t1 >> 25) & 1u) && !((t1 >> 26) & 1u)) {
			w[0] = r0; w[1] = r1; w[2] = t0; w[3] = t1;
			return (int)i;
		}
	}
	return -1;
}

/* a frame through (171, inst, ds): 1 + *o when a rule took it or none did (unchanged), -1 dropped */
static int dw_frame(u16 inst, u8 ds, u8 n, u16 v0, u16 v1, u8 p0, struct dw_frame *o)
{
	struct dw_frame f = { n, { v0, v1 }, { p0, p0 } };
	int k = dw_walk(inst, ds, &f, o);
	return k < 0 ? k : 1;
}

static void t_place_owner_nested(void)
{
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct dw_frame o, ref;
	u32 w[4];
	u16 p;
	const char *d;
	int iu, id, tx103, rx103;
	/* ---- the Huawei line: tvlan 100:1001.100 ---- */
	sa_line();
	kytech_choice(NULL, NULL);
	expect(local171() == 0, "nested sa: no setting -> no ME 171 at the router's port (frames cross unchanged)");
	kytech_choice(NULL, "100:1001.100");
	p = local171();
	s = svc_by(0x0002);
	expect(p != 0, "nested sa: the module's own ME 171 at the router's port carries the owner's row");
	{
		/* the row is G.988's "one tag R -> add S outside it, priority copied, TPID 0x8100": the vendor table's rule 21 alone */
		struct omcid_vid_map vm = { 100, 1001, -1, -1, 0, 1 };
		struct omcid_ev_fields ef;
		u8 row[16];
		u32 f[EVF_NUM];
		expect(omcid_place_row_tvlan(&vm, row), "nested: the pair has a row");
		omcid_ev_row_decode(row, &ef);
		f[EVF_O_PRIO] = ef.f_o_prio; f[EVF_O_VID] = ef.f_o_vid; f[EVF_O_TPID] = ef.f_o_tpid; f[EVF_I_PRIO] = ef.f_i_prio;
		f[EVF_I_VID] = ef.f_i_vid; f[EVF_I_TPID] = ef.f_i_tpid; f[EVF_ETYPE] = ef.f_ety; f[EVF_T_REMOVE] = ef.t_remove;
		f[EVF_T_O_PRIO] = ef.t_o_prio; f[EVF_T_O_VID] = ef.t_o_vid; f[EVF_T_O_TPID] = ef.t_o_tpid; f[EVF_T_I_PRIO] = ef.t_i_prio;
		f[EVF_T_I_VID] = ef.t_i_vid; f[EVF_T_I_TPID] = ef.t_i_tpid;
		printf("nested: the row %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x\n", row[0], row[1], row[2],
		       row[3], row[4], row[5], row[6], row[7], row[8], row[9], row[10], row[11], row[12], row[13], row[14], row[15]);
		expect(omci_api_ext_vlan_find_rule(f) == 21 && ef.f_o_prio == 15 && ef.f_i_prio == 8 && ef.f_i_vid == 100 &&
		       ef.t_remove == 0 && ef.t_o_prio == 15 && ef.t_i_prio == 8 && ef.t_i_vid == 1001 && ef.t_i_tpid == 4,
		       "nested: the row matches the vendor table's rule 21 alone (one tag 100 -> add 1001, priority copied, TPID code 4)");
	}
	iu = dw_nested_rule(p, 0, 1001, 100, w);
	if (iu >= 0)
		printf("nested: upstream rule %d   rule %08x %08x treatment %08x %08x\n", iu, w[0], w[1], w[2], w[3]);
	id = dw_nested_rule(p, 1, 1001, 100, w);
	if (id >= 0)
		printf("nested: downstream rule %d rule %08x %08x treatment %08x %08x\n", id, w[0], w[1], w[2], w[3]);
	expect(iu == 0 && id == 0, "nested sa: the driver holds the push upstream and the removal downstream, each the FIRST rule of "
	       "its set, every field as programmed");
	/* the owner's form both ways, each priority */
	expect(dw_frame(p, 0, 1, 100, 0, 0, &o) == 1 && o.n == 2 && o.vid[0] == 1001 && o.vid[1] == 100 && o.pcp[0] == 0 &&
	       dw_frame(p, 0, 1, 100, 0, 5, &o) == 1 && o.n == 2 && o.vid[0] == 1001 && o.vid[1] == 100 && o.pcp[0] == 5 &&
	       o.pcp[1] == 5, "nested sa: the router's [100] reaches the OLT as [1001, 100], the outer priority copied (p0, p5)");
	expect(dw_frame(p, 1, 2, 1001, 100, 5, &o) == 1 && o.n == 1 && o.vid[0] == 100 && o.pcp[0] == 5,
	       "nested sa: the OLT's [1001, 100] reaches the router as [100], its priority kept");
	/* the five other frames */
	expect(dw_frame(p, 0, 1, 1001, 0, 0, &o) == 1 && o.n == 1 && o.vid[0] == 1001 &&
	       dw_frame(p, 1, 1, 1001, 0, 0, &o) == 1 && o.n == 1 && o.vid[0] == 1001,
	       "nested sa (1, 5): a single-tagged 1001 crosses as it is both ways (the single-tag defaults: no rule of 1001 here)");
	expect(dw_frame(p, 0, 2, 1001, 100, 0, &o) == 1 && o.n == 2 && o.vid[0] == 1001 && o.vid[1] == 100 &&
	       dw_frame(p, 1, 2, 1001, 100, 0, &o) == 1 && o.n == 1 && o.vid[0] == 100,
	       "nested sa (2): the router's own [1001, 100] still reaches the OLT as it is; the OLT's [1001, 100] comes back as "
	       "[100] (one form downstream: the owner's)");
	expect(dw_frame(p, 0, 1, 101, 0, 0, &o) == 1 && o.n == 1 && o.vid[0] == 101 && dw_frame(p, 1, 1, 101, 0, 0, &o) == 1 &&
	       o.n == 1 && o.vid[0] == 101 && dw_frame(p, 0, 1, 99, 0, 0, &o) == 1 && o.n == 1 && o.vid[0] == 99 &&
	       dw_frame(p, 0, 0, 0, 0, 0, &o) == 1 && o.n == 0,
	       "nested sa (3): the router's other VLANs (101, 99) and its untagged frames cross as before");
	expect(dw_frame(p, 1, 2, 1001, 200, 0, &o) == 1 && o.n == 2 && o.vid[0] == 1001 && o.vid[1] == 200,
	       "nested sa (4): the OLT's [1001, 200] (inner not 100) meets the double-tag default: unchanged");
	/* in force, carried by the service of 1001; the map and the document */
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && m->tr_st[0].carried == 1 &&
	       strstr(m->tr_st[0].why, "bp:0x0002") && strstr(m->tr_st[0].why, "VLAN 1001"),
	       "nested sa: in force (walked both ways), carried by the service of VLAN 1001 (bp:0x0002)");
	expect(s && s->d_choice && !strcmp(s->d_choice, "nested") && !strcmp(s->d_by, "owner") && s->d_olt_vid == 1001 &&
	       s->d_outer == 0 && s->r_vid == 100 && !strcmp(s->decision, "owner_override") && (s->rules & (1u << 6)) &&
	       s->nstk >= 1 && s->stk[0].router_outer == OMCID_PL_VID_NULL && s->stk[0].olt_outer == 1001 && s->stk[0].inner == 100 &&
	       s->stk[0].tpid == 0x8100, "nested sa: delivery nested by the owner, router.vid 100; stacked[] led by {null, 1001, 100}");
	d = svc_doc_now();
	expect(strstr(d, "\"delivery\":{\"choice\":\"nested\",\"by\":\"owner\",\"olt_vid\":1001,\"outer\":null}") &&
	       strstr(d, "\"stacked\":[{\"router_outer\":null,\"olt_outer\":1001,\"inner\":100,\"tpid\":33024}") &&
	       strstr(d, "\"router_vid\":100,\"router_outer\":null,\"router_pcp\":null,\"olt_vid\":100,") &&
	       strstr(d, "\"carried\":\"yes\",\"olt_outer\":1001}"),
	       "nested sa: the document's delivery, stacked[] and local.tvlan[]");
	svc_doc_write("service_map.nested.json", d);   /* status_check.py validates it (test-status-json) */
	{
		const struct omcid_pl_svc *a = svc_by(0x0001), *c = svc_by(0x0003);
		expect(a && c && a->d_choice && c->d_choice && !strcmp(a->d_choice, "tagged") && !strcmp(c->d_choice, "tagged") &&
		       !strcmp(a->d_by, "engine") && !strcmp(c->d_by, "engine"), "nested sa: 101 and 99 still tagged, by the engine");
	}
	/* not carried: no service of the OLT carries the operator VLAN named */
	kytech_choice(NULL, "100:2000.100");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "not_carried") && m->tr_st[0].carried == 0 &&
	       strstr(m->tr_st[0].why, "VLAN 2000"), "nested sa: 100:2000.100 in force, not carried (no service carries 2000)");
	/* the router side is another service's VLAN: no identity row of R8's may take the owner's row's place */
	kytech_choice(NULL, "101:1001.101");
	p = local171();
	expect(p && dw_frame(p, 0, 1, 101, 0, 0, &o) == 1 && o.n == 2 && o.vid[0] == 1001 && o.vid[1] == 101 && ov_rule_n(8) == 0 &&
	       (m->tr_placed & 1u), "nested sa: 101:1001.101 — the router's [101] goes inside 1001, no R8 row of 101 replaces it");
	/* removed: no ME 171 of the module's again */
	kytech_choice(NULL, NULL);
	expect(local171() == 0, "nested sa: the setting removed -> the module's ME 171 gone");
	/* ---- the ALCL line (the OLT's sorted ME 171): the owner's rows first, both ways ---- */
	kytech_line();
	{
		u8 row[16];
		hexrow("f8 00 00 00 08 00 00 00 40 0f 00 00 00 00 7d 00", row);   /* the router's priority-0 frames of any VID -> 4000 */
		(void)ev_row(0x0101, row);
	}
	kytech_choice(NULL, NULL);
	expect(dw_tx(0x0101, 77) == 4000, "nested kytech: no choice -> the OLT's priority-0 any-VID row takes 77 to 4000");
	{
		struct dw_frame f = { 1, { 2132, 0 }, { 0, 0 } };
		(void)dw_walk(0x0101, 0, &f, &ref);   /* the OLT's own treatment of the router's single-tagged 2132 */
	}
	tx103 = dw_tx(0x0101, 103);
	rx103 = dw_rx(0x0101, 103, false);
	kytech_choice(NULL, "77:2132.77");
	s = svc_by(0x1102);
	expect(dw_frame(0x0101, 0, 1, 77, 0, 0, &o) == 1 && o.n == 2 && o.vid[0] == 2132 && o.vid[1] == 77 &&
	       dw_frame(0x0101, 1, 2, 2132, 77, 0, &o) == 1 && o.n == 1 && o.vid[0] == 77,
	       "nested kytech: the owner's row first — [77] p0 reaches the OLT as [2132, 77] (not 4000), [2132, 77] comes back as 77");
	expect(dw_nested_rule(0x0101, 0, 2132, 77, w) == 0 && dw_nested_rule(0x0101, 1, 2132, 77, w) == 0,
	       "nested kytech: the push and the removal are the first rules of the OLT's sets");
	{
		struct dw_frame f = { 1, { 2132, 0 }, { 0, 0 } };
		int k = dw_walk(0x0101, 0, &f, &o);
		expect(k == 1 && dw_frame_eq(&o, &ref) && dw_tx(0x0101, 103) == tx103 && dw_rx(0x0101, 103, false) == rx103,
		       "nested kytech: the router's single-tagged 2132 goes up as the OLT's own rule sends it; 103 as without the setting");
	}
	/* (2132 is owned by the owner's row — the tag it adds —, so every downstream rule of the OLT's keyed on 2132 is left out;
	 * this table's single-tag default has no downstream rule (it drops upstream), so a single-tagged 2132 matches nothing) */
	expect(dw_rx(0x0101, 2132, true) == 2132 && dw_rx(0x0101, 2132, false) == 2132,
	       "nested kytech: a single-tagged 2132 downstream matches no rule and reaches the router as it is (was VID 0)");
	expect((m->tr_placed & 1u) && !strcmp(m->tr_st[0].reason, "in_force") && m->tr_st[0].carried == 1 && s &&
	       !strcmp(s->d_choice, "nested") && s->r_vid == 77 && !strcmp(s->decision, "owner_override"),
	       "nested kytech: in force, carried, delivery nested 77 by the owner");
	kytech_choice(NULL, NULL);
	expect(dw_tx(0x0101, 77) == 4000 && dw_nested_rule(0x0101, 0, 2132, 77, w) < 0 && dw_nested_rule(0x0101, 1, 2132, 77, w) < 0,
	       "nested kytech: removed -> the OLT's program again");
}
OMCID_UTEST(t_place_owner_nested);

/*@ ==================================================================================================================
 * W1451 QQ2: THE TWO-TAG FORMS ON THE MAP (`services[].stacked`, `double_tagged`) — three lines' rows from their traces (VIDs
 * only): kytech r679 (ALCL: double-tagged frames whose outer is VID 0 / 1 get the outer turned into 2132, inner kept), ds8 r682
 * (Huawei: every tagged frame of the router gets 1001 pushed over it, a double-tagged one a third tag) and tersine r682 (ALCL:
 * outer 35 -> 1219, outer 0 / 75 -> 75, under the owner's uvlan 1219). Described, never acted on: each form is checked with
 * this file's own reader of the driver's ext-VLAN buffers (dw_walk), both ways. */
static bool stk_has(const struct omcid_pl_svc *s, s32 ro, s32 oo, s32 inner, s32 tpid)
{
	for (u8 k = 0; s && k < s->nstk; k++)
		if (s->stk[k].router_outer == ro && s->stk[k].olt_outer == oo && s->stk[k].inner == inner && s->stk[k].tpid == tpid)
			return true;
	return false;
}

/* the router's frame (n tags: [ro,] 10) reaches the OLT as [oo, 10] and the OLT's [oo, 10] comes back as it was (dw_walk) */
static bool stk_walks(u16 p171, s32 ro, u16 oo)
{
	struct dw_frame r = { (u8)(ro >= 0 ? 2 : 1), { (u16)(ro >= 0 ? ro : 10), 10 }, { 0, 0 } }, o, b, x = { 2, { oo, 10 }, { 0, 0 } };
	if (dw_walk(p171, 0, &r, &o) != 1 || o.n != 2 || o.vid[0] != oo || o.vid[1] != 10)
		return false;
	if (dw_walk(p171, 1, &x, &b) < 0 || b.n != r.n || b.vid[0] != r.vid[0] || (r.n == 2 && b.vid[1] != r.vid[1]))
		return false;
	return true;
}

/* the router's double-tagged frame of VLANs no row names, upstream, by dw_walk: -1 dropped, 0 passed as it is, 1 other */
static int dbl_dw(u16 p171)
{
	struct dw_frame f = { 2, { 4095, 4095 }, { 0, 0 } }, o;
	int k = dw_walk(p171, 0, &f, &o);
	return k == -1 ? -1 : k >= 0 && o.n == 2 && o.vid[0] == 4095 && o.vid[1] == 4095 ? 0 : 1;
}

/*@ a line of the kytech layout (router PPTP 0x0101, mappers 0x1102 / 0x1103 with their ANI ports) with `rows` on its ME 171 */
static void stk_line(const char *vendor, u16 v1102, u16 v1103, const char *const *rows, u32 n)
{
	u16 itp[8];
	u8 c[21], row[16];
	fix(false);
	omcid_test_olt_row(&M, vendor, NULL);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "stacked: the router's port on PPTP 0x0101");
	mk_gem_pair(&C, &M, &K, 0x8001, 274, 6);
	mk_gem_pair(&C, &M, &K, 0x8005, 315, 7);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "stacked: mapper 0x1102");
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8005;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "stacked: mapper 0x1103");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0 && port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "stacked: the two ANI ports");
	(void)filter84(0x1102, &v1102, 1, 0x10);
	(void)filter84(0x1103, &v1103, 1, 0x10);
	expect(ev171(0x0101, 2, 0x0101) == 0, "stacked: the OLT's ME 171 on the router's PPTP");
	for (u32 i = 0; i < n; i++) {
		hexrow(rows[i], row);
		(void)ev_row(0x0101, row);
	}
}

static void t_svc_stacked(void)
{
	static const char *const ds8[] = {   /*@ ds8 r682 omci_trace #11565 - #11649, the router's ME 171 */
		"f8 00 00 00 f8 00 00 00 c0 0f 00 00 00 0f 00 00", "f8 00 00 00 e8 00 00 00 00 0f 00 00 00 08 1f 48",
		"e8 00 00 00 e8 00 00 00 00 0f 00 00 00 08 1f 48", "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 00 03 2c",
	};
	static const char *const tersine[] = {   /*@ tersine r682 omci_trace #485 - #549 */
		"f8 00 00 00 e8 00 50 00 c0 0f 00 00 00 0f 80 02", "e8 00 50 00 e8 00 00 00 c0 0f 00 00 00 0f 80 03",
		"f8 00 00 00 f0 25 d0 00 c0 0f 00 00 00 0f 02 5a", "f8 00 00 00 80 11 d0 00 40 2f 00 00 00 08 26 1a",
		"80 11 d0 00 88 00 00 00 40 2f 00 00 00 09 26 1b", "f8 00 00 00 f0 25 d0 00 c0 0f 00 00 00 0f 02 5a",
		"f8 00 00 00 80 00 50 00 ff ff ff ff ff ff ff ff", "80 00 50 00 88 00 00 00 ff ff ff ff ff ff ff ff",
		"f8 00 00 00 80 25 d0 00 40 3f 00 00 00 08 02 5a", "80 25 d0 00 88 00 00 00 40 3f 00 00 00 09 02 5b",
		"f8 00 00 00 f0 25 d0 00 00 3f 00 00 00 00 02 5a", "f8 00 00 00 80 00 50 00 40 3f 00 00 00 08 02 5a",
		"80 00 50 00 88 00 00 00 40 3f 00 00 00 09 02 5b",
	};
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	const char *d;
	/*@ kytech (ALCL): the outer of a double-tagged frame swapped to 2132, the inner kept; the OLT's default drops the others */
	kytech_line();
	kytech_choice(NULL, NULL);
	s = svc_by(0x1102);
	expect(s && s->nstk == 1 && (stk_has(s, 0, 2132, OMCID_PL_VID_ANY, 0x8100) || stk_has(s, 1, 2132, OMCID_PL_VID_ANY, 0x8100)),
	       "stacked kytech: 2132 has one two-tag form, router outer 0 or 1 -> 2132, inner any, TPID 0x8100 (the table's)");
	expect(s && s->nstk == 1 && stk_walks(0x0101, s->stk[0].router_outer, 2132),
	       "stacked kytech: the form walks both ways in the driver's buffers (dw_walk)");
	expect(m->dbl && !strcmp(m->dbl, "dropped") && dbl_dw(0x0101) == -1,
	       "stacked kytech: double_tagged dropped — the OLT's own default row (and dw_walk agrees)");
	expect((s = svc_by(0x1103)) != NULL && s->nstk == 0, "stacked kytech: 103 has no two-tag form");
	/* the owner's tvlan 2132:2132: the OLT's downstream rules keyed on 2132 (its two-tag ones too) are not programmed — the form
	 * no longer comes back, so it is not listed */
	kytech_choice(NULL, "2132:2132");
	expect((s = svc_by(0x1102)) != NULL && s->nstk == 0 && !stk_walks(0x0101, 0, 2132) && !stk_walks(0x0101, 1, 2132),
	       "stacked kytech + tvlan 2132:2132: no two-tag form listed (none walks back)");
	/*@ ds8 (Huawei): every tagged frame of the router gets 1001 pushed over it; R8 passes 1001 and 99 as they are */
	stk_line("HWTC", 1001, 99, ds8, sizeof ds8 / sizeof ds8[0]);
	kytech_choice(NULL, NULL);
	s = svc_by(0x1102);
	expect(s && s->nstk == 1 && stk_has(s, OMCID_PL_VID_NULL, 1001, OMCID_PL_VID_ANY, -1) && stk_walks(0x0101, -1, 1001),
	       "stacked ds8: 1001 pushed over the router's own tag (router outer none, inner any, TPID copied: null), both ways");
	expect(s && s->d_choice && !strcmp(s->d_choice, "tagged") && s->r_vid == 1001,
	       "stacked ds8: the delivery stays R8's (1001 tagged): described, not acted on");
	expect((s = svc_by(0x1103)) != NULL && s->nstk == 0, "stacked ds8: 99 has no two-tag form (its port takes 99 only)");
	expect(m->dbl && !strcmp(m->dbl, "other") && dbl_dw(0x0101) == 1,
	       "stacked ds8: double_tagged other — a third tag (dw_walk: not dropped, not passed)");
	d = svc_doc_now();
	expect(strstr(d, "\"stacked\":[{\"router_outer\":null,\"olt_outer\":1001,\"inner\":\"any\",\"tpid\":null}]") != NULL &&
	       strstr(d, "\"double_tagged\":\"other\"") != NULL, "stacked ds8: the document carries both members");
	svc_doc_write("service_map.stacked.json", d);   /* status_check.py validates it (test-status-json) */
	/* tersine (ALCL): outer 35 -> 1219 and outer 0 -> 75; the owner's uvlan 1219 takes 1219's downstream form away */
	stk_line("ALCL", 1219, 75, tersine, sizeof tersine / sizeof tersine[0]);
	kytech_choice(NULL, NULL);
	expect(stk_has(svc_by(0x1102), 35, 1219, OMCID_PL_VID_ANY, 0x8100) && stk_walks(0x0101, 35, 1219),
	       "stacked tersine: router outer 35 -> 1219, both ways");
	expect(stk_has(svc_by(0x1103), 0, 75, OMCID_PL_VID_ANY, 0x8100) && stk_walks(0x0101, 0, 75),
	       "stacked tersine: router outer 0 -> 75, both ways");
	expect(m->dbl && !strcmp(m->dbl, "dropped"), "stacked tersine: double_tagged dropped");
	kytech_choice("1219", NULL);
	expect((s = svc_by(0x1102)) != NULL && s->nstk == 0 && stk_has(svc_by(0x1103), 0, 75, OMCID_PL_VID_ANY, 0x8100),
	       "stacked tersine + uvlan 1219: 1219's two-tag form gone (its downstream rules are the owner's now), 75's stays");
}
OMCID_UTEST(t_svc_stacked);

/* ==================================================================================================================
 * THE DELIVERY WALKED WITH THE PRIORITY THE SERVICE'S FRAMES CARRY. A single-tag
 * translation whose treatment sets an EXPLICIT priority has a downstream inverse that keys on the VID AND that priority (stock2's
 * ev_map); r680 walked priority 0 only, missed it, met the transparent default and read "tagged 835" for a service whose router
 * receives VLAN 10 — and, with the owner's tvlan 20@3:835@5 in force, "tagged 835, by the engine". The judge is the independent
 * one above (dw_walk over the fake driver's buffers), at the priority the frames carry. */ /*@ TASKS #717 (W1200, the r680 review's M1) */
static int dw_rx_p(u16 inst, u16 v, u8 pcp)
{
	struct dw_frame f = { 1, { v, 0 }, { pcp, 0 } }, o;
	int r = dw_walk(inst, 1, &f, &o);
	if (r < 0)
		return r == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

static int dw_tx_p(u16 inst, int r, u8 pcp)
{
	struct dw_frame f = { (u8)(r < 0 ? 0 : 1), { (u16)(r < 0 ? 0 : r), 0 }, { pcp, 0 } }, o;
	int k = dw_walk(inst, 0, &f, &o);
	if (k < 0)
		return k == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

/*@ the W995 line (router point PPTP 0x0101, ANI port 0x1102 filtering 835) with the OLT's rows at P (NULL ends; "T10" =
 * vi_row_tvlan(10, any, 835, 5), "T10p0" / "T10cp" the same with priority 0 / copied, "T10@3" = vi_row_tvlan(10, 3, 835, 5),
 * "T20@3" = vi_row_tvlan(20, any, 835, 3), else a hex row) and the owner's choice (uvlan / tvlan texts, NULL none), compiled
 * twice (a second quiet tick moves nothing) */
static const struct omcid_pl_svc *dp_line(const char *const *rows, const char *uv, const char *tv)
{
	static const u16 f835 = 835;
	struct omcid_intent in;
	u8 row[16];
	w995_line(&f835, 1, NULL);
	expect(ev171(0x0101, 2, 0x0101) == 0, "deliver prio: P's ME 171");
	for (u32 i = 0; rows[i]; i++) {
		if (!strcmp(rows[i], "T10"))
			vi_row_tvlan(10, 8, 835, 5, row);
		else if (!strcmp(rows[i], "T10p0"))
			vi_row_tvlan(10, 8, 835, 0, row);
		else if (!strcmp(rows[i], "T10cp"))
			vi_row_tvlan(10, 8, 835, 8, row);
		else if (!strcmp(rows[i], "T10@3"))
			vi_row_tvlan(10, 3, 835, 5, row);
		else if (!strcmp(rows[i], "T20@3"))
			vi_row_tvlan(20, 8, 835, 3, row);
		else
			hexrow(rows[i], row);
		(void)ev_row(0x0101, row);
	}
	memset(&in, 0, sizeof in);
	expect(omcid_svc_intent_parse(uv, tv, NULL, &in) == 0, "deliver prio: the owner's choice parses");
	(void)compile(&in);
	(void)compile(&in);
	return svc_by(0x1102);
}

static bool dp_is(const struct omcid_pl_svc *s, s32 vid, const char *choice, const char *by)
{
	return s && !strcmp(s->delivered, "yes") && s->r_vid == vid && s->d_choice && !strcmp(s->d_choice, choice) && s->d_by &&
	       !strcmp(s->d_by, by);
}

static void t_place_delivery_priority(void)
{
	static const char *const a[] = { "T10", NULL }, *const b[] = { "T10p0", NULL }, *const c[] = { "T10cp", NULL };
	static const char *const ut5[] = { "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };   /* untagged -> 835 prio 5 */
	static const char *const g[] = { "T10", "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };
	static const char *const f3[] = { "T10@3", "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };
	static const char *const two[] = { "T10", "T20@3", NULL };
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	/* A: router VLAN 10 -> 835 priority 5, no owner setting: the OLT's priority-5 frames of 835 reach the router as VLAN 10 */
	s = dp_line(a, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_tx_p(0x0101, 10, 0) == 835, "deliver prio A: the program gives 835@5 <-> 10");
	expect(dp_is(s, 10, "vlan", "engine") && !strcmp(s->decision, "translated"),
	       "deliver prio A: router.vid 10, vlan, by the engine (r680: tagged 835, priority 0 walked only)");
	/* B / C: the same row with priority 0 / priority copied */
	s = dp_line(b, NULL, NULL);
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio B: priority 0 -> router.vid 10, vlan");
	s = dp_line(c, NULL, NULL);
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio C: priority copied -> router.vid 10, vlan");
	/* D (control): untagged -> 835 priority 5 */
	s = dp_line(ut5, NULL, NULL);
	expect(dp_is(s, OMCID_PL_VID_UNTAGGED, "untagged", "engine"), "deliver prio D: untagged -> 835@5 stays untagged");
	/* E4: row A + the owner's tvlan 20@3:835@5 — in force, and the delivery says the same */
	s = dp_line(a, NULL, "20@3:835@5");
	expect(dw_rx_p(0x0101, 835, 5) == 20 && dw_tx_p(0x0101, 20, 3) == 835, "deliver prio E4: the program gives 835@5 <-> 20@3");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force"), "deliver prio E4: in force");
	expect(dp_is(s, 20, "vlan", "owner") && !strcmp(s->decision, "owner_override"),
	       "deliver prio E4: router.vid 20, vlan, by the owner (r680: tagged 835 by the engine beside in force)");
	/* E3b: the owner's tvlan 20:835@5 (the router's VLAN 20 at any priority): its downstream inverse copies a priority from a tag
	 * the one-tag frame lacks — the walk keeps the VID (r680: not in force, "another form") */
	s = dp_line(a, NULL, "20:835@5");
	expect(dw_rx_p(0x0101, 835, 5) == 20 && dw_tx_p(0x0101, 20, 0) == 835, "deliver prio E3b: the program gives 835@5 <-> 20");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && dp_is(s, 20, "vlan", "owner"),
	       "deliver prio E3b: tvlan 20:835@5 in force, router.vid 20 by the owner (r680: not in force, another form)");
	/* B4: the OLT's row with priority 0, the owner's 20@3:835@5 — the owner's setting is judged with its own priorities and the
	 * delivery walked with the same: "in force" and the delivery never disagree */
	s = dp_line(b, NULL, "20@3:835@5");
	expect((m->tr_placed & 1u) && dp_is(s, 20, "vlan", "owner"),
	       "deliver prio B4: OLT priority 0 + the owner's 20@3:835@5 -> in force and router.vid 20 by the owner");
	/* G: row A + untagged -> 835 priority 5: the OLT's 835@5 frames meet row A's inverse first -> the router receives VLAN 10 (the
	 * pairs alone say untagged) */
	s = dp_line(g, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10, "deliver prio G: the program gives 835@5 -> 10");
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio G: router.vid 10, vlan (r680: untagged)");
	/* F3: 10@3 -> 835@5 + untagged -> 835@5: the router's VLAN 10 frames reach 835 only with priority 3 — the upstream sample
	 * takes the router-side priority of the pair giving that form */
	s = dp_line(f3, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_tx_p(0x0101, 10, 3) == 835 && dw_tx_p(0x0101, 10, 0) == 10,
	       "deliver prio F3: the program gives 835@5 -> 10 and 10@3 -> 835 (10@0 stays 10)");
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio F3: router.vid 10, vlan (r680: untagged)");
	/* two OLT rows on 835 with different priorities: 835@5 -> 10, 835@3 -> 20 — the samples disagree: the pairs' reading */
	s = dp_line(two, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_rx_p(0x0101, 835, 3) == 20,
	       "deliver prio two: the program gives 835@5 -> 10, 835@3 -> 20");
	expect(s && s->d_choice && !strcmp(s->d_choice, "vlan") && s->nus >= 2 && s->r_vid == s->us[0].router_vid,
	       "deliver prio two: samples that disagree -> the pairs' reading (the first pair's VLAN)");
}
OMCID_UTEST(t_place_delivery_priority);

/*@ ============================================ W1334 part K1: R5, THE ROUTER'S BRIDGE — the routed point's VLAN operation is
 * the LAN's whichever ME holds the slot (the design: ~/ma5671a_scratch_keep/agents/REL/K_design_two_points.md §1, §5).
 * THE PLAN of anime4000's ALCL line as the OLT sends it on 11-06 / 11-08 (DATA: the design's decode, re-read in the coordinator's
 * identity-only maps — router point, the plan's two points, the services' VIDs): a PPTP module (PPTP 0x0101 on LAN 0);
 *   bridge 0x0101: its UNI-side port 0x0101 on that PPTP, ANI ports 0x1102 (VID 500, port 2) and 0x1103 (209, port 3), the
 *     broadcast port 0x110b {209, 500}; the OLT's ME 171 0x0101 (association 2 -> the PPTP: it holds LAN 0's slot) — three
 *     DISCARD defaults and one row "V, any priority -> V" per VID padded with its port number;
 *   bridge 0x0e01: its port 0x0e01 on VEIP 0x0e01 (the module has none), ANI ports 0xe102 (500, port 2), 0xe103 (400, port 3),
 *     0xe104 (209, port 4), the broadcast port 0xe10b {209, 400, 500} on the same broadcast GEM; its ME 171 0x0e01 on that VEIP
 *     (stored by the default policy), the same shape.
 * variant: KL_WILD the holder carries a row of its own the VEIP's lack — every single-tagged IPoE frame of any VID gets a tag
 * 1000 pushed (a wildcard); KL_ME78 the OLT runs the PPTP's VLAN handling with a ME 78 instead (tag 100 up, strip down: G.988's
 * modes); KL_OWNSLOT the PPTP's ME 171 holds no row the VEIP's take (its defaults only); KL_DISJ UNI-1's second service is
 * VLAN 300, which the VEIP's bridge does not carry (W1334 part K2's other reason; no recorded line has it) */
enum { KL_PLAIN = 0, KL_WILD, KL_ME78, KL_OWNSLOT, KL_DISJ, KL_ME78_0 };

static void k_vrow(u16 vid, u8 pad, u8 row[16])
{
	u32 w;
	vi_row_tvlan(vid, 8, vid, 8, row);
	w = get_be32(row + 8) | (u32)(pad & 0x3ffu) << 20;
	set_be32(row + 8, w);
}

static void k_point_ev(u16 inst, const u16 *vid, const u8 *pad, u8 n)
{
	static const u8 dis[3][16] = {
		{ 0xf8, 0, 0, 0, 0xf8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
		{ 0xf8, 0, 0, 0, 0xe8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
		{ 0xe8, 0, 0, 0, 0xe8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
	};
	u8 row[16];
	for (u32 d = 0; d < 3; d++)
		expect(ev_row(inst, dis[d]) == 0, "k line: a DISCARD default");
	for (u8 i = 0; i < n; i++) {
		k_vrow(vid[i], pad[i], row);
		expect(ev_row(inst, row) == 0, "k line: a V -> V row padded with its port");
	}
}

static void k_bcast(u16 br, u16 inst, u8 pn, const u16 *vid, u8 n, bool make)
{
	if (make) {
		mk_gem_pair(&C, &M, &K, 0x07fe, 4094, 9);
		me_set(266, 0x07fe, 2, 6);   /* interworking option 6: downstream broadcast */
	}
	expect(port(inst, br, pn, 5, 0x07fe) == 0, "k line: a broadcast port on the broadcast GEM IW TP");
	expect(filter84(inst, vid, n, 0x10) == 0, "k line: its VLAN list");
}

static void k_prov(u8 variant)
{
	static const u16 vv[3] = { 500, 400, 209 }, vb[3] = { 209, 400, 500 };
	static const u8 up[2] = { 2, 3 }, vp[3] = { 2, 3, 4 };
	u16 uv[2] = { 500, 209 }, ub[2] = { 209, 500 };
	if (variant == KL_DISJ)
		uv[1] = ub[0] = 300;
	K.nbind = 0;   /* (the fake driver's GEM port binds: mk_gem_pair makes them again) */
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "k line: UNI-1's port on the module's PPTP");
	if (variant == KL_ME78 || variant == KL_ME78_0) {
		/* (KL_ME78: upstream mode 1 tags with TCI 100, downstream mode 1 strips — its own rules follow the head; KL_ME78_0:
		 * both modes "as is" — the ME 78 programs no rule of its own, the head is the whole set) */
		expect((variant == KL_ME78 ? me78(0x0101, 1, 100, 1, 10, 0x0101) : me78(0x0101, 0, 0, 0, 10, 0x0101)) == 0,
		       "k line: the OLT's ME 78 on the PPTP (it holds LAN 0's slot)");
	} else {
		expect(ev171(0x0101, 2, 0x0101) == 0, "k line: UNI-1's ME 171 on the PPTP (it holds LAN 0's slot)");
		if (variant != KL_OWNSLOT)
			k_point_ev(0x0101, uv, up, 2);
		if (variant == KL_WILD) {
			u8 row[16];
			/* any VID, any priority, IPoE frames: push tag 1000 (an Ethertype row is a specific one: it is met before the
			 * VEIP's VID rows; "any VID, any priority" alone is the table's catch-all, met after them — the walk knows it) */
			hexrow("f8 00 00 00 88 00 00 01 00 0f 00 00 00 00 1f 40", row);
			expect(ev_row(0x0101, row) == 0, "k line: the holder's own wildcard row");
		}
	}
	svc_on(0x0101, 0x1102, 2, 0x0107, 263, 3, 500);
	svc_on(0x0101, 0x1103, 3, 0x0108, 284, 4, uv[1]);
	k_bcast(0x0101, 0x110b, 11, ub, 2, true);
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "k line: the VEIP bridge's port (the module has no VEIP)");
	expect(ev171(0x0e01, 10, 0x0e01) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0e01), "k line: the VEIP's ME 171 (stored)");
	k_point_ev(0x0e01, vv, vp, 3);
	svc_on(0x0e01, 0xe102, 2, 0x0207, 264, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 265, 14, 400);
	svc_on(0x0e01, 0xe104, 4, 0x0209, 266, 15, 209);
	k_bcast(0x0e01, 0xe10b, 11, vb, 3, false);
}

static void k_line(u8 variant)
{
	fix(false);   /* PPTP 0x0101, LAN 0 */
	k_prov(variant);
}

/* the upload entries of one ME (the OLT's MIB upload: what it reads of it) */
static u32 k_upload(u16 cls, u16 inst, u8 out[8][32])
{
	u32 n = 0;
	(void)mib_copy_ex(&C, &M);
	for (u32 i = 0; mib_copy_at(&M, i) && n < 8; i++)
		if (mib_copy_at(&M, i)->class_id == cls && mib_copy_at(&M, i)->instance == inst)
			memcpy(out[n++], mib_copy_at(&M, i), 32);
	return n;
}

static bool k_conflict(u8 rule, const char *needle)
{
	const struct omcid_pl_map *m = omcid_place_map();
	for (u32 i = 0; i < m->nconf; i++)
		if (m->conf[i].rule == rule && strstr(m->conf[i].text, needle))
			return true;
	return false;
}

/* the holder ME 171 0x0101 taking the VEIP's operation: P = the VEIP's bridge (3 services, R5) with the OLT's own port there
 * unrealised and a LOCAL port at P0; the VEIP's rows laid over the holder (its VLAN 400 row added, its 209 row in the place of
 * the holder's — the padding differs), its attribute 5 as the VEIP's; the OLT reads its own rows, its own attribute and its own
 * upload; the router receives 400 / 500 / 209 tagged by the walk of the holder's programmed sets; no LOCAL ME 171; the conflicts
 * of the fallback gone; compiling twice writes nothing */
static void t_place_k1_over(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct omcid_ev_rowinfo ri;
	static u8 up0[8][32], up1[8][32], own0[64][16], own1[64][16];
	u8 row[16], a5 = 0xee, c[3] = { 0x08, 0x00, 1 };   /* attr 5 (downstream mode) := 1 */
	u32 nu0, nu1, no0, no1, w0;
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	expect(olt(OMCI_ACT_SET, 171, 0x0101, c, 3) == 0, "k1 over: the OLT sets the holder's downstream mode to 1");
	nu0 = k_upload(171, 0x0101, up0);
	no0 = omcid_ev_olt_rows(0x0101, own0, 64);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && m->p_src == OMCID_PL_SRC_ROUTED &&
	       omcid_overlay_is_local(47, m->lan_port), "k1 over: the VEIP's bridge is the router's (R5, a LOCAL port at P)");
	expect(!k_conflict(5, "not routed") && !k_conflict(5, "R5 (merge)"), "k1 over: no fallback conflict, no merge conflict");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		expect(!(omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171),
		       "k1 over: no LOCAL ME 171 (the holder runs the operation)");
	k_vrow(400, 3, row);
	expect(omcid_ev_row_find(0x0101, row, &ri) && ri.ours && !memcmp(ri.data, row, 16), "k1 over: the VEIP's 400 row on the holder");
	k_vrow(209, 4, row);
	expect(omcid_ev_row_find(0x0101, row, &ri) && ri.ours && ri.has_olt && !memcmp(ri.data, row, 16),
	       "k1 over: the VEIP's 209 row (padding 4) in the place of the holder's (padding 3), the holder's kept as its shadow");
	expect(ov_find(OMCID_OV_ATTR, 171, 0x0101, 5) && mib_me_find(&M, 171, 0x0101)->data[4] == 0,
	       "k1 over: the holder runs the VEIP's downstream mode (0)");
	no1 = omcid_ev_olt_rows(0x0101, own1, 64);
	expect(no1 == no0 && !memcmp(own0, own1, no0 * 16u), "k1 over: the holder's rows as the OLT reads them: its own, unchanged");
	expect(olt_get(171, 0x0101, 5, &a5, 1) == 0 && a5 == 1, "k1 over: the OLT's Get of attribute 5 answers its own value (1)");
	nu1 = k_upload(171, 0x0101, up1);
	expect(nu1 == nu0 && !memcmp(up0, up1, nu0 * 32u), "k1 over: the OLT's MIB upload of the holder: byte-equal to before");
	for (u16 p = 0xe102; p <= 0xe104; p++) {
		s = svc_by(p);
		expect(s && !strcmp(s->delivered, "yes") && !strcmp(s->decision, "routed") && s->r_vid == s->plan.vids[0] &&
		       s->d_choice && !strcmp(s->d_choice, "tagged"),
		       "k1 over: each VEIP service delivered, routed, the router gets its VLAN tagged (walked)");
	}
	expect(!omcid_place_lan_owner(&C, 0x0101), "k1 over: UNI-1's port does not own the LAN");
	w0 = g_issued;
	(void)compile(&none);
	expect(g_issued == w0, "k1 over: compiling twice issues no driver request");
}
OMCID_UTEST(t_place_k1_over);

/*@ a holder row the VEIP's rows do not key that takes frames of the router's (any VID, any priority, IPv4 frames: a second tag
 * 1000): nothing laid over it, the fallback to the module's own point (UNI-1, R1), the conflict naming the frame; the holder
 * runs its own rows. The control first: the same line without that row IS laid over (W1334 part KF: on the parent of K1 both
 * halves fell back, so the refusal alone proved nothing) */
static void t_place_k1_wild(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && ov_rule_n(5) > 0,
	       "k1 wild: the control (no wildcard) -> laid over the holder (R5)");
	k_line(KL_WILD);
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0101 && m->lan_bridge == 0x0101,
	       "k1 wild: the holder's wildcard takes the router's IPv4 frames -> not routed: UNI-1 (R1)");
	if (!k_conflict(5, "IPv4 frames"))
		for (u32 i = 0; i < m->nconf; i++)
			SAY("  k1 wild: conflict R%u %s\n", (unsigned)m->conf[i].rule, m->conf[i].text);
	expect(k_conflict(5, "not routed") && k_conflict(5, "the router's VLAN") && k_conflict(5, "IPv4 frames"),
	       "k1 wild: the conflict says so, naming the frame");
	expect(ov_rule_n(5) == 0, "k1 wild: nothing laid over the holder");
}
OMCID_UTEST(t_place_k1_wild);

/*@ the slot held by the OLT's ME 78 (G.988's modes): the VEIP's rows at the head of its own table. Both modes "as is" (the ME 78
 * programs no rule of its own: the head is the whole set) -> every frame is what the VEIP's rows alone give: routed, in force by
 * the merge. Modes 1 / 1 (its own tagging and stripping follow the head, unmodelled) -> a frame only a DEFAULT row of the
 * VEIP's decides (the router's untagged frames) cannot be told: refused, the conflict naming it (W1334 part KF: on the parent of
 * K1 the refusal held for every ME 78, on K1 these modes were routed — the router's untagged frames then went up tagged 100) */
static void t_place_k1_me78(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	u32 nr = 0;
	int rc = -1;
	memset(&none, 0, sizeof none);
	k_line(KL_ME78_0);
	expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01, "k1 me78: modes 0 / 0 -> routed over the ME 78");
	expect(omcid_me78_merged(0x0101, &nr, &rc) && rc == 0 && nr == 6, "k1 me78: the ME 78's table holds the VEIP's six rows");
	s = svc_by(0xe103);
	expect(s && !strcmp(s->delivered, "yes") && s->r_vid == 400 && s->d_choice && !strcmp(s->d_choice, "tagged"),
	       "k1 me78: VLAN 400 delivered tagged (walked over the merge's rows)");
	(void)compile(&none);
	expect(omcid_me78_merged(0x0101, &nr, &rc) && nr == 6, "k1 me78: compiled twice: the same merge");
	k_line(KL_ME78);
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0101 && !omcid_me78_merged(0x0101, &nr, &rc),
	       "k1 me78 refused: modes 1 / 1 -> UNI-1 (R1), no merge");
	if (!k_conflict(5, "result unknown"))
		for (u32 i = 0; i < m->nconf; i++)
			SAY("  k1 me78: conflict R%u %s\n", (unsigned)m->conf[i].rule, m->conf[i].text);
	expect(k_conflict(5, "not routed") && k_conflict(5, "ME 78 0x0101") && k_conflict(5, "result unknown for the router's"),
	       "k1 me78 refused: the conflict names the frame only the ME 78's own rules decide");
}
OMCID_UTEST(t_place_k1_me78);

/* undo: the OLT deletes the holder -> the slot free: a LOCAL copy (today's ROUTED) carries the VEIP's operation; the VEIP's
 * bridge loses its services -> UNI-1 is the router's (R1) and the holder runs its own rows again; the OLT's MIB reset and the
 * same provisioning -> laid over again */
static void t_place_k1_undo(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	u16 p171 = 0;
	u32 gen;
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	(void)compile(&none);
	k_vrow(209, 3, row);
	/* P moves: the VEIP bridge's unicast ports go (UNI-1 has more services then) */
	expect(olt(OMCI_ACT_DELETE, 47, 0xe102, NULL, 0) == 0 && olt(OMCI_ACT_DELETE, 47, 0xe103, NULL, 0) == 0,
	       "k1 undo: the OLT deletes two of the VEIP's ports");
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0101 && ov_rule_n(5) == 0,
	       "k1 undo: UNI-1 is the router's (R1), nothing of R5 left");
	expect(omcid_ev_row_find(0x0101, row, &ri) && !ri.ours && !memcmp(ri.data, row, 16),
	       "k1 undo: the holder runs its own 209 row (padding 3) again");
	k_vrow(400, 3, row);
	expect(!omcid_ev_row_find(0x0101, row, &ri), "k1 undo: ... and no 400 row");
	/* the holder deleted with the VEIP's bridge back: the slot free, the copy */
	k_line(KL_PLAIN);
	(void)compile(&none);
	expect(olt(OMCI_ACT_DELETE, 171, 0x0101, NULL, 0) == 0, "k1 undo: the OLT deletes the holder ME 171 0x0101");
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01, "k1 undo: still routed");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		if (omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171)
			p171 = omcid_overlay_at(i)->inst;
	expect(p171 && omcid_ev_row_find(p171, row, &ri) && !memcmp(ri.data, row, 16),
	       "k1 undo: ... with a LOCAL copy holding the 400 row (the slot free)");
	/* the OLT's MIB reset and the same provisioning: laid over the holder again */
	gen = M.gen;
	expect(olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0) == 0 && M.gen != gen && omcid_overlay_count() == 0,
	       "k1 undo: the OLT resets the MIB -> nothing of the overlay left");
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);   /* (the template's PPTP on LAN 0, as fix() maps it) */
	(void)mib_me_create(&M, 134, 0, NULL);
	omcid_iphost_settle(NULL, &M);   /* (the build's end: THE IP host bound) */
	k_prov(KL_PLAIN);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && ov_find(OMCID_OV_ROW, 171, 0x0101, 6),
	       "k1 undo: provisioned again -> the VEIP's bridge, its rows over the holder");
}
OMCID_UTEST(t_place_k1_undo);

/*@ W1334 part KF (D1, the reader's t_rdr_hyst adopted): THE HYSTERESIS ON THE RECORDED LINE'S SHAPE with the tester's own
 * settings (anime4000 10-16 / 10-26: the module's VEIP 0x0e01 on LAN 0, UNI-1's PPTP 0x0101 one it lacks). Burst 1: UNI-1's
 * bridge, its ME 171 (stored: its point is not the module's), two services (500 / 209) -> routed, a LOCAL copy (the slot free).
 * Burst 2 begins: the VEIP's port and its ME 171 (the OLT's: it takes LAN 0's slot), no service yet -> the window. Traffic on
 * every GEM port from then (tx) or none. Burst 2 ends: the VEIP's three services (500 / 400 / 209) -> the VEIP's bridge (R1)
 * whether traffic passed in the window or not.
 *   KF_EMPTY: the VEIP's ME 171 holds only its create's rows in the window and at the end — UNI-1's rows laid over it are
 *             judged in force (they ARE the table then), so UNI-1 is routed OVER it in the window, and at the end route_how
 *             still accepts UNI-1 there: only the rule "a choice laid over another point's holder is never held" lets the VEIP
 *             win (D1's own discriminator);
 *   KF_FULL:  the reader's shape (the VEIP's 500 / 400 / 209 rows with its Create, as anime4000's OLT sends them): its 400 row
 *             would take the router's VLAN 400 frames under UNI-1's operation -> nothing laid over it (the judge): the window
 *             falls back to the module's own VEIP at once, as before W1334 part K1.
 * The control `copy`: the same traffic on UNI-1 routed as a LOCAL copy (the VEIP makes no ME 171, the slot stays the overlay's
 * own) IS held (the counters are read: the probe can see traffic) */
enum { KF_EMPTY = 0, KF_FULL };
static void kf_burst1(void)
{
	static const u16 uv[2] = { 500, 209 }, ub[2] = { 209, 500 };
	static const u8 up[2] = { 2, 3 };
	fix(true);   /* the module's VEIP 0x0e01 on LAN 0 */
	K.nbind = 0;
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "kf hyst: UNI-1's port (a PPTP the module lacks)");
	(void)ev171(0x0101, 2, 0x0101);
	k_point_ev(0x0101, uv, up, 2);
	svc_on(0x0101, 0x1102, 2, 0x0107, 263, 3, 500);
	svc_on(0x0101, 0x1103, 3, 0x0108, 284, 4, 209);
	k_bcast(0x0101, 0x110b, 11, ub, 2, true);
}

static void kf_burst2_end(void)
{
	static const u16 vb[3] = { 209, 400, 500 };
	svc_on(0x0e01, 0xe102, 2, 0x0207, 264, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 265, 14, 400);
	svc_on(0x0e01, 0xe104, 4, 0x0209, 266, 15, 209);
	k_bcast(0x0e01, 0xe10b, 11, vb, 3, false);
}

static void t_place_kf_hyst(void)
{
	static const u16 vv[3] = { 500, 400, 209 };
	static const u8 vp[3] = { 2, 3, 4 };
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	char what[112];
	memset(&none, 0, sizeof none);
	for (u8 v = KF_EMPTY; v <= KF_FULL; v++)
		for (u32 tx = 0; tx <= 100; tx += 100) {
			const char *vn = v == KF_EMPTY ? "empty" : "full";
			kf_burst1();
			expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0101 && m->p_src == OMCID_PL_SRC_ROUTED,
			       "kf hyst: burst 1 -> UNI-1's bridge, routed (a LOCAL copy)");
			bridge(0x0e01);
			expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "kf hyst: the VEIP's port (the module's own VEIP)");
			expect(ev171(0x0e01, 10, 0x0e01) == OMCI_MR_OK && mib_me_find(&M, 171, 0x0e01),
			       "kf hyst: the VEIP's ME 171 (the OLT's)");
			if (v == KF_FULL)
				k_point_ev(0x0e01, vv, vp, 3);
			(void)compile(&none);
			snprintf(what, sizeof what, "kf hyst %s tx=%u: the window -> %s", vn, (unsigned)tx,
				 v == KF_EMPTY ? "UNI-1 routed over the VEIP's ME 171" : "the VEIP's own point, said");
			if (v == KF_EMPTY)
				expect(m->lan_rule == 5 && m->lan_bridge == 0x0101 && ov_find(OMCID_OV_ROW, 171, 0x0e01, 6), what);
			else
				expect(m->lan_rule == 1 && m->lan_bridge == 0x0e01 && k_conflict(5, "not routed") &&
				       k_conflict(5, "VLAN 400"), what);
			g_gem_tx = tx;
			g_gem_reads = 0;
			kf_burst2_end();
			snprintf(what, sizeof what, "kf hyst %s tx=%u: the end -> the VEIP's bridge (R1), not held", vn, (unsigned)tx);
			expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0e01 && m->lan_bridge == 0x0e01 && !m->p_held,
			       what);
			s = svc_by(0xe103);
			snprintf(what, sizeof what, "kf hyst %s tx=%u: VLAN 400 delivered", vn, (unsigned)tx);
			expect(s && !strcmp(s->delivered, "yes"), what);
			snprintf(what, sizeof what, "kf hyst %s tx=%u: UNI-1's 500 / 209 same_vlan (the VEIP's carry them)", vn,
				 (unsigned)tx);
			expect((s = svc_by(0x1102)) && s->reason && !strcmp(s->reason, "same_vlan") && (s = svc_by(0x1103)) &&
			       s->reason && !strcmp(s->reason, "same_vlan"), what);
		}
	/* the control: UNI-1 routed as a LOCAL copy (the VEIP brings no ME 171: the slot stays the overlay's own), traffic on its
	 * GEMs, the VEIP's three services -> held on UNI-1 (the counters were read) */
	kf_burst1();
	(void)compile(&none);
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "kf hyst copy: the VEIP's port");
	g_gem_tx = 100;
	g_gem_reads = 0;
	kf_burst2_end();
	expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0101 && m->p_held && g_gem_reads > 0,
	       "kf hyst copy: UNI-1's LOCAL copy with traffic on its GEMs -> held (the counters read)");
	g_gem_tx = 0;
}
OMCID_UTEST(t_place_kf_hyst);

/*@ ======================================== W1334 part KF (D2 / D3): R5's JUDGE — laid over a holder only where the table the LAN
 * then runs gives EVERY frame what the routed point's rows alone give (omcid_place.c "THE JUDGE"). The identity-only shape of
 * anime4000 11-06 (k_line KL_PLAIN: the module's PPTP 0x0101 = UNI-1's point, its ME 171 holds LAN 0's slot; the VEIP, which
 * the module lacks, carries three services and is routed over it) with ONE row more on the holder. The reader's three holder
 * probes (L_VR t_rdr_c_*) and the classes of form K1's walk never tried: a priority, the router's untagged frames, a second tag,
 * the OLT's frames only (downstream), a rule the walk cannot follow (D3), a holder rule that takes frames with P's own result */
static void kf_vrows(u8 rows[6][16])
{
	static const u16 vv[3] = { 500, 400, 209 };
	static const u8 vp[3] = { 2, 3, 4 };
	static const char *const dis[3] = { "f8 00 00 00 f8 00 00 00 c0 0f 00 00 00 0f 00 00",
					    "f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00",
					    "e8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00" };
	for (u32 d = 0; d < 3; d++)
		hexrow(dis[d], rows[d]);
	for (u32 i = 0; i < 3; i++)
		k_vrow(vv[i], vp[i], rows[3 + i]);
}

/* every frame class of a small set, both ways: the REALISED holder's table (omcid_ev_walk: its program as written) against the
 * VEIP's rows on a fresh table (the copy's program) -> the number of frames that differ (the judge's verdict seen from the
 * walk the engine itself programs) */
static u32 kf_walk_diff(u16 holder)
{
	static const u16 vs[7] = { 500, 400, 209, 600, 700, 300, 4093 };
	static const u8 ps[3] = { 0, 5, 7 };
	static struct omcid_ev_prog pc;
	u8 rows[6][16];
	u32 nd = 0;
	kf_vrows(rows);
	if (omcid_ev_prog_over(&C, NULL, 0, (const u8 (*)[16])rows, 6, &pc) != 0)
		return 0xffffffffu;
	for (u8 ds = 0; ds < 2; ds++)
		for (u8 nt = 0; nt < 3; nt++)
			for (u8 e = 0; e < 6; e++)
				for (u32 a = 0; a < (nt ? 7u : 1u); a++)
					for (u32 b = 0; b < (nt == 2 ? 7u : 1u); b++)
						for (u32 q = 0; q < (nt ? 3u : 1u); q++) {
							struct omcid_ev_frame f, o1, o2;
							int k1, k2;
							memset(&f, 0, sizeof f);
							memset(&o1, 0, sizeof o1);
							memset(&o2, 0, sizeof o2);
							f.ntags = nt;
							f.ety = e;
							f.vid[0] = vs[a];
							f.pcp[0] = ps[q];
							f.vid[1] = vs[b];
							f.pcp[1] = ps[q];
							k1 = omcid_ev_walk(&C, holder, ds, &f, &o1);
							k2 = omcid_ev_prog_walk(&pc, ds, &f, &o2, NULL);
							if (k1 != k2 && !(k1 >= 0 && k2 >= 0))
								nd++;
							else if (k1 >= 0 && (o1.ntags != o2.ntags || memcmp(o1.vid, o2.vid, sizeof o1.vid) ||
									    memcmp(o1.pcp, o2.pcp, sizeof o1.pcp)))
								nd++;
						}
	return nd;
}

/* one holder row more (hex = NULL: none) -> placed / refused, and the conflict naming the frame (needle) */
static void kf_one(const char *what, const u8 *extra, bool placed, const char *needle)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	char t[160];
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	if (extra)
		expect(ev_row(0x0101, extra) == 0, "kf forms: the holder's extra row");
	(void)compile(&none);
	snprintf(t, sizeof t, "kf forms %s: %s", what, placed ? "laid over the holder (R5)" : "not laid over: UNI-1 (R1), said");
	if (placed) {
		if (!(m->lan_rule == 5 && m->lan_bridge == 0x0e01))
			for (u32 i = 0; i < m->nconf; i++)
				SAY("  kf forms %s: conflict R%u %s\n", what, (unsigned)m->conf[i].rule, m->conf[i].text);
		expect(m->lan_rule == 5 && m->lan_bridge == 0x0e01 && ov_rule_n(5) > 0, t);
		snprintf(t, sizeof t, "kf forms %s: the realised holder walks every frame as the VEIP's rows alone", what);
		expect(kf_walk_diff(0x0101) == 0, t);
		return;
	}
	expect(m->lan_rule == 1 && m->lan_port == 0x0101 && ov_rule_n(5) == 0, t);
	if (!k_conflict(5, needle))
		for (u32 i = 0; i < m->nconf; i++)
			SAY("  kf forms %s: conflict R%u %s\n", what, (unsigned)m->conf[i].rule, m->conf[i].text);
	snprintf(t, sizeof t, "kf forms %s: the conflict names \"%s\"", what, needle);
	expect(k_conflict(5, "not routed") && k_conflict(5, needle), t);
	/* what K1 would have laid: the holder's table with the VEIP's rows written over it differs from the copy for that frame */
	{
		static struct omcid_ev_prog pc, po;
		u8 rows[6][16];
		u16 h = 0x0101;
		kf_vrows(rows);
		snprintf(t, sizeof t, "kf forms %s: the holder's program with the VEIP's rows is not the copy's", what);
		expect(omcid_ev_prog_over(&C, NULL, 0, (const u8 (*)[16])rows, 6, &pc) != 0 ||
		       omcid_ev_prog_over(&C, &h, 0, (const u8 (*)[16])rows, 6, &po) != 0 || pc.nus != po.nus || pc.nds != po.nds ||
		       memcmp(pc.us, po.us, pc.nus * EVA_SIZE) || memcmp(pc.ds, po.ds, pc.nds * EVA_SIZE), t);
	}
}

static void t_place_kf_forms(void)
{
	u8 r[16];
	/* the control: no extra row -> the same program as the copy, laid over */
	kf_one("plain", NULL, true, NULL);
	/* PRIORITY: VLAN 500 priority 5 -> 600 (the reader's c_prio) */
	vi_row_tvlan(500, 5, 600, 8, r);
	kf_one("prio", r, false, "VLAN 500 prio 5");
	/* UNTAGGED: the router's untagged IPv4 frames -> push 500 (the reader's c_untag; the VEIP's rows discard them, and K1's
	 * map then called this row the OLT's own untagged rule) */
	hexrow("f8 00 00 00 f8 00 00 01 00 0f 80 00 00 00 0f a4", r);
	kf_one("untagged", r, false, "untagged IPv4");
	/* DOUBLE TAG: outer 500, any inner -> outer 700 (the reader's c_dbl; the VEIP's rows discard double-tagged frames) */
	hexrow("80 fa 00 00 88 00 00 00 40 0f 00 00 00 08 15 e0", r);
	kf_one("double", r, false, "VLAN 500/");
	/* DOWNSTREAM ONLY: VLAN 500 IPv6 -> 600 (the reader's c_ety): upstream it sorts after the VEIP's 500 row (every 500 frame
	 * is taken first), downstream its inverse keys VLAN 600, which no rule of the VEIP's names — the OLT's VLAN 600 IPv6 frames
	 * would reach the router as 500 */
	hexrow("f8 00 00 00 80 fa 00 04 40 0f 00 00 00 08 12 c0", r);
	kf_one("downstream", r, false, "the OLT's VLAN 600");
	/* A HOLDER RULE WITH P's OWN RESULT: the router's untagged IPv6 frames discarded (the VEIP's rows discard them too) — the
	 * holder's rule answers for them, where a later row of the VEIP's (R8) would not reach them */
	hexrow("f8 00 00 00 f8 00 00 04 c0 0f 00 00 00 0f 00 00", r);
	kf_one("own rule", r, false, "has a rule for");
	/* A SHADOWED HOLDER ROW: VLAN 500 IPv6 -> 500 sorts after the VEIP's 500 row both ways (its inverse keys 500 too): it takes
	 * no frame -> in force, and the realised table walks as the VEIP's rows alone */
	vi_row_tvlan(500, 8, 500, 8, r);
	r[7] = (u8)((r[7] & 0xf0u) | 4u);
	kf_one("shadowed", r, true, NULL);
}
OMCID_UTEST(t_place_kf_forms);

/* THE JUDGE'S BOUND (RO_FRAMES, frame classes per direction): a holder row whose walk would refuse it NAMING the frame — VLAN 300
 * prio 5 -> 600, a rule of the holder's taking the router's VLAN 300 priority-5 frames — but whose two programs name one VID
 * more than kf_forms prio (500 / 400 / 209 / 300 / 600 + two fresh, priority 5 + two fresh: 2,778 classes a direction, over the
 * bound) -> refused BEFORE any walk: "cannot take its rules", and no frame named (a walk would have named it). Its twin just
 * under the bound is kf_forms prio (2,058 classes: refused by the walk, the frame named) */
static void t_place_kf2_bound(void)
{
	u8 r[16];
	vi_row_tvlan(300, 5, 600, 8, r);
	kf_one("over the bound", r, false, "cannot take its rules");
	expect(!k_conflict(5, "has a rule for") && !k_conflict(5, "change the router's") && !k_conflict(5, "VLAN 300"),
	       "kf2 bound: over the bound -> refused before any walk (no frame named)");
}
OMCID_UTEST(t_place_kf2_bound);

/* a frame the walk cannot follow on either side (here: a single-tagged frame given two more tags, a third tag the walk
 * does not model) — K1 compared the two walks' codes and called two equal negative codes "no form changed". Cannot tell =
 * changed, unless both ran the byte-identical rule on it. The slot held by a ME 78 with both modes "as is" (its head is the whole
 * set, rows in their order) and two rows of the VEIP's for VLAN 600, written IPv4 first: the head takes the router's VLAN 600
 * IPv4 frames by the IPv4 row, the copy (its rows sorted by their filter bytes) by the any-Ethertype one — both unfollowable,
 * different rules: refused, said. The control: the two rows written any-Ethertype first take that frame by the same rule */ /*@ D3 */
static void t_place_kf_unsure(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	u8 any[16], p5[16];
	memset(&none, 0, sizeof none);
	/* (the added tags reuse VIDs the line names already — 500 / 400 / 209 — so the judge's classes stay under its bound,
	 * RO_FRAMES: 2,058 a direction; with four new VIDs they were 5,586) */
	hexrow("f8 00 00 00 81 2c 00 00 00 00 0f a0 00 00 0c 80", any);   /* VLAN 600 any priority: + tag 500 + tag 400 */
	hexrow("f8 00 00 00 81 2c 00 01 00 00 06 88 00 00 0f a0", p5);    /* VLAN 600 IPv4: + tag 209 + tag 500 */
	for (u32 order = 0; order < 2; order++) {
		struct omcid_ev_frame f, o;
		k_line(KL_ME78_0);
		expect(ev_row(0x0e01, order ? any : p5) == OMCI_MR_OK && ev_row(0x0e01, order ? p5 : any) == OMCI_MR_OK,
		       "kf unsure: the VEIP's two VLAN 600 rows (stored)");
		memset(&f, 0, sizeof f);
		f.ntags = 1;
		f.vid[0] = 600;
		f.ety = 1;
		expect(omcid_ev_walk_rows(&C, (const u8 (*)[16])(order ? any : p5), 1, 0, &f, &o) == -2,
		       "kf unsure: the walk cannot follow a single-tagged frame given two tags more (-2)");
		(void)compile(&none);
		if (order) {
			expect(m->lan_rule == 5 && m->lan_bridge == 0x0e01, "kf unsure: the control (the same rule both ways) -> routed");
			continue;
		}
		if (m->lan_rule != 1)
			for (u32 i = 0; i < m->nconf; i++)
				SAY("  kf unsure: conflict R%u %s\n", (unsigned)m->conf[i].rule, m->conf[i].text);
		expect(m->lan_rule == 1 && m->lan_port == 0x0101, "kf unsure: two rules the walk cannot follow -> not routed: UNI-1 (R1)");
		expect(k_conflict(5, "not routed") && k_conflict(5, "result unknown for the router's VLAN 600") &&
		       k_conflict(5, "IPv4 frames"), "kf unsure: said");
	}
}
OMCID_UTEST(t_place_kf_unsure);

/*@ ======================================== W1334 part KF2 (the second reader's KF-b): over a holder, the map's model of P's rows
 * (M.row) is the routed point's OWN rows (KF; K1 modelled the holder's rows under them). The reader's probe (L_VR t_rdr2_model):
 * the identity-only line of anime4000 11-06 (k_line KL_PLAIN) with a fourth VEIP VLAN, 700, and its service, and ONE holder row
 * more, "700 IPv4 -> 500", shadowed both ways (upstream by the VEIP's 700 row, downstream by its 500 row's inverse): the judge
 * passes, the VEIP's rows are laid over the holder (R5). Every reader of the model is checked against the REALISED table's walk
 * (omcid_ev_walk on the holder: its program as written) — never a count: the service pairs (upstream and downstream), the
 * broadcast's pairs, router.vid and the delivery, and plan.olt (the VEIP's own rows: P's operation as the OLT sent it). K1's model
 * gave service 0xe102 the phantom pairs router 700 -> operator 500 and back, which the hardware never carries */
static const u16 kf2_cand[7] = { 500, 400, 209, 700, 600, 300, 4093 };

static void kf2_line(void)
{
	static const u16 uv[2] = { 500, 209 }, ub[2] = { 209, 500 }, vv[4] = { 500, 400, 209, 700 }, vb[4] = { 209, 400, 500, 700 };
	static const u8 up[2] = { 2, 3 }, vp[4] = { 2, 3, 4, 5 };
	u8 row[16];
	fix(false);   /* PPTP 0x0101, LAN 0 */
	K.nbind = 0;
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "kf2 model: UNI-1's port on the module's PPTP");
	expect(ev171(0x0101, 2, 0x0101) == 0, "kf2 model: UNI-1's ME 171 on the PPTP (it holds LAN 0's slot)");
	k_point_ev(0x0101, uv, up, 2);
	hexrow("f8 00 00 00 81 5e 00 01 40 0f 00 00 00 08 0f a0", row);   /* VLAN 700 IPv4 -> 500 */
	expect(ev_row(0x0101, row) == 0, "kf2 model: the holder's own row (700 IPv4 -> 500)");
	svc_on(0x0101, 0x1102, 2, 0x0107, 263, 3, 500);
	svc_on(0x0101, 0x1103, 3, 0x0108, 284, 4, 209);
	k_bcast(0x0101, 0x110b, 11, ub, 2, true);
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "kf2 model: the VEIP bridge's port (the module has no VEIP)");
	expect(ev171(0x0e01, 10, 0x0e01) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0e01), "kf2 model: the VEIP's ME 171 (stored)");
	k_point_ev(0x0e01, vv, vp, 4);
	svc_on(0x0e01, 0xe102, 2, 0x0207, 264, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 265, 14, 400);
	svc_on(0x0e01, 0xe104, 4, 0x0209, 266, 15, 209);
	svc_on(0x0e01, 0xe105, 5, 0x020a, 267, 16, 700);
	k_bcast(0x0e01, 0xe10b, 11, vb, 4, false);
}

/* does the table of ME 171 `inst` (realised: inst set; else the program `pg`) turn a frame `in` (a VID, or untagged < 0) of some
 * Ethertype class, priority pcp, in direction ds into a single-tagged `out` (out < 0: untagged)? */
static bool kf2_reaches(u16 inst, const struct omcid_ev_prog *pg, u8 ds, s32 in, s32 out, u8 pcp)
{
	for (u8 e = 0; e < 6; e++) {
		struct omcid_ev_frame f, o;
		int k;
		memset(&f, 0, sizeof f);
		memset(&o, 0, sizeof o);
		f.ety = e;
		if (in >= 0) {
			f.ntags = 1;
			f.vid[0] = (u16)in;
			f.pcp[0] = pcp;
		}
		k = pg ? omcid_ev_prog_walk(pg, ds, &f, &o, NULL) : omcid_ev_walk(&C, inst, ds, &f, &o);
		if (k == 0)
			o = f;
		else if (k != 1)
			continue;
		if (out < 0 ? o.ntags == 0 : o.ntags == 1 && o.vid[0] == (u16)out)
			return true;
	}
	return false;
}

static bool kf2_has(const struct omcid_pl_vid *a, u8 n, s32 r, s32 o)
{
	for (u8 k = 0; k < n; k++)
		if (a[k].router_vid == r && a[k].olt_vid == o)
			return true;
	return false;
}

/* a service's pairs == the pairs the realised table carries for its operator VID v: every pair walked (no phantom), every
 * walked pair named (none missing); up = a unicast service of the one VID v (its upstream pairs too, and no pair of another
 * VID); else a downstream broadcast, checked one of its VLANs at a time */
static void kf2_pairs(const char *what, const struct omcid_pl_svc *s, u16 v, bool up)
{
	char t[160];
	bool ok = s != NULL;
	for (u8 k = 0; ok && up && k < s->nus; k++) {
		if (s->us[k].olt_vid != v || s->us[k].router_vid == OMCID_PL_VID_ANY ||
		    !kf2_reaches(0x0101, NULL, 0, s->us[k].router_vid, v, s->us[k].rpcp >= 0 ? (u8)s->us[k].rpcp : 0)) {
			SAY("  kf2 model %s: upstream pair router %d -> operator %d not carried\n", what, (int)s->us[k].router_vid,
			    (int)s->us[k].olt_vid);
			ok = false;
		}
	}
	for (u8 k = 0; ok && k < s->nds; k++) {
		if (s->ds[k].olt_vid != v && !up)
			continue;   /* (a broadcast's pair of another of its VLANs: checked with that VLAN) */
		if (s->ds[k].olt_vid != v || s->ds[k].router_vid == OMCID_PL_VID_ANY ||
		    !kf2_reaches(0x0101, NULL, 1, v, s->ds[k].router_vid, 0)) {
			SAY("  kf2 model %s: downstream pair operator %d -> router %d not carried\n", what, (int)s->ds[k].olt_vid,
			    (int)s->ds[k].router_vid);
			ok = false;
		}
	}
	for (s32 i = -1; ok && i < 7; i++) {   /* (-1: the router's untagged frames) */
		s32 r = i < 0 ? OMCID_PL_VID_UNTAGGED : (s32)kf2_cand[i];
		if (up && kf2_reaches(0x0101, NULL, 0, r, v, 0) && !kf2_has(s->us, s->nus, r, v)) {
			SAY("  kf2 model %s: the table carries router %d -> operator %u, the map does not say so\n", what, (int)r,
			    (unsigned)v);
			ok = false;
		}
		if (kf2_reaches(0x0101, NULL, 1, v, r, 0) && !kf2_has(s->ds, s->nds, r, v)) {
			SAY("  kf2 model %s: the table carries operator %u -> router %d, the map does not say so\n", what, (unsigned)v,
			    (int)r);
			ok = false;
		}
	}
	snprintf(t, sizeof t, "kf2 model %s: its pairs are exactly the ones the realised table carries for VLAN %u", what,
		 (unsigned)v);
	expect(ok, t);
}

/* the copy's program: the VEIP's own rows (its create's three defaults, then 500 / 400 / 209 / 700 padded 2-5) on a fresh table */
static int kf2_copy(struct omcid_ev_prog *pc)
{
	static const char *const dis[3] = { "f8 00 00 00 f8 00 00 00 c0 0f 00 00 00 0f 00 00",
					    "f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00",
					    "e8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00" };
	static const u16 vv[4] = { 500, 400, 209, 700 };
	u8 rows[7][16];
	for (u32 d = 0; d < 3; d++)
		hexrow(dis[d], rows[d]);
	for (u32 i = 0; i < 4; i++)
		k_vrow(vv[i], (u8)(2 + i), rows[3 + i]);
	return omcid_ev_prog_over(&C, NULL, 0, (const u8 (*)[16])rows, 7, pc);
}

static void t_place_kf2_model(void)
{
	static const u16 sv[4] = { 0xe102, 0xe103, 0xe104, 0xe105 }, vv[4] = { 500, 400, 209, 700 };
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	static struct omcid_ev_prog pc;
	char w[16], t[160];
	memset(&none, 0, sizeof none);
	kf2_line();
	(void)compile(&none);
	if (m->lan_rule != 5)
		for (u32 i = 0; i < m->nconf; i++)
			SAY("  kf2 model: conflict R%u %s\n", (unsigned)m->conf[i].rule, m->conf[i].text);
	expect(m->lan_rule == 5 && m->lan_bridge == 0x0e01 && m->p_src == OMCID_PL_SRC_ROUTED && ov_rule_n(5) > 0,
	       "kf2 model: the shadowed holder row passes the judge -> laid over the holder (R5)");
	for (u32 i = 0; i < 4; i++) {
		snprintf(w, sizeof w, "0x%04x", (unsigned)sv[i]);
		s = svc_by(sv[i]);
		snprintf(t, sizeof t, "kf2 model %s: delivered, routed", w);
		expect(s && !strcmp(s->delivered, "yes") && !strcmp(s->decision, "routed"), t);
		kf2_pairs(w, s, vv[i], true);
		/* router.vid and the delivery: what the router sends for V is a form the table carries to V, and it receives V so
		 * (svc_delivery walks the realised table for a one-VID service; K1's model alone does not move it here: a phantom
		 * pair the judge lets pass sorts after the real one — a holder row keyed below 500 takes the OLT's 500 frames and is
		 * refused) */
		snprintf(t, sizeof t, "kf2 model %s: router.vid is carried to VLAN %u both ways, the delivery as walked", w,
			 (unsigned)vv[i]);
		expect(s && s->r_vid >= 0 && kf2_reaches(0x0101, NULL, 0, s->r_vid, vv[i], 0) &&
		       kf2_reaches(0x0101, NULL, 1, vv[i], s->r_vid, 0) && s->d_choice &&
		       !strcmp(s->d_choice, s->r_vid == vv[i] ? "tagged" : "vlan"), t);
	}
	/* the reader's own discriminator, said plainly: 0xe102 has ONE pair each way, 500 <-> 500 */
	s = svc_by(0xe102);
	expect(s && s->nus == 1 && s->us[0].router_vid == 500 && s->us[0].olt_vid == 500 && s->nds == 1 &&
	       s->ds[0].router_vid == 500 && s->ds[0].olt_vid == 500, "kf2 model 0xe102: one pair each way, router 500 <-> 500");
	/* the downstream broadcast: its pairs per VLAN it carries */
	s = svc_by(0xe10b);
	expect(s && !strcmp(s->role, "broadcast") && !strcmp(s->delivered, "yes"), "kf2 model 0xe10b: the broadcast delivered");
	for (u32 i = 0; i < 4; i++)
		kf2_pairs("0xe10b", s, vv[i], false);
	expect(s && s->nds == 4, "kf2 model 0xe10b: one downstream pair per VLAN (209 / 400 / 500 / 700)");
	/* plan.olt (the map's "the OLT's own operation for that point"): pairs the VEIP's own rows carry on a fresh table */
	expect(kf2_copy(&pc) == 0, "kf2 model: the copy's program builds");
	for (u32 i = 0; i < 4; i++) {
		bool ok, own = false;
		s = svc_by(sv[i]);
		ok = s && s->plan.nolt > 0;
		for (u8 k = 0; ok && k < s->plan.nolt; k++) {
			ok = s->plan.olt[k].olt_vid == vv[i] && kf2_reaches(0, &pc, 0, s->plan.olt[k].router_vid, vv[i], 0);
			own = own || s->plan.olt[k].router_vid == vv[i];
		}
		snprintf(t, sizeof t, "kf2 model 0x%04x: plan.olt = pairs the VEIP's own rows carry, router %u -> %u among them",
			 (unsigned)sv[i], (unsigned)vv[i], (unsigned)vv[i]);
		expect(ok && own, t);
	}
}

OMCID_UTEST(t_place_kf2_model);

/*@ KF2: the downstream broadcast of the routed point on anime4000 11-06 / 11-08's identity-only shape (k_line KL_PLAIN, the VEIP's
 * rows laid over UNI-1's ME 171): the router receives each of its VLANs as itself (frame_walk on the recorded end states, KF and
 * K alike: GEM 2046's VLAN 209 / 400 / 500 frames reach LAN 0 tagged 209 / 400 / 500), so its downstream pairs are exactly those
 * the realised table carries, one per VLAN, each to itself — in whatever order. Its router.vid is one of them (the first pair;
 * which one follows the model's row order, and K -> KF moved it 209 -> 500 on those sessions: one number for three VLANs is
 * not pinned here) */
static void t_place_kf2_bcast(void)
{
	static const u16 vb[3] = { 209, 400, 500 };
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	bool self = true;
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	expect(compile(&none) >= 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01, "kf2 bcast: the VEIP's rows over the holder (R5)");
	s = svc_by(0xe10b);
	expect(s && !strcmp(s->role, "broadcast") && !strcmp(s->delivered, "yes"), "kf2 bcast: the VEIP's broadcast delivered");
	for (u32 i = 0; i < 3; i++)
		kf2_pairs("bcast 0xe10b", s, vb[i], false);
	for (u8 k = 0; s && k < s->nds; k++)
		self = self && s->ds[k].router_vid == s->ds[k].olt_vid;
	expect(s && s->nds == 3 && self, "kf2 bcast: one downstream pair per VLAN (209 / 400 / 500), each VLAN to itself");
	expect(s && (s->r_vid == 209 || s->r_vid == 400 || s->r_vid == 500), "kf2 bcast: router.vid is one of its VLANs");
}
OMCID_UTEST(t_place_kf2_bcast);

/*@ ============================================ W1334 part K2: a UNI-side port of a bridge that is not the router's binds NOTHING
 * on the LAN (R1 the single binder: the LAN row, the port's TP on the LAN, the LAN's flooding slot), and its services say why */
static u32 k_bridge_idx(u16 me45)
{
	u32 idx = 0xffu;
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGE, me45, &idx);
	return idx;
}

/* is LAN 0's flooding slot (slot 0) of a bridge on, and which bridge port does it name */
static bool k_lan_slot(u16 me45, u32 *bp)
{
	u32 b = k_bridge_idx(me45);
	*bp = row_egress(&K, b, 0);
	return (rowget(&K, OMCID_GPE_TBL_BRIDGE, b, BR_FLOODING_EN) & 1u) != 0;
}

static u32 k_bp_idx(u16 me47)
{
	u32 bp = 0xffffu;
	(void)omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, me47, &bp);
	return bp;
}

/*@ anime4000 11-06 / 11-08's plan: UNI-1's port 0x0101 binds LAN 0 while it is the only point (its create, before any compile:
 * the port at the module's PPTP owns the LAN); the compile makes the VEIP's bridge the router's — its LOCAL port binds the LAN
 * and takes LAN 0's slot from UNI-1's bridge; a later OLT Set of 0x0101 (its update runs again, not the owner) writes neither;
 * the services of UNI-1's bridge are not delivered: same_vlan, naming the VEIP bridge's service that has the VLAN */
static void t_place_k2_silent(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	u8 c[3] = { 0x00, 0x08, 4 };   /* a Set of ME 47 attr 13 (a changed value): the port's update runs again */
	u32 bp = 0;
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	expect(k_lan_slot(0x0101, &bp) && bp == k_bp_idx(0x0101), "k2 silent: before a compile UNI-1's port holds LAN 0's slot");
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01, "k2 silent: the VEIP's bridge is the router's");
	expect(k_lan_slot(0x0e01, &bp) && bp == k_bp_idx(m->lan_port), "k2 silent: the router's LOCAL port holds LAN 0's slot there");
	expect(!k_lan_slot(0x0101, &bp) && bp == 127u, "k2 silent: UNI-1's bridge no longer floods to LAN 0 (its slot cleared)");
	expect(olt(OMCI_ACT_SET, 47, 0x0101, c, 3) == 0 && !k_lan_slot(0x0101, &bp),
	       "k2 silent: an OLT Set of UNI-1's port (its update runs again): still no LAN slot in its bridge");
	expect(k_lan_slot(0x0e01, &bp) && bp == k_bp_idx(m->lan_port), "k2 silent: ... and the router's bridge keeps its slot");
	s = svc_by(0x1102);
	expect(s && !strcmp(s->delivered, "no") && !strcmp(s->decision, "not_delivered") && s->reason && !strcmp(s->reason, "same_vlan") &&
	       strstr(s->why, "the router already gets VLAN 500 from another service (bridge port 0xe102)"),
	       "k2 reasons: UNI-1's 500 -> same_vlan, the VEIP's 0xe102 named");
	s = svc_by(0x1103);
	expect(s && s->reason && !strcmp(s->reason, "same_vlan") && strstr(s->why, "VLAN 209") && strstr(s->why, "0xe104"),
	       "k2 reasons: UNI-1's 209 -> same_vlan, 0xe104 named");
	s = svc_by(0x110b);
	expect(s && s->reason && !strcmp(s->reason, "same_vlan") && strstr(s->why, "VLANs 209, 500") && strstr(s->why, "0xe10b"),
	       "k2 reasons: UNI-1's broadcast port -> same_vlan, the VEIP's broadcast port named");
	expect(svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes"), "k2 reasons: the VEIP's 400 delivered");
	expect(strstr(svc_doc_now(), "\"reason\":\"same_vlan\"") != NULL, "k2 reasons: the document carries same_vlan");
}
OMCID_UTEST(t_place_k2_silent);

/* UNI-1's second service on VLAN 300, which the router's bridge does not carry: other_bridge (it does not reach the router,
 * and the why says the router's port is in one bridge — nothing promised); its 500 still same_vlan */
static void t_place_k2_other(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	/* (UNI-1 brings VLAN 300, which the VEIP lacks: its 300 row would take the router's VLAN 300 frames under the VEIP's
	 * operation, so nothing is laid over its ME 171 and the line stays on UNI-1, R1: the VEIP's 400 is the other
	 * bridge's service, its 500 the same VLAN as UNI-1's) */ /*@ W1334 part KF */
	k_line(KL_DISJ);
	(void)compile(&none);
	expect(omcid_place_map()->lan_rule == 1 && omcid_place_map()->lan_bridge == 0x0101 && k_conflict(5, "VLAN 300"),
	       "k2 other: UNI-1's 300 row on the holder -> not routed, UNI-1 (R1), said");
	s = svc_by(0xe103);
	expect(s && !strcmp(s->delivered, "no") && s->reason && !strcmp(s->reason, "other_bridge") &&
	       strstr(s->why, "another port of its own device") && strstr(s->why, "does not reach the router"),
	       "k2 other: the VEIP's VLAN 400 -> other_bridge, said in plain words");
	s = svc_by(0xe10b);
	expect(s && s->reason && !strcmp(s->reason, "other_bridge"),
	       "k2 other: the VEIP's broadcast port lists 400 and 209 too (UNI-1's bridge has 500 and 300) -> other_bridge");
	s = svc_by(0x1103);
	expect(s && !strcmp(s->delivered, "yes"), "k2 other: UNI-1's 300 delivered");
	s = svc_by(0xe102);
	expect(s && s->reason && !strcmp(s->reason, "same_vlan"), "k2 other: the VEIP's 500 -> same_vlan");
}
OMCID_UTEST(t_place_k2_other);

/* no router port at all (a MIB with no Ethernet UNI or VEIP: nothing is placed): the old codes stay */
static void t_place_k2_no_router(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	fix(false);
	expect(mib_me_delete(&M, 11, 0x0101) == OMCI_MR_OK, "k2 no router: the MIB without its PPTP");
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "k2 no router: the OLT's port on that PPTP");
	svc_on(0x0101, 0x1102, 2, 0x0107, 263, 3, 500);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(!omcid_place_map()->has_lan && s && !strcmp(s->delivered, "no") && s->reason &&
	       (!strcmp(s->reason, "needs_uni") || !strcmp(s->reason, "no_router_point")),
	       "k2 no router: no router port at all -> needs_uni / no_router_point as before");
}
OMCID_UTEST(t_place_k2_no_router);

/* does the program of ME 171 `inst` DISCARD a frame of VID v in direction ds, for
 * every Ethertype class (the property the GPE's first match gives, read off the program as omcid_ev_walk records it) */ /*@ W1437 (OMCID-FIX(owner turns a service off)) */
static bool k_drops(u16 inst, u8 ds, u16 v)
{
	for (u8 e = 0; e < 6; e++) {
		struct omcid_ev_frame f, o;
		memset(&f, 0, sizeof f);
		f.ety = e;
		f.ntags = 1;
		f.vid[0] = v;
		if (omcid_ev_walk(&C, inst, ds, &f, &o) != -1)
			return false;
	}
	return true;
}

/* tvlan "x:V": the service of VLAN V is cut at the router's port both ways, its sibling delivered as before; the OLT's reads of
 * the ME (its rows, its MIB upload) are what they were; the map says the owner turned it off; the setting removed restores it;
 * a delivery of V beside it refuses the "x" (one meaning per VLAN) */
static void t_place_owner_off(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *s;
	const struct omcid_pl_map *m = omcid_place_map();
	static u8 up0[8][32], up1[8][32], own0[64][16], own1[64][16];
	u32 nu0, nu1, no0, no1;
	const char *d;
	memset(&none, 0, sizeof none);
	k_line(KL_PLAIN);
	expect(compile(&none) > 0 && svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes") && k_drops(0x0101, 1, 400) == false,
	       "owner off: fixture — VLAN 400 (bp 0xe103) reaches the router");
	nu0 = k_upload(171, 0x0101, up0);
	no0 = omcid_ev_olt_rows(0x0101, own0, 64);
	expect(omcid_svc_intent_parse(NULL, "x:400", NULL, &in) == 0 && in.n_tr == 1 && omcid_vid_map_off(&in.tr[0]) &&
	       in.tr[0].to_vid == 400, "owner off: tvlan x:400 parses");
	expect(compile(&in) >= 0, "owner off: compiled");
	expect(k_drops(0x0101, 1, 400) && k_drops(0x0101, 0, 400), "owner off: the router port's program drops VLAN 400 both ways");
	expect(kf2_reaches(0x0101, NULL, 1, 500, 500, 0) && kf2_reaches(0x0101, NULL, 0, 500, 500, 0) &&
	       kf2_reaches(0x0101, NULL, 1, 209, 209, 0), "owner off: VLANs 500 and 209 still cross as before");
	s = svc_by(0xe103);
	expect(s && !strcmp(s->delivered, "no") && s->decision && !strcmp(s->decision, "owner_override") && s->reason &&
	       !strcmp(s->reason, "owner_off") && s->d_choice && !strcmp(s->d_choice, "none") && s->d_by && !strcmp(s->d_by, "owner"),
	       "owner off: bp 0xe103 not delivered — owner_override / owner_off / delivery none by the owner");
	expect(svc_by(0xe102) && !strcmp(svc_by(0xe102)->delivered, "yes"), "owner off: bp 0xe102 (500) still delivered");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE) && m->tr_st[0].carried == 1,
	       "owner off: the pair is in force, carried by a service of the OLT's");
	/* the OLT is told nothing different: its own rows and its MIB upload of the ME, byte for byte */
	nu1 = k_upload(171, 0x0101, up1);
	no1 = omcid_ev_olt_rows(0x0101, own1, 64);
	expect(nu0 == nu1 && !memcmp(up0, up1, nu0 * 32u) && no0 == no1 && !memcmp(own0, own1, no0 * 16u),
	       "owner off: the OLT's rows and MIB upload of ME 171 0x0101 are unchanged");
	d = svc_doc_now();
	expect(strstr(d, "\"router_vid\":\"none\"") && strstr(d, "\"reason\":\"owner_off\""),
	       "owner off: service_map.json — local.tvlan router_vid none, the service's reason owner_off");
	svc_doc_write("service_map.owner_off.json", d);
	expect(compile(&none) >= 0 && svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes") && !k_drops(0x0101, 1, 400),
	       "owner off: the setting removed — VLAN 400 reaches the router again");
	/* one meaning per VLAN: a delivery of 400 beside "x:400" stands, the x refused and said */
	expect(omcid_svc_intent_parse(NULL, "x:400,400:400", NULL, &in) < 0 && in.n_tr == 1 && !omcid_vid_map_off(&in.tr[0]) &&
	       in.n_ref == 1 && !strcmp(in.ref[0].text, "x:400"), "owner off: x:400 beside 400:400 refused, the delivery kept");
	expect(omcid_svc_intent_parse("400", "x:400", NULL, &in) < 0 && in.n_tr == 0 && in.has_untag,
	       "owner off: x:400 beside uvlan 400 refused");
	expect(omcid_svc_intent_parse(NULL, "x:400,x:400", NULL, &in) < 0 && in.n_tr == 1, "owner off: a repeated x:400 refused");
}
OMCID_UTEST(t_place_owner_off);

/* the same over a ME 78 (KL_ME78: upstream mode 1 tags every router frame with VID 100, downstream strips): x:100 drops every
 * upstream frame (they all become 100) and a frame of 100 downstream */
static void t_place_owner_off_me78(void)
{
	struct omcid_intent in;
	k_line(KL_ME78);
	expect(omcid_svc_intent_parse(NULL, "x:100", NULL, &in) == 0, "owner off me78: tvlan x:100 parses");
	(void)compile(&in);
	expect(omcid_place_map()->tr_placed & 1u, "owner off me78: in force (the merge holds the cut, the walk drops 100)");
}
OMCID_UTEST(t_place_owner_off_me78);

/* mc_vlan "x" where the tag checks refuse any delivery choice (the joins' VLAN unknown): offered (choosable.off), in force,
 * the TV's tags left as the OLT set them, the multicast service not delivered by the owner's choice */
static void t_place_tv_off(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *s;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omci_msc_inst *mi;
	const char *d;
	memset(&none, 0, sizeof none);
	mc_line(0, 0, 0, -1, false, 1, false, 0);
	(void)compile(&none);
	expect(!m->tv_can_ok && m->tv_can.reason && !strcmp(m->tv_can.reason, OMCID_PL_R_JOIN_VLAN_UNKNOWN) && m->tv_can_off,
	       "tv off: no delivery choice on this line (join_vlan_unknown), but turning it off is offered");
	tv_in(&in, "x");
	expect(in.has_mc && in.mc_off, "tv off: mc_vlan x parses");
	(void)compile(&in);
	mi = omci_mcast_msc(0x0101);
	expect(m->tv_off && !m->tv_placed && m->tv_st.reason && !strcmp(m->tv_st.reason, OMCID_PL_R_IN_FORCE) && mi && !mi->owner,
	       "tv off: in force, no tag control of the module's on the subscriber (the profile's own stand)");
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "no") && s->decision && !strcmp(s->decision, "owner_override") && s->reason &&
	       !strcmp(s->reason, "owner_off") && s->d_choice && !strcmp(s->d_choice, "none") && s->d_by && !strcmp(s->d_by, "owner"),
	       "tv off: the multicast service not delivered — owner_override / owner_off / delivery none by the owner");
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"router_vid\":\"none\",\"in_force\":true") && strstr(d, "\"up\":null,\"down\":null") &&
	       strstr(d, "\"off\":true"), "tv off: tv.json — choice none in force, no controls, choosable.off");
	tv_doc_write("tv.owner_off.json", d);
	(void)compile(&none);
	expect(!m->tv_off && svc_mc() && !strcmp(svc_mc()->delivered, "yes"), "tv off: the setting removed — the TV delivered again");
}
OMCID_UTEST(t_place_tv_off);

/*@ W1437 ND2: tvlan "x:724" on MEO's R6 shape — bridge port 0x1102's per-GEM rule rewrites 724 -> 10 before the router's port,
 * so a cut keyed on 724 at P would meet nothing on that path: the pair is NOT in force (per_gem_rule), nothing of it is
 * written (P's program as without the setting: 10 still crosses both ways, no drop of 724), the service still delivered, and
 * the OLT's rows and MIB upload of P's ME 171 are what they were */
static void t_place_owner_off_r6(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	static u8 up0[8][32], up1[8][32], own0[64][16], own1[64][16];
	u32 nu0, nu1, no0, no1, ns0;
	const char *d;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	expect(compile(&none) > 0 && kf2_reaches(0x0101, NULL, 1, 10, 10, 0) && kf2_reaches(0x0101, NULL, 0, 10, 10, 0),
	       "owner off r6: fixture — R6 keeps VLAN 10 at P both ways");
	ns0 = m->nsvc;
	nu0 = k_upload(171, 0x0101, up0);
	no0 = omcid_ev_olt_rows(0x0101, own0, 64);
	expect(omcid_svc_intent_parse(NULL, "x:724", NULL, &in) == 0, "owner off r6: tvlan x:724 parses");
	(void)compile(&in);
	expect(!(m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, OMCID_PL_R_PER_GEM_RULE) &&
	       strstr(m->tr_st[0].why, "not in force") && strstr(m->tr_st[0].why, "0x1102"),
	       "owner off r6: not in force, per_gem_rule, naming the port behind its per-GEM rule");
	expect(omcid_place_owner_drops(&M, 0x0101, (u16[OMCID_INTENT_TR_MAX]){ 0 }, OMCID_INTENT_TR_MAX) == 0 &&
	       !k_drops(0x0101, 1, 724) && kf2_reaches(0x0101, NULL, 1, 10, 10, 0) && kf2_reaches(0x0101, NULL, 0, 10, 10, 0),
	       "owner off r6: nothing written — no drop in P's program, VLAN 10 crosses both ways as before");
	expect(m->nsvc == ns0 && m->nsvc && strcmp(m->svc[0].reason ? m->svc[0].reason : "", "owner_off"),
	       "owner off r6: no service reads owner_off");
	nu1 = k_upload(171, 0x0101, up1);
	no1 = omcid_ev_olt_rows(0x0101, own1, 64);
	expect(nu0 == nu1 && !memcmp(up0, up1, nu0 * 32u) && no0 == no1 && !memcmp(own0, own1, no0 * 16u),
	       "owner off r6: the OLT's rows and MIB upload of ME 171 0x0101 are unchanged");
	d = svc_doc_now();
	expect(strstr(d, "\"router_vid\":\"none\",\"router_outer\":null,\"router_pcp\":null,\"olt_vid\":724,\"olt_pcp\":null,\"placed\":false") &&
	       strstr(d, "\"reason\":\"per_gem_rule\""), "owner off r6: service_map.json — the pair placed false, per_gem_rule");
}
OMCID_UTEST(t_place_owner_off_r6);

/*@ ================================================================ W1447 part FH (TASKS #866): THE SERVICE A CLASS NAMES
 * A model states which attributes of a class give a service's GEM interworking TP and VLAN (`service` {tp_attr, vid_attr, pcp_attr}); the
 * placement joins that TP — one the OLT put on no bridge port — to the router's bridge, and R8 admits the VLAN at the router's
 * port. A hand model: class 65000 laid out as the line's WAN class (attrs 1-15, the contributor's layout) with `service` {tp 14,
 * vid 8, pcp 9}; the OLT's frames as the line's: its bridge with the router's port (filter VLAN 4000, op 0x10), a second GEM port
 * and its TP 0x0038 on no bridge port, then the class's Set of attributes 8 and 14 */
static const struct me_attr FH_WAN[] = {
	{ .number = 1, .size = 1, .offset = 0, .readable = 1, .writable = 1, .name = "index" },
	{ .number = 2, .size = 16, .offset = 1, .readable = 1, .writable = 1, .name = "name 1" },
	{ .number = 3, .size = 16, .offset = 17, .readable = 1, .writable = 1, .name = "name 2" },
	{ .number = 4, .size = 16, .offset = 33, .readable = 1, .writable = 1, .name = "name 3" },
	{ .number = 5, .size = 16, .offset = 49, .readable = 1, .writable = 1, .name = "name 4" },
	{ .number = 6, .size = 1, .offset = 65, .readable = 1, .writable = 1, .name = "mode" },
	{ .number = 7, .size = 1, .offset = 66, .readable = 1, .writable = 1, .name = "type" },
	{ .number = 8, .size = 2, .offset = 67, .readable = 1, .writable = 1, .name = "vlan" },
	{ .number = 9, .size = 2, .offset = 69, .readable = 1, .writable = 1, .name = "priority" },
	{ .number = 10, .size = 1, .offset = 71, .readable = 1, .writable = 1, .name = "nat" },
	{ .number = 11, .size = 1, .offset = 72, .readable = 1, .writable = 1, .name = "address" },
	{ .number = 12, .size = 1, .offset = 73, .readable = 1, .writable = 1, .name = "qos" },
	{ .number = 13, .size = 1, .offset = 74, .readable = 1, .writable = 1, .name = "status" },
	{ .number = 14, .size = 2, .offset = 75, .readable = 1, .writable = 1, .name = "tp" },
	{ .number = 15, .size = 10, .offset = 77, .readable = 1, .writable = 1, .name = "remote id" },
};
#define FH_WAN_CLS 65000u
#define FH_WAN_VID 0x0123u   /* (a synthetic VID) */
static struct omcid_lib_class g_fh_wan;
static struct omcid_persona g_fh_dev;

static void fh_model(bool service)
{
	memset(&g_fh_wan, 0, sizeof g_fh_wan);
	g_fh_wan.cls.class_id = FH_WAN_CLS;
	g_fh_wan.cls.name = "WAN";
	g_fh_wan.cls.attrs = FH_WAN;
	g_fh_wan.cls.nattr = (u8)ARRAY_LEN(FH_WAN);
	g_fh_wan.cls.data_size = 87;
	g_fh_wan.evidence = OMCID_PEV_MODEL;
	if (service) {
		g_fh_wan.svc_tp = 14;
		g_fh_wan.svc_vid = 8;
		g_fh_wan.svc_pcp = 9;
	}
	memset(&g_fh_dev, 0, sizeof g_fh_dev);
	g_fh_dev.name = "fh_wan";
	g_fh_dev.kind = OMCID_PK_MODEL;
	g_fh_dev.unsupported = OMCID_UNSUP_DEFAULT;
	g_fh_dev.classes = &g_fh_wan;
	g_fh_dev.nclasses = 1;
	omcid_test_persona_set(&g_fh_dev);
}

/* the line's frames; vid 0 = the class is never Set */
static void fh_line(u16 vid)
{
	static const u16 v4000 = 4000;
	u8 c[8];
	fix(false);
	bridge(1);
	expect(port(0x0101, 1, 1, 1, 0x0101) == 0 && filter84(0x0101, &v4000, 1, 0x10) == 0,
	       "fh service: the router's port, its filter VLAN 4000 (op 0x10)");
	mk_gem_pair(&C, &M, &K, 0x0038, 0x401, 5);
	expect(mib_me_find(&M, 266, 0x0038) && mib_me_find(&M, 268, 0x0038), "fh service: the second GEM port and its TP, on no "
	       "bridge port");
	if (vid) {
		set_be16(c, 0x0104);   /* attributes 8 and 14 */
		set_be16(c + 2, vid);
		set_be16(c + 4, 0x0038);
		expect(olt(OMCI_ACT_SET, FH_WAN_CLS, 0x0000, c, 6) == 0, "fh service: the class's Set (VLAN, TP) answered 0");
	}
}

static const char *fh_svc(const char *d, const char *id)
{
	static char one[4096];
	char key[48];
	const char *p, *q;
	snprintf(key, sizeof key, "{\"id\":\"%s\"", id);
	if (!(p = strstr(d, key)))
		return NULL;
	q = strstr(p + 1, "{\"id\":\"");
	snprintf(one, sizeof one, "%.*s", (int)(q ? (size_t)(q - p) : strlen(p)), p);
	return one;
}

static void t_place_class_service(void)
{
	struct omcid_intent in;
	const char *d, *s;
	struct me *p, *f;
	bool own = false;
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
	/* A: the model states the service */
	fh_model(true);
	fh_line(FH_WAN_VID);
	expect(omcid_persona_service_class(FH_WAN_CLS) && compile(&in) >= 0, "fh service: compiled under the statement");
	p = mib_me_find(&M, 47, 0xf020);
	f = mib_me_find(&M, 84, 0xf020);
	expect(p && p->data[3] == 5 && get_be16(p->data + 4) == 0x0038 && get_be16(p->data) == 1 && omcid_overlay_is_local(47, 0xf020) &&
	       f && get_be16(f->data) == FH_WAN_VID && f->data[24] == 0x10 && f->data[25] == 1,
	       "fh service: a LOCAL bridge port 0xf020 joins GEM IW TP 0x0038 to the router's bridge; its ME 84 admits the VLAN alone");
	f = mib_me_find(&M, 84, 0x0101);
	for (u8 k = 0; f && k < 12; k++)
		own = own || (get_be16(f->data + 2u * k) & 0x0fffu) == FH_WAN_VID;
	expect(f && own && f->data[25] == 2, "fh service: R8 admits the VLAN at the router's port (its filter: 4000 and it)");
	d = svc_doc_now();
	s = fh_svc(d, "bp:0xf020");
	expect(s && strstr(s, "\"class\":266,\"inst\":56") && strstr(s, "\"delivered\":\"yes\"") && strstr(s, "\"decision\":\"admitted\"")
	       && !fh_svc(d, "tp:0x0038"),
	       "fh service: the Service Map lists the service (bp:0xf020: its TP, delivered, the exit rule admitted its VLAN) and no "
	       "longer the unbridged TP");
	if (!s || !strstr(s, "\"delivered\":\"yes\""))
		SAY("  fh service: %.1500s\n", s ? s : d);
	{
		u8 v[24];
		expect(olt_get(84, 0x0101, 1, v, 24) == 0 && get_be16(v) == 4000 && get_be16(v + 2) == 0,
		       "fh service: the OLT's Get of the router's filter reads its own list (4000 alone)");
	}
	/* a second compile keeps the same port (its identity: the TP) */
	expect(compile(&in) >= 0 && mib_me_find(&M, 47, 0xf020) && !mib_me_find(&M, 47, 0xf021), "fh service: a later compile keeps "
	       "the one port");
	/* B: the same frames, no statement — DARK */
	fh_model(false);
	fh_line(FH_WAN_VID);
	expect(compile(&in) >= 0 && !mib_me_find(&M, 47, 0xf020) && fh_svc(svc_doc_now(), "tp:0x0038"),
	       "fh service dark: no statement, no port — the TP listed unbridged (not delivered, no_bridge) as before");
	/* C: the statement, the class never written: nothing placed */
	fh_model(true);
	fh_line(0);
	expect(compile(&in) >= 0 && !mib_me_find(&M, 47, 0xf020), "fh service: a class instance the OLT never wrote places nothing");
	/* D: the OLT bridges the TP itself: its set-up stands */
	fh_model(true);
	fh_line(FH_WAN_VID);
	expect(port(0x0038, 1, 2, 5, 0x0038) == 0 && compile(&in) >= 0 && !mib_me_find(&M, 47, 0xf020),
	       "fh service: a TP the OLT bridges itself is not joined again");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_place_class_service);

/*@ ====================================================================== TV281 (TASKS #863): the multicast GEM IW TP a service profile
 * pointer attaches (omcid_place.c place_mc_attach, OMCID-FIX(mc iwtp by service profile)). The Huawei OLT's shape at OMCC 0x80 / 0x82
 * (W1462 part IN11 §2 — every such filed session): MAC bridge service profile 0x0000; the router's port 0x0004 (TP 1 -> PPTP 0x0101);
 * the multicast GEM port 4095 (CTP 0x0001, downstream only, GPIX 10); ME 281 0x0001 with interworking option 1 and service profile
 * pointer 0x0000; no TP-6 bridge port, no ME 309 / 310. The expected programming is the TP-6 port's, read from the fake's tables
 * (omcid_api_bridge.c omci_api_mac_bridge_port_config_data_update case 6 — the one implementation), never from the code under test */
#define MCA_GPIX 10u
static void mca_ctp(void)
{
	u8 c[14];
	K.bind[K.nbind].gem_port_id = 4095;
	K.bind[K.nbind].gpix = MCA_GPIX;
	K.nbind++;
	memset(c, 0, sizeof c);
	set_be16(c, 4095);   /* attrs 1-5, 7, 9, 10 (G.988 9.2.3): port id 4095, T-CONT 0, direction 2 (downstream), the rest 0 */
	c[4] = 2;
	expect(olt(OMCI_ACT_CREATE, 268, 0x0001, c, 14) == 0, "tv281: the multicast GEM port network CTP 0x0001 (GEM 4095, downstream)");
}

static void mca_281(u8 iwo, u16 sp)
{
	u8 c[11];
	memset(c, 0, sizeof c);
	set_be16(c, 0x0001);   /* attrs 1-4, 7, 8: the CTP, the option, the service profile pointer, IW TP 0, GAL 1, loopback 0 */
	c[2] = iwo;
	set_be16(c + 3, sp);
	set_be16(c + 7, 1);
	expect(olt(OMCI_ACT_CREATE, 281, 0x0001, c, 11) == 0, "tv281: ME 281 0x0001 (its option and service profile pointer)");
}

static void mca_bridge(void)
{
	bridge(0x0000);
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "tv281: the router's port 0x0004 (TP 1 -> PPTP 0x0101) in bridge 0x0000");
}

/* the line, ME 281 after the bridge (bridge_first) or before it */
static void mca_line(bool bridge_first, u8 iwo, u16 sp)
{
	fix(false);
	omcid_omcc_version_set(0x80);
	g_gps_n = g_mcf_n = 0;
	if (bridge_first)
		mca_bridge();
	mca_ctp();
	mca_281(iwo, sp);
	if (!bridge_first)
		mca_bridge();
}

static u32 mca_bp(u16 me47)
{
	u32 v = 0xffffffffu;
	return omci_map_index_get(&C, OMCI_MAP_MACBRIDGEPORT, me47, &v) == OMCI_API_SUCCESS ? v : 0xffffffffu;
}

/* the GEM port's downstream row lists exactly bp (bp 0xffffffff: the row is invalid — no port names the GEM) */
static bool mca_ds_is(u32 bp)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(&C, OMCID_GPE_TBL_DS_GEM_PORT, MCA_GPIX, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return false;
	if (bp == 0xffffffffu)
		return !gte_get(&e, DSG_VALID);
	return gte_get(&e, DSG_VALID) && gte_get(&e, DSG_INTERWORKING_OPT) == 6 && gte_get(&e, DSG_GEM_PORT_TYPE) == 1 &&
	       gte_get(&e, DSG_MAX_BRIDGE_INDEX) == 0 && gte_dsg_bp_get(&e, 0) == bp;
}

/* the last GEM port SET of GEM 4095 made it multicast */
static bool mca_gem_mc(void)
{
	for (u32 k = g_gps_n; k-- > 0 && g_gps_n - k <= ARRAY_LEN(g_gps);)
		if (g_gps[k % ARRAY_LEN(g_gps)].gem_port_id == 4095)
			return g_gps[k % ARRAY_LEN(g_gps)].gem_port_is_mc == 1;
	return false;
}

static void t_place_mc_attach(void)
{
	struct omcid_intent none;
	struct gpe_table_entry b;
	const char *d, *s;
	u32 bp, bidx = 0, n, ov;
	static u8 f[2048];
	memset(&none, 0, sizeof none);
	/* A: the line as the OLT builds it, ME 281 after the bridge */
	mca_line(true, 1, 0x0000);
	expect(mca_ds_is(0xffffffffu), "tv281: before the compile the GEM port is on no bridge (its downstream row invalid: the filed lines' "
	       "vlan_hw, GEM 4095 ds null)");
	expect(compile(&none) >= 0, "tv281: compiled");
	{
		struct me *p = mib_me_find(&M, 47, 0xf030);
		expect(p && get_be16(p->data) == 0x0000 && p->data[3] == 6 && get_be16(p->data + 4) == 0x0001 && omcid_overlay_is_local(47, 0xf030),
		       "tv281: a LOCAL bridge port 0xf030 (TP type 6 -> ME 281 0x0001) in bridge 0x0000, the one the pointer names");
	}
	bp = mca_bp(0xf030);
	expect(bp != 0xffffffffu && omci_map_index_get(&C, OMCI_MAP_MACBRIDGE, 0x0000, &bidx) == OMCI_API_SUCCESS,
	       "tv281: the port has its bridge-port index");
	expect(mca_ds_is(bp) && mca_gem_mc(), "tv281: GEM 4095 programmed as a TP-6 port programs it — made multicast, its downstream row "
	       "bridged (option 6, multicast type) to that port alone");
	expect(omci_api_table_read(&C, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &b) == 0 && gte_get(&b, BP_VALID) &&
	       gte_get(&b, BP_BRIDGE_INDEX) == bidx && gte_get(&b, BP_TP_TYPE) == 3 && gte_get(&b, BP_TP_POINTER) == MCA_GPIX &&
	       gte_get(&b, BP_UMC_FLOOD_DIS) == 1 && gte_get(&b, BP_UMC_FLOOD_DIS_IPV6) == 1 && gte_get(&b, BP_LEARNING_EN) == 0,
	       "tv281: its bridge-port row — the bridge's, the GEM's, unknown multicast not flooded from it (IPv4 and IPv6), no learning");
	d = svc_doc_now();
	s = fh_svc(d, "bp:0xf030");
	expect(s && strstr(s, "\"mc\":true") && strstr(s, "\"delivered\":\"yes\"") && strstr(s, "by its service profile pointer") &&
	       strstr(s, "\"class\":281,\"inst\":1") && !fh_svc(d, "mc:0x0001"),
	       "tv281: the Service Map — the TV service on the router's bridge (bp:0xf030), delivered, why says how; no `mc:` service");
	if (!s || !strstr(s, "\"delivered\":\"yes\""))
		SAY("  tv281: %.1500s\n", s ? s : d);
	expect(strstr(d, "\"note\":\"ME 281 0x0001 joined to bridge 0x0000 by its service profile pointer\"") != NULL,
	       "tv281: the overlay entry says the same");
	{
		/*@ W970 rule 2 under W1079's rule (as t_place_route): our port answers as an id nobody created, never with its values */
		u8 a[3] = { 0xff, 0xff, 0xff }, z[3] = { 0xee, 0xee, 0xee };
		u8 ra = olt_get(47, 0xf030, 3, a, 1), rz = olt_get(47, 0xf0fe, 3, z, 1);
		u8 pa = olt_get(47, 0xf030, 4, a + 1, 2), pz = olt_get(47, 0xf0fe, 4, z + 1, 2);
		expect(ra == rz && pa == pz && !memcmp(a, z, 3) && a[0] != 6 && get_be16(a + 1) != 0x0001,
		       "tv281: the OLT's Get of the LOCAL port answers as an id nobody created, not with its TP type 6 / ME 281");
	}
	ov = omcid_overlay_count();
	expect(compile(&none) >= 0 && mib_me_find(&M, 47, 0xf030) && !mib_me_find(&M, 47, 0xf031) && omcid_overlay_count() == ov &&
	       mca_ds_is(bp), "tv281: a second compile keeps the one port, nothing again");
	/* only the groups the router joins: the multicast core's forwarding rows, in the router's bridge, for its LAN port; the
	 * OLT's address table (ME 281 attribute 9) applies through this port as through a TP-6 port */
	tv_start();
	{
		u8 r[14], v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 8);
		set_be16(r + 2, 4095);
		set_be32(r + 6, TV_IP4(239, 1, 0, 0));
		set_be32(r + 10, TV_IP4(239, 1, 0, 255));
		expect(olt(OMCI_ACT_SET, 281, 0x0001, r, 14) == 0, "tv281: the OLT's address row 239.1.0.0-239.1.0.255 on GEM 4095");
		g_mcf_n = 0;
		set_be32(v2 + 4, TV_IP4(239, 1, 0, 1));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 1, 0, 1), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1 && g_mcf_n == 1 && g_mcf_bridge == bidx && g_mcf_map == 1u && g_mcf_ip == TV_IP4(239, 1, 0, 1),
		       "tv281: the router's join of 239.1.0.1 -> its forwarding row (bridge 0x0000's index, LAN 0 alone), the join sent on");
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 7));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 7), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1 && g_mcf_n == 1 && strstr(tv_doc_now(), "\"outside_table\":1,") != NULL,
		       "tv281: a join outside the OLT's address table -> no forwarding row (outside_table 1), sent on");
	}
	/* B: ME 281 before the bridge — nothing until the bridge exists, then the same port */
	fix(false);
	omcid_omcc_version_set(0x80);
	mca_ctp();
	mca_281(1, 0x0000);
	expect(compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) && mca_ds_is(0xffffffffu), "tv281: no bridge yet -> no port");
	mca_bridge();
	expect(compile(&none) >= 0 && mib_me_find(&M, 47, 0xf030) && mca_ds_is(mca_bp(0xf030)),
	       "tv281: the bridge made after ME 281 -> the port at the next compile");
	/* C: the OLT's own TP-6 port for the TP arrives later: it wins — ours goes BEFORE its update runs, so the GEM port is bridged once */
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	expect(port(0xffff, 0x0000, 255, 6, 0x0001) == 0 && !mib_me_find(&M, 47, 0xf030) && mca_ds_is(mca_bp(0xffff)) && mca_gem_mc(),
	       "tv281: the OLT's TP-6 port 0xffff -> ours deleted first; the GEM's downstream row lists the OLT's port alone");
	expect(compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) && fh_svc(svc_doc_now(), "bp:0xffff") &&
	       !fh_svc(svc_doc_now(), "bp:0xf030"), "tv281: the next compile names none of ours; the service is the OLT's port");
	/* ... and a port the OLT re-points to TP 6 by a Set */
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	expect(port(0x0009, 0x0000, 9, 5, 0x0000) == 0, "tv281: an OLT port 0x0009 of another TP type");
	{
		u8 c[5];
		set_be16(c, 0x3000);   /* attributes 3 and 4 */
		c[2] = 6;
		set_be16(c + 3, 0x0001);
		expect(olt(OMCI_ACT_SET, 47, 0x0009, c, 5) == 0 && !mib_me_find(&M, 47, 0xf030) && mca_ds_is(mca_bp(0x0009)),
		       "tv281: the OLT's Set making 0x0009 a TP-6 port of the TP -> ours deleted first, the GEM on the OLT's port alone");
	}
	/* D: the cause goes — the port goes and takes its index out of the GEM's downstream row */
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	expect(olt(OMCI_ACT_DELETE, 281, 0x0001, NULL, 0) == 0 && compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) &&
	       mca_ds_is(0xffffffffu), "tv281: ME 281 deleted -> the port deleted, the GEM's downstream row invalid again");
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	{
		u8 c[3] = { 0x40, 0x00, 0 };   /* attribute 2 := 0 */
		expect(olt(OMCI_ACT_SET, 281, 0x0001, c, 3) == 0 && compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) &&
		       mca_ds_is(0xffffffffu) && fh_svc(svc_doc_now(), "mc:0x0001"),
		       "tv281: option set to 0 -> withdrawn; the TP on no bridge again (mc:0x0001)");
	}
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	bridge(0x0001);
	{
		u8 c[4] = { 0x20, 0x00, 0x00, 0x01 };   /* attribute 3 := 0x0001 */
		expect(olt(OMCI_ACT_SET, 281, 0x0001, c, 4) == 0 && compile(&none) >= 0, "tv281: the pointer moved to bridge 0x0001");
	}
	{
		struct me *p = mib_me_find(&M, 47, 0xf031);
		expect(!mib_me_find(&M, 47, 0xf030) && p && get_be16(p->data) == 0x0001 && mca_ds_is(mca_bp(0xf031)),
		       "tv281: the port moves with it (a fresh 0xf031 in bridge 0x0001, the old one gone) — the GEM on the new port alone");
		s = fh_svc(svc_doc_now(), "bp:0xf031");
		/*@ (W1334 part K2's words for a service of a bridge that is not the router's) */
		expect(s && strstr(s, "\"delivered\":\"no\"") && strstr(s, "\"reason\":\"other_bridge\""),
		       "tv281: ... in a bridge that is not the router's: not delivered (other_bridge), said");
		if (!s || !strstr(s, "\"reason\":\"other_bridge\""))
			SAY("  tv281 moved: %.1200s\n", s ? s : svc_doc_now());
	}
	/* E: a MIB reset — nothing of ours left; the OLT's new set-up gets it again */
	mca_line(true, 1, 0x0000);
	(void)compile(&none);
	expect(olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0) == 0 && !mib_me_find(&M, 47, 0xf030) && omcid_overlay_count() == 0,
	       "tv281: a MIB reset -> no LOCAL port, the overlay empty");
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);   /* (the template's PPTP on LAN 0, as fix() maps it) */
	(void)mib_me_create(&M, 134, 0, NULL);
	omcid_iphost_settle(NULL, &M);
	mca_bridge();
	mca_ctp();
	mca_281(1, 0x0000);
	expect(compile(&none) >= 0 && mib_me_find(&M, 47, 0xf030) && mca_ds_is(mca_bp(0xf030)), "tv281: provisioned again -> the port again");
	/* F: the shapes that are not this — option 0 (G.988's "not used": the Nokia lines) and a pointer naming no ME 45 (PTIN's 0) */
	mca_line(true, 0, 0x0000);
	expect(compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) && fh_svc(svc_doc_now(), "mc:0x0001") && mca_ds_is(0xffffffffu),
	       "tv281 (option 0): no port; the TP stays on no bridge");
	mca_line(true, 1, 0x0005);
	expect(compile(&none) >= 0 && !mib_me_find(&M, 47, 0xf030) && fh_svc(svc_doc_now(), "mc:0x0001"),
	       "tv281 (option 1, a pointer naming no MAC bridge service profile): no port");
}
OMCID_UTEST(t_place_mc_attach);

/*@ ====================================================================== TASKS #878 item 1 (W1460 part H1): the mapper's p-bit gap */
/* a router service on mapper 0x1102 whose filter takes VLAN 10: p-bits 2-4 select GEM 312, 5-7 GEM 313, and p-bits `nulls` (bit
 * p) are null pointers (0xffff: the GPE's GPIX 0xff, no upstream GEM port). row: P's OLT row (NULL = no VLAN operation at P) */
static void gap_line(u8 nulls, const u8 *row)
{
	u16 itp[8], v10 = 10;
	u8 c[21];
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "pbit gap: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	mk_gem_pair(&C, &M, &K, 0x8002, 313, 7);
	for (u32 i = 0; i < 8; i++)
		itp[i] = (nulls & (1u << i)) ? 0xffff : i < 5 ? 0x8001 : 0x8002;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 1, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "pbit gap: mapper 0x1102");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "pbit gap: bridge port 0x1102 on the mapper");
	expect(filter84(0x1102, &v10, 1, 0x10) == 0, "pbit gap: its filter takes VLAN 10");
	if (row) {
		expect(ev171(0x0101, 2, 0x0101) == 0, "pbit gap: P's ME 171");
		expect(ev_row(0x0101, row) == 0, "pbit gap: P's row");
	}
}

static void t_place_pbit_gap(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *s;
	const char *d;
	u8 row[16];
	memset(&none, 0, sizeof none);
	/* A: p-bits 0 and 1 null, no VLAN operation at P: the router's VLAN 10 frames leave P as sent (priority 0) -> no GEM port */
	gap_line(0x03, NULL);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && !strcmp(s->delivered, "no") && s->reason && !strcmp(s->reason, "pbit_gap") && !strcmp(s->decision, "not_delivered") &&
	       s->gap.has && s->gap.pbit == 0 && s->gap.slots == 0xfc && s->gap.to_pbit == 2 && s->gap.router_own && !s->gap.unmarked &&
	       s->gap.router_vid == 10 && s->r_vid == OMCID_PL_VID_NULL && !strcmp(s->d_choice, "none") && s->d_olt_vid == 10,
	       "pbit gap: VLAN 10 at priority 0 meets a null slot -> not delivered (pbit_gap), p-bit 0, slots 2-7, re-mark to 2, the "
	       "router's own priority");
	if (s && !s->gap.has)
		SAY("  pbit gap: delivered %s reason %s why %s\n", s->delivered, s->reason ? s->reason : "-", s->why);
	d = svc_doc_now();
	expect(strstr(d, "\"reason\":\"pbit_gap\"") && strstr(d, "\"pbit_gap\":{\"pbit\":0,\"slots\":[2,3,4,5,6,7],\"to_pbit\":2,"
							 "\"router_vid\":10,\"router_own\":true,\"unmarked\":false}"),
	       "pbit gap: the map says it — reason pbit_gap and its pbit_gap member");
	expect(s && strstr(s->why, "p-bit 0") && strstr(s->why, "2,3,4,5,6,7"), "pbit gap: why names the p-bit and the slots");
	/* B: the same line with slot 0 populated -> its p-bit has a GEM port: delivered, no pbit_gap member */
	gap_line(0x02, NULL);
	(void)compile(&none);
	s = svc_by(0x1102);
	d = svc_doc_now();
	expect(s && !strcmp(s->delivered, "yes") && !s->gap.has && strstr(d, "\"pbit_gap\":null") && !strstr(d, "\"pbit_gap\":{") &&
	       !strstr(d, "\"reason\":\"pbit_gap\""),
	       "pbit gap: p-bit 0 on a populated slot -> delivered, pbit_gap null");
	/* C: the gap, and the owner's re-marking tvlan 10:10@2 (the fix the Connection assistant offers): its row in force, the
	 * frames reach the mapper with p-bit 2 -> delivered, by the owner */
	gap_line(0x03, NULL);
	expect(omcid_svc_intent_parse(NULL, "10:10@2", NULL, &in) == 0, "pbit gap: tvlan 10:10@2 parses");
	(void)compile(&in);
	s = svc_by(0x1102);
	expect(s && (omcid_place_map()->tr_placed & 1u) && !strcmp(s->delivered, "yes") && !s->gap.has && s->r_vid == 10 &&
	       !strcmp(s->d_by, "owner"),
	       "pbit gap: tvlan 10:10@2 re-marks the frames to a populated slot -> delivered, by the owner");
	if (s && strcmp(s->delivered, "yes"))
		SAY("  pbit gap fix: delivered %s reason %s why %s\n", s->delivered, s->reason ? s->reason : "-", s->why);
	/* C2: a re-marking to another null slot (tvlan 10:10@1) keeps the gap: p-bit 1, not the router's own any more */
	gap_line(0x03, NULL);
	(void)omcid_svc_intent_parse(NULL, "10:10@1", NULL, &in);
	(void)compile(&in);
	s = svc_by(0x1102);
	expect(s && !strcmp(s->delivered, "no") && s->gap.has && s->gap.pbit == 1 && !s->gap.router_own,
	       "pbit gap: tvlan 10:10@1 lands on a null slot -> still not delivered, p-bit 1 (set by the rule, not the router's)");
	/* D: the OLT's own row at P sets p-bit 1 on VLAN 10 (null): the gap, the rule's priority (not the router's own); the re-mark
	 * goes to the lowest populated slot */
	vi_row_tvlan(10, 8, 10, 1, row);
	gap_line(0x03, row);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->gap.has && s->gap.pbit == 1 && !s->gap.router_own && s->gap.to_pbit == 2 && !strcmp(s->reason, "pbit_gap"),
	       "pbit gap: the OLT's row sets p-bit 1 on a null slot -> the gap, the rule's priority, re-mark to 2");
	if (s && !s->gap.has)
		SAY("  pbit gap row: delivered %s reason %s why %s\n", s->delivered, s->reason ? s->reason : "-", s->why);
	/* E: the OLT's row sets p-bit 5 (populated): no gap */
	vi_row_tvlan(10, 8, 10, 5, row);
	gap_line(0x03, row);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && !s->gap.has && strcmp(s->reason ? s->reason : "", "pbit_gap"), "pbit gap: the OLT's row sets p-bit 5 -> no gap");
	/* F: every slot null but GEM 312 on 0-4 downstream only: no upstream GEM port at all -> the gap, no slot to re-mark to */
	gap_line(0xe0, NULL);
	me_set(268, 0x8001, 3, 2);   /* ANI-to-UNI only */
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->gap.has && s->gap.slots == 0 && s->gap.to_pbit == -1 && strstr(svc_doc_now(), "\"slots\":[],\"to_pbit\":null"),
	       "pbit gap: no GEM port with an upstream direction -> the gap, slots [], to_pbit null");
}
OMCID_UTEST(t_place_pbit_gap);
