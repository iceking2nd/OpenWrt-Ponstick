/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_loopdet.c — ME 65528 ONU loop detection (TASKS #375, coverage ledger §0 item 6). PURE tier (host + mips).
 *
 * D6: every body below is re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e; `port_scoping/scripts/
 * mips16_dis.py`); the stock2 VA is cited at each site. Record 0x47db28: actions Create 0x42a850 / Delete 0x42a928 / Set
 * 0x42a154 / Get 0x42a44c (the generic handlers — no Get-Next, no Set-table), init 0x427ebc, shutdown 0x427dd4, validate
 * = the generic 0x42a980, update 0x428068, tbl_copy 0x427cf4 (DATA: record +0x588 / +0x600..+0x610).
 *
 * The data (19 B, model omcid751_me.json): 1 Operator ID (4, R, set-by-create), 2 Loop detection management (2, ENUM
 * {2, 1} @0x47e190), 3 Loop port down (2, ENUM {0, 1} @0x47e18c), 4 Loop detection message frequency (2), 5 Loop recovery
 * interval (2), 6 Port/VLAN table (rows of 7: {index, UNI ME id (2), SVLAN (2), CVLAN (2)}).
 *
 * Per ME (stock2: a 56-B malloc'd internal at me+12 — a list of 52-B row nodes {row[7], send timer id @8, recovery timer
 * id @12, frequency @16, a mutex @20, next @44, prev @48} + a count @52): ours keeps the rows in a static array in
 * insertion order. INFERENCE (ours): at most 4 rows ever exist — the index byte must be < 4 (@0x4280a0) and an equal
 * index overwrites in place (@0x4280e8) — and only instance 0 can exist (the init's -12 @0x427edc), so one state block.
 *
 * Timers: stock2's timeout facility (0x41045c add, 0x410544 remove — the latter returns 0 whether or not the id is
 * pending: `jr ra; li v0,0` @0x410326) is one-shot (every handler re-arms itself — INFERENCE from those re-arms). Ours:
 * a timer = {id, due}; id != 0 is stock2's stored id (it stays set after the timer fired, as stock2's does), due != 0 =
 * pending. omcid_loopdet_tick (from the alarm group's tick, which the event loop already drives) runs what is due. */
#include "omcid.h"
#include "omcid_table.h"
#include "omcid_loopdet.h"
#include "omcid_alarm.h"   /*@ omcid_alarm_set — me_alarm_set @0x40b2bc */
#include "omcid_lct.h"     /* omci_api_lan_exception_setup — stock2 0x4331bc */
#include "omcid_qos.h"     /* omci_api_uni2lan — stock2 0x433390 */
#include "omcid_uni.h"     /* FIO_LAN_PORT_ENABLE / _DISABLE */
#include "omcid_persona.h" /* a model whose class has no port table */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

#define LD_CLASS   65528u
#define LD_ROWS    4u
#define LD_ROW_LEN 7u

struct ld_tmr { u32 id; u64 due; };
struct ld_row {
	u8  e[LD_ROW_LEN];
	u16 freq;               /*@ stock2 node+16: attr 4, copied into every row by each update (@0x4281a2-0x4281c2) */
	struct ld_tmr send;     /* node+8: the packet-send timer */
	struct ld_tmr rec;      /* node+12: the recovery timer */
};
static struct ld_state {
	bool used;
	u32 n;
	struct ld_row row[LD_ROWS];
} g_ld;
static u32 g_ld_tid;        /* our timer ids (never 0) */
static u64 g_ld_now;        /* the last tick's time (the clock when ctx has none) */


static u64 ld_now(const struct omci_ctx *ctx)
{
	return ctx && ctx->run.now_ms ? ctx->run.now_ms() : g_ld_now;
}

static void tmr_arm(const struct omci_ctx *ctx, struct ld_tmr *t, u32 ms)
{
	if (++g_ld_tid == 0)
		g_ld_tid = 1;
	t->id = g_ld_tid;
	t->due = ld_now(ctx) + ms;
	if (t->due == 0)
		t->due = 1;
}

static void tmr_remove(struct ld_tmr *t)
{
	t->id = 0;
	t->due = 0;
}

/*@ the send period: 1000 / frequency ms, at least 50 (`slti a2,50` @0x42826e / @0x428024); frequency 0 -> 1000 (the
 * handlers' `beqz` @0x42801a / @0x427c98 skips the divide; the update never arms with 0) */
static u32 send_period(u16 freq)
{
	u32 p;
	if (!freq)
		return 1000u;
	p = 1000u / freq;
	return p < 50u ? 50u : p;
}

/* ================================================================================================ omci_api == */
/*@ stock2 omci_api_onu_loop_detection_create @0x443610 -> @0x446850(ctx, 1, 0xFFFA): PE table 79 (exception ethertype)
 * row 1 = {u16 0xFFFA at data byte 0} written with size 2 (id 79 / instance 63 / index 1 @0x446850-0x446860; table_write
 * @0x444174 with `li a1,2`). INFERENCE: stock2 does not clear the entry first — header word 3 (nil) and the data past
 * byte 1 are stack bytes; ours zeros them (the 18 bytes the driver copies: header + 2). */
static int ld_api_create(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_table_entry e;
	(void)me_id;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_EXC_ETHERTYPE;
	e.index = 1;
	((u8 *)e.data)[0] = (u8)(OMCID_LOOPDET_ETHERTYPE >> 8);   /* `sh a2,40(v0)` = entry byte 16, big-endian */
	((u8 *)e.data)[1] = (u8)OMCID_LOOPDET_ETHERTYPE;
	return omci_api_table_write(ctx, 2, &e);
}

/*@ stock2 omci_api_onu_loop_detection_update @0x4436ac(me_id, uni_me_id, enable, auto_shutdown): LAN = map 27 (PPTP
 * Ethernet UNI) of uni_me_id (@0x443708; a miss returned); the LAN's exception setup (profile 0, ingress |= 0x200000,
 * @0x443722 = 0x4331bc; its error returned); FIO_LAN_PORT_LOOP_DETECTION_CFG_SET {lan, enable != 0, auto != 0} (12 B) ->
 * its code. */
static int ld_api_update(struct omci_ctx *ctx, u16 me_id, u16 uni_me_id, u32 enable, u32 autosd)
{
	u32 lan = 0, c[3];
	int rc;
	(void)me_id;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, uni_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lan_exception_setup(ctx, (u8)lan, 0, 0x200000u, 0, 0, 0);
	if (rc != 0)
		return rc;
	c[0] = lan;
	c[1] = enable != 0;
	c[2] = autosd != 0;
	return omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET, c, (u32)sizeof c);
}

/*@ stock2 omci_api_onu_loop_detection_packet_send @0x443808(me_id, svlan, cvlan, uni_me_id): LAN = map 27 of uni_me_id
 * (@0x443864; miss returned); {u32 lan, u16 svlan, u16 cvlan} -> FIO_LAN_PORT_LOOP_DETECTION_PACKET_SEND (8 B) -> its code */
static int ld_api_packet_send(struct omci_ctx *ctx, u16 me_id, u16 svlan, u16 cvlan, u16 uni_me_id)
{
	struct { u32 lan; u16 svlan, cvlan; } p;
	u32 lan = 0;
	int rc;
	(void)me_id;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, uni_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	p.lan = lan;
	p.svlan = svlan;
	p.cvlan = cvlan;
	return omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND, &p, 8u);
}

/*@ stock2 @0x43f91c(uni_me_id, enable): uni2lan 0x433390 (error returned) -> FIO_LAN_PORT_ENABLE / _DISABLE {u32 port}
 * (4 B, @0x43f9b2-0x43f9be) -> its code */
static int ld_api_uni_port_enable(struct omci_ctx *ctx, u16 uni_me_id, u8 enable)
{
	u8 lport = 0;
	u32 w;
	int rc = omci_api_uni2lan(ctx, uni_me_id, &lport);
	if (rc != 0)
		return rc;
	w = lport;
	return omci_api_issue(ctx, enable ? OMCID_IOC_LAN_PORT_ENABLE : OMCID_IOC_LAN_PORT_DISABLE, &w, 4u);
}

/* ===================================================================================== the class hooks == */
/*@ validate = the generic default validate 0x42a980: the two ENUM attributes against their record code points (attr 2
 * {2, 1} @0x47e190, attr 3 {0, 1} @0x47e18c, two u16 each, DATA); the UINTs 4 / 5 span 0..0xffff (no bound); STR /
 * TBL unchecked. The bit numbering (attr n -> 0x8000 >> (n-1)) is the other groups' INFERENCE on 0x42a980. */
static enum omci_result ld_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	u16 a2 = get_be16(d + 4), a3 = get_be16(d + 6);
	(void)mib; (void)me;
	if (a2 != 2 && a2 != 1)
		*exec |= 0x4000u;
	if (a3 != 0 && a3 != 1)
		*exec |= 0x2000u;
	return OMCI_MR_OK;
}

/*@ me_update @0x428068(ctx, me, data, mask):
 *  1. mask has attr 6 (`li v0,1024; and` @0x428080): the row = data 12..18; index >= 4 -> -7 (@0x4280a0); its UNI ME
 *     (11, row 1-2) must exist (me_find @0x4280c0; its error returned); a row with the same index is overwritten in place
 *     (@0x4280e4-0x428110), else appended (malloc 52 @0x42811e, the list tail @0x42815e-0x428178);
 *  2. every row's frequency := attr 4 (@0x4281a2-0x4281c2);
 *  3. enable = attr 2 == 2, auto shutdown = attr 3 == 1 (@0x4281d8-0x4281f4);
 *  4. per row: the api update (@0x42823c; an error -> -13); then enable && frequency -> a send timer when none
 *     (@0x428216-0x42828a: period send_period); else a send timer is removed (@0x42829e-0x4282b6).
 * 0. (The init passes the set-by-create mask: no table leg at Create — see ld_init.) */
static enum omci_result ld_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *d, u16 mask)
{
	u32 enable, autosd;
	if (!g_ld.used)
		return OMCI_MR_PROC_ERR;
	if (mask & 0x0400u) {
		const u8 *row = d + 12;
		bool found = false;
		if (row[0] >= 4u)
			return OMCI_MR_PARAM_ERR;
		if (!mib_me_find(mib, 11, get_be16(row + 1)))
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < g_ld.n; i++)
			if (g_ld.row[i].e[0] == row[0]) {
				memcpy(g_ld.row[i].e, row, LD_ROW_LEN);
				found = true;
			}
		if (!found && g_ld.n < LD_ROWS) {
			memset(&g_ld.row[g_ld.n], 0, sizeof g_ld.row[0]);
			memcpy(g_ld.row[g_ld.n].e, row, LD_ROW_LEN);
			g_ld.n++;
		}
	}
	for (u32 i = 0; i < g_ld.n; i++)
		g_ld.row[i].freq = get_be16(d + 8);
	enable = get_be16(d + 4) == 2;
	autosd = get_be16(d + 6) == 1;
	for (u32 i = 0; i < g_ld.n; i++) {
		struct ld_row *r = &g_ld.row[i];
		if (ld_api_update(ctx, me->instance, get_be16(r->e + 1), enable, autosd) != 0)
			return OMCI_MR_PROC_ERR;
		if (enable && r->freq) {
			if (!r->send.id)
				tmr_arm(ctx, &r->send, send_period(r->freq));
		} else if (r->send.id) {
			tmr_remove(&r->send);
		}
	}
	return OMCI_MR_OK;
}

/*@ tbl_copy @0x427cf4: attr 6 only (else -7); the rows in list order, 7 B each (0 rows -> an empty copy) */
static enum omci_result ld_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	(void)ctx; (void)mib; (void)me;
	if (attr != 6)
		return OMCI_MR_PARAM_ERR;
	*size = 0;
	for (u32 i = 0; i < g_ld.n && *size + LD_ROW_LEN <= cap; i++) {
		memcpy(buf + *size, g_ld.row[i].e, LD_ROW_LEN);
		*size += LD_ROW_LEN;
	}
	return OMCI_MR_OK;
}

static const struct omci_tbl_class ld_tbl = { .tbl_mask = 0x0400, .copy = ld_copy, .update = NULL, .ops = NULL };

/* the stock ONT in force has the class without its port table (attribute 6): no port can be watched, so the frames' ethertype is
 * not taken out of the traffic either */
static bool ld_portless(void)
{
	const struct omcid_lib_class *lc = omcid_persona_class_fact(LD_CLASS);
	return lc && (lc->absent & 0x0400u);
}

static enum omci_result ld_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data, u16 *exec)
{
	u8 img[OMCID_ME_DATA_MAX];
	enum omci_result r;
	u16 v = 0;
	if (me->instance != 0)
		return OMCI_MR_PROC_ERR;
	memset(&g_ld, 0, sizeof g_ld);
	g_ld.used = true;
	memset(img, 0, sizeof img);
	if (init_data)
		memcpy(img, init_data, 19);
	(void)ld_validate(mib, me, img, &v);
	if (v & 0xf800u) {
		*exec = (u16)(v & 0xf800u);
		return OMCI_MR_PARAM_ERR;
	}
	r = ld_update(ctx, mib, me, img, 0xf800u);
	if (r != OMCI_MR_OK)
		return r;
	memcpy(me->data, img, 19);
	if (!ld_portless() && ld_api_create(ctx, me->instance) != 0)
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

static enum omci_result ld_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u16 exec = 0;
	return ld_init(ctx, mib, me, init_data, &exec);
}

/*@ Create = the generic create 0x42a850 -> the create worker 0x429c00 (the class validate — default_me_validate for 65528 —
 * BEFORE any ME exists: rc -> 1, a set-by-create attribute flagged -> 3 + those, @0x429c9e-0x429d22) -> mib_me_create
 * -> init with the set-by-create data; an init failure drops the ME (its shutdown runs) and maps -12/-11 -> 3, -4 -> 6,
 * anything else -> 1 (@0x429d44-0x429d5c).
 * OMCID-FIX(loopdet create inst): an instance other than 0 makes the init return -12 before it allocates its internal
 * state (@0x427edc), and stock2's shutdown @0x427dd4 then loads through that NULL pointer (`lw v0,12(v0)`, `lw s0,44(v0)`)
 * — SIGSEGV, the daemon dies (the differential fuzzer, 2026-10-14: Create 65528 inst 2 with valid data; stock2 never
 * answers). Ours answers the code stock2's create worker maps -12 to, 3, and the shutdown is harmless.
 * The content is parsed over the INSTANCE'S image, never over zeros (W1334 §5.3 THE CLASS'S INITIAL IMAGE, part M4b: the
 * dispatcher made the instance and laid the class entry's defaults into me->data; the validation and the init judge that
 * image with the content over it — an attribute the Create's layout does not carry keeps its default). */
static enum omci_result ld_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 d[OMCID_ME_DATA_MAX];
	u16 exec = 0;
	enum omci_result r;
	me_validate_fn vf = omcid_class_validate(me->cls);
	memcpy(d, me->data, sizeof d);   /* persona-mutant:image_loopdet */
	dp_sbc_parse(me->cls, req, d);
	if (vf) {
		u16 v = 0;
		if (vf(mib, me, d, &v) != OMCI_MR_OK) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
			return OMCI_MR_PROC_ERR;
		}
		v &= dp_sbc_layout(me->cls);   /* (the attributes the Create's content carried) */
		if (v) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PARAM_ERR, v);
			return OMCI_MR_PARAM_ERR;
		}
	}
	r = ld_init(ctx, mib, me, d, &exec);
	if (r == OMCI_MR_PARAM_ERR && !(exec & dp_sbc_layout(me->cls))) {   /* (refused for what its content did not carry) */
		r = OMCI_MR_PROC_ERR;
		exec = 0;
	}
	if (r == OMCI_MR_PROC_ERR && me->instance != 0)
		r = OMCI_MR_PARAM_ERR;   /* the init's -12 (instance != 0) -> 3 */
	if (r != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, r, exec);
		return r;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ shutdown @0x427dd4: per row its send and recovery timers removed (@0x427e0c / @0x427e28), the row freed; the internal
 * freed; omci_api_onu_loop_detection_destroy @0x4437b4 (a debug print, 0) */
static void ld_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib;
	if (me->instance != 0)
		return;
	memset(&g_ld, 0, sizeof g_ld);
}

static enum omci_result ld_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

/* ======================================================================== timers and the loop event == */
/*@ the send timer's handler @0x427fac: packet_send(instance, svlan = row 3-4, cvlan = row 5-6, uni = row 1-2) (@0x427fe8);
 * an error -> -13, NOT re-armed (the stale id stays, as stock2's node+8 does); else re-armed with send_period when the
 * row still holds an id (@0x428008-0x428044) */
static void ld_send_due(struct omci_ctx *ctx, struct ld_row *r)
{
	if (ld_api_packet_send(ctx, 0, get_be16(r->e + 3), get_be16(r->e + 5), get_be16(r->e + 1)) != 0)
		return;
	if (r->send.id)
		tmr_arm(ctx, &r->send, send_period(r->freq));
}

/*@ the recovery timer's handler @0x427ba8: the recovery id := 0 (@0x427bd8); the UNI ME (11, row 1-2) found
 * (@0x427be0) and refreshed — its update re-run, which re-enables the port (me_refresh @0x427bfa); the 65528 ME found,
 * its attr 2 read (@0x427c3e); the row's alarm (number = the row index) cleared (me_alarm_set(.., 0) @0x427c6c); attr 2
 * != 0 -> the send timer armed again (@0x427c88-0x427cc0). Any error ends it. */
static void ld_recovery_due(struct omci_ctx *ctx, struct ld_row *r)
{
	struct mib *mib = ctx->mib;
	struct me *uni, *me;
	u8 a2[2];
	mib_lock(mib);
	r->rec.id = 0;
	uni = mib_me_find(mib, 11, get_be16(r->e + 1));
	if (!uni || omcid_me_refresh(ctx, mib, uni) != OMCI_MR_OK)
		goto out;
	me = mib_me_find(mib, LD_CLASS, 0);
	if (!me || omcid_me_attr_get(ctx, mib, me, 2, a2, 2) != 0)
		goto out;
	if (omcid_alarm_set(ctx, me, r->e[0], false) < 0)
		goto out;
	if (get_be16(a2))
		tmr_arm(ctx, &r->send, send_period(r->freq));
out:
	mib_unlock(mib);
}

void omcid_loopdet_tick(struct omci_ctx *ctx, u64 now_ms)
{
	g_ld_now = now_ms;
	if (!ctx || !ctx->mib || !g_ld.used)
		return;
	for (u32 i = 0; i < g_ld.n && g_ld.used; i++) {
		struct ld_row *r = &g_ld.row[i];
		if (r->send.due && now_ms >= r->send.due) {
			r->send.due = 0;
			ld_send_due(ctx, r);
		}
		if (g_ld.used && r->rec.due && now_ms >= r->rec.due) {
			r->rec.due = 0;
			ld_recovery_due(ctx, r);
		}
	}
}

u64 omcid_loopdet_next_deadline(void)
{
	u64 d = 0;
	if (!g_ld.used)
		return 0;
	for (u32 i = 0; i < g_ld.n; i++) {
		if (g_ld.row[i].send.due && (!d || g_ld.row[i].send.due < d))
			d = g_ld.row[i].send.due;
		if (g_ld.row[i].rec.due && (!d || g_ld.row[i].rec.due < d))
			d = g_ld.row[i].rec.due;
	}
	return d;
}

/*@ @0x428318(ctx, instance, uni_me_id): no ctx -> -3; the 65528 ME (a miss -11 -> 0, @0x428366-0x428372); the FIRST row
 * of that UNI (@0x42838a-0x4283b8; none -> 0); attr 3 (Loop port down) read (@0x4283aa) — not 1 -> 0; the row's alarm
 * (number = the row index) raised (me_alarm_set(.., 1) @0x4283ce; its error returned); attr 5 (recovery interval) read
 * (@0x4283e2); the send timer removed (@0x4283fc); the UNI's LAN port DISABLED (@0x428410 = 0x43f91c(uni, 0); an error
 * -> -13); recovery interval != 0 -> a recovery timer of interval * 1000 ms (@0x428432-0x428466). */
int omcid_loopdet_event(struct omci_ctx *ctx, u16 instance, u16 uni_me_id)
{
	struct mib *mib;
	struct me *me;
	struct ld_row *r = NULL;
	u8 a3[2], a5[2];
	int rc = 0;
	if (!ctx || !ctx->mib)
		return -3;
	mib = ctx->mib;
	mib_lock(mib);
	me = mib_me_find(mib, LD_CLASS, instance);
	if (!me || !g_ld.used)
		goto out;
	for (u32 i = 0; i < g_ld.n && !r; i++)
		if (get_be16(g_ld.row[i].e + 1) == uni_me_id)
			r = &g_ld.row[i];
	if (!r)
		goto out;
	if (omcid_me_attr_get(ctx, mib, me, 3, a3, 2) != 0) {
		rc = -1;
		goto out;
	}
	if (get_be16(a3) != 1)
		goto out;
	rc = omcid_alarm_set(ctx, me, r->e[0], true);
	if (rc < 0)
		goto out;
	rc = 0;
	if (omcid_me_attr_get(ctx, mib, me, 5, a5, 2) != 0) {
		rc = -1;
		goto out;
	}
	if (r->send.id)
		tmr_remove(&r->send);
	if (ld_api_uni_port_enable(ctx, uni_me_id, 0) != 0) {
		rc = -13;
		goto out;
	}
	if (get_be16(a5)) {
		if (r->rec.id)
			tmr_remove(&r->rec);
		tmr_arm(ctx, &r->rec, (u32)get_be16(a5) * 1000u);
	}
out:
	mib_unlock(mib);
	return rc;
}

/* ================================================================================================ the class == */
static const struct me_attr ld_attrs[] = {
	{ .number = 1, .size = 4, .offset = 0,  .readable = 1, .writable = 0, .name = "Operator ID" },
	{ .number = 2, .size = 2, .offset = 4,  .readable = 1, .writable = 1, .name = "Loop Det Mgmt" },
	{ .number = 3, .size = 2, .offset = 6,  .readable = 1, .writable = 1, .name = "Loop Port Down" },
	{ .number = 4, .size = 2, .offset = 8,  .readable = 1, .writable = 1, .name = "Loop Det Msg Freq" },
	{ .number = 5, .size = 2, .offset = 10, .readable = 1, .writable = 1, .name = "Loop Recovery Interval" },
	{ .number = 6, .size = 7, .offset = 12, .readable = 1, .writable = 1, .name = "Port/VLAN table" },
};

static const struct me_class me_loopdet = {
	.class_id = LD_CLASS, .name = "ONU Loop Detection",
	.attrs = ld_attrs, .nattr = (u8)ARRAY_LEN(ld_attrs), .data_size = 19,
	.sbc_mask = 0xf800,   /* attrs 1-5 (model prop 'S') */
	.validate = ld_validate,
	.tbl = &ld_tbl,
	.init_ex = ld_init_ex,
	.update_ex = ld_update,
	.shutdown_ex = ld_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = ld_create,
		[OMCI_ACT_DELETE] = ld_delete,
		[OMCI_ACT_SET]    = omci_tbl_set,
		[OMCI_ACT_GET]    = omci_tbl_get,
	},
};

static const struct me_class *const loopdet_classes[] = { &me_loopdet };

static void loopdet_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_ld, 0, sizeof g_ld);
}

static const struct omcid_group loopdet_group = {
	"loopdet", loopdet_classes, (u32)ARRAY_LEN(loopdet_classes), NULL, 0, loopdet_reset
};
OMCID_GROUP(loopdet_group);
