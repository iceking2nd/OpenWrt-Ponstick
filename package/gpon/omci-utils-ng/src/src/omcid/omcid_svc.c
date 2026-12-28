/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_svc.c — the Service Map and the local intent (omcid_svc.h; TASKS #672, W970 §2.1 / §2.2, W973). PURE tier.
 *
 * WHEN THE COMPILE RUNS (W970 §1.1): after the OLT writes to a class the placement reads (CLASSES below), once 1 s passes
 * with no OMCI frame from the OLT — or SVC_READS_MS with no such write, whatever else it sends: the OLT's reads alone never
 * hold it back for good (W1030 F6: a poll at 1 Hz or faster after the writes left no second of quiet; the longest stretch of
 * seconds that each carry an OLT frame in the tester corpus is 8, DATA: port_scoping/tester_logs, every run-omci_trace, so the
 * 1-s rule decided every recorded session); after a MIB rebuild the same way (the OLT provisions again); at once on intent_set
 * (the start, every reload). Never on a timer of its own: the tick only looks at three counters and the clock. In process,
 * no driver read — with ONE exception, TASKS #727 (W1136): every SVC_MC_READ_MS the tick reads each multicast service's
 * bridge-port totals (one ioctl per such service; nothing is cleared) for `services[].traffic`, below — and (W1180, TASKS #754)
 * each placed-nowhere service's GEM-port totals (one ioctl per GEM port) for the same member.
 * The intent's grammar is vi_core.c's (the recipe's uvlan_set / vt_group / vt_row / ip_host_port), as its parse below.
 */
#include "omcid_svc.h"
#include "omcid_place.h"
#include "omcid_mcast.h"
#include "omcid_present.h"   /* W1440 S4c: the record "configured, not run as asked" */
#include "omcid_overlay.h"
#include "omcid.h"
#include "omcid_rbjson.h"
#include "omcid_oltreq.h"
#include "omcid_untag.h"
#include "omcid_pm.h"      /* the bridge-port totals */ /*@ TASKS #727 */
#include "omcid_mcc.h"     /* the channels the multicast core holds */ /*@ TASKS #727 */
#include "omcid_persona.h" /* the classes that state a service (the trigger) */ /*@ W1447 part FH */
#include "omcid_tv.h"      /*... the TV channels among its groups (omcid_tv_channels) */ /*@ TASKS #750 */
#include "omcid_qos.h"     /*@ W1457 UC: the unit of the OLT's traffic descriptors (td_unit, each rate's unit) */
#include "omcid_alu.h"     /*@ W1462 A1: the tag operations a G-010G-R's ALU 4.0 rule decided (igmp.by) */
#include "../common/omng_status.h"
#include "sysglue/omcid_rb.h"
#include <stdio.h>
#include <string.h>
#if defined(__mips__)
#include "slog/slog.h"
#include "gpon/prx300.h"
#include "gpon/saturn.h"
#include <syslog.h>
#include <unistd.h>
#endif

#define SVC_QUIET_MS 1000u
#define SVC_READS_MS 2500u
/*@ TASKS #727 (W1136): the multicast EVIDENCE. #693's `delivered` for a multicast service is STRUCTURAL (its set-up can reach the
 * router); it says nothing about frames. sudo's r677 line (Nokia ISAM; tester_logs/2026-11-06_r677_sudo_nokia, tick 6408) read
 * "delivered" while 28,802,040 frames had arrived on the multicast GEM port and its bridge port had DISCARDED all but one
 * (gpebptcg: ibp_good 28798643, ibp_discard 28798642; the router's port's egress good 1485990 = the other ports' good - discard
 * plus that one frame, to the frame). So `traffic` counts, per multicast service, the frames its ANI-side bridge port passed
 * into the bridge (good - discard: on toward the router's port) and the frames that arrived there (good), since the first read
 * of this MIB generation (the totals outlive a MIB reset — same tick: 9 h of the GEM port's frames on a port re-made at
 * 26262 s). SEEN once SVC_MC_SEEN_FRAMES have passed (latched for the generation): a TV channel passes that many in seconds
 * (SD ~2-4 Mbit/s in ~1.3-KB frames = ~190-380 frames/s, INFERENCE), the OLT's IGMP general queries — should they ride the same
 * port — need ~35 h at RFC 3376's 125-s default. Below it: NOT SEEN; no counters: UNKNOWN. INFERENCE: the multicast GEM port is
 * shared by every ONT on the fibre, so frames ARRIVING do not mean this router asked for them. */
#define SVC_MC_READ_MS 10000u
#define SVC_MC_WRITE_MS 60000u
#define SVC_MC_SEEN_FRAMES 1000u
#define SVC_MC_MAX OMCID_PL_SVC_MAX   /* one entry per service the map can hold */
struct svc_mc_ev {
	bool used, based, ok, seen;
	u16 me47;
	u64 base_good, base_disc, fwd, arr;
	u64 wfwd, warr;          /* what the last written document showed */
	u32 since_s, checked_s;
};
static struct svc_mc_ev g_mc[SVC_MC_MAX];
static bool g_mc_has_gen, g_mc_read;
static u32 g_mc_gen, g_mc_last_read, g_mc_last_write;
static u32 g_mc_wchan;   /* the channels the last written document showed */
/*@ W1180 (TASKS #754): the evidence for a UNICAST service the module could NOT place — `absent_uni` (its bridge serves only UNIs
 * this module does not have) and `delivered` no. anime4000's r679 ISP line (tester_logs/2026-11-08_r679_anime4000_isp, tick 600):
 * the OLT built a VEIP set (bp 0xe102 / 0xe103 / 0xe104, VLANs 500 / 400 / 209 on GEMs 264 / 283 / 285) AND an Ethernet-UNI-1
 * set (bp 0x1102 / 0x1103, VLANs 500 / 209 on GEMs 263 / 284); the module runs the VEIP one, and over 51 min GEMs 263 and 284
 * carried 0 frames both ways (gpegtcg) while GEM 264 carried 17.7 M down / 29.5 M up. Whether such a service costs anything is
 * the assistant's call (diagnose.uc absent_dup: its VLANs carried by a delivered service AND no frame on its GEM ports); this
 * counts the frames: `traffic` = the frames its GEM ports received (`arrived`, from the OLT) and sent (`sent`), summed, since
 * the first read of this MIB generation (the totals outlive a MIB reset, and an index may have served another GEM port before);
 * SEEN on the first frame either way, latched for the generation — a real loss is never hidden. A GEM port with no driver index
 * or a refused read leaves the service UNKNOWN (never "nothing seen"). */
struct svc_un_ev {
	bool used, based, ok, seen;
	u16 me47;
	u64 base_rx, base_tx, rx, tx;
	u64 wrx, wtx;            /* what the last written document showed */
	u32 since_s, checked_s;
};
static struct svc_un_ev g_un[SVC_MC_MAX];
static bool g_un_has_gen, g_un_read;
static u32 g_un_gen, g_un_last_read, g_un_last_write;

static struct omcid_intent g_intent;   /* the intent in force (the last omcid_svc_intent_set) */
static u32 g_frames, g_seen;            /* the OLT's frames msg_handle counted / the count the tick last saw */
static u32 g_writes, g_wseen;           /* ... its writes to a placement class (and MIB resets), the same way */
static u32 g_write_since;               /* the tick that last saw one */
static u32 g_quiet_since;
static bool g_saturn_starting;
static bool g_dirty;                    /* a write to a placement class (or a MIB rebuild) since the last compile */
static bool g_has_gen;
static u32 g_gen;
static bool g_started;                  /* the start's intent_set has run (a later one is a reload) */ /*@ W1090 */
static u32 g_check_since_s;             /* the CLOCK_MONOTONIC second the service-level check was armed (0 = never) */ /*@ W1090 */
/*@ W1440 TI: what armed it last (the document's armed_by): the start, a re-registration, a router-side setting */
enum { SVC_ARM_NONE, SVC_ARM_START, SVC_ARM_REREG, SVC_ARM_ROUTER };
static u8 g_check_by;
static const char *g_doc = OMCID_SVC_DOC;
/* the document's header: the writer's pid (the daemon sets it; 0 = unknown: null) and updated_s, the
 * CLOCK_MONOTONIC second of the compile that made the map (omcid_oltreq_mono: the daemon's mono_s hook) — so a reader has the
 * map's AGE (`omng agent get doc:service_map` answers age_s) without the u32 compiled_ms, which wraps at 49.7 days */ /*@ W1007; STATUS_SCHEMA §39 */
static u32 g_pid, g_updated_s;
void omcid_svc_set_pid(u32 pid) { g_pid = pid; }

/*@ the classes a compile reads (W970 §1.1 "when it runs"). W995 (G9): + what the GEM ports' description reads (T-CONT 262,
 * priority queue 277, traffic scheduler 278, traffic descriptor 280: gem_read) and the multicast profiles G1 reads (65531
 * extended operations profile, ZTE's 65282) — a write of one alone left the map stale. ONU-G 256 joined for its traffic
 * management option; the description reads it no more (W1430 §4 (e): the upstream queue is the one the module programs, by
 * the option it latched at the MIB build, which a write of 256 never moves). It stays in the list so that the compile's
 * cadence — and the reads a compile starts — is unchanged; taking it out is a change of its own, measured on the walk */
static bool placement_class(u16 cls)
{
	static const u16 c[] = { 11, 45, 47, 78, 79, 82, 84, 130, 134, 171, 256, 262, 266, 268, 277, 278, 280, 281, 309, 310,
				 329, 65282, 65531 };   /*@ (82: W1090's RF video service) */
	for (u32 i = 0; i < ARRAY_LEN(c); i++)
		if (c[i] == cls)
			return true;
	return omcid_persona_service_class(cls);   /* a class the model in force states a service in */ /*@ W1447 part FH */
}

/*@ ---- the intent: its parser is src/common/omng_intent.c (W1023: one grammar with the option registry's validator) ---- */

/* ---- the document ---- */
/* a local setting's state: why (plain words) and carried (yes / no / unknown; null when not in force) */ /*@ W1010 */
static void local_st_json(const struct omcid_rb_ops *rb, const struct omcid_pl_local *st)
{
	static const char *const cw[3] = { "no", "yes", "unknown" };
	omcid_rb_kstr(rb, "why", st->why);
	if (st->why[0] && st->reason)
		rb->str(rb->u, "reason", st->reason);   /* the state as a code (omcid_place.h OMCID_PL_R_*) */ /*@ TASKS #732 */
	else
		rb->null(rb->u, "reason");
	if (st->carried >= 0 && st->carried <= 2)
		rb->str(rb->u, "carried", cw[st->carried]);
	else
		rb->null(rb->u, "carried");
}

static void vid_json(const struct omcid_rb_ops *rb, const char *name, s32 v)
{
	if (v == OMCID_PL_VID_UNTAGGED)
		rb->str(rb->u, name, "untagged");
	else if (v == OMCID_PL_VID_ANY)
		rb->str(rb->u, name, "any");
	else if (v < 0)
		rb->null(rb->u, name);
	else
		rb->u32(rb->u, name, (u32)v);
}

/*@ W998 (G10): a row's Ethertype filter (G.988 9.3.13 filter Ethertype: 1 0x0800, 2 0x8863 / 0x8864, 3 0x0806, 4 0x86DD,
 * 5 0x888E EAPOL (the 3/2020 edition; TASKS #703); any other code as "code N" — omcid realises 1-5, each in its own custom
 * Ethertype slot, omcid_api_vlan.c OMCID-FIX(ety slot)). The caller passes only a non-zero code. */
static void ety_json(const struct omcid_rb_ops *rb, u8 ety)
{
	static const char *const nm[6] = { NULL, "ipv4", "pppoe", "arp", "ipv6", "eapol" };
	char b[12];
	if (ety >= 1 && ety < 6) {
		rb->str(rb->u, "ethertype", nm[ety]);
		return;
	}
	snprintf(b, sizeof b, "code %u", (unsigned)ety);
	rb->str(rb->u, "ethertype", b);
}

/* a service's plan — the UNI-side point the OLT bound its bridge to, its operator VLANs, the pairs the OLT's
 * own rows at the router point give it */ /*@ TASKS #700 (W1090) */
static void plan_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	rb->table_open(rb->u, "plan");
	if (s->plan.has_point) {
		rb->table_open(rb->u, "point");
		rb->u32(rb->u, "class", s->plan.point_cls);
		rb->u32(rb->u, "inst", s->plan.point_inst);
		rb->boolean(rb->u, "present", s->plan.point_present);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "point");
	}
	/* the operator VIDs its ANI port's filter admits ([] with any: it takes every VID; [] alone: none, or not read) */
	rb->boolean(rb->u, "any", s->plan.any);
	rb->array_open(rb->u, "vids");
	for (u8 k = 0; !s->plan.any && k < s->plan.nvids; k++)
		rb->u32(rb->u, NULL, s->plan.vids[k]);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "olt");
	for (u8 k = 0; k < s->plan.nolt; k++) {
		rb->table_open(rb->u, NULL);
		vid_json(rb, "router_vid", s->plan.olt[k].router_vid);
		vid_json(rb, "olt_vid", s->plan.olt[k].olt_vid);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
}

/* what the router sends for a delivered service (null: not delivered) */ /*@ W1090 */
static void router_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	if (s->r_vid == OMCID_PL_VID_NULL) {
		rb->null(rb->u, "router");
		return;
	}
	rb->table_open(rb->u, "router");
	vid_json(rb, "vid", s->r_vid);
	if (s->r_pcp >= 0)
		rb->u32(rb->u, "pcp", (u32)s->r_pcp);
	else
		rb->null(rb->u, "pcp");
	rb->table_close(rb->u);
}

/*@ TASKS #717 (W1123): how the service reaches the router and whose choice that is — {choice, by, olt_vid}: choice `tagged`
 * (the OLT's VID as it is) · `untagged` · `vlan` (another VID: `router.vid`) · `any` (every VID crosses) · `none` (not
 * delivered) · null (`delivered` unknown) · `stacked` (W1451 QQ3: two tags at the router — the owner's outer tag `outer` over
 * olt_vid, tvlan outer.V:V) · `nested` (W1451 R5: the router's own VLAN `router.vid` carried inside olt_vid, tvlan R:V.R);
 * by `engine` / `owner` (a row of the owner's uvlan / tvlan gives it its pair); olt_vid the operator
 * VID an owner's choice keys on (null: the service has none of its own — not choosable); outer the owner's outer VID (null: none) */
static void delivery_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	rb->table_open(rb->u, "delivery");
	if (s->d_choice)
		rb->str(rb->u, "choice", s->d_choice);
	else
		rb->null(rb->u, "choice");
	rb->str(rb->u, "by", s->d_by ? s->d_by : "engine");
	if (s->d_olt_vid >= 0)
		rb->u32(rb->u, "olt_vid", (u32)s->d_olt_vid);
	else
		rb->null(rb->u, "olt_vid");
	if (s->d_outer)
		rb->u32(rb->u, "outer", s->d_outer);
	else
		rb->null(rb->u, "outer");
	rb->table_close(rb->u);
}

/*@ TASKS #878 item 1 (W1460 part H1): the 802.1p mapper's p-bit gap of a service (reason pbit_gap; omcid_place.h struct
 * omcid_pl_svc gap) — null on every other service: {pbit, slots, to_pbit, router_vid, router_own, unmarked}. pbit the p-bit
 * the router's frames reach the mapper with; slots the p-bits that name a GEM port with an upstream direction (sorted, [] =
 * none); to_pbit the slot the owner's re-marking takes (null: none has a GEM port); router_vid the router form judged (a VID,
 * untagged); router_own the p-bit is the router's own (a frame sent with another priority keeps it); unmarked the frames reach
 * the mapper untagged (its unmarked frame option gave the p-bit) */
static void gap_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	if (!s->gap.has) {
		rb->null(rb->u, "pbit_gap");
		return;
	}
	rb->table_open(rb->u, "pbit_gap");
	rb->u32(rb->u, "pbit", s->gap.pbit);
	rb->array_open(rb->u, "slots");
	for (u8 b = 0; b < 8; b++)
		if (s->gap.slots & (1u << b))
			rb->u32(rb->u, NULL, b);
	rb->array_close(rb->u);
	if (s->gap.to_pbit >= 0)
		rb->u32(rb->u, "to_pbit", (u32)s->gap.to_pbit);
	else
		rb->null(rb->u, "to_pbit");
	vid_json(rb, "router_vid", s->gap.router_vid);
	rb->boolean(rb->u, "router_own", s->gap.router_own);
	rb->boolean(rb->u, "unmarked", s->gap.unmarked);
	rb->table_close(rb->u);
}

/* the IP host the OLT ends one of the service's VLANs at, and what the router needs for it (null: none) */ /*@ TASKS #717 (W1123) */
static void host_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	char mac[18];
	if (!s->host.has) {
		rb->null(rb->u, "ip_host");
		return;
	}
	rb->table_open(rb->u, "ip_host");
	rb->u32(rb->u, "port", s->host.port);
	rb->u32(rb->u, "class", s->host.cls);
	rb->u32(rb->u, "inst", s->host.inst);
	if (s->host.vid)
		rb->u32(rb->u, "vid", s->host.vid);
	else
		rb->null(rb->u, "vid");
	rb->boolean(rb->u, "passed", s->host.passed);
	if (s->host.kept)
		rb->str(rb->u, "kept", s->host.kept);
	else
		rb->null(rb->u, "kept");
	if (s->host.address)
		rb->str(rb->u, "address", s->host.address);
	else
		rb->null(rb->u, "address");
	rb->boolean(rb->u, "sip", s->host.sip);
	if (s->host.has_mac) {
		snprintf(mac, sizeof mac, "%02x:%02x:%02x:%02x:%02x:%02x", s->host.mac[0], s->host.mac[1], s->host.mac[2],
			 s->host.mac[3], s->host.mac[4], s->host.mac[5]);
		rb->str(rb->u, "mac", mac);
	} else {
		rb->null(rb->u, "mac");
	}
	rb->table_close(rb->u);
}

/* the router's untagged frames — the rule in force and whose it is (reported: the module never chooses one) */ /*@ W1090, W1131 */
static void untagged_json(const struct omcid_rb_ops *rb, const struct omcid_pl_map *m)
{
	static const char *const src[3] = { "none", "olt", "owner" };
	const struct omcid_pl_untag *u = &m->ut;
	if (!m->compiled) {
		rb->null(rb->u, "untagged");
		return;
	}
	rb->table_open(rb->u, "untagged");
	rb->str(rb->u, "source", u->source <= OMCID_PL_UT_OWNER ? src[u->source] : "none");
	vid_json(rb, "olt_vid", u->vid);
	if (u->pcp >= 0)
		rb->u32(rb->u, "pcp", (u32)u->pcp);
	else
		rb->null(rb->u, "pcp");
	omcid_rb_kstr(rb, "why", u->why);
	rb->table_close(rb->u);
}

/*@ W1090: the service-level check — armed at the start, after every re-registration and by a router-side change (W1440 TI:
 * armed_by says which); the agent's revert timer reads it for a router-side trial, a bounded trial collects it */
static void check_json(const struct omcid_rb_ops *rb, const struct omcid_pl_map *m)
{
	static const char *const cs[6] = { "off", "watching", "answered", "unanswered", "no_request", "unavailable" };
	static const char *const pr[3] = { NULL, "dhcp", "pppoe" };
	static const char *const by[4] = { NULL, "start", "reregistration", "router_setting" };
	const struct omcid_ut_state *t = omcid_ut_state();
	if (!m->compiled) {
		rb->null(rb->u, "service_check");
		return;
	}
	rb->table_open(rb->u, "service_check");
	rb->str(rb->u, "state", t->check <= OMCID_UT_C_UNAVAILABLE ? cs[t->check] : "off");
	if (t->check_proto >= 1 && t->check_proto <= 2)
		rb->str(rb->u, "proto", pr[t->check_proto]);
	else
		rb->null(rb->u, "proto");
	if (t->check == OMCID_UT_C_ANSWERED)
		vid_json(rb, "vid", t->check_vid);
	else
		rb->null(rb->u, "vid");
	rb->u32(rb->u, "requests", t->check_requests);
	rb->u32(rb->u, "answers", t->check_answers);
	if (t->check != OMCID_UT_C_OFF && g_check_since_s)
		rb->u32(rb->u, "since_s", g_check_since_s);
	else
		rb->null(rb->u, "since_s");
	if (t->check != OMCID_UT_C_OFF && g_check_by > SVC_ARM_NONE && g_check_by <= SVC_ARM_ROUTER)
		rb->str(rb->u, "armed_by", by[g_check_by]);
	else
		rb->null(rb->u, "armed_by");
	rb->boolean(rb->u, "watch_on", omcid_ut_exc_on());
	if (t->check_reason == OMCID_UT_REASON_OBSERVER)
		rb->str(rb->u, "reason", "observer_unavailable");
	else
		rb->null(rb->u, "reason");
	rb->table_close(rb->u);
}

/* a multicast service's subscriber and profile (null for any other role) */ /*@ W995 (G1) */
static void igmp_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct omcid_pl_igmp *g = &s->igmp;
	if (!s->mc) {
		rb->null(rb->u, "igmp");
		return;
	}
	rb->table_open(rb->u, "igmp");
	if (g->has_sub)
		rb->u32(rb->u, "subscriber", g->sub);
	else
		rb->null(rb->u, "subscriber");
	if (g->has_prof) {
		rb->table_open(rb->u, "profile");
		rb->u32(rb->u, "class", g->prof_cls);
		rb->u32(rb->u, "inst", g->prof_inst);
		rb->table_close(rb->u);
		rb->u32(rb->u, "version", g->version);
		rb->u32(rb->u, "us_ctrl", g->us_ctrl);
		rb->u32(rb->u, "ds_ctrl", g->ds_ctrl);
	} else {
		rb->null(rb->u, "profile");
		rb->null(rb->u, "version");
		rb->null(rb->u, "us_ctrl");
		rb->null(rb->u, "ds_ctrl");
	}
	rb->u32(rb->u, "groups", g->groups);
	/*@ W1462 A1 (TASKS #862): PRESENT ONLY where a G-010G-R's ALU 4.0 rule decided a tag operation (omcid_alu.h) — `us` / `ds`,
	 * each {class, inst} of the ME that decided it; absent otherwise, so every other line's document stays as it was */
	if (g->has_prof && g->alu) {
		rb->table_open(rb->u, "by");
		if (g->alu & OMCID_ALU_US) {
			rb->table_open(rb->u, "us");
			rb->u32(rb->u, "class", 65297);
			rb->u32(rb->u, "inst", g->alu_us);
			rb->table_close(rb->u);
		}
		if (g->alu & OMCID_ALU_DS) {
			rb->table_open(rb->u, "ds");
			rb->u32(rb->u, "class", 65305);
			rb->u32(rb->u, "inst", g->alu_ds);
			rb->table_close(rb->u);
		}
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
}

/* the router's channels the multicast core holds now (joined, not aged out), over its LAN ports.
 * only its TV CHANNELS (omcid_tv_not_tv: not link-local, not a protocol's group, inside the
 * OLT's channel list when it gave one) — the router's own ff02::2 / ff02::16 / SSDP joins were counted, and mc.tv warned "the
 * module holds 6 channels for the router, yet none passes" before any channel was asked for */ /*@ TASKS #727 (W1136); TASKS #750 (Laz, sudo — r678) */
static struct mib *g_mc_mib;   /* the MIB the last init / tick saw (the document is written from a tick or a ubus call) */
static u32 mc_channels(void)
{
	return omcid_tv_channels(g_mc_mib);
}

static struct svc_mc_ev *mc_ev_find(u16 me47)
{
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		if (g_mc[i].used && g_mc[i].me47 == me47)
			return &g_mc[i];
	return NULL;
}

/* a service `traffic` counts: multicast, on a bridge port (an `mc:` service has none; an RF one is not multicast) */
static bool mc_counted(const struct omcid_pl_svc *s)
{
	return s->mc && !s->unbridged && !s->video;
}

/* a service `traffic` counts on its GEM ports — unicast, placed nowhere (absent_uni, not delivered), with GEM ports */ /*@ W1180 */
static bool un_counted(const struct omcid_pl_svc *s)
{
	return !s->mc && !s->video && !s->unbridged && s->absent_uni && s->ngem > 0 && s->role && !strcmp(s->role, "unicast") &&
	       s->delivered && !strcmp(s->delivered, "no");
}

static struct svc_un_ev *un_ev_find(u16 me47)
{
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		if (g_un[i].used && g_un[i].me47 == me47)
			return &g_un[i];
	return NULL;
}

/* `traffic` of a service placed nowhere — the frames on its GEM ports (forwarded / channels: null, a multicast count) */ /*@ W1180 */
static void un_traffic_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct svc_un_ev *e = (g_un_has_gen && g_un_gen == omcid_place_map()->mib_gen) ? un_ev_find(s->me47) : NULL;
	rb->table_open(rb->u, "traffic");
	rb->str(rb->u, "state", (e && e->seen) ? "seen" : (e && e->ok) ? "not_seen" : "unknown");
	if (e && e->ok)
		rb->null(rb->u, "reason");
	else
		rb->str(rb->u, "reason", e ? "read_failed" : "not_read");
	rb->null(rb->u, "forwarded");
	if (e && e->based) {
		rb->u64(rb->u, "arrived", e->rx);
		rb->u64(rb->u, "sent", e->tx);
		rb->u32(rb->u, "since_s", e->since_s);
		rb->u32(rb->u, "checked_s", e->checked_s);
	} else {
		rb->null(rb->u, "arrived");
		rb->null(rb->u, "sent");
		rb->null(rb->u, "since_s");
		rb->null(rb->u, "checked_s");
	}
	rb->null(rb->u, "channels");
	rb->table_close(rb->u);
}

/* `traffic`: a multicast service's frames toward the router and a unicast service's placed
 * nowhere, on its GEM ports; null otherwise */ /*@ STATUS_SCHEMA §39; TASKS #727; W1180 */
static void traffic_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct svc_mc_ev *e = (mc_counted(s) && g_mc_has_gen && g_mc_gen == omcid_place_map()->mib_gen) ? mc_ev_find(s->me47)
										     : NULL;   /* (an older generation's: not this map's) */
	if (un_counted(s)) {
		un_traffic_json(rb, s);
		return;
	}
	if (!s->mc) {
		rb->null(rb->u, "traffic");
		return;
	}
	rb->table_open(rb->u, "traffic");
	rb->str(rb->u, "state", (e && e->seen) ? "seen" : (e && e->ok) ? "not_seen" : "unknown");
	if (e && e->ok)
		rb->null(rb->u, "reason");
	else   /* (seen and the last read failed: the counts below are the last good ones) */
		rb->str(rb->u, "reason", !mc_counted(s) ? "no_bridge_port" : e ? "read_failed" : "not_read");
	if (e && e->based) {
		rb->u64(rb->u, "forwarded", e->fwd);
		rb->u64(rb->u, "arrived", e->arr);
	} else {
		rb->null(rb->u, "forwarded");
		rb->null(rb->u, "arrived");
	}
	rb->null(rb->u, "sent");   /* one shape with the placed-nowhere kind (a bridge-port count has no upstream side) */ /*@ W1180 */
	if (e && e->based) {
		rb->u32(rb->u, "since_s", e->since_s);
		rb->u32(rb->u, "checked_s", e->checked_s);
	} else {
		rb->null(rb->u, "since_s");
		rb->null(rb->u, "checked_s");
	}
	if (mc_counted(s))
		rb->u32(rb->u, "channels", mc_channels());
	else
		rb->null(rb->u, "channels");
	rb->table_close(rb->u);
}

/*@ a provisioned rate pair or null: cir / pir AS THE OLT SENT THEM (ME 280 attrs 1 / 2, no unit: the map's ONE td_unit says the
 * unit they are read in — W1457 UC) and pir_kbps, the limit as programmed in kbit/s (0 = no limit sent) */
static void rate_json(const struct omcid_rb_ops *rb, const char *name, bool has, const struct omcid_pl_rate *r)
{
	if (!has) {
		rb->null(rb->u, name);
		return;
	}
	rb->table_open(rb->u, name);
	rb->u32(rb->u, "cir", r->cir);
	rb->u32(rb->u, "pir", r->pir);
	rb->u32(rb->u, "pir_kbps", omcid_td_kbit(r->pir, omcid_td_unit_now()->kbit));
	rb->table_close(rb->u);
}

/* one GEM port of a service as the OLT provisioned it */ /*@ W979 */
static void gem_json(const struct omcid_rb_ops *rb, const struct omcid_pl_gem *g)
{
	static const char *const dir[4] = { NULL, "up", "down", "both" };
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "id", g->id);
	rb->u32(rb->u, "ctp", g->ctp);
	if (g->dir >= 1 && g->dir <= 3)
		rb->str(rb->u, "direction", dir[g->dir]);
	else
		rb->null(rb->u, "direction");
	if (g->has_tcont) {
		rb->table_open(rb->u, "tcont");
		rb->u32(rb->u, "inst", g->tcont);
		if (g->has_alloc)
			rb->u32(rb->u, "alloc_id", g->alloc);
		else
			rb->null(rb->u, "alloc_id");
		if (g->tcont_olt >= 0)   /*@ W1440 S4c (D12): bound by the model's QoS presentation — the OLT's id beside the module's */
			rb->u32(rb->u, "olt_inst", (u32)g->tcont_olt);
		else
			rb->null(rb->u, "olt_inst");
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "tcont");
	}
	/* the mapper's p-bits that select it; [] = the service has no 802.1p mapper (a mapper's GEM port has at least one) */
	rb->array_open(rb->u, "pbits");
	for (u8 p = 0; g->has_pbits && p < 8; p++)
		if (g->pbits & (1u << p))
			rb->u32(rb->u, NULL, p);
	rb->array_close(rb->u);
	if (g->has_queue) {
		rb->table_open(rb->u, "queue");
		rb->u32(rb->u, "inst", g->queue);
		rb->u32(rb->u, "priority", g->q_prio);
		rb->u32(rb->u, "weight", g->q_weight);
		if (g->q_policy == 1 || g->q_policy == 2)
			rb->str(rb->u, "policy", g->q_policy == 1 ? "strict" : "weighted");
		else
			rb->null(rb->u, "policy");
		if (g->queue_olt >= 0)
			rb->u32(rb->u, "olt_inst", (u32)g->queue_olt);
		else
			rb->null(rb->u, "olt_inst");
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "queue");
	}
	rate_json(rb, "rate_up", g->has_up, &g->up);
	rate_json(rb, "rate_down", g->has_down, &g->down);
	rb->table_close(rb->u);
}

/* conflicts[].source, indexed by OMCID_PL_BY_* (omcid_place.h) */
static const char *const CONF_BY[] = { [OMCID_PL_BY_OLT] = "olt", [OMCID_PL_BY_OWNER] = "owner", [OMCID_PL_BY_MODULE] = "module" };

static void map_json(const struct omcid_rb_ops *rb)
{
	const struct omcid_pl_map *m = omcid_place_map();
	char id[24];
	rb->str(rb->u, "tool", "service_map");
	rb->u32(rb->u, "v", 1);
	if (g_pid)
		rb->u32(rb->u, "pid", g_pid);
	else
		rb->null(rb->u, "pid");
	if (!m->compiled) {
		rb->null(rb->u, "mib_gen");
		rb->null(rb->u, "compiled_ms");
	} else {
		rb->u32(rb->u, "mib_gen", m->mib_gen);
		rb->u32(rb->u, "compiled_ms", m->compiled_ms);
	}
	if (m->compiled && m->has_p) {
		static const char *const src[4] = { NULL, "plan", "routed", "module" };
		rb->table_open(rb->u, "router_point");
		rb->u32(rb->u, "class", m->p_cls);
		rb->u32(rb->u, "inst", m->p_inst);
		/* how it was chosen */ /*@ TASKS #696; STATUS_SCHEMA.md §39 */
		if (m->p_src >= 1 && m->p_src <= 3)
			rb->str(rb->u, "source", src[m->p_src]);
		else
			rb->null(rb->u, "source");
		rb->boolean(rb->u, "held", m->p_held);
		omcid_rb_kstr(rb, "why", m->p_why);
		rb->array_open(rb->u, "plan");
		for (u32 i = 0; i < m->nplan; i++) {
			const struct omcid_pl_plan *p = &m->plan[i];
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "port", p->port);
			rb->u32(rb->u, "bridge", p->bridge);
			rb->u32(rb->u, "class", p->cls);
			rb->u32(rb->u, "inst", p->inst);
			rb->boolean(rb->u, "present", p->present);
			rb->u32(rb->u, "services", p->services);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "router_point");
	}
	if (m->compiled && m->has_lan) {
		char r[4];
		snprintf(r, sizeof r, "R%u", (unsigned)m->lan_rule);
		rb->table_open(rb->u, "lan");
		rb->u32(rb->u, "bridge", m->lan_bridge);
		rb->u32(rb->u, "port", m->lan_port);
		rb->str(rb->u, "rule", r);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "lan");
	}
	untagged_json(rb, m);   /*@ W1090 (TASKS #692) */
	if (m->compiled && m->dbl)   /*@ W1451 QQ2: the router's double-tagged frames no row names (omcid_place.h map.dbl) */
		rb->str(rb->u, "double_tagged", m->dbl);
	else
		rb->null(rb->u, "double_tagged");
	check_json(rb, m);
	omcid_present_not_run_render(rb);   /*@ W1440 S4c: "configured, not run as asked" (W1439 FHB: and the engine's own carries) */
	omcid_td_unit_render(rb, "td_unit");   /*@ W1457 UC: the unit the OLT's limits are read in, who chose it, why */
	rb->array_open(rb->u, "services");
	for (u32 i = 0; m->compiled && i < m->nsvc; i++) {
		const struct omcid_pl_svc *s = &m->svc[i];
		rb->table_open(rb->u, NULL);
		/* a multicast GEM IW TP on no bridge is its own service, named by its ME 281 */ /*@ W995 (G1) */
		/* an RF video UNI the OLT set up is one too, named by its ME 82 (no bridge, no ANI side) */ /*@ W1090 (TASKS #700) */
		/*@ W1439 FHB (P4): so is a unicast GEM IW TP on no bridge or one the default policy stored (tp:, its ME 266), and a stored
		 * GEM port network CTP no TP names (ctp:, its ME 268) */
		snprintf(id, sizeof id, s->video ? "video:0x%04x" : !s->unbridged ? "bp:0x%04x" : s->mc ? "mc:0x%04x" :
			 s->tp_cls == 268 ? "ctp:0x%04x" : "tp:0x%04x", (unsigned)(s->video || s->unbridged ? s->tp_inst : s->me47));
		rb->str(rb->u, "id", id);
		if (s->unbridged || s->video)
			rb->null(rb->u, "bridge");
		else
			rb->u32(rb->u, "bridge", s->bridge);
		if (s->video) {
			rb->null(rb->u, "ani");
		} else {
			rb->table_open(rb->u, "ani");
			if (s->unbridged) {
				rb->null(rb->u, "me47");
				rb->null(rb->u, "port_num");
			} else {
				rb->u32(rb->u, "me47", s->me47);
				rb->u32(rb->u, "port_num", s->port_num);
			}
			rb->u32(rb->u, "class", s->tp_cls);
			rb->u32(rb->u, "inst", s->tp_inst);
			rb->table_close(rb->u);
		}
		rb->array_open(rb->u, "gems");
		for (u8 k = 0; k < s->ngem; k++)
			rb->u32(rb->u, NULL, s->gem[k].id);
		rb->array_close(rb->u);
		rb->array_open(rb->u, "gem_ports");
		for (u8 k = 0; k < s->ngem; k++)
			gem_json(rb, &s->gem[k]);
		rb->array_close(rb->u);
		rb->boolean(rb->u, "mc", s->mc);
		rb->array_open(rb->u, "us");
		for (u8 k = 0; k < s->nus; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "router_vid", s->us[k].router_vid);
			vid_json(rb, "olt_vid", s->us[k].olt_vid);
			if (s->us[k].pcp >= 0)
				rb->u32(rb->u, "pcp", (u32)s->us[k].pcp);
			else
				rb->null(rb->u, "pcp");
			if (s->us[k].ety)   /* only when the row filters on an Ethertype */ /*@ W998 (G10) */
				ety_json(rb, s->us[k].ety);
			if (s->us[k].rpcp >= 0)   /* only when the row keys on the router's priority */ /*@ W1090 */
				rb->u32(rb->u, "router_pcp", (u32)s->us[k].rpcp);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->array_open(rb->u, "ds");
		for (u8 k = 0; k < s->nds; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "olt_vid", s->ds[k].olt_vid);
			vid_json(rb, "router_vid", s->ds[k].router_vid);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->array_open(rb->u, "stacked");   /*@ W1451 QQ2: its two-tag forms (omcid_place.h struct omcid_pl_stk) */
		for (u8 k = 0; k < s->nstk; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "router_outer", s->stk[k].router_outer);
			vid_json(rb, "olt_outer", s->stk[k].olt_outer);
			vid_json(rb, "inner", s->stk[k].inner);
			if (s->stk[k].tpid >= 0)
				rb->u32(rb->u, "tpid", (u32)s->stk[k].tpid);
			else
				rb->null(rb->u, "tpid");
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->str(rb->u, "role", s->role);
		rb->str(rb->u, "delivered", s->delivered);
		omcid_rb_kstr(rb, "why", s->why);
		rb->array_open(rb->u, "rules");
		for (u8 r = 0; r < 9; r++)
			if (s->rules & (1u << r)) {
				char rn[4];
				snprintf(rn, sizeof rn, "R%u", (unsigned)(r + 1u));
				rb->str(rb->u, NULL, rn);
			}
		rb->array_close(rb->u);
		rb->boolean(rb->u, "absent_uni", s->absent_uni);   /*@ W995 (G3) */
		igmp_json(rb, s);                                 /*@ W995 (G1) */
		traffic_json(rb, s);                              /*@ TASKS #727 (W1136) */
		/* the three columns — the OLT's plan, the decision, what the router gets */ /*@ TASKS #700 (W1090) */
		rb->boolean(rb->u, "stored", s->stored);
		plan_json(rb, s);
		if (s->decision)
			rb->str(rb->u, "decision", s->decision);
		else
			rb->null(rb->u, "decision");
		if (s->reason)
			rb->str(rb->u, "reason", s->reason);
		else
			rb->null(rb->u, "reason");
		rb->str(rb->u, "purpose", s->purpose ? s->purpose : "unknown");
		if (s->purpose_src)
			rb->str(rb->u, "purpose_src", s->purpose_src);
		else
			rb->null(rb->u, "purpose_src");
		router_json(rb, s);
		delivery_json(rb, s);   /*@ TASKS #717 (W1123) */
		host_json(rb, s);
		gap_json(rb, s);        /*@ TASKS #878 item 1 (W1460 H1): the mapper's p-bit gap, null when none */
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* the T-CONTs with an Alloc-ID outside every service (and the GEM ports on them, outside every service too) */
	rb->array_open(rb->u, "tconts");
	for (u32 i = 0; m->compiled && i < m->ntc; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "inst", m->tc[i].inst);
		rb->u32(rb->u, "alloc_id", m->tc[i].alloc);
		rb->array_open(rb->u, "gems");
		for (u8 k = 0; k < m->tc[i].ngem; k++)
			rb->u32(rb->u, NULL, m->tc[i].gems[k]);
		rb->array_close(rb->u);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* the local intent and whether each part was placed */
	rb->table_open(rb->u, "local");
	if (m->compiled && m->intent.has_untag) {
		rb->table_open(rb->u, "untag");
		rb->str(rb->u, "router_vid", "untagged");
		if (m->intent.untag.to_pcp == 15)
			rb->str(rb->u, "olt_vid", "untagged");
		else
			rb->u32(rb->u, "olt_vid", m->intent.untag.to_vid);
		rb->boolean(rb->u, "placed", m->untag_placed);
		local_st_json(rb, &m->untag_st);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "untag");
	}
	rb->array_open(rb->u, "tvlan");
	for (u32 i = 0; m->compiled && i < m->intent.n_tr; i++) {
		const struct omcid_vid_map *t = &m->intent.tr[i];
		rb->table_open(rb->u, NULL);
		if (omcid_vid_map_off(t))
			rb->str(rb->u, "router_vid", "none");   /* "x:V", not delivered */ /*@ W1437 */
		else
			rb->u32(rb->u, "router_vid", t->from_vid);
		if (omcid_vid_map_stacked(t))   /*@ W1451 QQ3: "S.V:V", the owner's outer tag S over router_vid */
			rb->u32(rb->u, "router_outer", t->outer);
		else
			rb->null(rb->u, "router_outer");
		if (t->from_pcp >= 0)
			rb->u32(rb->u, "router_pcp", (u32)t->from_pcp);
		else
			rb->null(rb->u, "router_pcp");
		/* "R:S.R": the operator's frame is [S, R] — olt_vid its inner tag R, olt_outer S (null for every other pair) */
		if (t->to_pcp == 15)
			rb->str(rb->u, "olt_vid", "untagged");
		else
			rb->u32(rb->u, "olt_vid", omcid_vid_map_nested(t) ? t->from_vid : t->to_vid);
		if (t->to_pcp >= 0 && t->to_pcp < 8)
			rb->u32(rb->u, "olt_pcp", (u32)t->to_pcp);
		else
			rb->null(rb->u, "olt_pcp");
		rb->boolean(rb->u, "placed", (m->tr_placed >> i) & 1u);
		if (i < OMCID_INTENT_TR_MAX)
			local_st_json(rb, &m->tr_st[i]);
		if (omcid_vid_map_nested(t))   /*@ W1451 R5 */
			rb->u32(rb->u, "olt_outer", t->to_vid);
		else
			rb->null(rb->u, "olt_outer");
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* gpon.onu.mcast_vlan (#CLONE-DELTA(owner multicast VLAN)): the VID the router gets multicast on, optional 802.1p PCP,
	 * the operator's VID it is for (null = every one), and whether a subscriber or PRX300 bridge carries it */
	if (m->compiled && m->intent.mc_router_vid) {
		rb->table_open(rb->u, "mcast");
		rb->u32(rb->u, "router_vid", m->intent.mc_router_vid);
		if (m->intent.mc_router_pcp >= 0)
			rb->u32(rb->u, "router_pcp", (u32)m->intent.mc_router_pcp);
		else
			rb->null(rb->u, "router_pcp");
		if (m->intent.mc_olt_vid)
			rb->u32(rb->u, "olt_vid", m->intent.mc_olt_vid);
		else
			rb->null(rb->u, "olt_vid");
		rb->boolean(rb->u, "placed", m->mc_owner_placed);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "mcast");
	}
	if (m->compiled && m->intent.mc_igmp_ver)
		rb->u32(rb->u, "igmp_version", m->intent.mc_igmp_ver);
	if (m->compiled && m->intent.mgmt_vid)
		rb->u32(rb->u, "mgmt_vid", m->intent.mgmt_vid);
	else
		rb->null(rb->u, "mgmt_vid");
	if (m->compiled && m->mgmt_delivered >= 0)
		rb->boolean(rb->u, "mgmt_delivered", m->mgmt_delivered > 0);
	else
		rb->null(rb->u, "mgmt_delivered");
	/* the management VLAN in force (its IP-host port, ext-VLAN and row as the handlers hold them) and where it stands */ /*@ W1010 */
	if (m->compiled && m->intent.mgmt_vid) {
		rb->boolean(rb->u, "mgmt_placed", m->mgmt_placed);
		omcid_rb_kstr(rb, "mgmt_why", m->mgmt_st.why);
		if (m->mgmt_st.why[0] && m->mgmt_st.reason)
			rb->str(rb->u, "mgmt_reason", m->mgmt_st.reason);
		else
			rb->null(rb->u, "mgmt_reason");
	} else {
		rb->null(rb->u, "mgmt_placed");
		rb->null(rb->u, "mgmt_why");
		rb->null(rb->u, "mgmt_reason");
	}
	/* the owner's TV delivery (gpon.onu.mc_vlan) — ONLY while the option is set (absent otherwise: an unset
	 * choice leaves every earlier document as it was) */ /*@ TASKS #740 (W1160) */
	if (m->compiled && m->intent.has_mc) {
		rb->table_open(rb->u, "tv");
		if (m->intent.mc_off)
			rb->str(rb->u, "router_vid", "none");   /* "x", the TV not delivered */ /*@ W1437 */
		else if (m->intent.mc_untag)
			rb->str(rb->u, "router_vid", "untagged");
		else
			rb->u32(rb->u, "router_vid", m->intent.mc_vid);
		rb->boolean(rb->u, "placed", m->tv_placed || m->tv_off);
		if (m->tv_placed)
			vid_json(rb, "join_vid", m->tv_join);
		else
			rb->null(rb->u, "join_vid");
		local_st_json(rb, &m->tv_st);
		rb->table_close(rb->u);
	}
	/* what of the option texts was not used (a refused text, a 17th translation pair) */ /*@ W1010 */
	rb->array_open(rb->u, "refused");
	for (u32 i = 0; m->compiled && i < m->intent.n_ref && i < OMCID_INTENT_REF_MAX; i++) {
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "option", m->intent.ref[i].opt);
		omcid_rb_kstr(rb, "text", m->intent.ref[i].text);
		omcid_rb_kstr(rb, "why", m->intent.ref[i].why);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	rb->array_open(rb->u, "overlay");
	for (u32 i = 0; m->compiled && i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		char r[4];
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "op", e->op == OMCID_OV_ATTR ? "attr" : e->op == OMCID_OV_ROW ? "row" : "local");
		rb->u32(rb->u, "class", e->cls);
		rb->u32(rb->u, "inst", e->inst);
		if (e->op == OMCID_OV_LOCAL)
			rb->null(rb->u, "attr");
		else
			rb->u32(rb->u, "attr", e->attr);
		snprintf(r, sizeof r, "R%u", (unsigned)e->rule);
		rb->str(rb->u, "rule", r);
		omcid_rb_kstr(rb, "note", e->note);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "conflicts");
	for (u32 i = 0; m->compiled && i < m->nconf; i++) {
		char r[4];
		rb->table_open(rb->u, NULL);
		snprintf(r, sizeof r, "R%u", (unsigned)m->conf[i].rule);
		if (m->conf[i].rule)
			rb->str(rb->u, "rule", r);
		else
			rb->null(rb->u, "rule");
		if (m->conf[i].src < ARRAY_LEN(CONF_BY))   /* who set it (out of range: null, which the schema refuses) */ /*@ TASKS #787 */
			rb->str(rb->u, "source", CONF_BY[m->conf[i].src]);
		else
			rb->null(rb->u, "source");
		rb->str(rb->u, "text", m->conf[i].text);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "unknown");
	for (u32 i = 0; m->compiled && i < m->nunk; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", m->unk[i].cls);
		rb->u32(rb->u, "inst", m->unk[i].inst);
		rb->str(rb->u, "field", m->unk[i].field);
		rb->u32(rb->u, "raw", m->unk[i].raw);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* (the header's time LAST, as an envelope's: before the first compile null) */
	if (m->compiled)
		rb->u32(rb->u, "updated_s", g_updated_s);
	else
		rb->null(rb->u, "updated_s");
}

void omcid_svc_ubus(const struct omcid_rb_ops *rb)
{
	map_json(rb);
}

/* the document as one JSON object (the file, the tests) into buf: its length, 0 = it did not fit */
u32 omcid_svc_doc(char *buf, u32 cap)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, buf, cap);
	sb_putc(&sb, '{');
	map_json(omcid_rbjson_init(&j, &sb, false));
	sb_puts(&sb, "}\n");
	return sb.overflow ? 0u : sb.len;
}

/* the document's last write failed (the file holds an older state): the tick writes it again, at most once a second */
static bool g_doc_due;
static u32 g_doc_try_s;                 /* the second of the last write (omcid_oltreq_mono) */

void omcid_svc_doc_at(const char *path) { g_doc = path; }

/*@ the document after a compile. One larger than the buffer (OMCID_SVC_DOC_CAP holds the model's every bound filled: test
 * t_svc_doc_bound) is not written, and the previous one goes with a line in the log — a reader must never take an older
 * compile's map for the current one (W1030 F6: it stayed, unsaid) */
static void doc_write(void)
{
#if defined(__mips__)
	static char buf[OMCID_SVC_DOC_CAP];
	u32 n;
	if (!g_doc)
		return;
	n = omcid_svc_doc(buf, OMCID_SVC_DOC_CAP);
	g_doc_try_s = omcid_oltreq_mono();
	g_doc_due = false;
	if (n) {
		g_doc_due = omng_status_write(g_doc, buf, n) != 0;
	} else {
		(void)unlink(g_doc);
		slog(LOG_ERR, "[omcid] the Service Map is larger than %u bytes: not written, %s removed", (unsigned)sizeof buf, g_doc);
	}
#endif
}

#if defined(__mips__)
static void prx300_svc_rule_push(struct prx300_svc_rule *rules, u32 *nr, u32 cap,
				 u16 gid, u16 alloc_id, s32 rvid, s32 ovid, s8 rpcp, s8 opcp, bool mc)
{
	if (rvid == OMCID_PL_VID_NULL || ovid == OMCID_PL_VID_NULL)
		return;
	for (u32 k = 0; k < *nr; k++) {
		if (rules[k].gem_id == gid &&
		    rules[k].router_vid == rvid &&
		    rules[k].olt_vid == ovid &&
		    rules[k].mc == mc) {
			if (rules[k].router_pcp < 0 && rpcp >= 0)
				rules[k].router_pcp = rpcp;
			if (rules[k].olt_pcp < 0 && opcp >= 0)
				rules[k].olt_pcp = opcp;
			return;
		}
	}
	if (*nr < cap) {
		rules[*nr].gem_id = gid;
		rules[*nr].alloc_id = alloc_id;
		rules[*nr].router_vid = rvid;
		rules[*nr].olt_vid = ovid;
		rules[*nr].router_pcp = rpcp;
		rules[*nr].olt_pcp = opcp;
		rules[*nr].mc = mc;
		(*nr)++;
	}
}

static void prx300_push_service_map(void)
{
	const struct omcid_pl_map *m;
	struct prx300_svc_rule rules[32];
	u32 nr = 0u;
	u16 mgmt_gem_id = 0u;
	s32 mgmt_vid = 0;
	s32 mgmt_rvid = 0;

	if (!prx300_is_active())
		return;
	m = omcid_place_map();
	if (!m || !m->compiled)
		return;

	if (m->intent.mgmt_vid >= 1u && m->intent.mgmt_vid <= 4094u) {
		for (u32 i = 0; i < m->nsvc && mgmt_gem_id == 0u; i++) {
			const struct omcid_pl_svc *s = &m->svc[i];
			if (s->video || s->absent_uni || !s->ngem || s->mc || s->gem[0].id == 0u)
				continue;
			for (u32 k = 0; k < s->plan.nvids && k < 12u; k++) {
				if (s->plan.vids[k] == m->intent.mgmt_vid) {
					mgmt_gem_id = s->gem[0].id;
					break;
				}
			}
			for (u32 j = 0; j < s->nds && mgmt_gem_id == 0u; j++) {
				if (s->ds[j].olt_vid == (s32)m->intent.mgmt_vid)
					mgmt_gem_id = s->gem[0].id;
			}
			for (u32 j = 0; j < s->nus && mgmt_gem_id == 0u; j++) {
				if (s->us[j].olt_vid == (s32)m->intent.mgmt_vid)
					mgmt_gem_id = s->gem[0].id;
			}
		}
		if (mgmt_gem_id == 0u) {
			for (u32 i = 0; i < m->nsvc; i++) {
				const struct omcid_pl_svc *s = &m->svc[i];
				if (s->video || s->absent_uni || !s->ngem || s->mc || s->gem[0].id == 0u)
					continue;
				if (s->plan.any) {
					mgmt_gem_id = s->gem[0].id;
					break;
				}
			}
		}
		if (mgmt_gem_id != 0u)
			mgmt_vid = (s32)m->intent.mgmt_vid;
	} else if (m->intent.mgmt_vid == 0u) {
		for (u32 i = 0; i < m->nsvc; i++) {
			const struct omcid_pl_svc *s = &m->svc[i];
			if (s->video || s->absent_uni || s->mc || !s->ngem || s->gem[0].id == 0u)
				continue;
			if (s->host.has && s->host.kept != NULL && s->plan.nvids > 0u) {
				mgmt_gem_id = s->gem[0].id;
				mgmt_vid = (s32)s->plan.vids[0];
				break;
			}
		}
	}

	for (u32 i = 0; i < m->nsvc; i++) {
		const struct omcid_pl_svc *s = &m->svc[i];
		if (s->video || s->absent_uni || !s->ngem)
			continue;
		for (u32 g = 0; g < s->ngem; g++) {
			u16 gid = s->gem[g].id;
			u16 alloc_id = s->gem[g].has_alloc ? s->gem[g].alloc : 0;
			if (gid == 0u)
				continue;
			if (s->nds > 0u) {
				for (u32 j = 0; j < s->nds; j++) {
					s8 rpcp = (s->ds[j].pcp >= 0 && s->ds[j].pcp <= 7) ? s->ds[j].pcp : -1;
					s8 opcp = -1;
					if (mgmt_gem_id != 0u && gid == mgmt_gem_id &&
					    s->ds[j].olt_vid == mgmt_vid) {
						if (s->ds[j].router_vid >= 1 && s->ds[j].router_vid <= 4094 &&
						    (mgmt_rvid == 0 || s->ds[j].router_vid != mgmt_vid))
							mgmt_rvid = s->ds[j].router_vid;
						continue;
					}
					if (!s->mc) {
						for (u32 k = 0; k < s->nus; k++) {
							if (s->us[k].router_vid == s->ds[j].router_vid &&
							    s->us[k].olt_vid == s->ds[j].olt_vid &&
							    s->us[k].pcp >= 0 && s->us[k].pcp <= 7) {
								opcp = s->us[k].pcp;
								break;
							}
						}
						for (u32 t = 0; t < m->intent.n_tr; t++) {
							const struct omcid_vid_map *tm = &m->intent.tr[t];
							if ((s32)tm->from_vid == s->ds[j].router_vid &&
							    (s32)tm->to_vid == s->ds[j].olt_vid) {
								if (rpcp < 0 && tm->from_pcp >= 0 && tm->from_pcp <= 7)
									rpcp = tm->from_pcp;
								if (opcp < 0 && tm->to_pcp >= 0 && tm->to_pcp <= 7)
									opcp = tm->to_pcp;
							}
						}
					}
					prx300_svc_rule_push(rules, &nr, 32u, gid, alloc_id,
							     s->ds[j].router_vid, s->ds[j].olt_vid,
							     rpcp, opcp, s->mc);
				}
			} else if (s->nus > 0u) {
				s8 opcp = (s->us[0].pcp >= 0 && s->us[0].pcp <= 7) ? s->us[0].pcp : -1;
				if (mgmt_gem_id != 0u && gid == mgmt_gem_id &&
				    s->us[0].olt_vid == mgmt_vid) {
					if (s->us[0].router_vid >= 1 && s->us[0].router_vid <= 4094 &&
					    (mgmt_rvid == 0 || s->us[0].router_vid != mgmt_vid))
						mgmt_rvid = s->us[0].router_vid;
					continue;
				}
				prx300_svc_rule_push(rules, &nr, 32u, gid, alloc_id,
						     s->us[0].router_vid, s->us[0].olt_vid,
						     -1, opcp, s->mc);
			}
		}
	}
	/* Drop any untranslated identity rule (router_vid == olt_vid) when an explicit
	 * translation rule (router_vid != olt_vid) exists for the same (mc, gem_id, olt_vid),
	 * avoiding orphan swv<olt_vid> bridges and gem<id>.<olt_vid> port bounces. */
	{
		u32 keep = 0u;
		for (u32 i = 0u; i < nr; i++) {
			bool shadowed = false;
			if (rules[i].router_vid == rules[i].olt_vid &&
			    rules[i].olt_vid >= 1 && rules[i].olt_vid <= 4094) {
				for (u32 j = 0u; j < nr; j++) {
					if (j != i &&
					    rules[j].mc == rules[i].mc &&
					    rules[j].gem_id == rules[i].gem_id &&
					    rules[j].olt_vid == rules[i].olt_vid &&
					    rules[j].router_vid != rules[j].olt_vid) {
						shadowed = true;
						break;
					}
				}
			}
			if (!shadowed)
				rules[keep++] = rules[i];
		}
		nr = keep;
	}
	/* Ensure all N:1 tvlan pairs (multiple router VIDs -> same OLT VID) are pushed for PRX300 shared-VLAN bridging */
	bool nto1_en = (m->intent.nto1_vlan == 1u);
	if (m->intent.nto1_vlan == 2u) {
		for (u32 t1 = 0; t1 < m->intent.n_tr && !nto1_en; t1++) {
			if (m->intent.tr[t1].to_pcp == 15) continue;
			for (u32 t2 = t1 + 1u; t2 < m->intent.n_tr; t2++) {
				if (m->intent.tr[t2].to_pcp != 15 &&
				    m->intent.tr[t1].to_vid == m->intent.tr[t2].to_vid &&
				    m->intent.tr[t1].from_vid != m->intent.tr[t2].from_vid) {
					nto1_en = true;
					break;
				}
			}
		}
	}
	if (nto1_en) {
		u32 base_nr = nr;
		for (u32 t = 0; t < m->intent.n_tr; t++) {
			const struct omcid_vid_map *tm = &m->intent.tr[t];
			if (tm->to_pcp == 15 || tm->from_vid < 1u || tm->to_vid < 1u)
				continue;
			for (u32 r = 0; r < base_nr; r++) {
				if (!rules[r].mc && rules[r].olt_vid == (s32)tm->to_vid) {
					s8 rp = (tm->from_pcp >= 0 && tm->from_pcp <= 7) ? tm->from_pcp : -1;
					s8 op = (tm->to_pcp >= 0 && tm->to_pcp <= 7) ? tm->to_pcp : -1;
					prx300_svc_rule_push(rules, &nr, 32u, rules[r].gem_id, rules[r].alloc_id,
							     (s32)tm->from_vid, (s32)tm->to_vid,
							     rp, op, false);
				}
			}
		}
	}
	prx300_mgmt_prepare(mgmt_gem_id, mgmt_vid, mgmt_rvid);
	prx300_igmp_ver_set(m->intent.mc_igmp_ver);
	prx300_nto1_mode_set(nto1_en);
	prx300_svc_sync(rules, nr);
	if (nr)
		g_saturn_starting = false;
	prx300_mgmt_sync(mgmt_gem_id, mgmt_vid, mgmt_rvid);
}
#endif

static int compile(struct omci_ctx *ctx, u32 now_ms)
{
	int rc = omcid_place_compile(ctx, &g_intent, now_ms);
	g_updated_s = omcid_oltreq_mono();
	doc_write();
#if defined(__mips__)
	prx300_push_service_map();
#endif
	return rc;
}

/* do two intents differ in what the router's frames meet (uvlan, tvlan, mgmt_vlan)? */ /*@ W1090 */
static bool router_side_differs(const struct omcid_intent *a, const struct omcid_intent *b)
{
	if (a->has_untag != b->has_untag || a->n_tr != b->n_tr || a->mgmt_vid != b->mgmt_vid)
		return true;
	if (a->has_untag && memcmp(&a->untag, &b->untag, sizeof a->untag))
		return true;
	return a->n_tr && memcmp(a->tr, b->tr, a->n_tr * sizeof a->tr[0]);
}

/* the service-level check armed now (omcid_untag.h: it watches whether the router's own DHCP / PPPoE requests get answered; it
 * OBSERVES only — nothing is reverted, no answer to the OLT changes) */
static void check_arm(u32 now_ms, u8 by)
{
	omcid_ut_check_arm(now_ms);
	g_check_since_s = omcid_oltreq_mono();   /*@ (a reader matches it to ITS moment: the agent's apply time) */
	g_check_by = by;
}

int omcid_svc_intent_set(struct omci_ctx *ctx, const struct omcid_intent *in)
{
	struct omcid_intent prev = g_intent;
	u32 now = ctx && ctx->run.now_ms ? (u32)ctx->run.now_ms() : 0u;
	if (in) {
		g_intent = *in;
	} else {
		memset(&g_intent, 0, sizeof g_intent);
		g_intent.mc_router_pcp = -1;
	}
	/*@ the service-level check is armed at the START (W1440 TI, LT §6.2: a boot is a moment a line can come up registered and
	 * without service — until then it armed only on the change below, and read `off` through a whole failed trial) and when a
	 * router-side setting changed after it (W1090: a reload by LuCI, the agent, the assistant); omcid_svc_line_restarted arms it
	 * after every re-registration */
	if (!g_started)
		check_arm(now, SVC_ARM_START);
	else if (router_side_differs(&prev, &g_intent))
		check_arm(now, SVC_ARM_ROUTER);
	g_started = true;
	/* gpon.onu.mcast_vlan / igmp_version: the multicast VLAN and IGMP version per subscriber port (omcid_me_mcast.c) */
	omci_mcast_owner_vlan_set(ctx, ctx ? ctx->mib : NULL, g_intent.mc_router_vid, g_intent.mc_router_pcp, g_intent.mc_olt_vid);
	omci_mcast_owner_igmp_ver_set(g_intent.mc_igmp_ver);
	if (!ctx || !ctx->mib)
		return 0;
	g_dirty = false;
	return compile(ctx, now) < 0 ? -1 : 0;
}

/*@ W1440 TI: an in-process re-registration ran — every change of what the OLT sees (the identity, the model, the stack) goes
 * through one, and the one after an OLT Activate stands in for the vendor's reboot: the line comes up again, registered or not,
 * with service or not. The check is armed (observing only); the reload's omcid_svc_intent_set that follows re-arms it as a
 * router-side change when one came with it */
void omcid_svc_line_restarted(struct omci_ctx *ctx)
{
#if defined(__mips__)
	g_saturn_starting = saturn_is_active();
#endif
	check_arm(ctx && ctx->run.now_ms ? (u32)ctx->run.now_ms() : 0u, SVC_ARM_REREG);
}

/* read each counted multicast service's bridge-port totals (every SVC_MC_READ_MS, after the first compile)
 * -> true when what the document shows changed enough to write it again: a state at once, the counts / channels at most once
 * a minute. A new MIB generation starts every service over (its bridge ports were made again); a service no longer in the map
 * is forgotten. A total that went DOWN (its port made again inside a generation) is a new baseline; SEEN stays. */ /*@ TASKS #727 (W1136) */
static bool mc_poll(struct omci_ctx *ctx, u32 now_ms)
{
	const struct omcid_pl_map *m = omcid_place_map();
	bool state_moved = false, shown_moved;
	u32 chan;
	if (!m->compiled)
		return false;
	if (g_mc_read && (u32)(now_ms - g_mc_last_read) < SVC_MC_READ_MS)
		return false;
	if (!g_mc_has_gen || g_mc_gen != m->mib_gen) {
		memset(g_mc, 0, sizeof g_mc);
		g_mc_has_gen = true;
		g_mc_gen = m->mib_gen;
	}
	for (u32 i = 0; i < SVC_MC_MAX; i++) {   /* forget a service the map no longer has */
		bool in = false;
		for (u32 k = 0; g_mc[i].used && k < m->nsvc && !in; k++)
			in = mc_counted(&m->svc[k]) && m->svc[k].me47 == g_mc[i].me47;
		if (g_mc[i].used && !in)
			memset(&g_mc[i], 0, sizeof g_mc[i]);
	}
	g_mc_read = true;
	g_mc_last_read = now_ms;
	for (u32 k = 0; k < m->nsvc; k++) {
		const struct omcid_pl_svc *s = &m->svc[k];
		struct svc_mc_ev *e;
		u64 good = 0, disc = 0;
		bool was_ok, was_seen;
		if (!mc_counted(s))
			continue;
		e = mc_ev_find(s->me47);
		for (u32 i = 0; !e && i < SVC_MC_MAX; i++)
			if (!g_mc[i].used) {
				e = &g_mc[i];
				e->used = true;
				e->me47 = s->me47;
				state_moved = true;   /* (not_read -> what the first read found, a refusal included) */
			}
		if (!e)
			continue;   /* more than SVC_MC_MAX multicast services: the rest stay unknown */
		was_ok = e->ok;
		was_seen = e->seen;
		e->ok = omci_api_mac_bridge_port_total_get(ctx, s->me47, &good, &disc) == 0;
		if (e->ok) {
			if (!e->based || good < e->base_good || disc < e->base_disc) {
				e->base_good = good;
				e->base_disc = disc;
				if (!e->based)
					e->since_s = omcid_oltreq_mono();
				e->based = true;
			}
			e->arr = good - e->base_good;   /* (two counters read at once by the driver: discards past the arrivals count as all) */
			e->fwd = e->arr - (disc - e->base_disc < e->arr ? disc - e->base_disc : e->arr);
			e->checked_s = omcid_oltreq_mono();
			if (e->fwd >= SVC_MC_SEEN_FRAMES)
				e->seen = true;
		}
		state_moved |= was_ok != e->ok || was_seen != e->seen;
	}
	chan = mc_channels();
	shown_moved = chan != g_mc_wchan;
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		shown_moved |= g_mc[i].used && (g_mc[i].fwd != g_mc[i].wfwd || g_mc[i].arr != g_mc[i].warr);
	if (!state_moved && (!shown_moved || (u32)(now_ms - g_mc_last_write) < SVC_MC_WRITE_MS))
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {
		g_mc[i].wfwd = g_mc[i].fwd;
		g_mc[i].warr = g_mc[i].arr;
	}
	g_mc_wchan = chan;
	g_mc_last_write = now_ms;
	return true;
}

/* read each placed-nowhere service's GEM-port totals (every SVC_MC_READ_MS; the first read of a MIB
 * generation at once, so the baseline is the compile's) -> true when the document must be written again: a state at once, the
 * counts at most once a minute. A new generation starts every service over; a service no longer counted is forgotten; a total
 * that went DOWN (a GEM port made again) is a new baseline, SEEN stays. Every GEM port must read: one that fails leaves the
 * service UNKNOWN (read_failed), never a partial sum */ /*@ W1180 (TASKS #754) */
static bool un_poll(struct omci_ctx *ctx, u32 now_ms)
{
	const struct omcid_pl_map *m = omcid_place_map();
	bool state_moved = false, shown_moved = false;
	if (!m->compiled)
		return false;
	if (!g_un_has_gen || g_un_gen != m->mib_gen) {
		memset(g_un, 0, sizeof g_un);
		g_un_has_gen = true;
		g_un_gen = m->mib_gen;
		g_un_read = false;
	}
	if (g_un_read && (u32)(now_ms - g_un_last_read) < SVC_MC_READ_MS)
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {   /* forget a service the map no longer counts */
		bool in = false;
		for (u32 k = 0; g_un[i].used && k < m->nsvc && !in; k++)
			in = un_counted(&m->svc[k]) && m->svc[k].me47 == g_un[i].me47;
		if (g_un[i].used && !in)
			memset(&g_un[i], 0, sizeof g_un[i]);
	}
	g_un_read = true;
	g_un_last_read = now_ms;
	for (u32 k = 0; k < m->nsvc; k++) {
		const struct omcid_pl_svc *s = &m->svc[k];
		struct svc_un_ev *e;
		u64 rx = 0, tx = 0;
		bool ok = true, was_ok, was_seen;
		if (!un_counted(s))
			continue;
		e = un_ev_find(s->me47);
		for (u32 i = 0; !e && i < SVC_MC_MAX; i++)
			if (!g_un[i].used) {
				e = &g_un[i];
				e->used = true;
				e->me47 = s->me47;
				state_moved = true;   /* (not_read -> what the first read found, a refusal included) */
			}
		if (!e)
			continue;   /* (more services than the map holds: cannot happen, SVC_MC_MAX = OMCID_PL_SVC_MAX) */
		for (u8 g = 0; ok && g < s->ngem; g++) {
			u32 gpix = 0;
			u64 r = 0, t = 0;
			ok = omci_pm_gemctp_gpix(ctx, s->gem[g].ctp, &gpix) == 0 && omci_api_gem_frames_total_get(ctx, gpix, &r, &t) == 0;
			rx += r;
			tx += t;
		}
		was_ok = e->ok;
		was_seen = e->seen;
		e->ok = ok;
		if (ok) {
			if (!e->based || rx < e->base_rx || tx < e->base_tx) {
				e->base_rx = rx;
				e->base_tx = tx;
				if (!e->based)
					e->since_s = omcid_oltreq_mono();
				e->based = true;
			}
			e->rx = rx - e->base_rx;
			e->tx = tx - e->base_tx;
			e->checked_s = omcid_oltreq_mono();
			if (e->rx || e->tx)
				e->seen = true;
		}
		state_moved |= was_ok != e->ok || was_seen != e->seen;
	}
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		shown_moved |= g_un[i].used && (g_un[i].rx != g_un[i].wrx || g_un[i].tx != g_un[i].wtx);
	if (!state_moved && (!shown_moved || (u32)(now_ms - g_un_last_write) < SVC_MC_WRITE_MS))
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {
		g_un[i].wrx = g_un[i].rx;
		g_un[i].wtx = g_un[i].tx;
	}
	g_un_last_write = now_ms;
	return true;
}

void omcid_svc_init(struct omci_ctx *ctx)
{
#if defined(__mips__)
	g_saturn_starting = saturn_is_active();
#endif
	memset(g_mc, 0, sizeof g_mc);
	g_mc_has_gen = g_mc_read = false;
	g_mc_gen = g_mc_last_read = g_mc_last_write = g_mc_wchan = 0;
	memset(g_un, 0, sizeof g_un);
	g_un_has_gen = g_un_read = false;
	g_un_gen = g_un_last_read = g_un_last_write = 0;
	memset(&g_intent, 0, sizeof g_intent);
	g_started = false;
	g_check_since_s = 0;
	g_check_by = SVC_ARM_NONE;
	omcid_ut_reset();
	omcid_overlay_clear();
	omcid_place_reset();
	omcid_place_forget();
	g_frames = g_seen = g_quiet_since = 0;
	g_writes = g_wseen = g_write_since = 0;
	g_dirty = false;
	g_has_gen = ctx && ctx->mib;
	g_gen = g_has_gen ? ctx->mib->gen : 0;
	g_mc_mib = ctx ? ctx->mib : NULL;
}

void omcid_svc_olt_frame(u16 cls, u8 action)
{
	g_frames++;
	if (action == OMCI_ACT_MIB_RESET ||
	    ((action == OMCI_ACT_CREATE || action == OMCI_ACT_DELETE || action == OMCI_ACT_SET ||
	      action == OMCI_ACT_SET_TABLE) && placement_class(cls))) {
		g_dirty = true;
		g_writes++;
	}
}

/* Only shorten the initial placement debounce. A stream of reads must not
 * defer it indefinitely. No polls are added once the first map is installed. */
u32 omcid_svc_wait_ms(u32 now_ms)
{
	u32 quiet = now_ms - g_quiet_since, writes = now_ms - g_write_since;
	u32 q = g_saturn_starting ? 300u : SVC_QUIET_MS;
	u32 w = g_saturn_starting ? 750u : SVC_READS_MS;
	if (!g_dirty)
		return ~0u;
	if (quiet >= q || writes >= w)
		return 0;
	return q - quiet < w - writes ? q - quiet : w - writes;
}

void omcid_svc_tick(struct omci_ctx *ctx, u32 now_ms)
{
	if (!ctx || !ctx->mib)
		return;
	g_mc_mib = ctx->mib;
	if (!g_has_gen || ctx->mib->gen != g_gen) {   /* the MIB was rebuilt: nothing of the overlay is left; compile again */
		g_has_gen = true;
		g_gen = ctx->mib->gen;
#if defined(__mips__)
		g_saturn_starting = saturn_is_active();
#endif
		omcid_overlay_clear();
		omcid_place_reset();
		omcid_place_forget();
		g_dirty = true;
		g_quiet_since = g_write_since = now_ms;
	}
	if (g_frames != g_seen) {
		g_seen = g_frames;
		g_quiet_since = now_ms;
	}
	if (g_writes != g_wseen) {
		g_wseen = g_writes;
		g_write_since = now_ms;
	}
	/* the router-frame observer's timers (omcid_untag.h): its published state moved -> the document again */ /*@ W1090 */
	if ((omcid_ut_tick(ctx, now_ms) & 2u) && !g_dirty)
		doc_write();
	/*@ TASKS #727 (W1136): the multicast services' frames (not while a compile is due: the map is about to change); W1180: and
	 * the frames on the GEM ports of the services placed nowhere (both polls run: `|`, not `||`) */
	if (!g_dirty && (mc_poll(ctx, now_ms) | un_poll(ctx, now_ms)))
		doc_write();
	if (g_doc_due && !g_dirty && omcid_oltreq_mono() != g_doc_try_s)   /* (while a compile is due, it writes) */
		doc_write();
#if defined(__mips__)
	{
		static u32 last_up_ms;
		if ((u32)(now_ms - last_up_ms) >= 2000u) {
			last_up_ms = now_ms;
			prx300_svc_ensure_up();
		}
	}
#endif
	if (omcid_svc_wait_ms(now_ms))
		return;
	g_dirty = false;
	(void)compile(ctx, now_ms);
}
