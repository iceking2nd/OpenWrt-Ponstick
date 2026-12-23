/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_present_bind.c — THE BINDING RULE (W1440 S4c, omcid_present.h "THE BINDING", omcid_present.c bind_plan): what the
 * hardware is programmed with and what the OLT is answered when a model's rows state its T-CONTs, queues and schedulers. Every
 * check is named "present bind …".
 *
 * THE FIXTURE (synthetic — no shipped model states the data yet): synth_rows BY NAME, its compiled rows document's 262 row
 * replaced by QoS rows in THE LIBRARY FORM of S4c (list rows of 262 / 277 / 278 with `id_values`: 277 attributes 6 and 7, 278
 * attributes 1 and 2 at every id), on the module's VEIP template (mibs/data_1v_8q.ini: T-CONTs 0x8000-0x8007, their schedulers
 * 0xff00-0xff07, 8 upstream queues each at priorities 0-7 from 0x8000, downstream queues 0x0080-0x0087 of the UNI 0x0101):
 *   T-CONTs  shown 0x8100-0x8108: the first 8 onto 0x8000-0x8007 by ordinal, 0x8108 SHOWN ALONE (a 9th)
 *   queues   T-CONT 0x8100: 0x8001-0x8004 at priorities 0-3 -> 0x8000, 0x8001, 0x8002 and the LOWEST 0x8007 (both ends anchored)
 *            T-CONT 0x8101: 0x8005 alone (priority 5) -> 0x8008, the plan T-CONT's highest
 *            T-CONT 0x8102: 0x8006-0x800d at priorities 0-7 -> 0x8010-0x8017
 *            T-CONT 0x8108: 0x800e -> SHOWN ALONE (its T-CONT is)
 *            downstream 0x0000-0x0003 of the UNI 0x0101 at priorities 0-3 -> 0x0080, 0x0081, 0x0082, 0x0087 (a queue AT ID 0)
 *   schedulers 0x8001-0x8003 (T-CONTs 0x8100-0x8102) -> 0xff00-0xff02; 0x8009 (a second one of 0x8100) SHOWN ALONE
 * The engine ids below are the template's; the test's expectations are its own (it never asks the module how to bind). */
#include "omcid_test.h"
#include "omcid_config.h"   /* struct omcid_cfg: the by-name build */
#include "omcid_present.h"
#include "omcid_persona.h"
#include "omcid_rbjson.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include "omcid_equip.h"     /*@ omcid_onu_g_traff_mgmt_latched: the option the module runs (W1444 TM) */
#include "omcid_olt.h"       /*@ omcid_mode_of: the mode in force (W1444 TM) */
#include <string.h>
#include <stdio.h>

/*@ (synth_rows' T-CONT rows as compiled — W1440 S4c: a QoS row's upload statement splits it, the id it hides apart) */
static const char FROM[] = "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[32769,32784]},"
			   "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[32768],\"not_uploaded\":true}";
static char g_rows[8192];

struct q { u16 id, tcont, prio, sched; };
static const struct q Q[] = {
	{ 0x8001, 0x8100, 0, 0x8001 }, { 0x8002, 0x8100, 1, 0x8001 }, { 0x8003, 0x8100, 2, 0x8001 }, { 0x8004, 0x8100, 3, 0x8001 },
	{ 0x8005, 0x8101, 5, 0x8002 },
	{ 0x8006, 0x8102, 0, 0x8003 }, { 0x8007, 0x8102, 1, 0x8003 }, { 0x8008, 0x8102, 2, 0x8003 }, { 0x8009, 0x8102, 3, 0x8003 },
	{ 0x800a, 0x8102, 4, 0x8003 }, { 0x800b, 0x8102, 5, 0x8003 }, { 0x800c, 0x8102, 6, 0x8003 }, { 0x800d, 0x8102, 7, 0x8003 },
	{ 0x800e, 0x8108, 0, 0 },
	{ 0x0000, 0x0101, 0, 0 }, { 0x0001, 0x0101, 1, 0 }, { 0x0002, 0x0101, 2, 0 }, { 0x0003, 0x0101, 3, 0 },
};
static const struct { u16 id, tcont, parent; } S[] = { { 0x8001, 0x8100, 0 }, { 0x8002, 0x8101, 0 }, { 0x8003, 0x8102, 0 },
						       { 0x8009, 0x8100, 0 } };
/* the expected binding: {class, shown, engine}; engine 0 = shown alone */
static const struct { u16 cls, shown, engine; } WANT[] = {
	{ 262, 0x8100, 0x8000 }, { 262, 0x8101, 0x8001 }, { 262, 0x8102, 0x8002 }, { 262, 0x8107, 0x8007 }, { 262, 0x8108, 0 },
	{ 277, 0x8001, 0x8000 }, { 277, 0x8002, 0x8001 }, { 277, 0x8003, 0x8002 }, { 277, 0x8004, 0x8007 }, { 277, 0x8005, 0x8008 },
	{ 277, 0x8006, 0x8010 }, { 277, 0x8009, 0x8013 }, { 277, 0x800d, 0x8017 }, { 277, 0x800e, 0 },
	{ 277, 0x0000, 0x0080 }, { 277, 0x0001, 0x0081 }, { 277, 0x0002, 0x0082 }, { 277, 0x0003, 0x0087 },
	{ 278, 0x8001, 0xff00 }, { 278, 0x8002, 0xff01 }, { 278, 0x8003, 0xff02 }, { 278, 0x8009, 0 },
};

/* the rows (drop_q: one queue's attribute 7 left out — a partial statement) */
static const char *rows_text(int drop_q)
{
	u32 o = 0;
	o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[");
	for (u16 t = 0; t < 9; t++)
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "%s%u", t ? "," : "", 0x8100u + t);
	o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "]},{\"class\":277,\"evidence\":\"provisional\",\"ids\":[");
	for (u32 i = 0; i < ARRAY_LEN(Q); i++)
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "%s%u", i ? "," : "", Q[i].id);
	o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "],\"id_values\":{");
	for (u32 i = 0; i < ARRAY_LEN(Q); i++) {
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "%s\"%u\":{\"6\":\"%04x%04x\"", i ? "," : "", Q[i].id, Q[i].tcont,
				   Q[i].prio);
		if ((int)i != drop_q)
			o += (u32)snprintf(g_rows + o, sizeof g_rows - o, ",\"7\":\"%04x\"", Q[i].sched);
		if (Q[i].id == 0x8002)
			o += (u32)snprintf(g_rows + o, sizeof g_rows - o, ",\"8\":\"07\"");   /* (a stated weight) */
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "}");
	}
	o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "}},{\"class\":278,\"evidence\":\"provisional\",\"ids\":[");
	for (u32 i = 0; i < ARRAY_LEN(S); i++)
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "%s%u", i ? "," : "", S[i].id);
	o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "],\"id_values\":{");
	for (u32 i = 0; i < ARRAY_LEN(S); i++)
		o += (u32)snprintf(g_rows + o, sizeof g_rows - o, "%s\"%u\":{\"1\":\"%04x\",\"2\":\"%04x\"}", i ? "," : "", S[i].id,
				   S[i].tcont, S[i].parent);
	(void)snprintf(g_rows + o, sizeof g_rows - o, "}}");
	return g_rows;
}

/* ---- the driver stream of one request ---- */
static struct { bool on; u32 n, len; u8 buf[64 * 1024]; } g_rec;
static int (*g_fwd)(struct omci_ctx *, u32, void *, u32);
static int rec_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (g_rec.on && g_rec.len + 8u + size <= sizeof g_rec.buf) {
		memcpy(g_rec.buf + g_rec.len, &cmd, 4);
		memcpy(g_rec.buf + g_rec.len + 4, &size, 4);
		if (size && data)
			memcpy(g_rec.buf + g_rec.len + 8, data, size);
		g_rec.len += 8u + size;
		g_rec.n++;
	}
	return g_fwd ? g_fwd(ctx, cmd, data, size) : 0;
}

static u16 g_tci = 0x6400;
/* one request; its driver stream into out (len *ol) when out; the answer in *r -> its result byte, 0xff = none */
static u8 ask(struct omci_ctx *ctx, struct mib *m, u8 act, u16 cls, u16 inst, const u8 *c, u32 clen, struct omci_msg *r,
	      u8 *rsp, u8 *out, u32 *ol)
{
	int rc;
	memset(&g_rec, 0, sizeof g_rec);
	g_fwd = ctx->dev_issue;
	ctx->dev_issue = rec_issue;
	g_rec.on = true;
	rc = xfer(ctx, m, g_tci++, act, cls, inst, c, clen, rsp, r);
	g_rec.on = false;
	ctx->dev_issue = g_fwd;
	if (out && ol) {
		memcpy(out, g_rec.buf, g_rec.len);
		*ol = g_rec.len;
	}
	return rc == 0 && r->content_len ? r->content[0] : 0xffu;
}

/* a GEM port network CTP's Create content (its set-by-create attributes in order): port id, T-CONT, direction 3, US pointer, DS
 * queue */
static u32 ctp(struct mib *m, u16 port, u16 tcont, u16 us, u16 ds, u8 *c)
{
	const struct me_class *k = mib_class_lookup(m, 268);
	u16 sbc = dp_sbc_layout(k);
	u32 cur = 0;
	for (u8 i = 0; k && i < k->nattr; i++) {
		const struct me_attr *a = &k->attrs[i];
		u32 v = a->number == 1 ? port : a->number == 2 ? tcont : a->number == 3 ? 3u : a->number == 4 ? us :
			a->number == 7 ? ds : 0u;
		if (!(sbc & omci_attr_bit(a->number)))
			continue;
		for (u8 b = 0; b < a->size; b++)
			c[cur + b] = (u8)(v >> (8u * (a->size - 1u - b)));
		cur += a->size;
	}
	return cur;
}

/* attribute n of a baseline Get answer of layout k: its bytes, NULL = not answered */
static const u8 *aval(const struct omci_msg *r, const struct me_class *k, u8 n)
{
	u32 cur = 3;
	u16 mask;
	if (r->content_len < 3 || r->content[0] != 0)
		return NULL;
	mask = get_be16(r->content + 1);
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = NULL;
		if (!(mask & omci_attr_bit(a)))
			continue;
		for (u8 j = 0; k && j < k->nattr; j++)
			if (k->attrs[j].number == a)
				at = &k->attrs[j];
		if (!at)
			return NULL;
		if (a == n)
			return r->content + cur;
		cur += at->size;
	}
	return NULL;
}

static char g_nr[4096];
static const char *not_run(void)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, g_nr, sizeof g_nr);
	sb_putc(&sb, '{');
	omcid_present_not_run_render(omcid_rbjson_init(&j, &sb, false));
	sb_putc(&sb, '}');
	(void)sb_ok(&sb);
	return g_nr;
}

static bool binding_is(struct mib *m)
{
	bool ok = true;
	for (u32 i = 0; i < ARRAY_LEN(WANT); i++) {
		const struct omcid_present_ent *e = omcid_present_find(WANT[i].cls, WANT[i].shown);
		bool one = WANT[i].engine ? omcid_present_olt_id(WANT[i].cls, WANT[i].engine) == (s32)WANT[i].shown && !e :
					    e && e->kind == OMCID_PRESENT_SHOWN;
		if (!one)
			SAY("  present bind: %u #0x%04x want %s0x%04x (olt id of the engine's: %d, shown entry %d)\n",
			    (unsigned)WANT[i].cls, (unsigned)WANT[i].shown, WANT[i].engine ? "" : "shown alone ",
			    (unsigned)WANT[i].engine, (int)omcid_present_olt_id(WANT[i].cls, WANT[i].engine), e != NULL);
		ok = ok && one;
	}
	/* the plan's entities with no shown partner are engine-internal */
	ok = ok && omcid_present_internal(mib_me_find(m, 277, 0x8003)) && omcid_present_internal(mib_me_find(m, 278, 0xff03)) &&
	     omcid_present_internal(mib_me_find(m, 277, 0x0083)) && !omcid_present_internal(mib_me_find(m, 277, 0x8007));
	return ok;
}

/* the upload's records: which (class, instance) appear -> bit per WANT row / an engine-only id seen */
static void upload_scan(struct omci_ctx *ctx, struct mib *m, u32 *want_seen, u32 *engine_seen, u32 *rp_shown)
{
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	u32 n;
	*want_seen = *engine_seen = *rp_shown = 0;
	if (ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL) != 0 && r.content_len < 2)
		return;
	n = get_be16(r.content);
	for (u32 i = 0; i < n && i < 400u; i++) {
		u16 cls, inst;
		set_be16(c, (u16)i);
		if (xfer(ctx, m, g_tci++, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) != 0 || r.content_len < 6)
			continue;
		cls = get_be16(r.content);
		inst = get_be16(r.content + 2);
		for (u32 w = 0; w < ARRAY_LEN(WANT); w++)
			if (WANT[w].cls == cls && WANT[w].shown == inst)
				*want_seen |= 1u << w;
		if ((cls == 262 && inst < 0x8100) || (cls == 278 && inst >= 0xff00) || (cls == 277 && inst >= 0x0080 && inst < 0x8000))
			(*engine_seen)++;
		/* (shown queue 0x8001's related port: the shown T-CONT 0x8100 — attribute 6 is the 6th value set of 277's record) */
		if (cls == 277 && inst == 0x8001 && (get_be16(r.content + 4) & 0x0400u)) {
			u32 off = 6;
			for (u8 a = 1; a < 6; a++)
				if (get_be16(r.content + 4) & omci_attr_bit(a))
					off += a == 1 ? 1u : 2u;
			*rp_shown += get_be16(r.content + off) == 0x8100;
		}
	}
}

static void t_present_bind_rule(void)
{
	static char tmpl[16384];
	struct mib *m;
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64], io_a[4096], io_b[4096];
	u32 la = 0, lb = 0, ws, es, rps;
	const struct me_class *k268, *k277;
	u8 ra, rb2;
	(void)tmpl;
	m = omcid_test_rows_planted(FROM, rows_text(-1), NULL, 0);
	expect(m != NULL && omcid_present_active(), "present bind rule: the synthetic model's QoS rows build and engage the rule");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k268 = mib_class_lookup(m, 268);
	k277 = mib_class_lookup(m, 277);
	expect(binding_is(m), "present bind rule: T-CONTs by ordinal, the 9th shown alone; queues by priority ordinal with both ends "
	       "anchored (one queue on the highest); the downstream queues of the module's UNI (one AT ID 0); a T-CONT's first "
	       "scheduler; the plan's partnerless entities internal");
	/* THE UPLOAD: every shown entity at its shown id, no engine-only id, the pointers in the OLT's space */
	upload_scan(ctx, m, &ws, &es, &rps);
	expect(ws == (1u << ARRAY_LEN(WANT)) - 1u && es == 0 && rps == 1,
	       "present bind rule: the MIB upload carries every shown T-CONT, queue and scheduler at its shown id (bound and shown "
	       "alone), no engine id of the plan, a bound queue's related port naming the shown T-CONT");
	if (ws != (1u << ARRAY_LEN(WANT)) - 1u || es || rps != 1)
		SAY("  present bind: upload seen 0x%x of 0x%x, engine ids %u, related port shown %u\n", (unsigned)ws,
		    (unsigned)((1u << ARRAY_LEN(WANT)) - 1u), (unsigned)es, (unsigned)rps);
	/* a Get of a bound queue's stated attribute (its weight) and of its pointers: the shown image */
	set_be16(c, 0x0700);
	ra = ask(ctx, m, OMCI_ACT_GET, 277, 0x8002, c, 2, &r, rsp, NULL, NULL);
	expect(ra == 0 && aval(&r, k277, 6) && get_be16(aval(&r, k277, 6)) == 0x8100 && get_be16(aval(&r, k277, 6) + 2) == 1 &&
	       get_be16(aval(&r, k277, 7)) == 0x8001 && aval(&r, k277, 8)[0] == 7,
	       "present bind rule: a Get of a bound queue answers the row's related port (shown T-CONT, priority), scheduler and weight");
	/* a Get of a queue shown alone: from its image, no driver request */
	set_be16(c, 0x0600);
	ra = ask(ctx, m, OMCI_ACT_GET, 277, 0x800e, c, 2, &r, rsp, io_a, &la);
	expect(ra == 0 && la == 0 && get_be16(aval(&r, k277, 6)) == 0x8108,
	       "present bind rule: a Get of a queue shown alone answers its image and issues no driver request");
	/* THE TESTS THAT MATTER — what the hardware is programmed with, against the same requests in ENGINE ids to the module with
	 * no model (the same template) */
	{
		struct mib *mb;
		struct omci_ctx *cb;
		static struct { u8 act; u16 cls, inst; u8 c[48]; u32 clen; u8 ans; u32 l; u8 io[4096]; } A[4], B[4];
		u32 na = 0;
		/* 1. the T-CONT's Alloc-ID; 2. a GEM CTP on shown T-CONT 0x8100 and its LOWEST shown queue 0x8004 (engine 0x8007),
		 *    downstream queue at shown id 0 (engine 0x0080); 3. attribute 4 = attribute 2 on shown T-CONT 0x8101 */
		set_be16(A[0].c, 0x8000);
		set_be16(A[0].c + 2, 0x0123);
		A[0].act = OMCI_ACT_SET; A[0].cls = 262; A[0].inst = 0x8100; A[0].clen = 4;
		A[1].act = OMCI_ACT_CREATE; A[1].cls = 268; A[1].inst = 0x0201;
		A[1].clen = ctp(m, 0x0401, 0x8100, 0x8004, 0x0000, A[1].c);
		set_be16(A[2].c, 0x8000);
		set_be16(A[2].c + 2, 0x0124);
		A[2].act = OMCI_ACT_SET; A[2].cls = 262; A[2].inst = 0x8101; A[2].clen = 4;
		A[3].act = OMCI_ACT_CREATE; A[3].cls = 268; A[3].inst = 0x0202;
		A[3].clen = ctp(m, 0x0402, 0x8101, 0x8101, 0xffff, A[3].c);
		memcpy(B, A, sizeof B);
		B[0].inst = 0x8000;
		B[1].clen = ctp(m, 0x0401, 0x8000, 0x8007, 0x0080, B[1].c);
		B[2].inst = 0x8001;
		B[3].clen = ctp(m, 0x0402, 0x8001, 0x8001, 0xffff, B[3].c);
		for (u32 i = 0; i < 4; i++, na++)
			A[i].ans = ask(ctx, m, A[i].act, A[i].cls, A[i].inst, A[i].c, A[i].clen, &r, rsp, A[i].io, &A[i].l);
		/* the CTP read back in the OLT's ids: its T-CONT, its queue (the lowest), its downstream queue at id 0 */
		set_be16(c, 0x5200);
		ra = ask(ctx, m, OMCI_ACT_GET, 268, 0x0201, c, 2, &r, rsp, NULL, NULL);
		expect(ra == 0 && get_be16(aval(&r, k268, 2)) == 0x8100 && get_be16(aval(&r, k268, 4)) == 0x8004 &&
		       get_be16(aval(&r, k268, 7)) == 0x0000 && get_be16(mib_me_find(m, 268, 0x0201)->data + 5) == 0x8007 &&
		       get_be16(mib_me_find(m, 268, 0x0201)->data + 10) == 0x0080,
		       "present bind matters: a GEM CTP on a shown T-CONT and its lowest shown queue runs on the bound plan T-CONT's "
		       "lowest queue (0x8007) and the downstream queue the OEM numbers 0 (0x0080); the OLT reads its own ids back");
		ra = ask(ctx, m, OMCI_ACT_GET, 268, 0x0202, c, 2, &r, rsp, NULL, NULL);
		expect(ra == 0 && get_be16(aval(&r, k268, 2)) == 0x8101 && get_be16(aval(&r, k268, 4)) == 0x8101 &&
		       get_be16(mib_me_find(m, 268, 0x0202)->data + 5) == 0x8008,
		       "present bind matters: attribute 4 = attribute 2 runs on the plan T-CONT's first queue (0x8008); the OLT reads back "
		       "the T-CONT it wrote (the engine's rewrite, risk 10, never reaches it under a binding)");
		omcid_test_rows_planted_end();
		if (!omcid_test_cli_env("mibs/data_1v_8q.ini")) {
			expect(false, "present bind matters: the module's MIB with no model builds");
			return;
		}
		mb = omcid_test_cli_mib();
		cb = omcid_test_cli_ctx();
		(void)omcid_mib_origin(mb, OMCID_ORIGIN_OLT);
		for (u32 i = 0; i < na; i++)
			B[i].ans = ask(cb, mb, B[i].act, B[i].cls, B[i].inst, B[i].c, B[i].clen, &r, rsp, B[i].io, &B[i].l);
		{
			bool same = true;
			for (u32 i = 0; i < na; i++) {
				bool one = A[i].ans == B[i].ans && A[i].l == B[i].l && !memcmp(A[i].io, B[i].io, A[i].l) && A[i].l > 0;
				if (!one)
					SAY("  present bind: request %u answered %u / %u, %u / %u driver bytes\n", (unsigned)i,
					    (unsigned)A[i].ans, (unsigned)B[i].ans, (unsigned)A[i].l, (unsigned)B[i].l);
				same = same && one;
			}
			expect(same, "present bind matters: the Alloc-ID Sets and the two GEM CTP Creates in the OLT's ids issue the driver "
			       "stream of the same requests in the plan's ids to the module with no model, byte for byte");
		}
		omcid_test_cli_env_end();
	}
	(void)io_b; (void)lb; (void)rb2;
}
OMCID_UTEST(t_present_bind_rule);

/* the OLT's writes: 277 attribute 7 to 0, a policy, pointers the module cannot run, option 1 presented; then a MIB reset */
static void t_present_bind_writes(void)
{
	struct mib *m = omcid_test_rows_planted(FROM, rows_text(-1), NULL, 0);
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64], io[4096];
	u32 l = 0, cl;
	u8 a;
	const struct me_class *k268, *k277;
	if (!m) {
		expect(false, "present bind writes: the fixture builds");
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k268 = mib_class_lookup(m, 268);
	k277 = mib_class_lookup(m, 277);
	/* a Set of 277 attribute 7 to 0 (THE RULING 2: the only re-homing recorded): forwarded as the null it is */
	set_be16(c, 0x0200);
	set_be16(c + 2, 0x0000);
	a = ask(ctx, m, OMCI_ACT_SET, 277, 0x8002, c, 4, &r, rsp, NULL, NULL);
	set_be16(c, 0x0300);
	(void)ask(ctx, m, OMCI_ACT_GET, 277, 0x8002, c, 2, &r, rsp, NULL, NULL);
	expect(a == 0 && get_be16(mib_me_find(m, 277, 0x8001)->data + 13) == 0 && mib_me_find(m, 277, 0x8001)->data[15] == 0 &&
	       aval(&r, k277, 7) && get_be16(aval(&r, k277, 7)) == 0 && aval(&r, k277, 8)[0] == 7 &&
	       strstr(not_run(), "{\"class\":277,\"instance\":32770,\"attrs\":[7],\"why\":\"stored\"}"),
	       "present bind writes: 277 attribute 7 set to 0 reaches the engine queue as 0 (its weight forced 0), the OLT reads 0 "
	       "back, and it is recorded as stored, not run (the queue stays on its plan scheduler)");
	/* policies: the T-CONT's (stored, never run after its create) and the scheduler's (read-only to the engine) */
	set_be16(c, 0x2000);
	c[2] = 2;
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8100, c, 3, &r, rsp, NULL, NULL);
	expect(a == 0 && strstr(not_run(), "{\"class\":262,\"instance\":33024,\"attrs\":[3],\"why\":\"stored\"}"),
	       "present bind writes: a T-CONT policy Set is answered and recorded as stored, not run");
	set_be16(c, 0x2000);
	c[2] = 2;
	a = ask(ctx, m, OMCI_ACT_SET, 278, 0x8001, c, 3, &r, rsp, NULL, NULL);
	expect(a != 0xff && (a == 0 ? strstr(not_run(), "{\"class\":278,\"instance\":32769,\"attrs\":[3],\"why\":\"refused\"}") != NULL :
			    !strstr(not_run(), "\"class\":278")),
	       "present bind writes: a scheduler policy Set the engine refuses is recorded as refused where the OLT is answered done");
	/*@ a CTP naming the 9th T-CONT (shown alone) and its queue: W1443 BF, bind on first use — 0x8108 takes the first plan T-CONT the
	 * OLT does not use (0x8000: 0x8100 has no Alloc-ID and no CTP), its one queue 0x800e the plan's first queue; 0x8100 shown
	 * alone. Then a pointer to an id the model does not show (the plan's 0x8000): the engine meets no instance, recorded */
	cl = ctp(m, 0x0410, 0x8108, 0x800e, 0xffff, c);
	a = ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0210, c, cl, &r, rsp, io, &l);
	{
		const struct me *x = mib_me_find(m, 268, 0x0210);
		expect(a == 0 && x && get_be16(x->data + 2) == 0x8000 && get_be16(x->data + 5) == 0x8000 &&
		       omcid_present_olt_id(262, 0x8000) == 0x8108 && omcid_present_find(262, 0x8100) &&
		       !strstr(not_run(), "\"instance\":528,"),
		       "present bind writes: a GEM CTP naming the 9th T-CONT and its queue (shown alone) binds them on first use — the "
		       "plan's 0x8000 and its first queue, 0x8100 now shown alone — nothing recorded");
		if (!x || get_be16(x->data + 2) != 0x8000 || get_be16(x->data + 5) != 0x8000)
			SAY("  present bind writes: the CTP answered %u, its T-CONT 0x%04x queue 0x%04x; %s\n", (unsigned)a,
			    x ? (unsigned)get_be16(x->data + 2) : 0u, x ? (unsigned)get_be16(x->data + 5) : 0u, not_run());
	}
	cl = ctp(m, 0x0411, 0x8000, 0x8000, 0xffff, c);
	a = ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0211, c, cl, &r, rsp, io, &l);
	{
		const struct me *x = mib_me_find(m, 268, 0x0211);
		expect((!x || get_be16(x->data + 2) != 0x8000) && strstr(not_run(), "\"instance\":529,"),
		       "present bind writes: a GEM CTP naming the plan's own T-CONT id (one the model does not show) reaches no engine "
		       "instance, and is recorded");
	}
	/* option 1 presented (ONU-G attribute 4): attribute 4 names the T-CONT */
	{
		struct me *g = mib_me_find(m, 256, 0);
		const struct me_attr *a4 = NULL;
		for (u8 i = 0; g && i < g->cls->nattr; i++)
			if (g->cls->attrs[i].number == 4)
				a4 = &g->cls->attrs[i];
		if (a4)
			g->data[a4->offset] = 1;
		cl = ctp(m, 0x0412, 0x8102, 0x8102, 0xffff, c);
		a = ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0212, c, cl, &r, rsp, NULL, NULL);
		set_be16(c, 0x5000);
		(void)ask(ctx, m, OMCI_ACT_GET, 268, 0x0212, c, 2, &r, rsp, NULL, NULL);
		expect(a4 && mib_me_find(m, 268, 0x0212) && get_be16(mib_me_find(m, 268, 0x0212)->data + 2) == 0x8002 &&
		       get_be16(mib_me_find(m, 268, 0x0212)->data + 5) == 0x8010 && aval(&r, k268, 4) &&
		       get_be16(aval(&r, k268, 4)) == 0x8102 && get_be16(aval(&r, k268, 2)) == 0x8102,
		       "present bind writes: under the presented option 1 a CTP's attribute 4 naming its T-CONT runs on the bound plan "
		       "T-CONT's first queue and reads back as the T-CONT");
		if (a4)
			g->data[a4->offset] = 2;
	}
	/* a MIB reset: the binding is rebuilt, the record and the OLT's writes gone */
	a = ask(ctx, m, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	set_be16(c, 0x0300);
	(void)ask(ctx, m, OMCI_ACT_GET, 277, 0x8002, c, 2, &r, rsp, NULL, NULL);
	expect(a == 0 && binding_is(m) && !strstr(not_run(), "\"class\"") && aval(&r, k277, 7) &&
	       get_be16(aval(&r, k277, 7)) == 0x8001,
	       "present bind writes: a MIB reset rebuilds the binding — the record emptied, the OLT's writes gone (the row's values "
	       "answered again)");
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_writes);

/* the owner's template with FEWER queues than the model shows (4 a T-CONT): both ends anchored, those between carried */
static void t_present_bind_4q(void)
{
	static char tin[32768], tout[32768];
	FILE *f = fopen("src/omcid/test/fixtures/mibs/data_1v_8q.ini", "rb");
	size_t n = f ? fread(tin, 1, sizeof tin - 1, f) : 0;
	u32 o = 0;
	struct mib *m;
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64];
	u32 cl;
	if (f)
		fclose(f);
	tin[n] = 0;
	/* (every upstream queue line of priority 4-7 out: related port 0x800T000P, P >= 4) */
	for (char *s = tin; *s;) {
		char *e = strchr(s, '\n');
		size_t len = e ? (size_t)(e - s + 1) : strlen(s);
		unsigned qi = 0, rp = 0;
		bool drop = sscanf(s, "277 0x%x %*s %*s %*s %*s %*s 0x%x", &qi, &rp) == 2 && (qi & 0x8000u) && (rp & 0xffffu) >= 4u;
		if (!drop && o + len < sizeof tout) {
			memcpy(tout + o, s, len);
			o += (u32)len;
		}
		s += len;
	}
	tout[o] = 0;
	m = omcid_test_rows_planted(FROM, rows_text(-1), tout, o);
	expect(m != NULL && omcid_present_active() && !mib_me_find(m, 277, 0x8004),
	       "present bind 4q: the owner's 4-queue template builds under the model (its plan read from the MIB it built)");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	{
		/* T-CONT 0x8100's 4 shown queues onto 0x8000-0x8003 (the lowest on the plan's lowest, 0x8003); T-CONT 0x8102's 8:
		 * priorities 0-2 on 0x8010-0x8012, 7 on 0x8013, 3-6 shown alone and carried on 0x8013 */
		const struct omcid_present_ent *e = omcid_present_find(277, 0x8009);
		expect(omcid_present_olt_id(277, 0x8003) == 0x8004 && omcid_present_olt_id(277, 0x8013) == 0x800d &&
		       omcid_present_olt_id(277, 0x8012) == 0x8008 && e && e->kind == OMCID_PRESENT_SHOWN,
		       "present bind 4q: both ends anchored on the 4 plan queues of a T-CONT, the shown queues between them beyond the "
		       "plan shown alone");
	}
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0125);
	(void)ask(ctx, m, OMCI_ACT_SET, 262, 0x8102, c, 4, &r, rsp, NULL, NULL);
	cl = ctp(m, 0x0420, 0x8102, 0x8009, 0xffff, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0220, c, cl, &r, rsp, NULL, NULL);
	expect(mib_me_find(m, 268, 0x0220) && get_be16(mib_me_find(m, 268, 0x0220)->data + 2) == 0x8002 &&
	       get_be16(mib_me_find(m, 268, 0x0220)->data + 5) == 0x8013 &&
	       strstr(not_run(), "{\"class\":268,\"instance\":544,\"attrs\":[4],\"why\":\"carried\"}"),
	       "present bind 4q: a GEM CTP on a shown queue beyond the plan is carried on the bound plan T-CONT's lowest queue (its "
	       "egress the T-CONT holding the Alloc-ID), and recorded");
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_4q);

/*@ THE T-CONT IN USE (W1442 EA): the fixture with its first shown T-CONT 0x8100 stating attribute 1 = 0x0001 (the household ONT's
 * firmware constant on its 0x8000). It is SHOWN ALONE — a Get and its upload record read 0x0001, nothing bound, a Set of it kept in
 * its image with no driver request — and the other shown T-CONTs bind from the plan's FIRST: 0x8101 -> 0x8000 … 0x8108 -> 0x8007,
 * 0x8101's queue on the plan's 0x8000; 0x8100's queues and schedulers shown alone. A Set of the data Alloc-ID on 0x8101 issues
 * the driver stream of the same Set on 0x8000 to the module with no model, byte for byte */
static void t_present_bind_in_use(void)
{
	static char rw[sizeof g_rows + 64];
	static const char T262[] = "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024,33025,33026,33027,33028,33029,33030,"
				   "33031,33032]}";
	const char *base = rows_text(-1), *at = strstr(base, T262);
	struct mib *m;
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[8], io_a[4096], io_b[4096], aa = 0xff, ab = 0xfe, a;
	u32 la = 0, lb = 0, l0 = 0;
	bool up1 = false;
	const struct omcid_present_ent *e;
	const struct me_class *k262;
	if (!at) {
		expect(false, "present bind in use: the fixture's T-CONT row is where the test expects it");
		return;
	}
	(void)snprintf(rw, sizeof rw, "%.*s{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024,33025,33026,33027,33028,33029,"
		       "33030,33031,33032],\"id_values\":{\"33024\":{\"1\":\"0001\"}}}%s", (int)(at - base), base,
		       at + sizeof T262 - 1u);
	m = omcid_test_rows_planted(FROM, rw, NULL, 0);
	expect(m && omcid_present_active(), "present bind in use: the fixture with T-CONT 0x8100's Alloc-ID stated builds and binds");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k262 = mib_class_lookup(m, 262);
	e = omcid_present_find(262, 0x8100);
	expect(e && e->kind == OMCID_PRESENT_SHOWN && !e->hidden && omcid_present_olt_id(262, 0x8000) == 0x8101 &&
	       omcid_present_olt_id(262, 0x8001) == 0x8102 && omcid_present_olt_id(262, 0x8007) == 0x8108 &&
	       omcid_present_olt_id(277, 0x8000) == 0x8005 && omcid_present_find(277, 0x8001) && omcid_present_find(277, 0x8004) &&
	       omcid_present_find(278, 0x8001) && omcid_present_find(278, 0x8009),
	       "present bind in use: T-CONT 0x8100 (Alloc-ID stated) shown alone with its queues and schedulers; 0x8101-0x8108 on the "
	       "plan's 0x8000-0x8007 from its first, 0x8101's queue on the plan's 0x8000");
	(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *x = mib_copy_at(m, i);
		up1 = up1 || (x->class_id == 262 && x->instance == 0x8100 && (x->attr_mask & 0x8000u) && x->nvalues >= 2 &&
			      get_be16(x->values) == 0x0001);
	}
	set_be16(c, 0x8000);
	a = ask(ctx, m, OMCI_ACT_GET, 262, 0x8100, c, 2, &r, rsp, io_a, &l0);
	expect(a == 0 && l0 == 0 && aval(&r, k262, 1) && get_be16(aval(&r, k262, 1)) == 0x0001 && up1,
	       "present bind in use: a Get of T-CONT 0x8100 and its upload record read the stated Alloc-ID 0x0001");
	/* a Set of the in-use T-CONT: kept in its image, no driver request */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0456);
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8100, c, 4, &r, rsp, io_a, &la);
	set_be16(c, 0x8000);
	(void)ask(ctx, m, OMCI_ACT_GET, 262, 0x8100, c, 2, &r, rsp, NULL, NULL);
	expect(a == 0 && la == 0 && aval(&r, k262, 1) && get_be16(aval(&r, k262, 1)) == 0x0456,
	       "present bind in use: a Set of the in-use T-CONT's Alloc-ID is answered 0, kept in its image, no driver request");
	if (a != 0 || la)
		SAY("  present bind in use: the in-use T-CONT's Set answered %u, %u driver bytes\n", (unsigned)a, (unsigned)la);
	/* the data Alloc-ID on the second shown T-CONT: the engine's first T-CONT's driver stream */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0123);
	aa = ask(ctx, m, OMCI_ACT_SET, 262, 0x8101, c, 4, &r, rsp, io_a, &la);
	omcid_test_rows_planted_end();
	if (omcid_test_cli_env("mibs/data_1v_8q.ini")) {
		struct mib *mb = omcid_test_cli_mib();
		(void)omcid_mib_origin(mb, OMCID_ORIGIN_OLT);
		ab = ask(omcid_test_cli_ctx(), mb, OMCI_ACT_SET, 262, 0x8000, c, 4, &r, rsp, io_b, &lb);
		omcid_test_cli_env_end();
	}
	expect(aa == 0 && aa == ab && la > 0 && la == lb && !memcmp(io_a, io_b, la),
	       "present bind in use: the data Alloc-ID Set on the second shown T-CONT (0x8101) issues the driver stream of the same "
	       "Set on the plan's first T-CONT (0x8000) to the module with no model, byte for byte");
	if (aa != ab || la != lb || !la)
		SAY("  present bind in use: Set answered %u / %u, %u / %u driver bytes\n", (unsigned)aa, (unsigned)ab, (unsigned)la,
		    (unsigned)lb);
}
OMCID_UTEST(t_present_bind_in_use);

/*@ THE DEFAULT ALLOCATION'S T-CONT (W1443 EA2): the fixture with T-CONT 0x8100 named among a mode-b row's default_alloc_ids (mode b
 * is in force: no OLT kept). It is shown alone; 0x8101 binds onto the plan's first T-CONT. The MIB upload's snapshot (taken at the
 * MIB rebuild here) writes the engine's ONU-ID — the driver's GTC status onu_id — into its Alloc-ID: unranged (255) the image
 * and a Get read unassigned (0x00ff); ranged (0x17, the fixture's) the upload record and a Get read 0x0017. The same row under
 * mode a (not in force) binds as today: 0x8100 on the plan's first */
static u32 g_ea2_id, g_ea2_before;
static int (*g_ea2_fwd)(struct omci_ctx *, u32, void *, u32);
static int ea2_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = g_ea2_fwd ? g_ea2_fwd(ctx, cmd, data, size) : 0;
	if (cmd == 0x402c0304u && data && size >= 0x20u)   /*@ FIO_GTC_STATUS_GET: onu_id @0x1c */
		set_be32((u8 *)data + 0x1c, g_ea2_id);
	return rc;
}
static const char *ea2_rows(char *out, u32 cap, const char *mode)
{
	static const char T262[] = "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024,33025,33026,33027,33028,33029,33030,"
				   "33031,33032]}";
	const char *base = rows_text(-1), *at = strstr(base, T262);
	if (!at)
		return NULL;
	(void)snprintf(out, cap, "%.*s{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024],\"modes\":[\"%s\"],"
		       "\"default_alloc_ids\":[33024]},%s", (int)(at - base), base, mode, at);
	return out;
}
/* a MIB rebuild with the driver's onu_id = id, the OLT's MIB upload, then a Get of 262 #0x8100 attribute 1 -> its value (0xffffffff: not answered);
 * *up: the upload snapshot's 262 #0x8100 record carries id at attribute 1 */
static u32 ea2_round(struct omci_ctx *ctx, struct mib *m, u32 id, bool *up)
{
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	const struct me_class *k262 = mib_class_lookup(m, 262);
	g_ea2_id = id;
	g_ea2_fwd = ctx->dev_issue;
	ctx->dev_issue = ea2_issue;
	(void)mib_reset_ex(ctx, m, true);   /* (a rebuild: the snapshot the upload sends is taken there) */
	set_be16(c, 0x8000);   /* (a Get between the rebuild and the OLT's upload: the image, unassigned until the upload) */
	g_ea2_before = ask(ctx, m, OMCI_ACT_GET, 262, 0x8100, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k262, 1) ?
		       get_be16(aval(&r, k262, 1)) : 0xffffffffu;
	(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	ctx->dev_issue = g_ea2_fwd;
	*up = false;
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *x = mib_copy_at(m, i);
		*up = *up || (x->class_id == 262 && x->instance == 0x8100 && (x->attr_mask & 0x8000u) && x->nvalues >= 2 &&
			      get_be16(x->values) == (id <= 253u ? id : 0x00ffu));
	}
	set_be16(c, 0x8000);
	if (ask(ctx, m, OMCI_ACT_GET, 262, 0x8100, c, 2, &r, rsp, NULL, NULL) != 0 || !aval(&r, k262, 1))
		return 0xffffffffu;
	return get_be16(aval(&r, k262, 1));
}
static void t_present_bind_default_alloc(void)
{
	static char rw[sizeof g_rows + 160];
	struct mib *m;
	struct omci_ctx *ctx;
	const struct omcid_present_ent *e;
	bool up0 = false, up1 = false;
	u32 a0, a1;
	m = ea2_rows(rw, sizeof rw, "b") ? omcid_test_rows_planted(FROM, rw, NULL, 0) : NULL;
	expect(m && omcid_present_active(), "present bind default alloc: the fixture with a mode-b default_alloc_ids row builds and binds");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	a0 = ea2_round(ctx, m, 255u, &up0);
	a1 = ea2_round(ctx, m, 0x17u, &up1);
	expect(g_ea2_before == 0x00ff, "present bind default alloc: a Get between the MIB reset and the OLT's upload answers unassigned "
	       "(as the OEM's MIB before its upload); the upload request gives the image the ONU-ID");
	e = omcid_present_find(262, 0x8100);
	expect(e && e->kind == OMCID_PRESENT_SHOWN && omcid_present_olt_id(262, 0x8000) == 0x8101 &&
	       omcid_present_olt_id(262, 0x8007) == 0x8108 && a0 == 0x00ff && up0 && a1 == 0x17u && up1,
	       "present bind default alloc: the default allocation's T-CONT is shown alone (0x8101 on the plan's first); unranged its "
	       "upload record and a Get read unassigned, ranged the engine's ONU-ID");
	if (a0 != 0x00ff || !up0 || a1 != 0x17u || !up1)
		SAY("  present bind default alloc: unranged Get 0x%x uploaded %d; ranged Get 0x%x uploaded %d; entry %d, 0x8000 runs %d\n",
		    (unsigned)a0, up0, (unsigned)a1, up1, e ? (int)e->kind : -1, (int)omcid_present_olt_id(262, 0x8000));
	omcid_test_rows_planted_end();
	m = ea2_rows(rw, sizeof rw, "a") ? omcid_test_rows_planted(FROM, rw, NULL, 0) : NULL;
	expect(m && omcid_present_olt_id(262, 0x8000) == 0x8100 && omcid_present_olt_id(262, 0x8001) == 0x8101,
	       "present bind default alloc: the same row under mode a (not in force) binds as today — 0x8100 on the plan's first");
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_default_alloc);

/*@ THE "NO ALLOC-ID" MARKER (W1444 UM): the fixture's T-CONT row stating unassigned_alloc_id "ffff". While unassigned, a bound
 * T-CONT (0x8101, the engine's 0x8001 holding 0x00ff) and the one shown alone (0x8108) upload and answer 0xffff; the OLT's Alloc-ID
 * Set on 0x8101 replaces it (a Get reads 0x0123) */
static void t_present_bind_unassigned_marker(void)
{
	static char rw[sizeof g_rows + 64];
	static const char T262[] = "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024,33025,33026,33027,33028,33029,33030,"
				   "33031,33032]";
	const char *base = rows_text(-1), *at = strstr(base, T262);
	struct mib *m;
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[4];
	const struct me_class *k262;
	u32 up = 0, g1 = 0, g8 = 0, gs = 0;
	if (!at) {
		expect(false, "present bind marker: the fixture's T-CONT row is where the test expects it");
		return;
	}
	(void)snprintf(rw, sizeof rw, "%.*s,\"unassigned_alloc_id\":\"ffff\"%s", (int)(at - base + sizeof T262 - 1u), base,
		       at + sizeof T262 - 1u);
	m = omcid_test_rows_planted(FROM, rw, NULL, 0);
	expect(m && omcid_present_active(), "present bind marker: the fixture with the marker builds and binds");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k262 = mib_class_lookup(m, 262);
	(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *x = mib_copy_at(m, i);
		if (x->class_id == 262 && (x->instance == 0x8101 || x->instance == 0x8108) && (x->attr_mask & 0x8000u) &&
		    x->nvalues >= 2 && get_be16(x->values) == 0xffff)
			up |= x->instance == 0x8101 ? 1u : 2u;
	}
	set_be16(c, 0x8000);
	if (ask(ctx, m, OMCI_ACT_GET, 262, 0x8101, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k262, 1))
		g1 = get_be16(aval(&r, k262, 1));
	if (ask(ctx, m, OMCI_ACT_GET, 262, 0x8108, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k262, 1))
		g8 = get_be16(aval(&r, k262, 1));
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0123);
	(void)ask(ctx, m, OMCI_ACT_SET, 262, 0x8101, c, 4, &r, rsp, NULL, NULL);
	set_be16(c, 0x8000);
	if (ask(ctx, m, OMCI_ACT_GET, 262, 0x8101, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k262, 1))
		gs = get_be16(aval(&r, k262, 1));
	expect(up == 3u && g1 == 0xffff && g8 == 0xffff && gs == 0x0123,
	       "present bind marker: an unassigned T-CONT, bound or shown alone, uploads and answers the model's marker 0xffff; the "
	       "OLT's Alloc-ID Set replaces it");
	if (up != 3u || g1 != 0xffff || g8 != 0xffff || gs != 0x0123)
		SAY("  present bind marker: uploaded 0x%x, Get 0x8101 0x%x, 0x8108 0x%x, after the Set 0x%x\n", (unsigned)up,
		    (unsigned)g1, (unsigned)g8, (unsigned)gs);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_unassigned_marker);

/*@ BIND ON FIRST USE (W1443 BF, design §2.5): the fixture's 9th shown T-CONT 0x8108 is shown alone at start-up.
 *   use       its Alloc-ID Set binds it onto the first plan T-CONT the OLT does not use (0x8000; 0x8100 shown alone) and issues the
 *             driver stream of the same Set on 0x8000 to the module with no model, byte for byte
 *   replay    a policy the OLT wrote to 0x8100 while it was shown alone reaches the engine T-CONT when a CTP naming 0x8100 / its
 *             queue 0x8001 binds it (the plan's 0x8001, queue 0x8008), and is read back
 *   refusal   with every plan T-CONT used, an Alloc-ID Set on a shown-alone T-CONT is refused, recorded, no driver request
 *   release   a plan T-CONT the OLT unassigns (nothing names it) is free again: the same Set then binds and is answered 0 */
static void t_present_bind_first_use(void)
{
	struct mib *m = omcid_test_rows_planted(FROM, rows_text(-1), NULL, 0);
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64], io_a[4096], io_b[4096], aa, ab = 0xfe, a;
	u32 la = 0, lb = 0, cl;
	const struct me_class *k262;
	const struct me_attr *p3 = NULL;
	bool used = true;
	if (!m) {
		expect(false, "present bind first use: the fixture builds");
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k262 = mib_class_lookup(m, 262);
	for (u8 i = 0; k262 && i < k262->nattr; i++)
		if (k262->attrs[i].number == 3)
			p3 = &k262->attrs[i];
	/* before: the 9th, shown alone with no Alloc-ID stated, presents the engine's unassigned one (0x00ff) to a Get and the upload */
	{
		bool up = false;
		u8 ga;
		(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
		for (u32 i = 0; i < m->copy_num; i++) {
			const struct mib_copy_entry *x = mib_copy_at(m, i);
			up = up || (x->class_id == 262 && x->instance == 0x8108 && (x->attr_mask & 0x8000u) && x->nvalues >= 2 &&
				    get_be16(x->values) == 0x00ff);
		}
		set_be16(c, 0x8000);
		ga = ask(ctx, m, OMCI_ACT_GET, 262, 0x8108, c, 2, &r, rsp, NULL, NULL);
		expect(up && ga == 0 && aval(&r, k262, 1) && get_be16(aval(&r, k262, 1)) == 0x00ff,
		       "present bind first use: the 9th T-CONT shown alone (no Alloc-ID stated) uploads and answers the engine's unassigned "
		       "Alloc-ID 0x00ff, never 0x0000");
	}
	/* use: the Alloc-ID on the 9th */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0400);
	aa = ask(ctx, m, OMCI_ACT_SET, 262, 0x8108, c, 4, &r, rsp, io_a, &la);
	expect(aa == 0 && omcid_present_olt_id(262, 0x8000) == 0x8108 && omcid_present_olt_id(277, 0x8000) == 0x800e &&
	       omcid_present_find(262, 0x8100) && omcid_present_find(277, 0x8001),
	       "present bind first use: the 9th T-CONT's Alloc-ID Set binds it and its queue onto the plan's first unused T-CONT "
	       "(0x8000, its first queue); the T-CONT given up (0x8100) and its queues shown alone");
	/* replay: a policy on 0x8100 (shown alone since the use above), then a CTP naming it and its queue 0x8001 */
	set_be16(c, 0x2000);   /* attribute 3 */
	c[2] = 1;
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8100, c, 3, &r, rsp, NULL, NULL);
	cl = ctp(m, 0x0420, 0x8100, 0x8001, 0xffff, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0220, c, cl, &r, rsp, NULL, NULL);
	set_be16(c, 0x2000);
	(void)ask(ctx, m, OMCI_ACT_GET, 262, 0x8100, c, 2, &r, rsp, NULL, NULL);
	{
		const struct me *t1 = mib_me_find(m, 262, 0x8001);
		const struct me *x = mib_me_find(m, 268, 0x0220);
		bool ok = a == 0 && p3 && t1 && t1->data[p3->offset] == 1 && aval(&r, k262, 3) && aval(&r, k262, 3)[0] == 1 &&
			  omcid_present_olt_id(262, 0x8001) == 0x8100 && omcid_present_olt_id(277, 0x8008) == 0x8001 && x &&
			  get_be16(x->data + 2) == 0x8001 && get_be16(x->data + 5) == 0x8008 &&
			  !strstr(not_run(), "{\"class\":262,\"instance\":33024,\"attrs\":[3],\"why\":\"shown_only\"}") &&
			  strstr(not_run(), "{\"class\":262,\"instance\":33024,\"attrs\":[3],\"why\":\"stored\"}");
		expect(ok, "present bind first use: a policy written to a T-CONT shown alone is replayed onto its engine T-CONT when a CTP "
		       "binds it (the plan's 0x8001, the CTP on queue 0x8008) — the engine holds it, the OLT reads it back, recorded as "
		       "stored, its shown_only line gone");
		if (!ok)
			SAY("  present bind first use: policy Set %u; 0x8001 runs %d (policy %u); CTP 0x%04x / 0x%04x; %s\n", (unsigned)a,
			    (int)omcid_present_olt_id(262, 0x8001), t1 && p3 ? (unsigned)t1->data[p3->offset] : 0u,
			    x ? (unsigned)get_be16(x->data + 2) : 0u, x ? (unsigned)get_be16(x->data + 5) : 0u, not_run());
	}
	/* refusal: every plan T-CONT used (Alloc-IDs on 0x8102-0x8107), then an Alloc-ID on the shown-alone 0x8101 */
	for (u16 t = 0; t < 6u; t++) {
		set_be16(c, 0x8000);
		set_be16(c + 2, (u16)(0x0410u + t));
		used = used && ask(ctx, m, OMCI_ACT_SET, 262, (u16)(0x8102u + t), c, 4, &r, rsp, NULL, NULL) == 0;
	}
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0420);
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8101, c, 4, &r, rsp, io_b, &lb);
	expect(used && a != 0 && a != 0xff && lb == 0 && omcid_present_olt_id(262, 0x8001) == 0x8100 &&
	       strstr(not_run(), "{\"class\":262,\"instance\":33025,\"attrs\":[1],\"why\":\"refused\"}"),
	       "present bind first use: with every plan T-CONT used, the Alloc-ID Set on a shown-alone T-CONT is refused (never done), "
	       "recorded, no driver request");
	if (!used || !a || a == 0xff || lb)
		SAY("  present bind first use: refusal answered %u, %u driver bytes (the six Sets %s)\n", (unsigned)a, (unsigned)lb,
		    used ? "done" : "NOT done");
	/* release: 0x8107 unassigned, then the same Set binds 0x8101 onto its plan T-CONT 0x8007 */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x00ff);
	(void)ask(ctx, m, OMCI_ACT_SET, 262, 0x8107, c, 4, &r, rsp, NULL, NULL);
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0420);
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8101, c, 4, &r, rsp, NULL, NULL);
	expect(a == 0 && omcid_present_olt_id(262, 0x8007) == 0x8101 && omcid_present_find(262, 0x8107),
	       "present bind first use: a plan T-CONT the OLT unassigned and nothing names is free again — the Set binds 0x8101 onto "
	       "0x8007 (0x8107 shown alone) and is answered 0");
	omcid_test_rows_planted_end();
	/* the reference: the same Alloc-ID Set on the plan's 0x8000 to the module with no model */
	if (omcid_test_cli_env("mibs/data_1v_8q.ini")) {
		struct mib *mb = omcid_test_cli_mib();
		(void)omcid_mib_origin(mb, OMCID_ORIGIN_OLT);
		set_be16(c, 0x8000);
		set_be16(c + 2, 0x0400);
		ab = ask(omcid_test_cli_ctx(), mb, OMCI_ACT_SET, 262, 0x8000, c, 4, &r, rsp, io_b, &lb);
		omcid_test_cli_env_end();
	}
	expect(aa == ab && la > 0 && la == lb && !memcmp(io_a, io_b, la),
	       "present bind first use: the 9th T-CONT's Alloc-ID Set issues the driver stream of the same Set on the plan's 0x8000 to "
	       "the module with no model, byte for byte");
	if (aa != ab || la != lb || !la)
		SAY("  present bind first use: Set answered %u / %u, %u / %u driver bytes\n", (unsigned)aa, (unsigned)ab, (unsigned)la,
		    (unsigned)lb);
}
OMCID_UTEST(t_present_bind_first_use);

/*@ AN ID THAT IS BOTH A T-CONT AND A QUEUE (W1443 BF): the FG1000R by name shows T-CONT 0x8000 and its lowest queue 0x8000. A GEM
 * CTP whose attribute 4 = attribute 2 = 0x8000 reads as the T-CONT under the presented option 2 (the engine's equality test: the
 * plan T-CONT's first queue 0x8000); under the presented option 0 (priority controlled) attribute 4 is the queue: shown 0x8000 runs
 * on the plan's lowest queue 0x8007 */
static void t_present_bind_tm_option(void)
{
	static struct omcid_cfg bc;
	const char *const by[] = { "gpon.onu.persona", "sercomm_fg1000r", "gpon.onu.uni_type", "pptp", NULL };
	struct omci_ctx *ctx;
	struct mib *m;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64];
	u32 cl;
	struct me *g;
	const struct me_attr *a4 = NULL;
	const struct me *x2, *x0;
	bool built = omcid_test_cli_env_byname(&bc, by, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "sercomm_fg1000r");
	if (!built) {
		expect(false, "present bind option: the FG1000R builds by name");
		omcid_test_cli_env_byname_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	m = omcid_test_cli_mib();
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	g = mib_me_find(m, 256, 0);
	for (u8 i = 0; g && i < g->cls->nattr; i++)
		if (g->cls->attrs[i].number == 4)
			a4 = &g->cls->attrs[i];
	cl = ctp(m, 0x0440, 0x8000, 0x8000, 0xffff, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0240, c, cl, &r, rsp, NULL, NULL);
	x2 = mib_me_find(m, 268, 0x0240);
	if (a4)
		g->data[a4->offset] = 0;   /* (the presented option 0, as a model stating it would present it) */
	cl = ctp(m, 0x0441, 0x8000, 0x8000, 0xffff, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0241, c, cl, &r, rsp, NULL, NULL);
	x0 = mib_me_find(m, 268, 0x0241);
	expect(a4 && x2 && get_be16(x2->data + 5) == 0x8000 && x0 && get_be16(x0->data + 2) == 0x8000 &&
	       get_be16(x0->data + 5) == 0x8007,
	       "present bind option: a CTP whose attribute 4 = attribute 2 = 0x8000 runs on the T-CONT's first queue under option 2 "
	       "and on the shown queue 0x8000's engine queue (0x8007) under option 0");
	if (!x2 || !x0 || get_be16(x2->data + 5) != 0x8000 || get_be16(x0->data + 5) != 0x8007)
		SAY("  present bind option: option 2 queue 0x%04x, option 0 queue 0x%04x\n", x2 ? (unsigned)get_be16(x2->data + 5) : 0u,
		    x0 ? (unsigned)get_be16(x0->data + 5) : 0u);
	omcid_test_cli_env_byname_end();
}
OMCID_UTEST(t_present_bind_tm_option);

/*@ THE OPTION PER MODE (W1444 TM): the EG8145V5 by name, an ALCL OLT kept — its mode third_party in force, where its cell 256.4
 * states 0 (the firmware forces it under a third-party OLT). The OLT reads 0 (ONU-G attribute 4 in the upload and to a Get); the
 * module RUNS the template's option (the latch: 2); and the pointer class follows the PRESENTED 0 — a GEM CTP whose attribute 4
 * equals its attribute 2 (an id that is both a shown T-CONT and a shown queue) runs on that QUEUE's engine queue, not on the
 * T-CONT's first queue */
static void t_present_bind_tm_per_mode(void)
{
	static struct omcid_cfg bc;
	const char *const by[] = { "gpon.onu.persona", "huawei_eg8145v5", "gpon.onu.uni_type", "pptp", NULL };
	struct omci_ctx *ctx;
	struct mib *m;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64];
	const struct omcid_persona *b;
	const struct me *g, *x;
	const struct me_class *k256;
	int k;
	u16 cls, shown, eng, tc = 0, qe = 0;
	u32 cl, ga = 0xffff, up = 0xffff;
	static const char kept[] = "414c434c0000000000000000000000000000 olt_g";   /* (the kept OLT-G: vendor ALCL, a third party) */
	bool built = omcid_test_cli_env_byname(&bc, by, kept) && bc.prof.base && str_eq(bc.prof.base->name, "huawei_eg8145v5");
	if (!built) {
		expect(false, "present bind tm per mode: the EG8145V5 builds by name");
		omcid_test_cli_env_byname_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	m = omcid_test_cli_mib();
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	b = omcid_persona_get();
	k = b ? omcid_mode_of(b) : -1;
	g = mib_me_find(m, 256, 0);
	k256 = mib_class_lookup(m, 256);
	set_be16(c, 0x1000);   /* attribute 4 */
	if (ask(ctx, m, OMCI_ACT_GET, 256, 0, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k256, 4))
		ga = aval(&r, k256, 4)[0];
	(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		u32 cur = 0;
		if (e->class_id != 256 || !(e->attr_mask & 0x1000u))
			continue;
		for (u8 a = 1; a < 4; a++)
			if (e->attr_mask & omci_attr_bit(a)) {
				const struct me_attr *at = NULL;
				for (u8 j = 0; k256 && j < k256->nattr; j++)
					if (k256->attrs[j].number == a)
						at = &k256->attrs[j];
				cur += at ? at->size : 0u;
			}
		if (cur < e->nvalues)
			up = e->values[cur];
	}
	expect(k >= 0 && str_eq(b->modes[k].name, "third_party") && omcid_persona_tm_presented() == 0 && g && g->data[26] == 0 &&
	       omcid_onu_g_traff_mgmt_latched() == 2 && ga == 0 && up == 0,
	       "present bind tm per mode: under third_party the OLT reads the model's 0 (upload and Get), the module runs the template's 2");
	if (ga != 0 || up != 0 || omcid_onu_g_traff_mgmt_latched() != 2)
		SAY("  present bind tm per mode: mode %s, presented %d, Get %u, upload %u, runs %u\n", k >= 0 ? b->modes[k].name : "-",
		    omcid_persona_tm_presented(), (unsigned)ga, (unsigned)up, (unsigned)omcid_onu_g_traff_mgmt_latched());
	/* an id both a bound shown T-CONT and a bound shown queue */
	for (u32 i = 0; !tc && omcid_present_bound_at(i, &cls, &shown, &eng); i++) {
		u16 c2, s2, e2;
		if (cls != 262)
			continue;
		for (u32 j = 0; omcid_present_bound_at(j, &c2, &s2, &e2); j++)
			if (c2 == 277 && s2 == shown) {
				tc = shown;
				qe = e2;
			}
	}
	cl = ctp(m, 0x0450, tc, tc, 0xffff, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0250, c, cl, &r, rsp, NULL, NULL);
	x = mib_me_find(m, 268, 0x0250);
	expect(tc && x && get_be16(x->data + 5) == qe,
	       "present bind tm per mode: under the presented 0 a CTP's attribute 4 equal to its attribute 2 names the QUEUE of that id "
	       "(its engine queue), never the T-CONT");
	if (!tc || !x || get_be16(x->data + 5) != qe)
		SAY("  present bind tm per mode: shared id 0x%04x (queue engine 0x%04x), CTP queue 0x%04x\n", (unsigned)tc, (unsigned)qe,
		    x ? (unsigned)get_be16(x->data + 5) : 0u);
	/* the OLT's Set of attribute 4 (writable in the Huawei ONU-G): answered, read back, the option the module runs unmoved */
	{
		u8 sa;
		set_be16(c, 0x1000);
		c[2] = 1;
		sa = ask(ctx, m, OMCI_ACT_SET, 256, 0, c, 3, &r, rsp, NULL, NULL);
		set_be16(c, 0x1000);
		ga = ask(ctx, m, OMCI_ACT_GET, 256, 0, c, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k256, 4) ? aval(&r, k256, 4)[0] : 0xffu;
		expect(sa == 0 && ga == 1 && omcid_onu_g_traff_mgmt_latched() == 2,
		       "present bind tm per mode: the OLT's Set of attribute 4 is answered 0 and read back; the option the module runs "
		       "stays the template's");
		if (sa != 0 || ga != 1)
			SAY("  present bind tm per mode: Set answered %u, read back %u\n", (unsigned)sa, (unsigned)ga);
	}
	omcid_test_cli_env_byname_end();
}
OMCID_UTEST(t_present_bind_tm_per_mode);

/* DARK: the rows as shipped (ids alone) and a partial statement engage nothing */
static void t_present_bind_dark(void)
{
	struct mib *m = omcid_test_rows_planted(NULL, NULL, NULL, 0);
	expect(m && !omcid_present_active() && !omcid_present_internal(mib_me_find(m, 277, 0x8000)) &&
	       strstr(not_run(), "\"not_run\":[],\"not_run_more\":0"),
	       "present bind dark: synth_rows as shipped (its 262 row ids alone) binds nothing, the record empty");
	omcid_test_rows_planted_end();
	m = omcid_test_rows_planted(FROM, rows_text(3), NULL, 0);
	expect(m && !omcid_present_active() && !omcid_present_find(277, 0x800e),
	       "present bind dark: one queue short of attribute 7 (a partial statement) engages nothing");
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_dark);

/*@ THE UPLOADED FIRST (W1441 BR): the Sercomm FG1000R by name (the shipped library, PPTP template) shows 8 queues on each of its
 * T-CONTs 0x8000-0x8007 (priorities 0-7, the lowest-priority one at the T-CONT's own id) and its never-uploaded cfg rows add 8
 * more each (0xff00 + 8k.., priorities 8-15). The ranking that hands out a plan T-CONT's 8 queues is made over the 8 the OLT is
 * shown: the uploaded lowest (shown 0x8000) takes the plan's lowest queue 0x8007, uploaded; the withheld ones find no queue left
 * and are shown alone, carried on it, never uploaded. A GEM CTP the OLT points at the uploaded lowest runs on 0x8007 */
static void t_present_bind_withheld(void)
{
	static struct omcid_cfg bc;
	const char *const by[] = { "gpon.onu.persona", "sercomm_fg1000r", "gpon.onu.uni_type", "pptp", NULL };
	struct omci_ctx *ctx;
	struct mib *m;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64];
	const struct omcid_present_ent *w;
	const struct me *q7, *x;
	bool up8000 = false, upff00 = false;
	u32 cl;
	u8 a;
	bool built = omcid_test_cli_env_byname(&bc, by, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "sercomm_fg1000r");
	expect(built && omcid_present_active(), "present bind withheld: the FG1000R builds by name and binds");
	if (!built) {
		omcid_test_cli_env_byname_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	m = omcid_test_cli_mib();
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	w = omcid_present_find(277, 0xff00);
	q7 = mib_me_find(m, 277, 0x8007);
	expect(omcid_present_olt_id(277, 0x8007) == 0x8000 && omcid_present_olt_id(277, 0x8000) == 0x8007 && q7 &&
	       !(q7->flags & OMCI_ME_F_NO_UPLOAD) && w && w->kind == OMCID_PRESENT_SHOWN && w->hidden && w->run_id == 0x8007,
	       "present bind withheld: the uploaded lowest queue (shown 0x8000) takes the plan T-CONT's lowest (0x8007), uploaded; the "
	       "never-uploaded queue 0xff00 is shown alone, carried on it, hidden");
	(void)ask(ctx, m, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, &r, rsp, NULL, NULL);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		up8000 = up8000 || (e->class_id == 277 && e->instance == 0x8000);
		upff00 = upff00 || (e->class_id == 277 && e->instance == 0xff00);
	}
	expect(up8000 && !upff00, "present bind withheld: the upload carries the uploaded queue 0x8000, never the withheld 0xff00");
	/* (on T-CONT 0x8001: its uploaded lowest is 0x8008 — on 0x8000 the queue's id equals the T-CONT's, which RULING 3 reads as
	 * the T-CONT itself) */
	cl = ctp(m, 0x0431, 0x8001, 0x8008, 0xffff, c);
	a = ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0231, c, cl, &r, rsp, NULL, NULL);
	x = mib_me_find(m, 268, 0x0231);
	expect(x && get_be16(x->data + 5) == 0x800f && !strstr(not_run(), "\"instance\":561,"),
	       "present bind withheld: a GEM CTP on an uploaded lowest queue (0x8008) runs on the plan T-CONT's lowest queue "
	       "(0x800f), nothing carried");
	if (!x || get_be16(x->data + 5) != 0x800f)
		SAY("  present bind withheld: the CTP's Create answered %u, its queue 0x%04x; %s\n", (unsigned)a,
		    x ? (unsigned)get_be16(x->data + 5) : 0u, not_run());
	omcid_test_cli_env_byname_end();
}
OMCID_UTEST(t_present_bind_withheld);

/*@ THE HOUSEHOLD'S MODEL (ptin_ont7sfu_bl, by name, on the module's PPTP template — the shipped library): its OEM's T-CONTs,
 * schedulers and queues bound (W1440 S4D.md §2: T-CONT 0x8000 shows no queue; 0x8001-0x8007 show 8 each, 0x8001-0x8038 at
 * priorities 0-7; schedulers 0x8001-0x8008 on T-CONTs 0x8000-0x8007; downstream queues 0x0000-0x0007 naming UNI 0x0000), and
 * the real ONT's OLT's set-up on it: the Alloc-ID on T-CONT 0x8001, a CTP on it with attribute 4 = attribute 2 and downstream
 * queue 0x0000, a downstream-only CTP on queue 0x0000, 277 attribute 7 = 0. W1442 (the second live trial, TASKS #820): the
 * model states T-CONT 0x8000's Alloc-ID 0x0001 (the OEM's firmware constant: in use), so 0x8000 is SHOWN ALONE with its
 * scheduler 0x8001, and 0x8001-0x8007 run on the plan's FIRST seven T-CONTs (0x8000-0x8006); the plan's eighth is internal */
static void t_present_bind_household(void)
{
	static struct omcid_cfg bc;
	const char *const by[] = { "gpon.onu.persona", "ptin_ont7sfu_bl", "gpon.onu.uni_type", "pptp", NULL };
	struct omci_ctx *ctx;
	struct mib *m;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], c[64];
	u32 cl;
	u8 a;
	s32 ds0 = -1;
	bool built = omcid_test_cli_env_byname(&bc, by, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "ptin_ont7sfu_bl");
	expect(built && omcid_present_active(), "present bind household: the household's model builds by name and binds");
	if (!built) {
		omcid_test_cli_env_byname_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	m = omcid_test_cli_mib();
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	/* the plan's downstream queue of priority 0 of the module's UNI */
	for (const struct me *q = mib_me_next(m, 277, NULL); q; q = mib_me_next(m, 277, q))
		if (!(q->instance & 0x8000u) && (get_be32(q->data + 9) & 0xffffu) == 0 && ds0 < 0)
			ds0 = q->instance;
	expect(omcid_present_olt_id(262, 0x8000) == 0x8001 && omcid_present_olt_id(262, 0x8006) == 0x8007 &&
	       omcid_present_olt_id(277, 0x8000) == 0x8001 && omcid_present_olt_id(277, 0x8037) == 0x8038 && ds0 >= 0 &&
	       omcid_present_olt_id(277, (u16)ds0) == 0x0000 && omcid_present_olt_id(278, 0xff00) == 0x8002 &&
	       omcid_present_internal(mib_me_find(m, 262, 0x8007)) && omcid_present_internal(mib_me_find(m, 277, 0x8038)) &&
	       omcid_present_internal(mib_me_find(m, 277, 0x803f)),
	       "present bind household: T-CONT 0x8000 (Alloc-ID stated: in use) shown alone, 0x8001-0x8007 on the plan's first seven, "
	       "the queues of T-CONT 0x8001 on the plan's first T-CONT's, the downstream queues naming UNI 0x0000 on the module "
	       "UNI's, the plan's eighth T-CONT and its queues internal");
	set_be16(c, 0x4000);
	a = ask(ctx, m, OMCI_ACT_GET, 277, 0x8001, c, 2, &r, rsp, NULL, NULL);
	expect(a == 0 && r.content_len >= 3 && get_be16(r.content + 1) == 0,
	       "present bind household: a Get of a bound queue answers the OEM's EMPTY success (result 0, no attribute: the model's "
	       "answer rule, the OEM's dispatcher hands these classes to no handler)");
	/* the OLT's set-up (the real ONT's session, ids and pointers only) */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0126);
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8001, c, 4, &r, rsp, NULL, NULL);
	cl = ctp(m, 0x0430, 0x8001, 0x8001, 0x0000, c);
	(void)ask(ctx, m, OMCI_ACT_CREATE, 268, 0x0230, c, cl, &r, rsp, NULL, NULL);
	{
		const struct me *x = mib_me_find(m, 268, 0x0230);
		const struct me_class *k268 = mib_class_lookup(m, 268);
		set_be16(c, 0x5200);
		(void)ask(ctx, m, OMCI_ACT_GET, 268, 0x0230, c, 2, &r, rsp, NULL, NULL);
		expect(a == 0 && x && get_be16(x->data + 2) == 0x8000 && get_be16(x->data + 5) == 0x8000 &&
		       get_be16(x->data + 10) == (u16)ds0 && aval(&r, k268, 4) && get_be16(aval(&r, k268, 4)) == 0x8001 &&
		       get_be16(aval(&r, k268, 2)) == 0x8001 && get_be16(aval(&r, k268, 7)) == 0x0000,
		       "present bind household: the OLT's CTP on T-CONT 0x8001 (attribute 4 = attribute 2, downstream queue 0x0000) runs "
		       "on the plan's first T-CONT, its first queue, and the module UNI's downstream queue; the OLT reads back what it wrote");
	}
	set_be16(c, 0x0200);
	set_be16(c + 2, 0);
	a = ask(ctx, m, OMCI_ACT_SET, 277, 0x8001, c, 4, &r, rsp, NULL, NULL);
	expect(a == 0 && get_be16(mib_me_find(m, 277, 0x8000)->data + 13) == 0,
	       "present bind household: 277 attribute 7 = 0 reaches the bound engine queue");
	omcid_test_cli_env_byname_end();
}
OMCID_UTEST(t_present_bind_household);

/*@ W1443 SV (part BF's record, item 6): a Set on a shown-alone QoS id that is also an engine-internal instance (the fixture's queue
 * 0x800e: engine queue 0x800e runs no entry) is answered non-zero — and its image keeps what it held, so nothing replayed at a
 * later bind carries a write the OLT was told failed; the control, a shown-alone T-CONT no engine instance holds (0x8108), is
 * answered done and its image takes the value */
static u8 img_byte(const struct omcid_present_ent *e, u8 n)
{
	for (u8 j = 0; e && j < e->me.cls->nattr; j++)
		if (e->me.cls->attrs[j].number == n)
			return e->me.data[e->me.cls->attrs[j].offset];
	return 0xee;
}

static void t_present_bind_take_answered(void)
{
	struct mib *m = omcid_test_rows_planted(FROM, rows_text(-1), NULL, 0);
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	const struct omcid_present_ent *q = m ? omcid_present_find(277, 0x800e) : NULL, *t = m ? omcid_present_find(262, 0x8108) : NULL;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], sq[3] = { 0x01, 0x00, 0x33 }, st[3] = { 0x20, 0x00, 0x02 }, q8, rq, rt;
	expect(q && t && q->kind == OMCID_PRESENT_SHOWN && t->kind == OMCID_PRESENT_SHOWN && mib_me_find(m, 277, 0x800e),
	       "present bind take: the fixture's queue 0x800e is shown alone over an engine-internal id, T-CONT 0x8108 shown alone");
	if (!q || !t) {
		omcid_test_rows_planted_end();
		return;
	}
	q8 = img_byte(q, 8);
	rq = ask(ctx, m, OMCI_ACT_SET, 277, 0x800e, sq, sizeof sq, &r, rsp, NULL, NULL);   /* attribute 8, the weight */
	q = omcid_present_find(277, 0x800e);
	expect(rq != 0 && rq != 0xffu && q && img_byte(q, 8) == q8,
	       "present bind take: a Set on the shown-alone queue at an engine-internal id answered non-zero leaves its image as it was");
	rt = ask(ctx, m, OMCI_ACT_SET, 262, 0x8108, st, sizeof st, &r, rsp, NULL, NULL);   /* attribute 3, the policy */
	t = omcid_present_find(262, 0x8108);
	expect(rt == 0 && t && img_byte(t, 3) == 2,
	       "present bind take: the control — a Set on the shown-alone T-CONT 0x8108 answered done, its image takes the value");
	if (rq == 0 || rt != 0)
		SAY("  present bind take: the queue's Set answered %u, the T-CONT's %u\n", (unsigned)rq, (unsigned)rt);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_take_answered);

/*@ THE IN-USE T-CONT AT THE ENGINE'S OWN FIRST ID (the HN8145X6N's 0x8000): the row states attribute 1 (in use -> shown
 * alone) at 32768 while the plan's first T-CONT (also 32768) binds to the next shown T-CONT 0x8100. The OLT's Set of 32768 is
 * the shown image's, answered 0 by the default policy (row_unheld looks at the OLT's view, not at the engine's raw MIB) */
static void t_present_bind_in_use_collision(void)
{
	static char rw[sizeof g_rows + 96];
	static const char T262[] = "{\"class\":262,\"evidence\":\"provisional\",\"ids\":[33024,33025,33026,33027,33028,33029,33030,"
				   "33031,33032]}";
	const char *base = rows_text(-1), *at = strstr(base, T262);
	struct mib *m;
	struct omci_ctx *ctx;
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], set[3] = { 0x20, 0x00, 0x01 }, get[2], io_a[64];
	const struct omcid_present_ent *e;
	const struct me_class *k262;
	u8 a, g;
	u32 io = 0;
	if (!at) {
		expect(false, "present bind in-use collision: the fixture's T-CONT row is where the test expects it");
		return;
	}
	(void)snprintf(rw, sizeof rw, "%.*s{\"class\":262,\"evidence\":\"provisional\",\"ids\":[32768,33024,33025,33026,"
		       "33027,33028,33029,33030,33031,33032],\"id_values\":{\"32768\":{\"1\":\"0001\"}}}%s", (int)(at - base),
		       base, at + sizeof T262 - 1u);
	m = omcid_test_rows_planted(FROM, rw, NULL, 0);
	expect(m && omcid_present_active() && omcid_present_olt_id(262, 0x8000) == 0x8100,
	       "present bind in-use collision: 0x8000 is shown alone over the plan T-CONT bound to 0x8100");
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	k262 = mib_class_lookup(m, 262);
	a = ask(ctx, m, OMCI_ACT_SET, 262, 0x8000, set, sizeof set, &r, rsp, io_a, &io);
	e = omcid_present_find(262, 0x8000);
	set_be16(get, 0x2000);
	g = 0xff;
	if (ask(ctx, m, OMCI_ACT_GET, 262, 0x8000, get, 2, &r, rsp, NULL, NULL) == 0 && aval(&r, k262, 3))
		g = *aval(&r, k262, 3);
	expect(a == 0 && io == 0 && e && img_byte(e, 3) == 1 && g == 1,
	       "present bind in-use collision: Set 0x8000 Policy=1 answered 0, kept in the shown image, no driver request");
	if (a != 0 || !e || img_byte(e, 3) != 1 || g != 1)
		SAY("  present bind in-use collision: Set %u, ioctls %u, image %u, Get %u\n", (unsigned)a, (unsigned)io,
		    e ? (unsigned)img_byte(e, 3) : 0u, (unsigned)g);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_present_bind_in_use_collision);
