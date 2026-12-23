/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_pm.c — the PM group's tests: every PM class through msg_handle with the capture shim, the counter
 * ioctls answered by canned driver structs (OUR own wrapper around cap_issue — the shared shim is not edited), the
 * interval machinery, thresholds and the Threshold-Crossing-Alert frames.
 *
 * The expected field mapping is RE-STATED here from the DATA (stock2 VAs in omcid_api_pm.c), not read back from the code
 * under test, so a wrong index in either fails. Every canned u64 is distinct: ((index + 1) << 32) | (base + index).
 */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omng_mem.h"      /* OMNG_MEM_FLOOR_KB (t_w874_pm) */
#include "omcid_rows.h"    /* omcid_rows_mem_set (t_w874_pm) */
#include "omcid_pm.h"
#include "omcid_equip.h"
#include "omcid_alarm.h"
#include "omcid_persona.h"
#include "omcid_present.h"
#include "omcid_qos.h"   /* the CTP map (QOS_MAP_GEMCTP) the GEM port PMHD apis read */
#include "base/base.h"
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------------------------- the canned-driver wrapper */
#define PF_EV 64u
struct pf_ev { u32 cmd, size; u32 w[100]; };
struct pf_ans { u32 cmd, from, nw; u32 img[100]; };
static struct pmf {
	u32 n;
	struct pf_ev ev[PF_EV];
	struct pf_ans ans[16];
	u32 nans;
	u32 fail_cmd;
	int fail_rc;
	u32 ntca;
	u8 tca[8][64];
	u32 tcalen[8];
} F;

static int pm_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	if (F.n < PF_EV) {
		struct pf_ev *e = &F.ev[F.n++];
		e->cmd = cmd;
		e->size = size;
		memset(e->w, 0, sizeof e->w);
		memcpy(e->w, data, size > sizeof e->w ? sizeof e->w : size);
	}
	if (F.fail_cmd == cmd)
		return F.fail_rc;
	for (u32 i = 0; i < F.nans; i++)
		if (F.ans[i].cmd == cmd) {
			for (u32 k = 0; k < F.ans[i].nw && (F.ans[i].from + k) * 4u < size; k++)
				w[F.ans[i].from + k] = F.ans[i].img[k];
			return 0;
		}
	return cap_issue(ctx, cmd, data, size);
}

static struct pf_ans *ans(u32 cmd, u32 from, u32 nw)
{
	struct pf_ans *a = NULL;
	for (u32 i = 0; i < F.nans; i++)
		if (F.ans[i].cmd == cmd)
			a = &F.ans[i];
	if (!a)
		a = &F.ans[F.nans++];
	memset(a, 0, sizeof *a);
	a->cmd = cmd;
	a->from = from;
	a->nw = nw;
	return a;
}

static void put64w(u32 *img, u32 wi, u64 v) { img[wi] = (u32)(v >> 32); img[wi + 1] = (u32)v; }
static u64 get64w(const u32 *w, u32 wi) { return ((u64)w[wi] << 32) | w[wi + 1]; }
static u64 cv(u32 base, u32 byte) { u32 i = byte / 8u; return ((u64)(i + 1u) << 32) | (base + i); }

/* the LAN counter answer images: lan_cnt_val (46 u64) at word 4 of the GET union / word 1 of the total+threshold struct */
static void ans_lan(u32 cmd, u32 from, u32 base)
{
	struct pf_ans *a = ans(cmd, from, 92);
	for (u32 b = 0; b < 368u; b += 8u)
		put64w(a->img, b / 4u, cv(base, b));
}

static void ans_gtc(u32 base)
{
	struct pf_ans *a = ans(PM_IOC_GTC_COUNTER_GET, 2, 42);
	for (u32 b = 0; b < 168u; b += 8u)
		put64w(a->img, b / 4u, cv(base, b));
}

static int fev(u32 cmd, u32 nth)
{
	for (u32 i = 0; i < F.n; i++)
		if (F.ev[i].cmd == cmd && nth-- == 0)
			return (int)i;
	return -1;
}

static u32 nev(u32 cmd)
{
	u32 k = 0;
	for (u32 i = 0; i < F.n; i++)
		k += F.ev[i].cmd == cmd;
	return k;
}

static int tca_hook(struct omci_ctx *ctx, const u8 *frame, u32 len, void *user)
{
	(void)ctx; (void)user;
	if (F.ntca < 8u) {
		memcpy(F.tca[F.ntca], frame, len > 64u ? 64u : len);
		F.tcalen[F.ntca++] = len;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ the environment */
struct env { struct mib mib; struct omci_ctx ctx; struct cap cap; };
static struct env E;

static void env(void)
{
	memset(&F, 0, sizeof F);
	mib_init(&E.mib);
	cap_ctx(&E.ctx, &E.mib, &E.cap);
	E.cap.fake = true;
	E.ctx.dev_issue = pm_issue;
	omcid_pm_set_notify(tca_hook, NULL, false);
	omcid_pm_set_iphost_source(NULL, NULL);
	portmap_set(&E.ctx, OMCID_GPE_MAX_UNI, NULL);   /*@ the driver's map (omci_api_init_seq's), the live unit's {4, 0 1 2 3} */
}

/* a parent class another group owns may not be registered in this tree yet: add a stub for the test MIB only */
static void ensure_class(struct mib *m, const struct me_class *stub)
{
	u32 at = 0;
	if (mib_class_lookup(m, stub->class_id))
		return;
	while (at < m->nclass && m->classes[at].class_id < stub->class_id)
		at++;
	for (u32 i = m->nclass; i > at; i--)
		m->classes[i] = m->classes[i - 1];
	m->classes[at].class_id = stub->class_id;
	m->classes[at].cls = stub;
	m->classes[at].head = -1;
	m->nclass++;
}
static const struct me_class stub11 = { .class_id = 11, .name = "stub PPTP Ethernet UNI" };
static const struct me_class stub134 = { .class_id = 134, .name = "stub IP host config data" };
static const struct me_class stub263 = { .class_id = 263, .name = "stub ANI-G" };

static struct me *parent(u16 cls, u16 inst)
{
	if (cls == 11)
		ensure_class(&E.mib, &stub11);
	if (cls == 134)
		ensure_class(&E.mib, &stub134);
	if (cls == 263)
		ensure_class(&E.mib, &stub263);
	return mib_me_create(&E.mib, cls, inst, NULL);
}

/* a bridge port ME 47 with TP type / pointer, mapped to bridge-port index bp whose table-65 row says tp_type/pointer */
static void bridge_port(u16 inst, u8 me_tp_type, u16 me_tp_ptr, u32 bp, u32 row_tp_type, u32 row_tp_ptr)
{
	struct me *m = parent(47, inst);
	const struct me_attr *a = m ? m->cls->attrs : NULL;
	struct fake_row *r;
	expect(m != NULL, "pm env: ME 47 created");
	if (!m)
		return;
	for (u8 i = 0; i < m->cls->nattr; i++) {
		if (a[i].number == 3)
			m->data[a[i].offset] = me_tp_type;
		if (a[i].number == 4)
			set_be16(m->data + a[i].offset, me_tp_ptr);
	}
	omci_map_explicit(&E.ctx, OMCI_MAP_MACBRIDGEPORT, inst, bp);
	r = fake_row(&E.cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, true);
	r->data[0] = (row_tp_type & 3u) << 8 | (row_tp_ptr & 0xffu);
}

static u8 RSP[OMCI_FRAME_MAX];
static int req(u8 action, u16 cls, u16 inst, const u8 *c, u32 clen, struct omci_msg *r)
{
	return xfer(&E.ctx, &E.mib, 0x4242, action, cls, inst, c, clen, RSP, r);
}

static int get(u8 action, u16 cls, u16 inst, u16 mask, struct omci_msg *r)
{
	u8 c[2];
	set_be16(c, mask);
	return req(action, cls, inst, c, 2, r);
}

static void mk_thr(u16 inst, u32 v1, u32 v8)
{
	u8 c[28];
	struct omci_msg r;
	for (u32 i = 0; i < 7u; i++) {
		c[4 * i] = 0; c[4 * i + 1] = 0; c[4 * i + 2] = (u8)((v1 + i) >> 8); c[4 * i + 3] = (u8)(v1 + i);
	}
	expect(req(OMCI_ACT_CREATE, PM_CLS_THR1, inst, c, 28, &r) == 0 && r.content[0] == OMCI_MR_OK, "pm: 273 create");
	for (u32 i = 0; i < 7u; i++) {
		c[4 * i] = 0; c[4 * i + 1] = 0; c[4 * i + 2] = (u8)((v8 + i) >> 8); c[4 * i + 3] = (u8)(v8 + i);
	}
	expect(req(OMCI_ACT_CREATE, PM_CLS_THR2, inst, c, 28, &r) == 0 && r.content[0] == OMCI_MR_OK, "pm: 274 create");
}

static int create_pm(u16 cls, u16 inst, u16 thr)
{
	u8 c[2];
	struct omci_msg r;
	set_be16(c, thr);
	if (req(OMCI_ACT_CREATE, cls, inst, c, 2, &r) != 0)
		return -1;
	return r.content[0];
}

static u64 ben(const u8 *p, u32 n) { u64 v = 0; for (u32 i = 0; i < n; i++) v = v << 8 | p[i]; return v; }

/* =================================================================================================== registry */
static void t_pm_registry(void)
{
	static const u16 ids[] = { 24, 51, 52, 89, 135, 267, 273, 274, 276, 296, 312, 321, 322, 334, 341, 343, 425 };
	/*@ 341: stock2's 27 + attribute 7 Encryption key errors (4 B, 8.19.3 — TASKS #629) */
	static const u16 sizes[] = { 59, 7, 23, 7, 19, 30, 28, 28, 7, 59, 21, 59, 59, 73, 31, 15, 129 };
	env();
	for (u32 i = 0; i < ARRAY_LEN(ids); i++) {
		const struct me_class *c = mib_class_lookup(&E.mib, ids[i]);
		u32 sum = 0, off = 0;
		bool contiguous = true;
		expect(c != NULL, "pm registry: class registered");
		if (!c)
			continue;
		for (u8 a = 0; a < c->nattr; a++) {
			if (c->attrs[a].offset != off || c->attrs[a].number != a + 1)
				contiguous = false;
			off += c->attrs[a].size;
			sum += c->attrs[a].size;
		}
		expect(sum == sizes[i] && c->data_size == sizes[i], "pm registry: data_size = model attribute sizes");
		expect(contiguous, "pm registry: attributes 1..n at cumulative offsets");
		expect(c->actions[OMCI_ACT_CREATE] && c->actions[OMCI_ACT_DELETE] && c->actions[OMCI_ACT_SET] &&
		       c->actions[OMCI_ACT_GET], "pm registry: create/delete/set/get (record +0x588)");
		expect((c->actions[OMCI_ACT_GET_CURRENT] != NULL) == (ids[i] != 273 && ids[i] != 274),
		       "pm registry: get-current-data on every PMHD, not on threshold data");
	}
}
OMCID_UTEST(t_pm_registry);

/* ============================================================================================= 24 Ethernet PMHD */
static const u16 eth_fields[14] = {   /*@ DATA: stock2 @0x43704e-0x4370d8 */
	0xf0 + 0x00, 0xf0 + 0x40, 0xf0 + 0x48, 0x18, 0x58, 0xf0 + 0x28, 0xf0 + 0x50, 0xf0 + 0x58, 0xf0 + 0x70,
	0xf0 + 0x60, 0xf0 + 0x30, 0xf0 + 0x68, 0xf0 + 0x08, 0x68,
};

static void t_pm_eth_pmhd(void)
{
	struct omci_msg r;
	int i;
	env();
	parent(11, 0x0101);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 2);
	mk_thr(5, 0x11, 0x18);
	ans_lan(PM_IOC_LAN_COUNTER_GET, 4, 0x1000);
	ans_lan(PM_IOC_LAN_THRESHOLD_GET, 1, 0x5000);
	F.n = 0;
	expect(create_pm(24, 0x0101, 5) == OMCI_MR_OK, "24 create -> OK");
	/*@ thresholds at create (OMCID-FIX(pm thr at create)): THRESHOLD_GET then SET with thr[0..13] in the 14 fields */
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 0);
	expect(fev(PM_IOC_LAN_THRESHOLD_GET, 0) >= 0 && i > fev(PM_IOC_LAN_THRESHOLD_GET, 0), "24 create: THRESHOLD_GET then SET");
	if (i >= 0) {
		const u32 *w = F.ev[i].w;
		bool ok = w[0] == 2 && F.ev[i].size == 372;
		for (u32 k = 0; k < 14u; k++)
			ok = ok && get64w(w, 1 + eth_fields[k] / 4u) == 0x11u + k;
		expect(ok, "24 thresholds: values 1..14 -> the 14 counters, Threshold data 2 at thr[7..13] (OMCID-FIX thr2 index)");
		/* untouched fields keep the driver's GET answer */
		expect(get64w(w, 1 + 0x08 / 4u) == cv(0x5000, 0x08), "24 thresholds: the other fields are the GET answer");
	}
	/* Get (previous interval): LAN_COUNTER_GET {lan 2, mask 0, curr 0}; attr 1 = interval end time */
	F.n = 0;
	expect(get(OMCI_ACT_GET, 24, 0x0101, 0xf000, &r) == 0 && r.content[0] == OMCI_MR_OK, "24 Get -> OK");
	i = fev(PM_IOC_LAN_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].size == 384 && F.ev[i].w[0] == 2 && F.ev[i].w[1] == 0 && F.ev[i].w[2] == 0 &&
	       F.ev[i].w[3] == 0, "24 Get: LAN_COUNTER_GET {lan 2, reset 0, curr 0}");
	expect(get_be16(r.content + 1) == 0xf000 && r.content[3] == omcid_pm_interval_end_time() &&
	       get_be16(r.content + 4) == 5 && get_be32(r.content + 6) == 0x1000u + eth_fields[0] / 8u &&
	       get_be32(r.content + 10) == 0x1000u + eth_fields[1] / 8u, "24 Get: iet, thr id, FCS, excessive collisions");
	/* every counter attribute, by Get-current-data (curr 1) */
	for (u8 a = 3; a <= 16; a++) {
		F.n = 0;
		get(OMCI_ACT_GET_CURRENT, 24, 0x0101, (u16)(0x8000u >> (a - 1)), &r);
		i = fev(PM_IOC_LAN_COUNTER_GET, 0);
		expect(i >= 0 && F.ev[i].w[3] == 1 && get_be32(r.content + 3) == 0x1000u + eth_fields[a - 3] / 8u,
		       "24 Get-current: attribute -> its LAN field, low 32 bits, curr 1");
	}
	/* Delete: LAN_COUNTER_RESET {lan, 0x00000fec60002808, curr 1} (CORRECTED vs 4.5.0: curr 1) */
	F.n = 0;
	expect(req(OMCI_ACT_DELETE, 24, 0x0101, NULL, 0, &r) == 0 && r.content[0] == OMCI_MR_OK, "24 Delete -> OK");
	i = fev(PM_IOC_LAN_COUNTER_RESET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 2 && F.ev[i].w[1] == 0x00000fecu && F.ev[i].w[2] == 0x60002808u && F.ev[i].w[3] == 1,
	       "24 Delete: LAN_COUNTER_RESET {2, 0xfec60002808, 1}");
	expect(mib_me_find(&E.mib, 24, 0x0101) == NULL, "24 Delete: instance gone");
}
OMCID_UTEST(t_pm_eth_pmhd);

static void t_pm_create_parent(void)
{
	env();
	expect(create_pm(24, 7, 0) == OMCI_MR_PARAM_ERR, "24 create without its PPTP UNI -> parameter error");
	expect(mib_me_find(&E.mib, 24, 7) == NULL, "24 failed create leaves no instance");
	expect(create_pm(312, 0, 0) == OMCI_MR_PARAM_ERR, "312 create without ANI-G -> parameter error");
	parent(263, 0x8001);
	expect(create_pm(312, 0x8001, 0) == OMCI_MR_OK, "312 create with its ANI-G -> OK");
	/* 321: ME 47 must point at a PPTP UNI (TP type 1) -> else processing error (-14) */
	bridge_port(0x0201, 3, 0x0005, 4, 0, 0);
	expect(create_pm(321, 0x0201, 0) == OMCI_MR_PROC_ERR, "321 on a bridge port of TP type 3 -> processing error");
	bridge_port(0x0202, 1, 0x0105, 5, 0, 1);
	expect(create_pm(321, 0x0202, 0) == OMCI_MR_PARAM_ERR, "321 whose PPTP UNI is missing -> parameter error");
	parent(11, 0x0105);
	expect(create_pm(321, 0x0202, 0) == OMCI_MR_OK, "321 on a UNI bridge port -> OK");
	expect(create_pm(343, 3, 0) == OMCI_MR_OK, "343 has no parent check");
}
OMCID_UTEST(t_pm_create_parent);

/* ===================================================================================== 89 / 296: other LAN mappings */
static void t_pm_eth_pmhd23(void)
{
	struct omci_msg r;
	int i;
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	ans_lan(PM_IOC_LAN_COUNTER_GET, 4, 0x2000);
	ans_lan(PM_IOC_LAN_THRESHOLD_GET, 1, 0x6000);
	mk_thr(9, 0x31, 0x38);
	F.n = 0;
	expect(create_pm(89, 1, 9) == OMCI_MR_OK && create_pm(296, 1, 9) == OMCI_MR_OK, "89/296 create");
	/* 89 thr: thr[0] -> sce.rx_non_pppoe (val 0x70+0x18) */
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 0);
	expect(i >= 0 && get64w(F.ev[i].w, 1 + 0x88 / 4u) == 0x31, "89 thr: value 1 -> sce.rx_non_pppoe_frames");
	/* 296 thr: thr[1] -> rx_undersized, thr[2] -> mac.rx_frag, thr[3] -> rx_oversized */
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 1);
	expect(i >= 0 && get64w(F.ev[i].w, 1 + 0x10 / 4u) == 0x32 && get64w(F.ev[i].w, 1 + 0x100 / 4u) == 0x33 &&
	       get64w(F.ev[i].w, 1 + 0x18 / 4u) == 0x34, "296 thr: values 2/3/4 -> undersized, fragments, oversized");
	F.n = 0;
	get(OMCI_ACT_GET, 89, 1, 0x2000, &r);
	expect(get_be32(r.content + 3) == 0x2000u + 0x88 / 8u && F.ev[fev(PM_IOC_LAN_COUNTER_GET, 0)].w[0] == 0,
	       "89 Get: PPPoE filtered = sce.rx_non_pppoe_frames");
	get(OMCI_ACT_GET, 296, 1, 0x3e00, &r);   /* attrs 3..7 */
	expect(get_be32(r.content + 3) == (0x2000u + 2) + (0x2000u + 3) + (0x2000u + 0xf0 / 8u) &&
	       get_be32(r.content + 7) == 0x2000u + 1 && get_be32(r.content + 11) == 0x2000u + 0 &&
	       get_be32(r.content + 15) == 0x2000u + 0x70 / 8u && get_be32(r.content + 19) == 0x2000u + 0x78 / 8u,
	       "296 Get: drop = under+over+fcs (low words), octets, packets, broadcast, multicast");
	get(OMCI_ACT_GET, 296, 1, 0x01ff, &r);   /* attrs 8..16 -> 36 B: only 6 fit (25 B), the rest unreported */
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x01f8 && get_be32(r.content + 3) == 0x2000u + 2 &&
	       get_be32(r.content + 7) == 0x2000u + 0x100 / 8u && get_be32(r.content + 11) == 0x2000u + 3 &&
	       get_be32(r.content + 15) == 0x2000u + 4, "296 Get: undersize, fragments, jabbers=oversized, 64.. ; 25-B cut");
}
OMCID_UTEST(t_pm_eth_pmhd23);

/* ============================================================================== 321 / 322 Ethernet frame PMHD */
static void t_pm_efr(void)
{
	struct omci_msg r;
	int i;
	env();
	parent(11, 0x0105);
	bridge_port(0x0202, 1, 0x0105, 5, 0, 3);      /* table row: a LAN port, LAN 3 */
	bridge_port(0x0203, 1, 0x0105, 6, 2, 0);      /* table row: tp_type 2 (not a LAN port) -> -2 -> zeros */
	ans_lan(PM_IOC_LAN_COUNTER_GET, 4, 0x3000);
	ans_lan(PM_IOC_LAN_THRESHOLD_GET, 1, 0x7000);
	mk_thr(2, 0x41, 0x48);
	F.n = 0;
	expect(create_pm(321, 0x0202, 2) == OMCI_MR_OK && create_pm(322, 0x0202, 2) == OMCI_MR_OK, "321/322 create");
	expect(nev(PM_IOC_LAN_THRESHOLD_SET) == 1, "321 thresholds dropped (EXTERNAL + default_me_thr_set); 322 sets one");
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 3 && get64w(F.ev[i].w, 1 + 0x10 / 4u) == 0x43 &&
	       get64w(F.ev[i].w, 1 + 0x18 / 4u) == 0x44, "322 thr: value 3 -> undersized, value 4 -> oversized, LAN 3");
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 321, 0x0202, 0x3f00, &r);   /* 3..8 */
	i = fev(PM_IOC_LAN_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 3 && F.ev[i].w[3] == 1, "321 Get-current: LAN 3 from the bridge-port row, curr 1");
	expect(get_be32(r.content + 3) == 0x3000u + 0x168 / 8u && get_be32(r.content + 7) == 0x3000u + 0xb0 / 8u &&
	       get_be32(r.content + 11) == 0x3000u + 0xa8 / 8u && get_be32(r.content + 15) == 0x3000u + 0x98 / 8u &&
	       get_be32(r.content + 19) == 0x3000u + 0x90 / 8u && get_be32(r.content + 23) == 0,
	       "321: drop=tx_drop, octets=tx_bytes, packets=tx_frames, bc/mc = sce.tx_egruni_bc/mc, crc 0");
	get(OMCI_ACT_GET, 321, 0x0202, 0x00e0, &r);   /* 9, 10, 11 */
	expect(get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 0x3000u + 0xe8 / 8u &&
	       get_be32(r.content + 11) == 0x3000u + 0xb8 / 8u, "321: undersize 0, oversize tx1519, 64 = tx64");
	get(OMCI_ACT_GET, 322, 0x0202, 0x3fc0, &r);   /* 3..10 = 32 B: 6 fit */
	expect(get_be32(r.content + 3) == (u32)(cv(0x3000, 0x10) + cv(0x3000, 0x18) + cv(0x3000, 0xf0)) &&
	       get_be32(r.content + 23) == 0x3000u + 0xf0 / 8u, "322: drop = 64-bit under+over+fcs (low word), crc = fcs");
	/* a bridge port whose row is not a LAN port: all counters 0, success, no LAN ioctl */
	F.n = 0;
	expect(create_pm(321, 0x0203, 0) == OMCI_MR_OK, "321 on a non-LAN row: created");
	get(OMCI_ACT_GET, 321, 0x0203, 0x1000, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0 && nev(PM_IOC_LAN_COUNTER_GET) == 0,
	       "321 non-LAN row: zeros with success (stock2 -2 arm @0x436b04)");
	F.n = 0;
	req(OMCI_ACT_DELETE, 321, 0x0203, NULL, 0, &r);
	expect(r.content[0] == OMCI_MR_OK && nev(PM_IOC_LAN_COUNTER_RESET) == 0, "321 non-LAN delete: no reset ioctl");
	F.n = 0;
	req(OMCI_ACT_DELETE, 322, 0x0202, NULL, 0, &r);
	i = fev(PM_IOC_LAN_COUNTER_RESET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 3 && F.ev[i].w[1] == 0 && F.ev[i].w[2] == 0x2000c3ffu && F.ev[i].w[3] == 1,
	       "322 delete: LAN_COUNTER_RESET {3, 0x2000c3ff, 1}");
}
OMCID_UTEST(t_pm_efr);

/* ================================================================================ 51 bridge, 52 bridge port */
static void t_pm_bridge(void)
{
	struct omci_msg r;
	struct pf_ans *a;
	int i;
	env();
	parent(45, 0x0100);
	omci_map_explicit(&E.ctx, OMCI_MAP_MACBRIDGE, 0x0100, 3);
	mk_thr(4, 0x51, 0x58);
	F.n = 0;
	expect(create_pm(51, 0x0100, 4) == OMCI_MR_OK, "51 create");
	i = fev(PM_IOC_BRIDGE_THRESHOLD_SET, 0);
	expect(fev(PM_IOC_BRIDGE_THRESHOLD_GET, 0) >= 0 && i >= 0 && F.ev[i].w[0] == 3 && F.ev[i].w[1] == 0 &&
	       F.ev[i].w[2] == 0x51, "51 thr: BRIDGE_THRESHOLD_GET, SET {3, 0, value 1}");
	/* 51's init is default_me_init -> me_data_write: default_me_update 0x42ab70 (a thr_set of its own) THEN pm_me_thr_set */
	expect(nev(PM_IOC_BRIDGE_THRESHOLD_SET) == 2 && nev(PM_IOC_BRIDGE_THRESHOLD_GET) == 2 &&
	       F.ev[fev(PM_IOC_BRIDGE_THRESHOLD_SET, 1)].w[2] == 0x51, "51 create: two threshold sets (update, pm_me_thr_set)");
	{
		u8 c[4];
		F.n = 0;
		set_be16(c, 0x4000); set_be16(c + 2, 4);   /* Set attr 2 to the value it holds */
		expect(req(OMCI_ACT_SET, 51, 0x0100, c, 4, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       nev(PM_IOC_BRIDGE_THRESHOLD_SET) == 0, "51 Set unchanged: result 0, no threshold call (0x429f3a)");
		mk_thr(5, 0x61, 0x68);
		F.n = 0;
		set_be16(c + 2, 5);
		expect(req(OMCI_ACT_SET, 51, 0x0100, c, 4, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       nev(PM_IOC_BRIDGE_THRESHOLD_SET) == 2 && F.ev[fev(PM_IOC_BRIDGE_THRESHOLD_SET, 0)].w[2] == 0x61 &&
		       F.ev[fev(PM_IOC_BRIDGE_THRESHOLD_SET, 1)].w[2] == 0x61,
		       "51 Set attr 2: the update's thr_set then pm_me_thr_set, both with Threshold data 5");
		mk_thr(6, 0x71, 0x78);
		F.n = 0;
		set_be16(c + 2, 6);
		(void)mib_me_delete(&E.mib, PM_CLS_THR1, 6);   /*@ Threshold data 1 absent: OMCID-FIX(pm update thr uninit) -> 0 */
		expect(req(OMCI_ACT_SET, 51, 0x0100, c, 4, &r) == 0 && nev(PM_IOC_BRIDGE_THRESHOLD_SET) == 2 &&
		       F.ev[fev(PM_IOC_BRIDGE_THRESHOLD_SET, 0)].w[2] == 0,
		       "51 Set, Threshold data 1 absent: the update's value 0 (stock2: an uninitialised stack word)");
	}
	a = ans(PM_IOC_BRIDGE_COUNTER_GET, 3, 2);
	put64w(a->img, 0, 0x0000000900001234ull);
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 51, 0x0100, 0x2000, &r);
	i = fev(PM_IOC_BRIDGE_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].size == 20 && F.ev[i].w[0] == 3 && F.ev[i].w[1] == 0 && F.ev[i].w[2] == 1 &&
	       get_be32(r.content + 3) == 0x1234, "51: BRIDGE_COUNTER_GET {3, 0, curr} -> low word of learning_discard");

	/* 52: forwarded = ebp_good, delay 0, MTU = the PPTP UNI's LAN oversized, received = ibp_good, rx+discarded = ibp_discard */
	parent(11, 0x0105);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 0x0105, 1);
	bridge_port(0x0202, 1, 0x0105, 5, 0, 1);
	a = ans(PM_IOC_BP_COUNTER_GET, 3, 10);
	for (u32 b = 0; b < 40u; b += 8u)
		put64w(a->img, b / 4u, cv(0x4000, b));
	ans_lan(PM_IOC_LAN_COUNTER_GET, 4, 0x4800);
	expect(create_pm(52, 0x0202, 0) == OMCI_MR_OK, "52 create");
	F.n = 0;
	get(OMCI_ACT_GET, 52, 0x0202, 0x3e00, &r);
	i = fev(PM_IOC_BP_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 5 && F.ev[i].w[1] == 0 && F.ev[i].w[2] == 0, "52: BP_COUNTER_GET {5, 0, curr 0}");
	expect(get_be32(r.content + 3) == 0x4000u + 3 && get_be32(r.content + 7) == 0 && get_be32(r.content + 11) == 0x4800u + 3 &&
	       get_be32(r.content + 15) == 0x4000u + 1 && get_be32(r.content + 19) == 0x4000u + 2,
	       "52: fwd=ebp_good, delay 0, MTU=LAN rx_oversized, recv=ibp_good, recv+disc=ibp_discard");
	i = fev(PM_IOC_LAN_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 1, "52 MTU: LAN_COUNTER_GET on the PPTP UNI's LAN port");
	bridge_port(0x0203, 2, 0x0105, 6, 0, 1);   /* TP type 2: MTU exceeded = 0, no LAN read */
	expect(create_pm(52, 0x0203, 0) == OMCI_MR_OK, "52 create (TP type 2)");
	F.n = 0;
	get(OMCI_ACT_GET, 52, 0x0203, 0x0800, &r);
	expect(get_be32(r.content + 3) == 0 && nev(PM_IOC_LAN_COUNTER_GET) == 0, "52 TP type 2: MTU exceeded 0, no LAN read");
}
OMCID_UTEST(t_pm_bridge);

/* =========================================================================================== 267 / 341 GEM */
static void t_pm_gem(void)
{
	struct omci_msg r;
	struct pf_ans *a;
	struct me *ctp;
	int i;
	env();
	ctp = mib_me_create(&E.mib, 268, 0x0300, NULL);
	expect(ctp != NULL, "pm env: CTP 268 created");
	if (!ctp)
		return;
	set_be16(ctp->data, 1100);                    /* attr 1 Port id value */
	/*@ the CTP's map entry (stock2 mapper type 19: gem_port_id << 16 | gpix), as its update leaves it: the GEM port PMHD
	 * apis resolve gpix 17 there with NO ioctl (cnt_get @0x43bb26, thr_set @0x43bc0a) */
	expect(omci_qos_map_explicit(&E.ctx, QOS_MAP_GEMCTP, 0x0300, (1100u << 16) | 17u) == OMCI_API_SUCCESS,
	       "pm env: the CTP's map entry (port 1100 -> gpix 17)");
	a = ans(PM_IOC_GEM_COUNTER_GET, 3, 8);
	put64w(a->img, 0, 0x000000a1000000a2ull);     /* rx_frames */
	put64w(a->img, 2, 0x000000b1000000b2ull);     /* rx_bytes */
	put64w(a->img, 4, 0x000000c1000000c2ull);     /* tx_frames */
	put64w(a->img, 6, 0x000000d1000000d2ull);     /* tx_bytes */
	mk_thr(6, 0x61, 0x68);
	F.n = 0;
	expect(create_pm(341, 0x0300, 6) == OMCI_MR_OK && create_pm(267, 0x0300, 6) == OMCI_MR_OK, "341/267 create");
	/* 341 thr (thr0, thr1, thr2, thr3, 0): GTC rx_gem_dropped = 0; GEM {17, rx_frames=thr1, rx_bytes=thr2, tx_frames=thr0,
	 * tx_bytes=thr3}; 267 (0, thr2, thr3, thr4, thr0) */
	i = fev(PM_IOC_GEM_THRESHOLD_SET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 17 && get64w(F.ev[i].w, 1) == 0x62 && get64w(F.ev[i].w, 3) == 0x63 &&
	       get64w(F.ev[i].w, 5) == 0x61 && get64w(F.ev[i].w, 7) == 0x64, "341 thr: GEM thresholds B/C/A/D");
	i = fev(PM_IOC_GTC_THRESHOLD_SET, 0);
	expect(i >= 0 && get64w(F.ev[i].w, 0x78 / 4u) == 0, "341 thr: GTC rx_gem_frames_dropped = E = 0");
	i = fev(PM_IOC_GEM_THRESHOLD_SET, 1);
	expect(i >= 0 && get64w(F.ev[i].w, 1) == 0x63 && get64w(F.ev[i].w, 3) == 0x64 && get64w(F.ev[i].w, 5) == 0 &&
	       get64w(F.ev[i].w, 7) == 0x65, "267 thr: rx_frames thr2, rx_bytes thr3, tx_frames 0, tx_bytes thr4");
	i = fev(PM_IOC_GTC_THRESHOLD_SET, 1);
	expect(i >= 0 && get64w(F.ev[i].w, 0x78 / 4u) == 0x61, "267 thr: GTC rx_gem_frames_dropped = thr0 (lost packets)");
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 341, 0x0300, 0x3c00, &r);
	i = fev(PM_IOC_GEM_COUNTER_GET, 0);
	expect(fev(PM_IOC_GTC_COUNTER_GET, 0) >= 0 && fev(PM_IOC_GTC_COUNTER_GET, 0) < i, "341: GTC_COUNTER_GET first");
	expect(i >= 0 && F.ev[i].w[0] == 17 && F.ev[i].w[1] == 0 && F.ev[i].w[2] == 1, "341: GEM_COUNTER_GET {17, 0, curr 1}");
	expect(get_be32(r.content + 3) == 0xc2 && get_be32(r.content + 7) == 0xa2 && ben(r.content + 11, 8) == 0x000000b1000000b2ull &&
	       ben(r.content + 19, 8) == 0x000000d1000000d2ull, "341: tx frames, rx frames (low 32), rx/tx payload bytes (u64)");
	/* one whole-ME read per requested attribute that fits (get_handle_helper 0x429aec): attrs 3-6 -> four GEM counter reads
	 * (the live end state's Get 341: stock2 one pair per attribute) */
	expect(fev(PM_IOC_GEM_COUNTER_GET, 3) >= 0 && fev(PM_IOC_GEM_COUNTER_GET, 4) < 0,
	       "341: Get-current-data of attrs 3-6 reads the counters four times");
	/*@ an attribute the class lacks (341 has 7 since TASKS #629; stock2's 6): its size-0 descriptor still costs one whole-ME
	 * read (the live end state's Get 341 mask 0x0200 on stock2: one GTC + GEM counter pair) — attr 8 now; with no persona
	 * the answer is G.988's 9 with the attribute in the optional-attribute mask (stock2: 1 — TASKS #686, omcid_get_result) */
	F.n = 0;
	get(OMCI_ACT_GET, 341, 0x0300, 0x0100, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 28) == 0x0100 && fev(PM_IOC_GEM_COUNTER_GET, 0) >= 0 &&
	       fev(PM_IOC_GEM_COUNTER_GET, 1) < 0, "341: Get of attr 8 (absent) -> 9, optional mask 0x0100, after one counter read");
	/*@ OMCID-FIX(gem ctp pmhd key errors): attribute 7 Encryption key errors — the live unit's Huawei OLT's Get and Get
	 * current data (mask 0x0200, x12 refused with 1 in the r605 recording) answer 0, mask 0x0200, the 4-byte value 0 (7.5.1
	 * counts no key error), after the one GTC + GEM counter read the whole-ME read costs. A planted non-zero byte at the
	 * attribute's offset is overwritten by the read (the getter stores 0, it does not merely leave the image alone). */
	{
		struct me *m341 = mib_me_find(&E.mib, 341, 0x0300);
		for (u32 k = 0; k < 2; k++) {
			u8 act = k ? OMCI_ACT_GET_CURRENT : OMCI_ACT_GET;
			if (m341)
				m341->data[27] = m341->data[30] = 0x5a;
			F.n = 0;
			get(act, 341, 0x0300, 0x0200, &r);
			expect(r.content[0] == OMCI_MR_OK && r.content[1] == 0x02 && r.content[2] == 0x00 && get_be32(r.content + 3) == 0 &&
			       fev(PM_IOC_GEM_COUNTER_GET, 0) >= 0 && fev(PM_IOC_GEM_COUNTER_GET, 1) < 0,
			       k ? "341: Get current data of attr 7 Encryption key errors -> 0, mask 0x0200, value 0"
				 : "341: Get of attr 7 Encryption key errors -> 0, mask 0x0200, value 0");
		}
		/*@ attrs 3-7 in one baseline Get: 4 + 4 + 8 + 8 = 24 value bytes fit, attribute 7 (4 more) is past the 25-byte
		 * budget and ends the walk unreported (get_handle_helper's sltu @0x429b50) */
		get(OMCI_ACT_GET, 341, 0x0300, 0x3e00, &r);
		expect(r.content[0] == OMCI_MR_OK && r.content[1] == 0x3c && r.content[2] == 0x00,
		       "341: Get of attrs 3-7 answers 3-6 (24 B), attribute 7 past the 25-byte budget");
	}
	get(OMCI_ACT_GET, 267, 0x0300, 0x3e00, &r);
	expect(get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 0 && ben(r.content + 11, 5) == 0xa1000000a2ull &&
	       ben(r.content + 16, 5) == 0xb1000000b2ull && ben(r.content + 21, 5) == 0xd1000000d2ull,
	       "267: lost 0, misinserted 0, received packets/blocks = rx frames/bytes, transmitted blocks = tx bytes (40-bit)");
	get(OMCI_ACT_GET, 267, 0x0300, 0xff00, &r);   /* 30 B: attribute 7 (26 B) ends the walk; 8 (4 B) is not reported */
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0xfc00, "267 Get all: the walk stops at the first misfit");
	F.n = 0;
	req(OMCI_ACT_DELETE, 267, 0x0300, NULL, 0, &r);
	i = fev(PM_IOC_GEM_COUNTER_RESET, 0);
	expect(fev(PM_IOC_GTC_COUNTER_RESET, 0) >= 0 && F.ev[fev(PM_IOC_GTC_COUNTER_RESET, 0)].w[0] == 0x8000 &&
	       i >= 0 && F.ev[i].w[0] == 17 && F.ev[i].w[1] == 15 && F.ev[i].w[2] == 1,
	       "267 delete: GTC reset {0x8000,1}, GEM reset {17 (OMCID-FIX: stock2 index 0), 15, 1}");
}
OMCID_UTEST(t_pm_gem);

/*@ ============================================ W1297: a persona's PM class from its OEM's tables (the G-010G-R's ME 65281) */
#include "omcid_persona.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include "omcid_olt.h"       /* the kept OLT, the modes */ /*@ W1344 */
/*@ W1344: the OLT's OLT-G Set — this session's row (vendor, release), then the update's call: the kept record (the modes take it
 * at the next MIB build) */
static void pm_olt(const char *vendor, const u8 *version)
{
	omcid_test_olt_row(&E.mib, vendor, version);
	omcid_olt_set(&E.mib);
}

static void t_persona_w1297_pm(void)
{
	static const u8 v0406[14] = { 4, 6 }, v0408[14] = { 4, 8 };
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	struct omci_msg r;
	struct pf_ans *a;
	const struct me *m;
	const u64 rxf = 0x000000a1000000a2ull, rxb = 0x000000b1000000b2ull, txf = 0x000000c1000000c2ull,
		  txb = 0x000000d1000000d2ull, m40 = 0xffffffffffull;
	expect(g != NULL, "w1297 pm: the library has the G-010G-R");
	if (!g)
		return;
	omcid_test_persona_set(NULL);
	omcid_test_persona_set(g);
	omcid_olt_reset();   /* no OLT kept: the build fixes the G-010G-R's last mode, alu */ /*@ W1344 */
	env();
	(void)omcid_mib_origin(&E.mib, OMCID_ORIGIN_OLT);
	/* two GEM ports (CTPs 0x0300 / 0x0301 -> gpix 17 / 18), each answering the same counters: the sum is twice them */
	for (u16 k = 0; k < 2; k++) {
		struct me *ctp = mib_me_create(&E.mib, 268, (u16)(0x0300 + k), NULL);
		expect(ctp && omci_qos_map_explicit(&E.ctx, QOS_MAP_GEMCTP, (u16)(0x0300 + k), ((1100u + k) << 16) | (17u + k)) ==
			      OMCI_API_SUCCESS, "w1297 pm: a CTP and its map entry");
	}
	(void)mib_me_create(&E.mib, 268, 0x0302, NULL);   /* a CTP not mapped yet: carries no traffic, adds nothing */
	a = ans(PM_IOC_GEM_COUNTER_GET, 3, 8);
	put64w(a->img, 0, rxf);
	put64w(a->img, 2, rxb);
	put64w(a->img, 4, txf);
	put64w(a->img, 6, txb);
	/* the OLT not identified: CIG's rule gives the 40-bit table (0x6d needs an ALCL OLT-G of version 04 06) */
	expect(create_pm(65281, 1, 0) == OMCI_MR_OK && (m = mib_me_find(&E.mib, 65281, 1)) != NULL &&
	       omcid_persona_lib_of(m->cls) && omcid_persona_lib_of(m->cls)->pm && m->cls->data_size == 39,
	       "w1297 pm: Create 65281 under the G-010G-R, OLT not identified -> its 40-bit layout (Alu47GemPortPmData, 39 B)");
	F.n = 0;
	get(OMCI_ACT_GET, 65281, 1, 0xbc00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0xbc00 && get_be32(r.content + 4) == 0 &&
	       get_be32(r.content + 8) == 0 && ben(r.content + 12, 5) == ((2 * rxf) & m40) &&
	       ben(r.content + 17, 5) == 0 && nev(PM_IOC_GEM_COUNTER_GET) >= 2,
	       "w1297 pm: Get 0xbc00 -> 0, lost 0 / 0, received packets = the sum of every GEM port's rx frames (40-bit), received "
	       "blocks 0 (MecMgr's word 0x10: no counter of this driver), the driver's previous interval read per port");
	expect(fev(PM_IOC_GEM_COUNTER_GET, 0) >= 0 && F.ev[fev(PM_IOC_GEM_COUNTER_GET, 0)].w[2] == 0,
	       "w1297 pm: a Get reads the previous interval (curr 0)");
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 65281, 1, 0x0280, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0280 && ben(r.content + 3, 5) == 0 &&
	       ben(r.content + 8, 5) == ((2 * txf) & m40) && fev(PM_IOC_GEM_COUNTER_GET, 0) >= 0 &&
	       F.ev[fev(PM_IOC_GEM_COUNTER_GET, 0)].w[2] == 1,
	       "w1297 pm: Get current data 0x0280 -> transmitted blocks 0 (word 0x1c: no counter here), transmitted packets = tx frames, the current "
	       "interval (curr 1)");
	get(OMCI_ACT_GET, 65281, 1, 0x0030, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0x0030,
	       "w1297 pm: Get 0x0030 (attributes 11-12, which its layout lacks) -> 9, optional-attribute mask 0x0030");
	/*@ the OLT identifies itself as an ALCL of release 04 06: CIG's table 0x6d (the 32-bit counters) is the class now (W1344:
	 * the release read from this session's OLT-G row; ALCL is the alu mode in force: nothing to re-register) */
	pm_olt("ALCL", v0406);
	expect(omcid_olt_stats()->reregs == 0, "olt mode: an ALCL OLT kept under the alu mode in force -> no re-registration");
	get(OMCI_ACT_GET, 65281, 1, 0x8000, &r);
	expect(r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "w1297 pm: under the 04 06 release the 40-bit ME is another table's -> 5 (MecMgr's one table per class)");
	expect(create_pm(65281, 2, 0) == OMCI_MR_OK && (m = mib_me_find(&E.mib, 65281, 2)) != NULL &&
	       m->cls->data_size == 35, "w1297 pm: Create 65281 under ALCL 04 06 -> the 32-bit layout (AluGemPortPmData, 35 B)");
	get(OMCI_ACT_GET, 65281, 2, 0x0800, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0800 && get_be32(r.content + 3) == (u32)(2 * rxf),
	       "w1297 pm: its received packets: the low 32 bits of the sum");
	pm_olt("ALCL", v0408);
	expect(create_pm(65281, 3, 0) == OMCI_MR_OK && mib_me_find(&E.mib, 65281, 3)->cls->data_size == 39,
	       "w1297 pm: another ALCL release (04 08) -> the 40-bit layout again");
	/*@ W1299 F2: an OLT request re-points a variant class to its release's entry; the next MIB rebuild restores the build's */
	pm_olt("ALCL", v0406);
	get(OMCI_ACT_GET, 65308, 0x0101, 0x8000, &r);
	expect(r.content[0] == OMCI_MR_UNKNOWN_ME_INST && mib_class_lookup(&E.mib, 65308)->data_size == 51,
	       "w1297 variant: under ALCL 04 06 an OLT request of 65308 meets the HPNA PM entry (51 B)");
	(void)mib_reset_ex(&E.ctx, &E.mib, true);
	expect(mib_class_lookup(&E.mib, 65308)->data_size == 16,
	       "w1299 rebuild: the MIB reset restores 65308's build entry (the ONU-created EFM table, 16 B) for the template");
	(void)omcid_mib_origin(&E.mib, OMCID_ORIGIN_OLT);
	/*@ W1299 F3: a class of the persona's own under omcid's number (65282 AluEthPmData `replaces` ZTE's EMOP) answers by ITS
	 * layout: attributes 1 and 3 are read-only there (EMOP's model row would make them writable) */
	{
		u8 c3[8] = { 0 };
		expect(create_pm(65282, 7, 0) == OMCI_MR_OK, "w1299 replaces: Create 65282 (the OEM's PM class)");
		c3[0] = 0x80;
		c3[2] = 5;
		expect(req(OMCI_ACT_SET, 65282, 7, c3, 3, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
		       "w1299 replaces: Set 65282 attribute 1 (IntEndTime, R in the OEM's layout) -> 9");
		c3[0] = 0x20;
		expect(req(OMCI_ACT_SET, 65282, 7, c3, 6, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
		       "w1299 replaces: Set 65282 attribute 3 (TxUsPkts, R) -> 9");
	}
	/*@ W1299 F8, W1344: CIG's mode is the OLT it KEPT (MecMgr's vendor type, rewritten by its OLT-G handler; the unit restarts
	 * into it, W1137) — on an identified non-ALCL OLT the ALU classes are not the stack's (4, unknown_class_4) and its
	 * Huawei-mode classes are; not identified / ALCL: ALU mode. The mode is fixed at each MIB build: a new maker's OLT
	 * re-registers (the stand-in for the restart), and until then the class set stays the mode's */
	omcid_olt_reset();
	(void)mib_reset_ex(&E.ctx, &E.mib, true);
	(void)omcid_mib_origin(&E.mib, OMCID_ORIGIN_OLT);
	get(OMCI_ACT_GET, 65296, 0, 0x8000, &r);
	expect(r.content[0] == OMCI_MR_UNKNOWN_ME_INST && omcid_persona_known(65296) && !omcid_persona_known(289),
	       "w1299 mode: the OLT not identified -> ALU mode (65296 known: an absent instance 5; 289 not the stack's)");
	pm_olt("HWTC", v0406);
	expect(omcid_olt_stats()->reregs == 1 && omcid_persona_known(65296) && !omcid_persona_known(289),
	       "olt mode: a Huawei OLT's OLT-G Set -> the G-010G-R re-registers (once); until the build the ALU mode holds");
	pm_olt("HWTC", v0406);
	expect(omcid_olt_stats()->reregs == 1 && omcid_olt_stats()->stores == 1,
	       "olt mode: the same OLT again -> nothing stored, no second re-registration");
	(void)mib_reset_ex(&E.ctx, &E.mib, true);   /* the re-registration's build */
	(void)omcid_mib_origin(&E.mib, OMCID_ORIGIN_OLT);
	get(OMCI_ACT_GET, 65296, 0, 0x8000, &r);
	expect(r.content[0] == OMCI_MR_UNKNOWN_ME && !omcid_persona_known(65281) && omcid_persona_known(289) &&
	       omcid_persona_known(256),
	       "w1299 mode: a Huawei OLT (HWTC kept) -> CIG's Huawei mode: 65296 / 65281 unknown (4), 289 the stack's, ONU-G kept");
	pm_olt("ALCL", v0408);
	(void)mib_reset_ex(&E.ctx, &E.mib, true);
	(void)omcid_mib_origin(&E.mib, OMCID_ORIGIN_OLT);
	expect(omcid_olt_stats()->reregs == 2 && omcid_persona_known(65296) && !omcid_persona_known(289),
	       "w1299 mode: an ALCL OLT -> ALU mode again (one more re-registration)");
	/* the validity rule reads the persona (absent = the class lacks it: a Get answers the undefined-attribute rule) */
	expect(!omcid_attr_valid(&E.ctx, 5, 6) && !omcid_attr_valid(&E.ctx, 5, 9) && omcid_attr_valid(&E.ctx, 5, 5) &&
	       !omcid_attr_valid(&E.ctx, 256, 13) && omcid_attr_valid(&E.ctx, 256, 11),
	       "w1297 validity: the G-010G-R's cardholder lacks 6-9, its ONU-G 13 (option 0xff); ONU-G 11 is valid at 0xA0");
	{
		const struct omcid_persona *d = omcid_persona_find("dlink_dpn_fx3060v");
		omcid_test_persona_set(NULL);
		omcid_test_persona_set(d);
		expect(d && omcid_attr_valid(&E.ctx, 263, 13) && omcid_persona_class_fact(263) &&
		       (omcid_persona_class_fact(263)->not_uploaded & 0x0008) && !(omcid_persona_class_fact(263)->absent & 0x0008),
		       "w1297 validity: the DPN-FX3060V's ANI-G 13 is only left out of its upload (not_uploaded): still valid");
	}
	/*@ W1306 M2: the G-010G-R matches the padded equipment id a real unit most likely holds, and the typed plain one */
	expect(omcid_library_attach(omcid_persona_match("ALCL", "__________G-010G-R__"), NULL, 0) == g &&
	       omcid_library_attach(omcid_persona_match("ALCL", "G-010G-R"), NULL, 0) == g &&
	       omcid_library_attach(omcid_persona_match("ALCL", "_G-010G-R"), NULL, 0) != g,
	       "w1306 match: ALCL with '__________G-010G-R__' or 'G-010G-R' chooses the G-010G-R (not another padding)");
	omcid_olt_reset();
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_persona_w1297_pm);

/* ================================================================================= 312 FEC, 276 GAL, 343 energy */
static void t_pm_gtc_psm(void)
{
	struct omci_msg r;
	struct pf_ans *a;
	int i;
	env();
	parent(263, 0x8001);
	parent(266, 0x0400);
	mk_thr(8, 0x71, 0x78);
	ans_gtc(0x9000);
	a = ans(PM_IOC_GTC_STATUS_GET, 0, 1);
	a->img[0] = 1;   /* ds_fec_enable */
	F.n = 0;
	expect(create_pm(312, 0x8001, 8) == OMCI_MR_OK && create_pm(276, 0x0400, 8) == OMCI_MR_OK &&
	       create_pm(343, 0, 8) == OMCI_MR_OK, "312/276/343 create");
	i = fev(PM_IOC_GTC_THRESHOLD_SET, 0);
	expect(i >= 0 && get64w(F.ev[i].w, 0x28 / 4u) == 0x71 && get64w(F.ev[i].w, 0x30 / 4u) == 0x72 &&
	       get64w(F.ev[i].w, 0x38 / 4u) == 0x73 && get64w(F.ev[i].w, 0x40 / 4u) == 0x74 &&
	       get64w(F.ev[i].w, 0x48 / 4u) == 0x75, "312 thr: values 1..5 -> fec_error_corr..fec_seconds");
	i = fev(PM_IOC_GTC_THRESHOLD_SET, 1);
	expect(i >= 0 && get64w(F.ev[i].w, 0x88 / 4u) == 0x71, "276 thr: value 1 -> gtc drop");
	expect(nev(PM_IOC_GTC_THRESHOLD_SET) == 2, "343 thr_set is a stub (@0x427200)");
	F.n = 0;
	get(OMCI_ACT_GET, 312, 0x8001, 0x3e00, &r);
	i = fev(PM_IOC_GTC_COUNTER_GET, 0);
	expect(fev(PM_IOC_GTC_STATUS_GET, 0) >= 0 && i >= 0 && F.ev[i].w[0] == 0 && F.ev[i].w[1] == 0,
	       "312: GTC_STATUS_GET then GTC_COUNTER_GET {0, curr 0}");
	expect(get_be32(r.content + 3) == 0x9000u + 5 && get_be32(r.content + 7) == 0x9000u + 6 && get_be32(r.content + 11) == 0x9000u + 7 &&
	       get_be32(r.content + 15) == 0x9000u + 8 && get_be16(r.content + 19) == 0x9000u + 9,
	       "312: corrected bytes/words, uncorrectable, total (low 32), FEC seconds (low 16)");
	F.fail_cmd = PM_IOC_GTC_COUNTER_GET;
	F.fail_rc = -5;
	get(OMCI_ACT_GET, 312, 0x8001, 0x2000, &r);
	F.fail_cmd = 0;
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be32(mib_me_find(&E.mib, 312, 0x8001)->data + 3) == 0,
	       "312 failed read: the zeroed outputs were stored before the check (@0x416a82)");
	a = ans(PM_IOC_GTC_STATUS_GET, 0, 1);
	a->img[0] = 0;
	F.n = 0;
	get(OMCI_ACT_GET, 312, 0x8001, 0x2000, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0 && nev(PM_IOC_GTC_COUNTER_GET) == 0,
	       "312 with downstream FEC off: zeros, no counter read");
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 276, 0x0400, 0x2000, &r);
	i = fev(PM_IOC_GTC_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[1] == 1 && get_be32(r.content + 3) == 0x9000u + 0x88 / 8u, "276: gtc drop, curr 1");
	a = ans(PM_IOC_PSM_COUNTER_GET, 2, 4);
	put64w(a->img, 0, 0x0000000700000111ull);
	put64w(a->img, 2, 0x0000000800000222ull);
	F.n = 0;
	get(OMCI_ACT_GET_CURRENT, 343, 0, 0x3800, &r);
	i = fev(PM_IOC_PSM_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 0 && F.ev[i].w[1] == 1 && get_be32(r.content + 3) == 0x111 &&
	       get_be32(r.content + 7) == 0x222 && get_be32(r.content + 11) == 0, "343: PSM {0, curr} doze, cyclic sleep, energy 0");
}
OMCID_UTEST(t_pm_gtc_psm);

/* =============================================================================== Get error shapes */
static void t_pm_get_errors(void)
{
	struct omci_msg r;
	env();
	parent(11, 1);   /* no PPTP mapping: every counter read fails */
	expect(create_pm(89, 1, 0) == OMCI_MR_OK, "89 create");
	get(OMCI_ACT_GET, 89, 1, 0xe000, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 30) == 0xe000,
	       "Get with the counter read failing: result 9, attr mask 0, exec mask = requested");
	get(OMCI_ACT_GET, 89, 1, 0x1000, &r);   /*@ attribute 4: 89 has 3 (TASKS #686: no persona -> G.988's answer; stock2 1) */
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0x1000 &&
	       get_be16(r.content + 30) == 0, "Get of an attribute the class lacks: result 9, optional mask = it, execution mask 0");
	/* the PM Get answers by the same rule (omcid_get_result): the Huawei stack 9 with every mask 0, ma5671a_own stock2's 1 */
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	get(OMCI_ACT_GET, 89, 1, 0x1000, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0 &&
	       get_be16(r.content + 30) == 0, "Get of an attribute the class lacks, the Huawei stack: result 9, every mask 0");
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(omcid_persona_find("ma5671a_own"));
	get(OMCI_ACT_GET, 89, 1, 0x1000, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR && get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0 &&
	       get_be16(r.content + 30) == 0, "Get of an attribute the class lacks, ma5671a_own: result 1, every mask 0 (stock2)");
	omcid_test_persona_set(NULL);
	{
		u8 c[4];
		set_be16(c, 0x2000);
		set_be16(c + 2, 1);
		req(OMCI_ACT_SET, 89, 1, c, 4, &r);
		expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 3) == 0x2000, "Set of a read-only counter -> 9");
	}
}
OMCID_UTEST(t_pm_get_errors);

/* ===================================================================== 334/425 extended PM: the internal machinery */
static void ext_ctrl(u8 *c, u16 thr, u16 pclass, u16 pinst, u16 acc, u16 tca, u16 ctl)
{
	memset(c, 0, 16);
	set_be16(c, thr);
	set_be16(c + 2, pclass);
	set_be16(c + 4, pinst);
	set_be16(c + 6, acc);
	set_be16(c + 8, tca);
	set_be16(c + 10, ctl);
}

static void ext_answers(u32 tmu0, u32 sce, u32 lanbase)
{
	struct pf_ans *a = ans(PM_IOC_TMU_COUNTER_GET, 2, 4);
	a->img[0] = tmu0;
	a->img[1] = 1000;   /* dropped[1..3]: read only by the downstream helpers */
	a->img[2] = 2000;
	a->img[3] = 3000;
	a = ans(PM_IOC_SCE_COUNTER_GET, 2, 1);
	a->img[0] = sce;
	ans_lan(PM_IOC_LAN_TOTAL_COUNTER_GET, 1, lanbase);
}

static void t_pm_ext(void)
{
	struct omci_msg r;
	u8 c[16];
	int i;
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	mk_thr(7, 100, 0x1000);
	ext_answers(50, 10, 0x100);
	ext_ctrl(c, 7, 11, 1, 0, 0, 0);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 9, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "334 create on a PPTP UNI");
	/* the creation baseline (OMCID-FIX pm baseline at create): upstream UNI = TMU {1, base 3}, SCE {3, 3}, LAN total */
	i = fev(PM_IOC_TMU_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 1 && F.ev[i].w[1] == 3 && fev(PM_IOC_SCE_COUNTER_GET, 0) >= 0 &&
	       F.ev[fev(PM_IOC_SCE_COUNTER_GET, 0)].w[0] == 3 && F.ev[fev(PM_IOC_SCE_COUNTER_GET, 0)].w[1] == 3 &&
	       fev(PM_IOC_LAN_TOTAL_COUNTER_GET, 0) >= 0, "334 create: the US UNI baseline (TMU {1,3}, SCE {3,3}, LAN total)");
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3e00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 0,
	       "334 current interval starts at 0 (baseline taken)");
	/* traffic: TMU 50 -> 200; LAN totals +5 per field */
	ext_answers(200, 10, 0x105);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	expect(F.ntca == 1 && F.tcalen[0] == 48 && F.tca[0][2] == 0x10 && F.tca[0][3] == 0x0a && get_be16(F.tca[0] + 4) == 334 &&
	       get_be16(F.tca[0] + 6) == 9 && F.tca[0][8] == 0x80 && F.tca[0][39] == 0 && get_be16(F.tca[0]) == 0,
	       "334 drop events 150 > threshold 100 -> TCA 0 (OMCID-FIX tca table terminator): alarm MT 0x10, bit 0, seq 0");
	{
		struct omci_msg m;
		expect(omci_parse(F.tca[0], 48, &m) == 0, "334 TCA frame: a valid baseline frame (MIC)");
	}
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3e00, &r);
	expect(get_be32(r.content + 3) == 150 && get_be32(r.content + 7) == 5 && get_be32(r.content + 11) == 15,
	       "334 current: drop 150, octets +5, frames (rx+fcs+oversized) +15");
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	expect(F.ntca == 1, "334: a crossed TCA is not re-sent within the interval");
	/* interval end: CURR -> HIST, TCA bitmap re-sent whole then cleared — after an extended request has latched the
	 * extended notification format, the TCA goes out extended (the format is read at send time, ctx+4420) */
	{
		struct omci_msg em;
		memset(&em, 0, sizeof em);
		em.dev_id = OMCI_DEV_EXTENDED;
		omcid_notify_rx(&em);
	}
	omcid_pm_interval_end_event(&E.ctx, &E.mib);
	expect(F.ntca == 2 && F.tcalen[1] == 43 && F.tca[1][3] == 0x0b && F.tca[1][10] == 0x80,
	       "334 interval end: the TCA bitmap re-sent (interval_end_walker @0x40f590), EXTENDED after the latch");
	omcid_notify_format_reset();
	get(OMCI_ACT_GET, 334, 9, 0xa000, &r);
	expect(r.content[3] == 0 && get_be32(r.content + 4) == 150, "334 Get (history): iet 0 (first interval), drop 150");
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x2000, &r);
	expect(get_be32(r.content + 3) == 0, "334 current after the interval end: 0");
	/*@ accumulation disable bit 1 (attribute 3) — OMCID-FIX(ext pm disable bits) */
	ext_ctrl(c, 7, 11, 1, 0x0001, 0, 0);
	{
		u8 sc[18];
		set_be16(sc, 0x4000);
		memcpy(sc + 2, c, 16);
		req(OMCI_ACT_SET, 334, 9, sc, 18, &r);
		expect(r.content[0] == OMCI_MR_OK, "334 Set control block");
	}
	ext_answers(300, 10, 0x10a);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3000, &r);
	expect(get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 5, "334: attribute 3 accumulation disabled, 4 still counts");
	/*@ accumulation-disable bit 16: reset the counters now, the bit self-clears (@0x40fdba-0x40fe08) */
	ext_ctrl(c, 7, 11, 1, 0x8000, 0, 0);
	{
		u8 sc[18];
		set_be16(sc, 0x4000);
		memcpy(sc + 2, c, 16);
		req(OMCI_ACT_SET, 334, 9, sc, 18, &r);
	}
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x5000, &r);
	expect(get_be16(r.content + 9) == 0 && get_be32(r.content + 19) == 0, "334 reset bit: counters 0, the bit read back clear");
	/* a bad parent in a Set: parameter error, control block kept */
	ext_ctrl(c, 7, 12, 1, 0, 0, 0);
	{
		u8 sc[18];
		set_be16(sc, 0x4000);
		memcpy(sc + 2, c, 16);
		req(OMCI_ACT_SET, 334, 9, sc, 18, &r);
		expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x4000, "334 Set with parent class 12 -> 3");
	}
	get(OMCI_ACT_GET, 334, 9, 0x4000, &r);
	expect(get_be16(r.content + 5) == 11, "334 attribute 2 reads the kept control block (parent class 11)");
}
OMCID_UTEST(t_pm_ext);

/*@ W906 (#658, W901 F6): the UNI -> port map the extended-PM counters read is the DRIVER's (ctx->portmap), not a copy of its own:
 * with the driver's map {4, 2 3 0 1}, UNI index 0 is LAN port 2 — the upstream baseline reads TMU {1, base[2] = 1} and SCE
 * {3, 1}, the downstream one the egress queues 0x90.. (base[2]); a UNI index past the map's count reads nothing.
 * Until W906 the PM group kept {4, 0 1 2 3} whatever the driver said (its setter was never called): base 3, queues 0x80.. */
static void t_pm_ext_portmap(void)
{
	static const u8 map[4] = { 2, 3, 0, 1 };
	struct omci_msg r;
	u8 c[16];
	int i;
	env();
	portmap_set(&E.ctx, 4, map);
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	mk_thr(7, 100, 0x1000);
	ext_answers(50, 10, 0x100);
	ext_ctrl(c, 7, 11, 1, 0, 0, 0);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 9, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "334 create (driver map 2 3 0 1)");
	i = fev(PM_IOC_TMU_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 1 && F.ev[i].w[1] == 1, "334 create: UNI 0 is LAN port 2 -> TMU {1, 1} (not {1, 3})");
	i = fev(PM_IOC_SCE_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 3 && F.ev[i].w[1] == 1, "334 create: ... and SCE {3, 1}");
	/* downstream (control bit 2): the egress queues of port 2 */
	ext_ctrl(c, 7, 11, 1, 0, 0, 0x0002);
	ext_answers(50, 10, 0x100);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 10, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "334 create downstream");
	i = fev(PM_IOC_TMU_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 0 && F.ev[i].w[1] == 0x90, "334 downstream: LAN port 2's egress queues start at 0x90");
	/* a driver map with fewer UNIs than the mapper's index: no port, nothing read */
	portmap_set(&E.ctx, 0, NULL);
	ext_ctrl(c, 7, 11, 1, 0, 0, 0);
	F.n = 0;
	(void)req(OMCI_ACT_CREATE, 334, 11, c, 16, &r);
	expect(fev(PM_IOC_TMU_COUNTER_GET, 0) < 0 && fev(PM_IOC_LAN_TOTAL_COUNTER_GET, 0) < 0,
	       "334 create on a UNI the driver's map lacks: no counter read");
}
OMCID_UTEST(t_pm_ext_portmap);

static void t_pm_ext_modes(void)
{
	struct omci_msg r;
	u8 c[16];
	int i;
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 1);
	ext_answers(0, 0, 0x200);
	/* downstream (control bit 2) + continuous accumulation (bit 1): the 8 egress queues of LAN 1's port (base 0x88) */
	ext_ctrl(c, 0, 11, 1, 0, 0, 3);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 425, 2, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "425 create (DS, continuous)");
	expect(nev(PM_IOC_TMU_COUNTER_GET) == 8 && F.ev[fev(PM_IOC_TMU_COUNTER_GET, 0)].w[0] == 0 &&
	       F.ev[fev(PM_IOC_TMU_COUNTER_GET, 0)].w[1] == 0x88 && F.ev[fev(PM_IOC_TMU_COUNTER_GET, 7)].w[1] == 0x8f,
	       "425 DS: TMU {0, q} for q = 0x88..0x8f");
	ext_answers(4, 0, 0x205);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 425, 2, 0xb000, &r);   /* 1, 3, 4 */
	expect(r.content[0] == OMCI_MR_OK && r.content[3] == 0 && ben(r.content + 4, 8) == 8u * (4 + 1000 + 2000 + 3000) - 8u * 6000 &&
	       ben(r.content + 12, 8) == 5, "425: iet 0 (continuous), drop = 8 queues' delta, octets (tx_bytes) +5, u64");
	omcid_pm_interval_end_event(&E.ctx, &E.mib);
	get(OMCI_ACT_GET_CURRENT, 425, 2, 0x2000, &r);
	expect(ben(r.content + 3, 8) == 32, "425 continuous: the interval end does not reset it");
	/* a total going backwards on a 64-bit attribute with 2^32 <= old < 2^40: wrap at 0xff_ffffffff (OMCID-FIX pm wrap 40-bit) */
	ext_answers(4, 0, 0x100);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 425, 2, 0x1000, &r);
	expect(ben(r.content + 3, 8) == 5u + 0x10000000000ull - 0x105u, "425: octets wrap at 0xff_ffffffff");
	ext_answers(4, 0, 0x205);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	/* unavailable LAN totals (-6011): data kept, success */
	F.fail_cmd = PM_IOC_LAN_TOTAL_COUNTER_GET;
	F.fail_rc = -6011;
	get(OMCI_ACT_GET_CURRENT, 425, 2, 0x2000, &r);
	expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == 32, "425: counters unavailable -> kept, success");
	F.fail_cmd = 0;
	/* a 334 on a bridge port of the ANI side: frames = SCE {6, bp} */
	bridge_port(0x0601, 1, 1, 9, 2, 0);
	ext_ctrl(c, 0, 47, 0x0601, 0, 0, 0);
	ext_answers(0, 77, 0x200);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 3, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "334 on an ANI-side bridge port");
	i = fev(PM_IOC_SCE_COUNTER_GET, 0);
	expect(i >= 0 && F.ev[i].w[0] == 6 && F.ev[i].w[1] == 9, "334/47 US ANI side: SCE {6, bp 9}");
	ext_ctrl(c, 0, 400, 1, 0, 0, 0);
	expect(req(OMCI_ACT_CREATE, 334, 4, c, 16, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "334 with an unsupported parent class -> processing error (-14)");
}
OMCID_UTEST(t_pm_ext_modes);

/*@ HN8145X6N's extended PM (bin/omci OMCI_ME_ExtendEthPMCreate @0x5af10, OMCI_ExtendPM_GetStatFromHardWare @0x5a8b0): the parent
 * class list includes ANI-G 263, xDSL 98, 162 and private 65297, a shown-only PPTP UNI 0x0102 is a parent the OLT sees (its
 * counters read 0 with no driver call), an ANI-G parent reads 0 success, and an unsupported parent class answers 3 */
static void t_pm_ext_huawei(void)
{
	struct omci_msg r;
	struct omcid_present_ent pe;
	u8 c[16], sc[18];
	const struct omcid_persona *p = omcid_persona_find("huawei_hn8145x6n");
	env();
	omcid_test_persona_set(p);
	expect(p && omcid_persona_quirk(OMCID_PQ_EXT_PM_ANY_PARENT), "pm huawei: the HN8145X6N model takes ext_pm_any_parent");
	parent(263, 0x8001);
	omcid_present_reset();
	memset(&pe, 0, sizeof pe);
	pe.kind = OMCID_PRESENT_SHOWN;
	pe.me.class_id = 11;
	pe.me.instance = 0x0102;
	expect(omcid_present_add(&pe) == 0, "pm huawei: shown-only PPTP UNI 0x0102 presented");
	mk_thr(7, 100, 0x1000);
	ext_ctrl(c, 7, 11, 0x0102, 0, 0, 0);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 9, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "pm huawei: 334 Create on the shown-only PPTP UNI 0x0102 -> 0");
	expect(F.n == 0, "pm huawei: the shown-only UNI's counters issue no driver call");
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3e00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 0,
	       "pm huawei: 334 Get on the shown-only UNI reads 0, success");
	ext_ctrl(c, 7, 263, 0x8001, 0, 0, 0);
	F.n = 0;
	expect(req(OMCI_ACT_CREATE, 334, 10, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "pm huawei: 334 Create on ANI-G 263 #0x8001 -> 0");
	get(OMCI_ACT_GET_CURRENT, 334, 10, 0x3e00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0 && get_be32(r.content + 7) == 0,
	       "pm huawei: 334 Get on the ANI-G parent reads 0, success");
	ext_ctrl(c, 7, 400, 1, 0, 0, 0);
	expect(req(OMCI_ACT_CREATE, 334, 11, c, 16, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "pm huawei: 334 Create with an unsupported parent class -> 3");
	ext_ctrl(c, 7, 46, 1, 0, 0, 0);
	set_be16(sc, 0x4000);
	memcpy(sc + 2, c, 16);
	expect(req(OMCI_ACT_SET, 334, 9, sc, 18, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 3) == 0x4000, "pm huawei: 334 Set with parent class 46 -> 9, mask attr2");
	omcid_present_reset();
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_pm_ext_huawei);

/* =============================================================================== 135 IP host monitoring data */
static u32 iph_v[6];
static int iph_src(u16 me, u32 out[6], void *user)
{
	(void)me; (void)user;
	memcpy(out, iph_v, sizeof iph_v);
	return 0;
}

static void t_pm_iphost(void)
{
	struct omci_msg r;
	u8 c[28];
	env();
	omcid_pm_set_iphost_source(iph_src, NULL);
	parent(134, 1);
	memset(iph_v, 0, sizeof iph_v);
	iph_v[0] = 3;
	expect(create_pm(135, 1, 2) == OMCI_MR_OK, "135 create");
	memset(c, 0, sizeof c);
	c[3] = 5;    /* threshold 1 (ICMP errors) = 5 */
	c[11] = 1;   /* threshold 3 (DHCP timeouts) = 1 */
	expect(req(OMCI_ACT_CREATE, PM_CLS_THR1, 2, c, 28, &r) == 0, "273 created after the PM ME: the walk applies it");
	iph_v[0] = 10;   /* +7 ICMP errors */
	iph_v[1] = 3;    /* +3 DNS errors: threshold 2 is 0 -> never a TCA */
	iph_v[2] = 4;    /* +4 DHCP timeouts */
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	expect(F.ntca == 2 && F.tca[0][8] == 0x40 && F.tca[1][8] == 0x10,
	       "135: ICMP 7 > 5 -> TCA 1, DHCP 4 > 1 -> TCA 3 (G.988 numbers 1..6), DNS (threshold 0) none");
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	expect(F.ntca == 2, "135: no re-send while the bits are set");
	expect(omcid_pm_sync_time(&E.ctx, &E.mib) == 0, "135: sync time");
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	expect(F.ntca == 4, "135: sync time cleared the TCA bits (@0x4203d4): the still-crossed counters alert again");
	iph_v[2] = 0xffff;
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	iph_v[2] = 5;      /* the u16 source wrapped: +6 on top of 0xffff -> saturates */
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 135, 1, 0x0800, &r);
	expect(get_be16(r.content + 3) == 0xffff, "135: DHCP timeouts saturate at 0xffff (attr_add)");
	iph_v[2] = 4;
	get(OMCI_ACT_GET_CURRENT, 135, 1, 0x3800, &r);
	expect(get_be32(r.content + 3) == 7 && get_be32(r.content + 7) == 3, "135 current: ICMP 7, DNS 3");
	F.n = 0;
	omcid_pm_set_iphost_source(NULL, NULL);
	get(OMCI_ACT_GET_CURRENT, 135, 1, 0x2000, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED, "135 without a counter source: the read fails");
}
OMCID_UTEST(t_pm_iphost);

/*@ ============================================================== 135's counter source on the unit (W986)
 * The daemon wires omcid_pm_iphost_proc over the real /proc files; here the same function reads fixtures through its seam:
 *  · fixtures/proc_net/r660_{snmp,netstat} — /proc/net/snmp and /proc/net/netstat as a tester's r660 (kernel 6.18) logger
 *    report recorded them (port_scoping/tester_logs/2026-10-28_r660_meo_jpatriarca/4320.scrubbed.txt, the two sections, byte
 *    copies; counters only);
 *  · fixtures/proc_net/k310_netstat — stock2's kernel's TcpExt header: the 94 names in the order 3.10.108's vmlinux holds them
 *    (unpacked/stock2/kernel.uImage, its snmp4_net_list strings from SyncookiesFailed on, after SyncookiesSent / SyncookiesRecv),
 *    with the value of name k = 1000 + k.
 * The expected values are RE-STATED from the files' own header lines, not from the code under test: stock2's reader takes
 * Icmp column 1 and TcpExt column 60 (DATA @0x419264 / @0x419274), which on 3.10 is TCPAbortOnMemory — the value ours must
 * report on both kernels. */
#define PNFIX "src/omcid/test/fixtures/proc_net/"
static struct { const char *snmp, *netstat; u32 nread; } PN;

static long pn_slurp(const char *path, char *buf, u32 cap)
{
	FILE *f = fopen(path, "rb");
	size_t n;
	if (!f)
		return -2;
	n = fread(buf, 1, cap - 1, f);
	fclose(f);
	buf[n] = 0;
	return (long)n;
}

static long pn_read(const char *path, char *buf, u32 cap, void *user)
{
	const char *src = NULL;
	(void)user;
	PN.nread++;
	if (strcmp(path, "/proc/net/snmp") == 0)
		src = PN.snmp;
	else if (strcmp(path, "/proc/net/netstat") == 0)
		src = PN.netstat;
	if (!src)
		return -2;   /* -ENOENT */
	if (src[0] == '@')
		return pn_slurp(src + 1, buf, cap);
	if (strlen(src) >= cap)
		return -27;  /* -EFBIG */
	strcpy(buf, src);
	return (long)strlen(src);
}

/* a copy of the fixture whose value line under `prefix` is replaced by 1000 + index (the header line kept) */
static void pn_numbered(const char *path, const char *prefix, char *out, u32 cap)
{
	static char raw[8192];
	char *p, *e, *o = out;
	u32 k = 0;
	bool hdr = false;
	expect(pn_slurp(path, raw, sizeof raw) > 0, "iphost src: fixture read");
	for (p = raw; *p; p = *e ? e + 1 : e) {
		e = strchr(p, '\n');
		if (!e)
			e = p + strlen(p);
		if (strncmp(p, prefix, strlen(prefix)) == 0 && hdr) {
			char *q = p + strlen(prefix);
			o += snprintf(o, cap - (u32)(o - out), "%s", prefix);
			while (q < e) {
				while (q < e && *q == ' ')
					q++;
				if (q >= e)
					break;
				while (q < e && *q != ' ')
					q++;
				o += snprintf(o, cap - (u32)(o - out), " %u", 1000u + k++);
			}
			o += snprintf(o, cap - (u32)(o - out), "\n");
			continue;
		}
		if (strncmp(p, prefix, strlen(prefix)) == 0)
			hdr = true;
		o += snprintf(o, cap - (u32)(o - out), "%.*s\n", (int)(e - p), p);
	}
}

/* the index of `name` in the header line under `prefix` of a fixture, counted here (the test's own reading of the file) */
static int pn_index(const char *path, const char *prefix, const char *name)
{
	static char raw[8192];
	char *p, *tok, *save = NULL;
	int k = 0;
	expect(pn_slurp(path, raw, sizeof raw) > 0, "iphost src: fixture read");
	p = strstr(raw, prefix);
	if (!p)
		return -1;
	*strchr(p, '\n') = 0;
	for (tok = strtok_r(p + strlen(prefix), " ", &save); tok; tok = strtok_r(NULL, " ", &save), k++)
		if (strcmp(tok, name) == 0)
			return k;
	return -1;
}

static void t_pm_iphost_proc(void)
{
	static char snmp[4096], netstat[8192];
	struct omcid_pm_iphost_files files = { pn_read, NULL };
	struct omci_msg r;
	u32 v[6], x;
	int i618 = pn_index(PNFIX "r660_netstat", "TcpExt:", "TCPAbortOnMemory");
	int icmp = pn_index(PNFIX "r660_snmp", "Icmp:", "InErrors");
	expect(i618 == 56 && icmp == 1 && pn_index(PNFIX "k310_netstat", "TcpExt:", "TCPAbortOnMemory") == 60,
	       "iphost src: the fixtures' headers — TCPAbortOnMemory is 6.18's 56th and 3.10's 60th (stock2's column), InErrors 1");

	/* the recorded files as they are (every counter 0 in that capture): the read succeeds */
	PN.snmp = "@" PNFIX "r660_snmp";
	PN.netstat = "@" PNFIX "r660_netstat";
	memset(v, 0xa5, sizeof v);
	expect(omcid_pm_iphost_proc(0, v, &files) == 0 && v[0] == 0 && v[4] == 0, "iphost src: the r660 capture reads");
	expect(v[1] == 0 && v[2] == 0 && v[3] == 0 && v[5] == 0, "iphost src: DNS / DHCP / IP conflict / internal read 0");

	/* numbered values: each counter is the one its NAME says */
	pn_numbered(PNFIX "r660_snmp", "Icmp:", snmp, sizeof snmp);
	pn_numbered(PNFIX "r660_netstat", "TcpExt:", netstat, sizeof netstat);
	PN.snmp = snmp;
	PN.netstat = netstat;
	expect(omcid_pm_iphost_proc(0, v, &files) == 0 && v[0] == 1001u && v[4] == 1056u,
	       "iphost src (6.18): ICMP errors = Icmp InErrors (1001), out of memory = TCPAbortOnMemory (1056, not column 60's 1060)");
	PN.netstat = "@" PNFIX "k310_netstat";
	expect(omcid_pm_iphost_proc(0, v, &files) == 0 && v[4] == 1060u,
	       "iphost src (3.10 header): TCPAbortOnMemory = the 61st value, the counter stock2's column 60 reads");

	/*@ stock2's failure rules (@0x419050): a file it cannot open or a value line that does not parse fails the read; a
	 * prefix line pair that is absent reads 0 */
	PN.netstat = NULL;
	expect(omcid_pm_iphost_proc(0, v, &files) == -1, "iphost src: no /proc/net/netstat -> the read fails");
	PN.netstat = netstat;
	PN.snmp = "Ip: Forwarding\nIp: 1\n";
	expect(omcid_pm_iphost_proc(0, v, &files) == 0 && v[0] == 0 && v[4] == 1056u, "iphost src: no Icmp lines -> ICMP 0");
	PN.snmp = "Icmp: InMsgs InErrors\nIcmp: 5\n";
	expect(omcid_pm_iphost_proc(0, v, &files) == -1, "iphost src: a value line short of the column -> fails");
	PN.snmp = "Icmp: InMsgs InErrors\nIcmp: 5 x7\n";
	expect(omcid_pm_iphost_proc(0, v, &files) == -1, "iphost src: a value that is not a number -> fails");
	PN.snmp = "Icmp: InMsgs InErrors\n";
	expect(omcid_pm_iphost_proc(0, v, &files) == 0 && v[0] == 0, "iphost src: a header without its value line -> 0");
	expect(omcid_pm_proc_counter("Icmp: InMsgs\nIcmp: 5\n", "Icmp:", "InErrors", &x) == 1 && x == 0,
	       "iphost src: a name the kernel does not print -> absent, 0");
	expect(omcid_pm_proc_counter("IcmpMsg: InType3\nIcmpMsg: 9\nIcmp: InMsgs InErrors\nIcmp: 5 6\n", "Icmp:", "InErrors", &x)
	       == 0 && x == 6, "iphost src: IcmpMsg lines are not Icmp lines");
	expect(omcid_pm_iphost_proc(0, v, NULL) == -1, "iphost src: no file seam -> fails");

	/* through ME 135: the PM group with this source answers, and the counters reach attributes 3 and 7 */
	env();
	omcid_pm_set_iphost_source(omcid_pm_iphost_proc, &files);
	PN.snmp = "Icmp: InMsgs InErrors\nIcmp: 0 10\n";
	PN.netstat = "TcpExt: SyncookiesSent TCPAbortOnMemory\nTcpExt: 0 20\n";
	parent(134, 0);
	expect(create_pm(135, 0, 0) == OMCI_MR_OK, "135 create (the source)");
	PN.snmp = "Icmp: InMsgs InErrors\nIcmp: 0 13\n";
	PN.netstat = "TcpExt: SyncookiesSent TCPAbortOnMemory\nTcpExt: 0 22\n";
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	PN.nread = 0;
	get(OMCI_ACT_GET_CURRENT, 135, 0, 0x2000 | 0x0200, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 3 && get_be16(r.content + 7) == 2,
	       "135 current with the source: OK, ICMP errors +3, out of memory +2");
	expect(PN.nread >= 2, "135 current: the files were read");
	get(OMCI_ACT_GET, 135, 0, 0x2000, &r);
	expect(r.content[0] == OMCI_MR_OK, "135 Get (the previous interval) with the source: OK");
	omcid_pm_set_iphost_source(NULL, NULL);
}
OMCID_UTEST(t_pm_iphost_proc);

/* ======================================================================== intervals, sync time, threshold walk */
static void t_pm_intervals(void)
{
	struct omci_msg r;
	int i;
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	expect(create_pm(89, 1, 0) == OMCI_MR_OK, "89 create");
	omcid_pm_tick(&E.ctx, &E.mib, 899999);
	expect(omcid_pm_interval_end_time() == 0, "tick: 899999 ms is not yet an interval");
	omcid_pm_tick(&E.ctx, &E.mib, 1);
	expect(omcid_pm_interval_end_time() == 1, "tick: > 899999 ms -> interval end time + 1 (@0x40f508)");
	omcid_pm_interval_end_event(&E.ctx, &E.mib);
	expect(omcid_pm_interval_end_time() == 0, "event 14: iet = the api counter (0), post-increment (@0x434014)");
	omcid_pm_interval_end_event(&E.ctx, &E.mib);
	expect(omcid_pm_interval_end_time() == 1, "event 14 again: 1");
	get(OMCI_ACT_GET, 89, 1, 0x8000, &r);
	expect(r.content[3] == 1, "PM attribute 1 reads the interval end time");
	F.n = 0;
	expect(omcid_pm_sync_time(&E.ctx, &E.mib) == 0 && omcid_pm_interval_end_time() == 0, "sync time: iet 0");
	i = fev(PM_IOC_ONU_SYNC_TIME_SET, 0);
	expect(i >= 0 && F.ev[i].size == 8 && get_be32((const u8 *)&F.ev[i].w[0]) == 1 && F.ev[i].w[1] == 0,
	       "sync time: ONU_SYNC_TIME_SET {1, 0} (big-endian words, the equipment group's writer)");
	omcid_pm_interval_end_event(&E.ctx, &E.mib);
	expect(omcid_pm_interval_end_time() == 0, "after sync time the api counter restarts at 0");
	{
		struct omci_msg m;
		struct omci_rsp rsp;
		u8 f[48];
		mk_req(f, 1, OMCI_ACT_SYNC_TIME, 256, 0, NULL, 0);
		omci_parse(f, 48, &m);
		omci_rsp_start(&rsp, &m);
		F.fail_cmd = PM_IOC_ONU_SYNC_TIME_SET;
		F.fail_rc = -5;
		(void)omcid_onu_g_sync_time(&E.ctx, &E.mib, NULL, &m, &rsp);
		expect(rsp.content[0] == 1,
		       "sync time action: a driver failure answers 1");
		F.fail_cmd = 0;
	}
}
OMCID_UTEST(t_pm_intervals);

static void t_pm_thr_walk(void)
{
	struct omci_msg r;
	u8 c[6];
	int i;
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	ans_lan(PM_IOC_LAN_THRESHOLD_GET, 1, 0);
	expect(create_pm(89, 1, 3) == OMCI_MR_OK && create_pm(296, 1, 4) == OMCI_MR_OK, "89 (thr 3) / 296 (thr 4) create");
	mk_thr(3, 0x91, 0x98);
	F.n = 0;
	set_be16(c, 0x8000);
	c[2] = 0; c[3] = 0; c[4] = 0x0a; c[5] = 0xbc;
	expect(req(OMCI_ACT_SET, PM_CLS_THR1, 3, c, 6, &r) == 0 && r.content[0] == OMCI_MR_OK, "273 Set value 1");
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 0);
	expect(nev(PM_IOC_LAN_THRESHOLD_SET) == 1 && i >= 0 && get64w(F.ev[i].w, 1 + 0x88 / 4u) == 0x0abc,
	       "273 update: only the PM ME pointing at instance 3 gets the new value");
	/* a Set of attribute 2 re-targets the thresholds (OMCID-FIX pm thr id: stock2 used instance 0 for these classes) */
	F.n = 0;
	set_be16(c, 0x4000);
	set_be16(c + 2, 3);
	req(OMCI_ACT_SET, 296, 1, c, 4, &r);
	i = fev(PM_IOC_LAN_THRESHOLD_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && i >= 0 && get64w(F.ev[i].w, 1 + 0x10 / 4u) == 0x92,
	       "296 Set attribute 2 = 3: its thresholds from instance 3");
}
OMCID_UTEST(t_pm_thr_walk);

static void t_pm_tca_frame(void)
{
	u8 bm[28], f[64];
	int n;
	memset(bm, 0, sizeof bm);
	bm[0] = 0x80;
	bm[27] = 0x01;
	n = omcid_pm_tca_frame(f, sizeof f, true, 334, 0x1234, bm);
	expect(n == 43 && f[2] == 0x10 && f[3] == 0x0b && get_be16(f + 8) == 29 && f[10] == 0x80 && f[37] == 0x01 && f[38] == 0,
	       "TCA extended: device 0x0B, length 29, bitmap @10, seq @38 (@0x40a3c2)");
	n = omcid_pm_tca_frame(f, sizeof f, false, 24, 1, bm);
	expect(n == 48 && f[35] == 0x01 && f[36] == 0 && f[39] == 0 && get_be32(f + 40) == 0x28,
	       "TCA baseline: bitmap 8..35, 36..39 zero (seq 0), trailer 0x28");
}
OMCID_UTEST(t_pm_tca_frame);

/*@ W874: PM contexts past the 128 static ones — stock2 mallocs each PM ME's context (76 B @0x40f928) with no count limit. Checks
 * named "w874 pm" (the mutants' group). */
static long w874_pm_kb = -1;
static long w874_pm_mem(void *user) { (void)user; return w874_pm_kb; }
static void t_w874_pm(void)
{
	struct omci_msg r;
	u32 ok = 0, k;
	int rc = OMCI_MR_OK;
	env();
	omcid_rows_mem_set(NULL, NULL);
	for (k = 0; k < 200; k++) {
		(void)parent(11, (u16)(0x0101 + k));
		ok += create_pm(24, (u16)(0x0101 + k), 0) == OMCI_MR_OK;
	}
	expect(ok == 200, "w874 pm: 200 PM MEs (Ethernet PMHD) created — the 129th past the old 128 contexts");
	expect(req(OMCI_ACT_DELETE, 24, 0x0101 + 150, NULL, 0, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       req(OMCI_ACT_DELETE, 24, 0x0101 + 199, NULL, 0, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       create_pm(24, 0x0101 + 199, 0) == OMCI_MR_OK && create_pm(24, 0x0101 + 150, 0) == OMCI_MR_OK,
	       "w874 pm: deletes in the middle and at the end, re-created (the contexts past 128 compacted and reused)");
	/* the floor: the PM create past the held chunk answers 6 (stock2's -4) */
	omcid_rows_mem_set(w874_pm_mem, NULL);
	w874_pm_kb = (long)OMNG_MEM_FLOOR_KB;
	for (k = 200; k < 2000 && rc == OMCI_MR_OK; k++) {
		(void)parent(11, (u16)(0x0101 + k));
		rc = create_pm(24, (u16)(0x0101 + k), 0);
	}
	expect(rc == OMCI_MR_DEVICE_BUSY && !mib_me_find(&E.mib, 24, (u16)(0x0101 + k - 1u)),
	       "w874 pm: under the floor the PM Create past the held chunk answers 6, no ME left");
	omcid_rows_mem_set(NULL, NULL);
	w874_pm_kb = -1;
	mib_init(&E.mib);
	mib_free(&E.mib);
}
OMCID_UTEST(t_w874_pm);

/*@ PRX300 (omcid_pm.h OMCID_PM_*): MaxLinear's PM rules against stock2's — the clamp of a driver-kept count narrowed into its
 * attribute (8311 omcid @0x2fcc0), and Synchronize time clearing an INTERNAL class's intervals with a new baseline
 * (pm_me_reset @0x30930). With no rule set every answer stays stock2's. */
static void t_pm_maxlinear_rules(void)
{
	struct omci_msg r;
	struct pf_ans *a;
	struct me *ctp;
	u8 c[16];
	env();
	omcid_pm_set_rules(0);
	/* ---- 312: a FEC count over 32 bits (XGS-PON's ~4.5e9 codewords in an interval) */
	parent(263, 0x8001);
	mk_thr(8, 0x71, 0x78);
	a = ans(PM_IOC_GTC_STATUS_GET, 0, 1);
	a->img[0] = 1;
	a = ans(PM_IOC_GTC_COUNTER_GET, 2, 42);
	put64w(a->img, 0x28 / 4u, 0x0000000100000005ull);   /* corrected bytes */
	put64w(a->img, 0x30 / 4u, 7u);                      /* corrected codewords */
	put64w(a->img, 0x40 / 4u, 4511704527ull);           /* total codewords */
	expect(create_pm(312, 0x8001, 8) == OMCI_MR_OK, "rules: 312 create");
	get(OMCI_ACT_GET, 312, 0x8001, 0x3c00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 5u && get_be32(r.content + 7) == 7u &&
	       get_be32(r.content + 15) == (u32)4511704527ull, "rules 0 (stock2): 312 counts over 32 bits keep their low 32");
	omcid_pm_set_rules(OMCID_PM_CLAMP);
	get(OMCI_ACT_GET, 312, 0x8001, 0x3c00, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0xffffffffu && get_be32(r.content + 7) == 7u &&
	       get_be32(r.content + 15) == 0xffffffffu, "OMCID_PM_CLAMP: 312 counts over 32 bits read 0xffffffff, the rest exact");
	/* ---- 267: a byte count over the 5-byte attribute */
	ctp = mib_me_create(&E.mib, 268, 0x0300, NULL);
	expect(ctp != NULL, "rules: CTP 268 created");
	if (!ctp)
		return;
	set_be16(ctp->data, 1100);
	expect(omci_qos_map_explicit(&E.ctx, QOS_MAP_GEMCTP, 0x0300, (1100u << 16) | 17u) == OMCI_API_SUCCESS, "rules: CTP map");
	a = ans(PM_IOC_GEM_COUNTER_GET, 3, 8);
	put64w(a->img, 0, 0x20u);                            /* rx_frames */
	put64w(a->img, 2, 0x0000012300000000ull);            /* rx_bytes: over 40 bits */
	mk_thr(6, 0x61, 0x68);
	expect(create_pm(267, 0x0300, 6) == OMCI_MR_OK, "rules: 267 create");
	omcid_pm_set_rules(0);
	get(OMCI_ACT_GET, 267, 0x0300, 0x0c00, &r);
	expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 5) == 0x20u && ben(r.content + 8, 5) == 0x2300000000ull,
	       "rules 0: 267 received blocks keep their low 40 bits");
	omcid_pm_set_rules(OMCID_PM_CLAMP);
	get(OMCI_ACT_GET, 267, 0x0300, 0x0c00, &r);
	expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 5) == 0x20u && ben(r.content + 8, 5) == 0xffffffffffull,
	       "OMCID_PM_CLAMP: 267 received blocks read the 5-byte maximum, received packets exact");
	/* ---- 334 (INTERNAL) across Synchronize time */
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	mk_thr(7, 100, 0x1000);
	ext_answers(50, 10, 0x100);
	ext_ctrl(c, 7, 11, 1, 0, 0, 0);
	expect(req(OMCI_ACT_CREATE, 334, 9, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "rules: 334 create");
	ext_answers(200, 10, 0x105);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	omcid_pm_interval_end_event(&E.ctx, &E.mib);         /* history: drop 150 */
	ext_answers(260, 10, 0x107);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);                 /* current: drop 60 */
	omcid_pm_set_rules(0);
	omcid_pm_sync_reset(&E.ctx, &E.mib);
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x2000, &r);
	expect(get_be32(r.content + 3) == 60u, "rules 0: Synchronize time keeps 334's current interval (drop 60)");
	get(OMCI_ACT_GET, 334, 9, 0xa000, &r);
	expect(r.content[3] == 0 && get_be32(r.content + 4) == 150u, "rules 0: and its previous interval (drop 150)");
	omcid_pm_set_rules(OMCID_PM_SYNC_CLEARS);
	omcid_pm_sync_reset(&E.ctx, &E.mib);
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3000, &r);
	expect(get_be32(r.content + 3) == 0u && get_be32(r.content + 7) == 0u, "OMCID_PM_SYNC_CLEARS: 334 current 0 after it");
	get(OMCI_ACT_GET, 334, 9, 0xa000, &r);
	expect(r.content[3] == 0 && get_be32(r.content + 4) == 0u, "OMCID_PM_SYNC_CLEARS: 334 previous interval 0 after it");
	ext_answers(300, 10, 0x108);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3000, &r);
	expect(get_be32(r.content + 3) == 40u && get_be32(r.content + 7) == 1u,
	       "OMCID_PM_SYNC_CLEARS: the next tick counts from the sync's baseline (drop 260 -> 300, octets +1)");
	/* the clamp narrows what the OLT reads, never an INTERNAL class's absolute snapshot: the LAN totals here are over 32 bits
	 * (cv: word i+1 in the high half), so a clamped 4-byte snapshot would stop at 0xffffffff and count nothing */
	omcid_pm_set_rules(OMCID_PM_CLAMP | OMCID_PM_SYNC_CLEARS);
	ext_answers(320, 10, 0x10b);
	omcid_pm_tick(&E.ctx, &E.mib, 1000);
	get(OMCI_ACT_GET_CURRENT, 334, 9, 0x3000, &r);
	expect(get_be32(r.content + 3) == 60u && get_be32(r.content + 7) == 4u,
	       "OMCID_PM_CLAMP: 334 still counts from its over-32-bit LAN totals (drop 300 -> 320, octets +3)");
	omcid_pm_set_rules(0);
}
OMCID_UTEST(t_pm_maxlinear_rules);

/*@ PRX300 OMCID_PM_EXT_UNI (omcid_pm.h): the extended PM on a UNI-side bridge port (this OLT's 425s: parent 47, one per
 * direction) and on a PPTP UNI (334, both directions) reports the UNI's own counts as 8311's libponnet name table does —
 * drop events, broadcast, multicast, CRC errored (upstream), undersize and oversize frames — and a PPTP parent's upstream
 * frames do not count the oversize ones twice. Without the rule every answer stays stock2's. The LAN totals move +5 in every
 * field (cv), the SCE counts +7 (the bridge port's frames sent, and a PPTP parent's upstream SCE drop share), TMU not at all. */
/* add `add` to one lan_cnt_val field (its byte offset) of the LAN total answer image */
static void lan_bump(u32 byte, u32 add)
{
	for (u32 i = 0; i < F.nans; i++)
		if (F.ans[i].cmd == PM_IOC_LAN_TOTAL_COUNTER_GET)
			F.ans[i].img[byte / 4u + 1u] += add;
}

static void t_pm_ext_uni(void)
{
	struct omci_msg r;
	u8 c[16];
	env();
	parent(11, 1);
	omci_map_explicit(&E.ctx, OMCI_MAP_PPTPETHUNI, 1, 0);
	bridge_port(0x0003, 1, 1, 5, 0, 0);   /* a UNI-side bridge port on PPTP 1: index 5, table row LAN port 0 (the PRX126's zero row) */
	for (u32 on = 0; on < 2u; on++) {
		u16 base = (u16)(on ? 0x20 : 0x10);
		u64 v;
		omcid_pm_set_rules(on ? OMCID_PM_EXT_UNI : 0u);
		ext_answers(0, 40, 0x300);
		ext_ctrl(c, 0, 47, 0x0003, 0, 0, 2);
		expect(req(OMCI_ACT_CREATE, 425, base + 1, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "ext uni: 425 DS on 47");
		ext_ctrl(c, 0, 47, 0x0003, 0, 0, 0);
		expect(req(OMCI_ACT_CREATE, 425, base + 2, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "ext uni: 425 US on 47");
		ext_ctrl(c, 0, 11, 1, 0, 0, 0);
		expect(req(OMCI_ACT_CREATE, 334, base + 3, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "ext uni: 334 US on 11");
		ext_ctrl(c, 0, 11, 1, 0, 0, 2);
		expect(req(OMCI_ACT_CREATE, 334, base + 4, c, 16, &r) == 0 && r.content[0] == OMCI_MR_OK, "ext uni: 334 DS on 11");
		ext_answers(0, 47, 0x305);
		/* the counts sent move +8, those received +5: a direction mixed up shows */
		lan_bump(LAN_TX_DROP, 3u); lan_bump(LAN_SCE_TX_BC, 3u); lan_bump(LAN_SCE_TX_MC, 3u); lan_bump(LAN_TX1519, 3u);
		lan_bump(LAN_TX_UNDERSIZED_PRX, 3u);
		omcid_pm_tick(&E.ctx, &E.mib, 1000);
		/* 425 DS on the bridge port: 3 drop 4 octets 5 frames 6 bc 7 mc 8 crc 9 under 10 over (mask 0x3fc0) */
		get(OMCI_ACT_GET_CURRENT, 425, base + 1, 0x2000, &r);
		v = ben(r.content + 3, 8);
		expect(r.content[0] == OMCI_MR_OK && v == (on ? 8u : 0u), on ? "EXT_UNI 425 DS: drop events = the UNI's tx drops (8)"
									      : "rules 0: 425 DS on a bridge port: no drop events");
		get(OMCI_ACT_GET_CURRENT, 425, base + 1, 0x0e00, &r);   /* 5 frames, 6 broadcast, 7 multicast (a baseline Get holds 3 x 8 bytes) */
		expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == 7u && ben(r.content + 11, 8) == (on ? 8u : 0u) &&
		       ben(r.content + 19, 8) == (on ? 8u : 0u),
		       on ? "EXT_UNI 425 DS: frames 7 (SCE), broadcast 8, multicast 8"
			  : "rules 0: 425 DS on a bridge port: frames 7, no broadcast or multicast (stock2)");
		get(OMCI_ACT_GET_CURRENT, 425, base + 1, 0x01c0, &r);   /* 8 CRC, 9 undersize, 10 oversize */
		expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == 0u && ben(r.content + 11, 8) == (on ? 8u : 0u) &&
		       ben(r.content + 19, 8) == (on ? 8u : 0u),
		       on ? "EXT_UNI 425 DS: CRC 0, undersize 8, oversize 8" : "rules 0: 425 DS on a bridge port: no CRC, undersize, oversize");
		get(OMCI_ACT_GET_CURRENT, 425, base + 2, 0x2000, &r);
		expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == (on ? 5u : 0u),
		       on ? "EXT_UNI 425 US: drop events = the UNI's rx drops (5)" : "rules 0: 425 US on a bridge port: no drop events");
		get(OMCI_ACT_GET_CURRENT, 425, base + 2, 0x0e00, &r);
		expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == 5u && ben(r.content + 11, 8) == (on ? 5u : 0u) &&
		       ben(r.content + 19, 8) == (on ? 5u : 0u),
		       on ? "EXT_UNI 425 US: frames 5, broadcast 5, multicast 5" : "rules 0: 425 US on a bridge port: frames 5, no broadcast or multicast");
		get(OMCI_ACT_GET_CURRENT, 425, base + 2, 0x01c0, &r);
		expect(r.content[0] == OMCI_MR_OK && ben(r.content + 3, 8) == (on ? 5u : 0u) && ben(r.content + 11, 8) == (on ? 5u : 0u) &&
		       ben(r.content + 19, 8) == (on ? 5u : 0u),
		       on ? "EXT_UNI 425 US: CRC 5, undersize 5, oversize 5" : "rules 0: 425 US on a bridge port: no CRC, undersize, oversize");
		/* 334 (4-byte counters) US on the PPTP UNI: drop = TMU + SCE {3} (stock2: 0 + 7) or the UNI's rx drops (5) */
		get(OMCI_ACT_GET_CURRENT, 334, base + 3, 0x3840, &r);   /* 3 drop, 4 octets, 5 frames, 10 oversize */
		expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == (on ? 5u : 7u) && get_be32(r.content + 11) == (on ? 10u : 15u) &&
		       get_be32(r.content + 15) == 5u,
		       on ? "EXT_UNI 334 US on a PPTP UNI: drop 5 (rx drops), frames = good + FCS (10), oversize 5"
			  : "rules 0: 334 US on a PPTP UNI: drop 7 (TMU + SCE), frames = rx + FCS + oversized (15), oversize 5");
		get(OMCI_ACT_GET_CURRENT, 334, base + 4, 0x2000, &r);
		expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == (on ? 8u : 0u),
		       on ? "EXT_UNI 334 DS on a PPTP UNI: drop 8 (tx drops)" : "rules 0: 334 DS on a PPTP UNI: drop 0 (the TMU queues')");
		get(OMCI_ACT_GET_CURRENT, 334, base + 4, 0x00c0, &r);   /* 9 undersize, 10 oversize */
		expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == (on ? 8u : 0u) && get_be32(r.content + 7) == (on ? 8u : 0u),
		       on ? "EXT_UNI 334 DS on a PPTP UNI: undersize 8, oversize 8" : "rules 0: 334 DS on a PPTP UNI: undersize 0, oversize 0");
	}
	omcid_pm_set_rules(0);
}
OMCID_UTEST(t_pm_ext_uni);
