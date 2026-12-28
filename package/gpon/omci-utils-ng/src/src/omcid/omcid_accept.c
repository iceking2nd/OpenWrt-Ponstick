/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_accept.c — THE DEFAULT ANSWER POLICY (TASKS #689 "Added", W1066; the rules: omcid_persona.h "THE DEFAULT POLICY").
 * PURE tier. The answer rule every OLT session gets when no persona is selected (W1079, the user 2026-11-03: "we should always
 * assume the OEM ONT has it and we should fake, unless ... we have data"): a configuration request is answered as done —
 * carried out where the module can, STORED here where it cannot — and a probe of what nobody created or set is answered as an
 * existing ME would (fake_probe), unless a documented refusal row keeps omcid's answer. A RESOURCE refusal (a write the module
 * drives and cannot fit) is never answered done (omcid_persona_answer; its cause is marked here).
 * OMCID-FIX(default accept): stock2 answers each of these with its refusal (4 / 5 / 3 / 1 / 9); the exceptions keep it.
 *
 * THE STORE: one entry per (class, instance), never in the MIB — nothing here reaches the driver, the Service Map or the MIB
 * upload (by construction: no MIB node, no handler group's hook ever sees it). One reader outside: the placement (omcid_place.c
 * R5) reads the VLAN operation the OLT created for a point the module lacks (omcid_accept_created_next / _row_at) and realises
 * a copy of it at the router point through its own overlay — the store itself is never changed by it. Three kinds:
 *   CREATED     the OLT created it and the module could not (an unknown class, a Create the class refused): Get / Get next /
 *               Get current data read it back, a Set / Delete of it is answered from here; with a layout it starts from the
 *               image the probe answers (acc_image: the class entry's defaults, the Create's content over them — W1334 M4e)
 *   CONFIGURED  the OLT set an instance the module does not have (and never created it): the values are kept, later Sets
 *               answered, and a Get reads back what was set (W1079, Q1: never "Set 0 / Get 5"); a Test of it stays omcid's
 *   HELD        an ME the module HAS: a Set the class refused — the refused values are kept and an OLT Get of the ME reads them
 *               (non-table attributes); a later Set that the class accepts, or the ME's Delete, ends them — and (W1334 part M33,
 *               D4) the rows the OLT wrote into a table attribute of a class of the model's own (omcid_accept_rows_put: the class
 *               has no table of its own to keep them in); the ME's going ends the entry (omcid_accept_rows_gone)
 * THE LAYOUT (W1334 part M33, D1: the ONE layout the probe answers with — acc_layout): a class omcid models (omcid_model.c,
 * stock2's 99 records + the later ones) is stored through the model's store-only stand-in (its attribute sizes, writability,
 * OMCC versions: omcid_set_front, dp_sbc_parse, omci_generic_get / omci_tbl_get — the same code a persona's sink runs); a class
 * it does not model through the class entry in force (omcid_persona_layout: the entry's own layout, the owner's attribute rows
 * read by the one accessor, omcid_attr_shown). Every entry with a layout starts from the class's initial image (acc_image), so
 * an attribute the OLT never wrote reads after its write what it read before it. Table rows are kept in the entry (arrival
 * order, an identical row once, at most ACC_ROWS rows in ACC_ROW_BYTES bytes an entry — a row past them is answered and not
 * kept; add / delete semantics NOT modelled: no class entry states a row key) and read back through the table framework. A
 * class with no layout (no model, no entry in force) is kept as sent: each write (mask + bytes, ACC_RAW of them) and a Get
 * whose mask equals the newest write naming those attributes reads its bytes back; any other Get of it answers 0 with no
 * attribute (the answer a promiscuous OEM stack gives for a class outside its table — INFERENCE, W1061 §6.1 / W1064 open
 * question 4). UNDER A MODEL'S OWN ANSWER RULE (W1435 §2.3, part M33 D2) the store takes, at an id a row in force gives that
 * the module does not hold, only what it can honestly serve there — the Get family and the Sets (acc_takes); every other
 * request of such an id is the dispatcher's, answered as a held instance of its class is (omcid_accept_unheld_answer).
 * Cleared at every MIB rebuild (mib_reset_ex).
 * THE RECORD AND THE ANSWER (W1430 (f), W1440 part C7): the store is two things — it ANSWERS (a Get read back, a Set / Delete of
 * a stored entity answered from here, a probe answered as present) and it RECORDS what the OLT configured on what the module
 * lacks (CREATED, CONFIGURED: class, instance, the attributes written and their values) for its readers (the placement, the
 * owner's not-delivered list). The answer is the profile's; the record is the engine's, kept under EVERY profile that answers
 * such a write done: the default policy (both halves, as above) and a model's own `success` rule (omcid_accept_record, called by
 * omcid_persona_answer once that rule has answered 0). Under a model the entry is RECORD ONLY (acc_ent.rec): no Get reads it,
 * no Set or Delete is answered from it, no probe is faked from it, the upload never holds it (it is no MIB instance), the
 * dispatcher's instance tests never see it (omcid_accept_kind); a growth the memory floor refuses leaves the answer and the
 * frame's resource cause as they were. Under a model's `refuse` rule nothing is recorded: the OLT was told.
 * THE SIZE (TASKS #746, W1163): the store GROWS — one anonymous mapping (omcid_rows.h), doubled when an entry finds no free slot,
 * a growth admitted only above the unit's memory floor (omng_mem.h). A fixed 48 entries filled in a Huawei HGU's own session
 * (hw_issue119: 48 by the 48th refused request — ME 277 queues the OLT shaped to that ONT's MIB — and 55 more requests then
 * answered with omcid's refusal, the voice Creates of 139-153 / 58 / 65420 / 65421 among them, each answered 0 by the Huawei
 * ONT). A growth the floor refuses is a RESOURCE REFUSAL (omcid_rows marks it): the class's own code, never answered done.
 * Entries MOVE when the store grows: no pointer into it is kept across a request (the placement's walks run between them).
 * Emptied, and the mapping given back, at every MIB rebuild.
 */
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_asked.h"   /*@ omcid_accept_excepted (W1158: the ledger's own_entity reason) */
#include "omcid_table.h"
#include "omcid_rows.h"   /* the store grows under the memory floor */ /*@ TASKS #746 */
#include "base/base.h"
#include <string.h>

#define ACC_RAW      4u    /* layout-free writes kept per entry */
#define ACC_RAW_LEN  32u   /* bytes of one (a baseline Set carries 30) */
#define ACC_ROWS     16u   /* table rows kept per entry */
#define ACC_ROW_BYTES 384u /*@ their bytes (W1334 part M33, D4: 16 rows of 24 — 309's ACL, 281's IPv6 row — as before, now any width:
                            * the shipped classes of the models' own hold rows up to 120 bytes, ME 145's dial plan 30) */
#define ACC_CLS      16u   /* classes with a table attribute in the store at once */

enum { ACC_FREE = 0, ACC_CREATED, ACC_CONFIGURED, ACC_HELD };

struct acc_raw { u16 mask; u8 len; u8 v[ACC_RAW_LEN]; };
struct acc_row { u8 attr, len; u16 off; };   /* a table row: its attribute, its bytes at rowb[off] */
struct acc_ent {
	u8 kind;
	u8 rec;                           /* RECORD ONLY (part C7): kept under a model's `success` rule — answers nothing */
	u8 nraw, nrows;
	u16 held;                         /* HELD: the attributes whose OLT value is in me.data */
	u16 rused;                        /* rowb bytes taken */
	struct me me;                     /* class_id, instance, cls (the layout; NULL = none), data */
	struct acc_raw raw[ACC_RAW];      /* no layout: the writes as sent, oldest first */
	struct acc_row rows[ACC_ROWS];    /* table rows, arrival order */
	u8 rowb[ACC_ROW_BYTES];
};
static struct omcid_rows g_store;     /* the entries (slot i at (struct acc_ent *)g_store.p + i; a zero slot is free) */
static u32 g_full;                    /* requests the store could not take (the memory floor: answered as omcid refuses) */

static u32 acc_cap(void) { return g_store.bytes / (u32)sizeof(struct acc_ent); }
static struct acc_ent *acc_at(u32 i) { return (struct acc_ent *)g_store.p + i; }

/* a class with a table attribute: the stand-in with the table framework wired to the stored rows */
static struct { u16 id; struct me_class c; struct omci_tbl_class t; } g_cls[ACC_CLS];
static u32 g_ncls;

static bool is_write(u8 a)
{
	return a == OMCI_ACT_CREATE || a == OMCI_ACT_DELETE || a == OMCI_ACT_SET || a == OMCI_ACT_SET_TABLE;
}

static bool is_probe(u8 a)
{
	return a == OMCI_ACT_GET || a == OMCI_ACT_GET_NEXT || a == OMCI_ACT_GET_CURRENT || a == OMCI_ACT_TEST;
}

/*@ THE EXCEPTIONS (omcid_persona.h): the MIB itself (ONU data: the data sync, MIB reset), the software images (TASKS #485: the
 * download capture and its pretence stay as they are), the module's identity (ONU-G, ONU2-G: what it presents follows the
 * configured identity, omcid_ident), and Enhanced security control (ME 332, G.988 §9.13.11: challenge-response state machine
 * requiring an attr-5/6/9 AVC; faking Set success stalls XG-PON/XGS-PON OLTs waiting ~24–30s per attempt and Get of unstored
 * attr 12 returns an empty mask 0x0000). */
static bool excepted(u16 cls)
{
	return cls == 2 || cls == 7 || cls == 256 || cls == 257 || cls == 332;
}
bool omcid_accept_excepted(u16 cls) { return excepted(cls); }

/* ------------------------------------------------------------------------------ THE RESOURCE REFUSAL's cause
 * omcid_persona.h: marked by the driver seam (omci_api_issue / _optic / _fd), omcid_rows (the memory floor) and the
 * dispatcher (no room in the MIB); read by omcid_persona_answer for the frame the dispatcher began */ /*@ W1079 */
static u8 g_res;
static bool g_took;   /* this frame's write was KEPT by the store (omcid_accept_took) */ /*@ W1334 part M33 (N1) */
void omcid_resource_begin(void)
{
	g_res = OMCID_RES_NONE;
	g_took = false;   /* (the frame the dispatcher began: what the store keeps of it is said per frame too) */
}
void omcid_resource_mark(u8 cause)
{
	if (g_res == OMCID_RES_NONE)
		g_res = cause;
}
u8 omcid_resource_cause(void) { return g_res; }

void omcid_accept_reset(void)
{
	omcid_rows_free(&g_store);   /* emptied, the memory given back */ /*@ TASKS #746 */
	/* the synthesized classes stay (their tables are rebuilt from the same model) */
}

/* the entry of (class, instance): rec 0 = one that ANSWERS (every answering path), 1 = a record-only one (part C7), 2 = either
 * (the record's readers) */
static struct acc_ent *acc_lookup(u16 cls, u16 inst, u8 rec)
{
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		struct acc_ent *e = acc_at(i);
		if (e->kind != ACC_FREE && e->me.class_id == cls && e->me.instance == inst && (rec == 2 || e->rec == rec))
			return e;
	}
	return NULL;
}

static struct acc_ent *acc_find(u16 cls, u16 inst)
{
	return acc_lookup(cls, inst, 0);
}

static void acc_drop(struct acc_ent *e)
{
	if (e)
		memset(e, 0, sizeof *e);
}

static u16 tbl_mask_of(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	u16 m = 0;
	for (u8 i = 0; mc && i < mc->nattr; i++)
		if (mc->attrs[i].prop & OMCID_AP_TABLE)
			m |= omci_attr_bit(mc->attrs[i].n);
	return m;
}

/* a layout's table attributes: the model's, and the layout's own (a class of the model's own: its entry's tables) */
static u16 layout_tm(const struct me_class *k, u16 cls)
{
	return (u16)(tbl_mask_of(cls) | (k && k->tbl ? k->tbl->tbl_mask : 0u));
}

/*@ THE ROWS the store keeps of (class, instance), attribute attr, in arrival order — the table a Get reads (W1334 part M33, D4: the
 * model stand-in's copy below, and a class of the model's own, omcid_persona.c omcid_persona_tbl_copy: an instance the module
 * holds or not) */
enum omci_result omcid_accept_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct acc_ent *e = acc_find(me->class_id, me->instance);
	u32 n = 0;
	(void)ctx; (void)mib;
	for (u32 i = 0; e && i < e->nrows; i++) {
		if (e->rows[i].attr != attr)
			continue;
		if (n + e->rows[i].len > cap)
			return OMCI_MR_PROC_ERR;
		memcpy(buf + n, e->rowb + e->rows[i].off, e->rows[i].len);
		n += e->rows[i].len;
	}
	*size = n;
	return OMCI_MR_OK;
}

/* THE ONE LAYOUT of a class — the probe of an instance nobody created (fake_probe) and every entry of the
 * store: the model's store-only stand-in (a table class: its copy with the stored rows as the table), else the class entry in
 * force (omcid_persona_layout: the entry's own layout — its table read from the store by the class's own copy hook), else none */ /*@ W1334 part M33, D1 */
static const struct me_class *acc_layout(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	const struct omcid_lib_class *lc;
	u16 tm;
	if (!mc || !mc->fallback) {
		lc = omcid_persona_layout(cls);
		return lc && lc->cls.attrs ? &lc->cls : NULL;   /* persona-mutant:store_entry_layout */
	}
	tm = tbl_mask_of(cls);
	if (!tm)
		return mc->fallback;
	for (u32 i = 0; i < g_ncls; i++)
		if (g_cls[i].id == cls && g_cls[i].c.attrs == mc->fallback->attrs)
			return &g_cls[i].c;
	if (g_ncls >= ACC_CLS)
		return mc->fallback;   /* (16 table classes at once: the rows read back as the stand-in's last one) */
	g_cls[g_ncls].id = cls;
	g_cls[g_ncls].c = *mc->fallback;
	g_cls[g_ncls].t.tbl_mask = tm;
	g_cls[g_ncls].t.copy = omcid_accept_tbl_copy;
	g_cls[g_ncls].c.tbl = &g_cls[g_ncls].t;
	return &g_cls[g_ncls++].c;
}

/*@ THE INSTANCE THE STOCK ONT HOLDS (W1334 §5.3 THE BINDING, part M4e) — ONE function for the probe of an instance nobody created
 * (fake_probe) and the store of a Create the class refused (omcid_accept_answer): me (its class_id, instance and layout set)
 * starts from the class entry in force's image — zeros, then the entry's defaults laid by attribute into me's layout from
 * where the loader laid them (omcid_persona.c omcid_persona_image_of: THE ENTRY KEEPS ITS LAYOUT). So a Get of a Create the
 * policy kept answers the image under the Create's content, as the probe of the same class answered it before the Create: the
 * stock ONT took that Create and holds its defaults there. A layout-free entry (a class omcid does not model: each write kept as
 * sent) holds no image */
static void acc_image(struct me *me)
{
	memset(me->data, 0, sizeof me->data);
	/*@ (W1334 part O6h: the class fact in force, the owner's attribute rows laid — the image's one fact, omcid_persona_image_lay) */
	(void)omcid_persona_image_of(omcid_persona_class_fact(me->class_id), me->cls, me->class_id, me->instance, 0,
				     me->data);   /* persona-mutant:store_image */
}

/* a free slot, else the store grows by one slot (omcid_rows doubles the mapping; the new slots are zero = free) */
static struct acc_ent *acc_new(u16 cls, u16 inst, u8 kind)
{
	struct acc_ent *e = NULL;
	u32 n = acc_cap();
	for (u32 i = 0; i < n && !e; i++)
		if (acc_at(i)->kind == ACC_FREE)
			e = acc_at(i);
	if (!e) {
		/*@ TASKS #746: until W1163 a fixed 48 entries (hw_issue119 filled them) */
		if (omcid_rows_fit(&g_store, (n + 1u) * (u32)sizeof *e, "the store of the OLT's requests the module keeps") != 0) {
			g_full++;
			return NULL;
		}
		e = acc_at(n);
	}
	memset(e, 0, sizeof *e);
	e->kind = kind;
	e->me.class_id = cls;
	e->me.instance = inst;
	e->me.cls = acc_layout(cls);
	e->me.origin = OMCID_ORIGIN_OLT;
	if (e->me.cls)
		acc_image(&e->me);   /*@ persona-mutant:store_new_image (W1334 part M33, D1: the instance the stock ONT holds, before its
		                      * first write and after it alike) */
	return e;
}

static void raw_add(struct acc_ent *e, u16 mask, const u8 *v, u32 len);
static bool acc_write(struct mib *mib, struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp);

/* THE RECORD's two kinds (part C7: ONE way under every profile that answers the write done) — a Create the module could not carry
 * out: the instance the stock ONT holds (acc_new's image), the Create's content over it; a class with no layout keeps the content
 * as sent (mask 0). NULL = no room (the memory floor) */
static struct acc_ent *rec_created(const struct omci_msg *m)
{
	struct acc_ent *e = acc_new(m->class_id, m->instance, ACC_CREATED);
	if (!e)
		return NULL;
	if (e->me.cls)
		dp_sbc_parse(e->me.cls, m, e->me.data);   /*@ (over the probe's image, acc_new: W1334 part M4e) */
	else if (m->content_len)
		raw_add(e, 0, m->content, m->content_len);   /* (mask 0: the set-by-create values, kept for the record) */
	return e;
}

/* ... a Set / Set table of an instance the module does not have, written into `had` (the entry of that id already there) or a new
 * CONFIGURED entry: 1 kept (*out the entry), 0 no room (the memory floor), -1 the class refuses those attributes (rsp holds its
 * answer, 9 — a new entry is given back) */
static int rec_configured(struct mib *mib, const struct omci_msg *m, struct acc_ent *had, struct omci_rsp *rsp, struct acc_ent **out)
{
	struct acc_ent *e = had ? had : acc_new(m->class_id, m->instance, ACC_CONFIGURED);
	*out = NULL;
	if (!e)
		return 0;
	if (!acc_write(mib, e, m, rsp)) {
		if (e != had)
			acc_drop(e);
		return -1;
	}
	*out = e;
	return 1;
}

static void row_add(struct acc_ent *e, u8 attr, const u8 *v, u32 len)
{
	for (u32 i = 0; i < e->nrows; i++)
		if (e->rows[i].attr == attr && e->rows[i].len == len && !memcmp(e->rowb + e->rows[i].off, v, len))
			return;   /* the same row again: kept once */
	if (e->nrows >= ACC_ROWS || len > 255u || e->rused + len > ACC_ROW_BYTES)
		return;   /* (past the entry's rows: answered, not kept — the store's bound) */
	e->rows[e->nrows].attr = attr;
	e->rows[e->nrows].len = (u8)len;
	e->rows[e->nrows].off = e->rused;
	memcpy(e->rowb + e->rused, v, len);
	e->rused = (u16)(e->rused + len);
	e->nrows++;
}

static void raw_add(struct acc_ent *e, u16 mask, const u8 *v, u32 len)
{
	if (len > ACC_RAW_LEN)
		len = ACC_RAW_LEN;
	if (e->nraw >= ACC_RAW) {
		memmove(&e->raw[0], &e->raw[1], sizeof e->raw[0] * (ACC_RAW - 1));
		e->nraw = ACC_RAW - 1;
	}
	e->raw[e->nraw].mask = mask;
	e->raw[e->nraw].len = (u8)len;
	memcpy(e->raw[e->nraw].v, v, len);
	e->nraw++;
}

/* the attribute numbers a Set table's rows (extended, action 29: mask + rows) and a Set carry, written into an entry with a
 * layout: the table rows kept, every other attribute into me.data. false = the class refuses the attributes (a read-only,
 * undefined or unsupported one: omcid_set_front's 9) — rsp then holds that answer */
static bool acc_write(struct mib *mib, struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, tm;
	enum omci_result res = OMCI_MR_OK;
	if (!e->me.cls) {
		if (m->content_len < 2)
			return false;
		raw_add(e, m->action == OMCI_ACT_CREATE ? 0 : get_be16(m->content), m->content + 2, m->content_len - 2u);
		return true;
	}
	if (m->action == OMCI_ACT_SET_TABLE) {
		const struct me_attr *at;
		u8 n = 0;
		if (m->content_len < 2)
			return false;
		mask = get_be16(m->content);
		for (u8 k = 1; k <= 16; k++)
			if (mask & omci_attr_bit(k))
				n = n ? 0xff : k;
		at = (n && n != 0xff) ? omci_tbl_attr(e->me.cls, n) : NULL;
		if (!at || !(layout_tm(e->me.cls, e->me.class_id) & omci_attr_bit(n)) || !at->size)
			return false;
		for (u32 off = 2; off + at->size <= m->content_len; off += at->size)
			row_add(e, n, m->content + off, at->size);
		return true;
	}
	if (!omcid_set_front(mib, &e->me, m, rsp, &mask, stage, &res))
		return false;
	tm = layout_tm(e->me.cls, e->me.class_id);
	for (u8 i = 0; i < e->me.cls->nattr; i++) {
		const struct me_attr *at = &e->me.cls->attrs[i];
		u16 bit = omci_attr_bit(at->number);
		if (!(mask & bit))
			continue;
		if (tm & bit)
			row_add(e, at->number, stage + at->offset, at->size);
		else
			memcpy(e->me.data + at->offset, stage + at->offset, at->size);
	}
	return true;
}

/* the result omcid's own path answers a request on a stored entry (the record's `result`): the instance is absent */
static u8 own_result(struct mib *mib, u16 cls)
{
	return mib_class_lookup(mib, cls) ? (u8)OMCI_MR_UNKNOWN_ME_INST : (u8)OMCI_MR_UNKNOWN_ME;
}

/* a success as the class's own handler answers it (G.988 11.2: Create = result + execution mask; Set = result + optional +
 * execution masks; Delete / Set table = the result) */
static void ok_rsp(struct omci_rsp *rsp, u8 action)
{
	memset(rsp->content, 0, rsp->clen);
	rsp->clen = 0;
	rsp->overflow = false;
	if (action == OMCI_ACT_SET) {
		omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
		return;
	}
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	if (action == OMCI_ACT_CREATE)
		omci_rsp_put_be16(rsp, 0);
}

/* a Get of a stored entry with no layout: the newest write naming exactly these attributes, if no later one changed part of
 * them; else 0 and no attribute */
static void raw_get(const struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp)
{
	static const u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
	u16 mask = m->content_len >= 2 ? get_be16(m->content) : 0;
	const struct acc_raw *hit = NULL;
	u32 n = 0;
	for (u32 i = e->nraw; i-- > 0;) {
		if (e->raw[i].mask == mask && mask) {
			hit = &e->raw[i];
			break;
		}
		if (e->raw[i].mask & mask)
			break;   /* a newer write changed part of them: their values are not known one by one */
	}
	if (hit)
		n = m->extended ? hit->len : (hit->len < OMCI_BASELINE_GET_VALUES_MAX ? hit->len : OMCI_BASELINE_GET_VALUES_MAX);
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	omci_rsp_put_be16(rsp, hit ? mask : 0);
	if (m->extended) {
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
		if (hit)
			omci_rsp_put_bytes(rsp, hit->v, n);
	} else {
		if (hit)
			omci_rsp_put_bytes(rsp, hit->v, n);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - n);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
	}
}

/*@ W1435 §2.3 (part M32 (2)) and W1334 part M33 (D2): what the store takes under the model's own answer rule — at an instance its
 * rows state that the module does not hold, the requests it can honestly serve there: the Get family and the Sets its class takes
 * (omcid_accept_unheld_answer 0xff). Every other request of such an id is the dispatcher's, answered as a held instance of its
 * class answers it — never re-answered here. (A class registered nowhere — routed, not decoded: no layout, W1435 §1.4 — has no
 * held instance to answer as: the default policy's, as part M32 left it) */
static bool acc_takes(struct mib *mib, const struct omci_msg *m)
{
	const struct me_class *k;
	if (!omcid_persona_replaces_policy())
		return true;   /* the default policy: every request it answers (below) */
	if (!omcid_persona_row_unheld(mib, m->class_id, m->instance))   /* persona-mutant:takes_unheld */
		return false;
	k = mib_class_lookup(mib, m->class_id);
	return !k || omcid_accept_unheld_answer(k, m->action) == 0xff;   /* persona-mutant:unheld_takes */
}

/* a Get of a stored or probed instance laid out (me->cls), the mask cut to cut: its table framework's or the generic Get */
static void acc_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp, u16 cut)
{
	struct omci_msg cm = *m;
	u8 cc[OMCI_EXT_CONTENT_MAX];
	if (m->content_len >= 2 && m->content_len <= sizeof cc) {
		memcpy(cc, m->content, m->content_len);
		set_be16(cc, cut);
		cm.content = cc;
	}
	if (me->cls->tbl)
		(void)omci_tbl_get(ctx, mib, me, &cm, rsp);
	else
		(void)omci_generic_get(ctx, mib, me, &cm, rsp);
}

/* ------------------------------------------------------------------------------- before the dispatch: the store */
bool omcid_accept_serve(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp)
{
	struct acc_ent *e;
	/* (part C7: an OLT Create of an id the record holds under a model — the module tries it, its class's own answer; carried out, the
	 * module holds the instance and the record of it is over; refused, omcid_accept_record records it again) */
	if (mib && m && m->action == OMCI_ACT_CREATE)
		acc_drop(acc_lookup(m->class_id, m->instance, 1));
	if (!mib || !m || !rsp || !acc_takes(mib, m))   /* persona-mutant:serve_unheld */
		return false;
	e = acc_find(m->class_id, m->instance);
	if (!e || e->kind == ACC_HELD)
		return false;
	switch (m->action) {
	case OMCI_ACT_CREATE:
		if (e->kind == ACC_CREATED) {
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_INSTANCE_EXISTS);   /* the OLT created it: G.988's answer to a second Create */
			omci_rsp_put_be16(rsp, 0);
			return true;
		}
		acc_drop(e);   /* configured, never created: the module tries the Create (refused again -> stored as CREATED) */
		return false;
	case OMCI_ACT_DELETE:
		omcid_persona_note(m, own_result(mib, m->class_id));
		acc_drop(e);
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
		mib_data_sync_bump(mib);
		return true;
	case OMCI_ACT_SET:
	case OMCI_ACT_SET_TABLE:
		/*@ (W1334 part M33, D2: under the model's own rule what the class refuses at such an id — a read-only or absent
		 * attribute's 9 — is answered the one way every refusal of it is, the model's rule over it: not here — the dispatcher
		 * goes on to omcid_persona_answer, and nothing is kept) */
		if (omcid_persona_replaces_policy()) {
			struct omci_rsp scratch;
			memset(&scratch, 0, sizeof scratch);
			if (!acc_write(mib, e, m, &scratch))   /* persona-mutant:served_rule */
				return false;
		} else if (!acc_write(mib, e, m, rsp)) {
			return true;   /*@ the class's own answer (a read-only / undefined attribute: 9), as on a real ME (W1079: a
			                * configured-only one too — the module answers it as present) */
		}
		omcid_persona_note(m, own_result(mib, m->class_id));
		ok_rsp(rsp, m->action);
		mib_data_sync_bump(mib);
		return true;
	case OMCI_ACT_GET:
	case OMCI_ACT_GET_CURRENT:
	case OMCI_ACT_GET_NEXT:
		/* created OR set by the OLT — the stored values read back (a request answered done is never then
		 * reported absent); a PROBE of what nobody created or set has no entry and never reaches here */ /*@ W1079 (Q1) */
		if (e->kind != ACC_CREATED && e->kind != ACC_CONFIGURED)
			return false;
		if (!e->me.cls) {
			if (m->action == OMCI_ACT_GET_NEXT) {
				omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);   /* no table is known of it */
				return true;
			}
			raw_get(e, m, rsp);
			return true;
		}
		if (m->action == OMCI_ACT_GET_NEXT && e->me.cls->tbl)
			(void)omci_tbl_get_next(ctx, mib, &e->me, m, rsp);
		else if (m->action == OMCI_ACT_GET_NEXT)
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
		else if (m->action == OMCI_ACT_GET && m->content_len >= 2)
			/*@ (W1334 part M33, D1: under the model's own rule the mask a held instance's Get is handed — the probe's, before
			 * the write: omcid_persona_get_mask; the default policy's Get the mask asked) */
			acc_get(ctx, mib, &e->me, m, rsp,
				omcid_persona_replaces_policy() ? omcid_persona_get_mask(mib, &e->me, get_be16(m->content))
								: get_be16(m->content));   /* persona-mutant:serve_get_held */
		else if (m->action == OMCI_ACT_GET && e->me.cls->tbl)
			(void)omci_tbl_get(ctx, mib, &e->me, m, rsp);
		else
			(void)omci_generic_get(ctx, mib, &e->me, m, rsp);
		return true;
	default:
		return false;   /* Test and the rest: as today */
	}
}

/* ------------------------------------------------------------------- after the handler: an ME the module HAS */
bool omcid_accept_after(struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp)
{
	struct acc_ent *e;
	bool read = false;
	if (omcid_persona_replaces_policy() || !mib || !me || !m || !rsp || !rsp->clen)
		return false;
	e = acc_find(m->class_id, m->instance);
	if (!e || e->kind != ACC_HELD)
		return false;
	if (rsp->content[0] != OMCI_MR_OK)
		return false;
	if (m->action == OMCI_ACT_DELETE) {
		acc_drop(e);   /* the ME is gone: what was held with it too */
		return false;
	}
	if ((m->action == OMCI_ACT_SET) && m->content_len >= 2) {
		e->held &= (u16)~get_be16(m->content);   /* the class took these values now: they are the module's again */
		if (!e->held && !e->nrows)
			acc_drop(e);
		return false;
	}
	if (m->action == OMCI_ACT_GET && me->cls) {
		/* the held values in the answer, attribute by attribute (a table attribute in it: left as the class answered) */
		u16 am = get_be16(rsp->content + 1), tm = layout_tm(me->cls, m->class_id);
		u32 off = m->extended ? 7u : 3u;
		if (am & tm)
			return false;
		for (u8 n = 1; n <= 16; n++) {
			const struct me_attr *at;
			if (!(am & omci_attr_bit(n)))
				continue;
			at = omci_tbl_attr(me->cls, n);
			if (!at || off + at->size > rsp->clen)
				return read;
			if (e->held & omci_attr_bit(n)) {
				memcpy(rsp->content + off, e->me.data + at->offset, at->size);
				read = true;
			}
			off += at->size;
		}
	}
	return read;
}

/* the stock ONT's documented refusal of this request (omcid_persona_refusal: the device's or the stack's row) — the
 * OEM's own result where the row states one (the answer rewritten: that result, every other content byte 0), else omcid's
 * own answer stands. true = rewritten */ /*@ W1091 */
static bool oem_refusal(const struct omcid_refusal_row *r, struct omci_rsp *rsp)
{
	if (r->result < 0 || !rsp->clen)
		return false;
	memset(rsp->content, 0, rsp->clen);
	rsp->content[0] = (u8)r->result;
	return true;
}

/*@ TASKS #748 (W1171): the stock ONT answers a request naming an instance it does not hold with 5 (policy absent_instance 5: CIG's
 * MecMgr — strict, etc/sys.cfg OmciOmitErr = no — answers 5 to a Get, Set, Delete or Get current data of an absent instance of a
 * class it has, and creates without checking pointers: W1171's harness). The dispatcher answered 4 (a class the module lacks)
 * or 5 and the store holds nothing for it (a Create the OLT made is served from the store first): the answer is 5, every other
 * content byte 0, nothing faked or stored. True = this rule decided the answer (*rsp then holds it). */
static bool oem_absent(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp, u8 res)
{
	const u8 word = omcid_persona_slot(OMCID_POL_ABSENT_INSTANCE);
	const bool read = m->action == OMCI_ACT_GET || m->action == OMCI_ACT_GET_NEXT || m->action == OMCI_ACT_GET_CURRENT;
	if (word == OMCID_AI_DEFAULT || (word == OMCID_AI_1 && !read) || m->action == OMCI_ACT_CREATE ||
	    (res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST))
		return false;
	/*@ W1342 (W1334 step 2, W1333 M2, W1329 §6.1): only against a CLOSED instance set — the stock ONT's own MIB text in force, and
	 * (W1334 §5.3, part M2) per class and instance: a statement in force decodes the class and no row in force gives the id.
	 * With no OEM instance set there is no evidence the OEM lacks the instance: the default policy (W1079: fake it) */
	if (!omcid_persona_instances_closed(mib, m->class_id, m->instance))   /* persona-mutant:absent_closed */
		return false;
	memset(rsp->content, 0, rsp->clen);
	rsp->content[0] = word == OMCID_AI_1 ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_UNKNOWN_ME_INST;
	return true;
}

/* ... under a model's own answer rule (omcid_persona_answer, whose `success` would answer the read 0): the word 1 alone. An instance
 * the OLT created that the module could not make is one the stock ONT holds: the rule's, never this one */
bool omcid_accept_read_absent(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp)
{
	return mib && omcid_persona_slot(OMCID_POL_ABSENT_INSTANCE) == OMCID_AI_1 && !acc_lookup(m->class_id, m->instance, 2) &&
	       omcid_persona_known(m->class_id) && oem_absent(mib, m, rsp, rsp->content[0]);
}

/*@ --------------------------------------------- W1079: a PROBE of what nobody created or set, answered as present
 * The dispatcher answered 4 (no such class) or 5 (no such instance) and the store holds nothing for it. An existing ME's answer:
 * a Get / Get current data with the class's values where a layout is known — the model's for a class omcid models, else the
 * stock ONT's own from the persona library (W1091) — filled with the stock ONT's DEFAULT values where the library has them
 * (the device persona's, else its maker's decoded MIB; zeros where none is known), else success with no attribute; a Get next
 * as an empty table (a layout-free class: success, no data); a Test with success. Nothing stored, nothing driven; recorded for
 * the owner. A refusal row of the stock ONT keeps omcid's answer (or gives the OEM's own result); a class the stock ONT lacks
 * (outside its class set) keeps omcid's answer. */
static bool fake_probe(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp, u8 res)
{
	static const struct acc_ent none;
	const struct omcid_refusal_row *row;
	struct me tmp;
	if ((res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST) || excepted(m->class_id))
		return false;
	if ((row = omcid_persona_refusal(m->class_id, m->action)) != NULL)
		return oem_refusal(row, rsp);
	if (!omcid_persona_known(m->class_id))
		return false;   /* the stock ONT lacks the class (its class set, model / maker evidence): omcid's answer */ /*@ W1091 */
	if (oem_absent(mib, m, rsp, res))
		return true;    /* the stock ONT has the class, not the instance: 5 */ /*@ TASKS #748 */
	memset(&tmp, 0, sizeof tmp);
	tmp.class_id = m->class_id;
	tmp.instance = m->instance;
	tmp.cls = acc_layout(m->class_id);   /*@ (the one layout: the store's — W1334 part M33, D1) */
	acc_image(&tmp);   /* persona-mutant:probe_image */
	tmp.origin = OMCID_ORIGIN_OLT;
	memset(rsp->content, 0, rsp->clen);
	rsp->clen = 0;
	rsp->overflow = false;
	if (m->action == OMCI_ACT_TEST || (!tmp.cls && m->action == OMCI_ACT_GET_NEXT))
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	else if (!tmp.cls)
		raw_get(&none, m, rsp);
	else if (m->action == OMCI_ACT_GET_NEXT && tmp.cls->tbl)
		(void)omci_tbl_get_next(NULL, mib, &tmp, m, rsp);
	else if (m->action == OMCI_ACT_GET_NEXT)
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);   /* no table attribute: as an existing ME answers (G.988) */
	else {
		/*@ the attributes the layout has: a mask naming others is cut to them (the model may hold only a placeholder, e.g.
		 * stock2's ME 247 "dummy" — success with what is known, as the FGW6's promiscuous Get answers, W1065). W1435 §2
		 * (part M32 (2)): under the model's own answer rule this is an instance its rows state (omcid_persona_row_unheld: no
		 * other request of that rule reaches here) — answered as the class answers an instance the module HOLDS: with the mask
		 * the dispatcher hands a held one's Get (omcid_persona_get_mask: the success rule's cut, else the mask asked), so an
		 * attribute the class lacks meets the class's undefined-attribute rule, never 0 with mask 0 */
		u16 keep = 0, valid = omcid_me_valid_mask(mib, tmp.cls), asked = m->content_len >= 2 ? get_be16(m->content) : 0;
		bool held = omcid_persona_replaces_policy();   /* persona-mutant:probe_as_held */
		for (u8 i = 0; !held && i < tmp.cls->nattr; i++) {
			u16 bit = omci_attr_bit(tmp.cls->attrs[i].number);
			struct omcid_attr_shown sh;   /* what the OLT is shown */ /*@ W1342; TASKS #782 */
			omcid_attr_shown(mib, tmp.cls, tmp.cls->attrs[i].number, &sh);
			if (sh.readable && (valid & bit))
				keep |= bit;
		}
		acc_get(NULL, mib, &tmp, m, rsp, held ? omcid_persona_get_mask(mib, &tmp, asked) : asked & keep);
	}
	omcid_persona_note(m, res);
	return true;
}

/* ------------------------------------------------------------------ the answer: a refused configuration request */
bool omcid_accept_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp)
{
	u8 res;
	struct me *real;
	struct acc_ent *e = NULL;
	struct omci_rsp scratch;
	if (!mib || !m || !rsp || !rsp->clen || !acc_takes(mib, m))   /* persona-mutant:answer_unheld */
		return false;
	res = rsp->content[0];
	if (is_probe(m->action))
		return fake_probe(mib, m, rsp, res);   /* assume the stock ONT has it */ /*@ W1079 */
	if (!is_write(m->action))
		return false;
	/* kept: success; "instance exists" (the OLT's view and the module's agree it is there); "device busy" (the OLT retries) */
	if (res == OMCI_MR_OK || res == OMCI_MR_INSTANCE_EXISTS || res == OMCI_MR_DEVICE_BUSY || excepted(m->class_id))
		return false;
	/* the stock ONT's documented refusal (its own result, or omcid's), and a class it lacks: never stored */ /*@ W1091 */
	{
		const struct omcid_refusal_row *row = omcid_persona_refusal(m->class_id, m->action);
		if (row)
			return oem_refusal(row, rsp);
		if (!omcid_persona_known(m->class_id))
			return false;
		if (oem_absent(mib, m, rsp, res))
			return true;   /* a Set / Delete / Set table of an instance the stock ONT lacks: 5, nothing stored */ /*@ TASKS #748 */
	}
	/* the instance the dispatcher saw: absent for 4 / 5 (a LOCAL overlay instance answers as absent too) */
	real = (res == OMCI_MR_UNKNOWN_ME || res == OMCI_MR_UNKNOWN_ME_INST) ? NULL : mib_me_find(mib, m->class_id, m->instance);
	memset(&scratch, 0, sizeof scratch);
	switch (m->action) {
	case OMCI_ACT_DELETE:
		if (real)
			return false;   /* the module still holds and runs it: a success would part the OLT's view from it */
		break;              /* nothing there: the state the OLT asked for holds */
	case OMCI_ACT_CREATE:
		if (real)
			return false;
		if (!(e = rec_created(m)))
			return false;
		break;
	default:   /* Set / Set table */
		if (real) {
			u8 stage[OMCID_ME_DATA_MAX];
			u16 mask, fail, tm;
			enum omci_result r2 = OMCI_MR_OK;
			if (m->action == OMCI_ACT_SET_TABLE)
				break;   /* a row the class refused on an ME it has: answered done, kept in the record (its table answers
				          * what the module holds) */
			/*@ a read-only, undefined or unsupported attribute: G.988's 9 stays (not configuration, W1066 §1) */
			if (!real->cls || !omcid_set_front(mib, real, m, &scratch, &mask, stage, &r2))
				return false;
			fail = mask;
			if (res == OMCI_MR_ATTR_FAILED && rsp->clen >= 5 && (get_be16(rsp->content + 1) | get_be16(rsp->content + 3)))
				fail = mask & (u16)(get_be16(rsp->content + 1) | get_be16(rsp->content + 3));
			tm = layout_tm(real->cls, m->class_id);
			fail &= (u16)~tm;      /* a table row: answered done, kept in the record only */
			if (fail) {
				e = acc_find(m->class_id, m->instance);
				if (!e && !(e = acc_new(m->class_id, m->instance, ACC_HELD)))
					return false;
				for (u8 i = 0; i < real->cls->nattr; i++) {
					const struct me_attr *at = &real->cls->attrs[i];
					if (fail & omci_attr_bit(at->number))
						memcpy(e->me.data + at->offset, stage + at->offset, at->size);
				}
				e->held |= fail;
			}
			break;
		}
		{
			/* (an entry of this id already: a LOCAL overlay instance answers the OLT as absent, so its Sets come here
			 * each time rather than through omcid_accept_serve) */
			struct acc_ent *had = acc_find(m->class_id, m->instance);
			int k = rec_configured(mib, m, had && had->kind == ACC_CONFIGURED ? had : NULL, &scratch, &e);
			if (k == 0)
				return false;
			if (k < 0) {
				if (!scratch.clen)
					return false;
				/* the class refuses those attributes even where it exists (9): the answer an existing ME gives */ /*@ W1079 */
				memcpy(rsp->content, scratch.content, scratch.clen);
				rsp->clen = scratch.clen;
				rsp->overflow = false;
				omcid_persona_note(m, res);
				return true;
			}
		}
		break;
	}
	ok_rsp(rsp, m->action);
	mib_data_sync_bump(mib);   /* a request answered done counts as one carried out (G.988 MIB data sync) */
	omcid_persona_note(m, res);
	g_took = e != NULL;   /*@ persona-mutant:accept_took (W1334 part M33, N1: an entry holds what the request wrote) */
	return true;
}

bool omcid_accept_took(void) { return g_took; }

/* THE PROFILE IN FORCE ANSWERS DONE a write of class cls (action) that the class refuses on what the module lacks
 * — a model's own `success` rule, or the default policy (no rule of its own) unless the class is an exception, a documented
 * refusal row of the stock ONT names it, or the stock ONT lacks the class (omcid_accept_answer's class-level tests above). Under
 * a `refuse` rule: false — stock2's refusal stands. The engine's carry rules read it (omcid_me_datapath.c: a GEM port network
 * CTP's upstream queue, a GEM interworking TP's option): where the OLT would be told "done" anyway, what the module CAN carry out
 * is carried out rather than stored */ /*@ W1439 part FHB */
bool omcid_accept_answers_done(u16 cls, u8 action)
{
	u8 u = omcid_persona_unsupported();
	if (u == OMCID_UNSUP_SUCCESS)
		return true;
	if (u != OMCID_UNSUP_DEFAULT || excepted(cls))
		return false;
	return !omcid_persona_refusal(cls, action) && omcid_persona_known(cls);
}

/* THE RECORD UNDER A MODEL'S OWN `success` RULE — omcid_persona_answer has answered the OLT's write 0 (the
 * rule's answer, untouched here); what the default policy would have recorded of it is recorded, RECORD ONLY (acc_ent.rec: it
 * answers nothing, the file's head). res = the result the module's own path gave. The same cases as the default policy's record:
 * a write the module refused (not 0, 7 or 6), of a class outside the exceptions, that no resource refusal ended (the owner's
 * refused[] is that one's record), on what the module does NOT hold (a Create it could not carry out: CREATED; a Set / Set table
 * of an absent instance: CONFIGURED, into the record of that id if one is there; a Delete: the record of that id goes — the state
 * the OLT asked for holds). An ME the module holds is the module's: its refused values are an answer of the default policy
 * (HELD), never the record. A growth the memory floor refuses records nothing and leaves the frame's resource cause as it was. */ /*@ W1430 (f), W1440 part C7 */
void omcid_accept_record(struct mib *mib, const struct omci_msg *m, u8 res)
{
	struct acc_ent *e = NULL, *had;
	struct omci_rsp scratch;
	const u32 full = g_full;
	if (!mib || !m || !is_write(m->action) || res == OMCI_MR_OK || res == OMCI_MR_INSTANCE_EXISTS || res == OMCI_MR_DEVICE_BUSY ||
	    excepted(m->class_id) || g_res != OMCID_RES_NONE)
		return;
	if (res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST && mib_me_find(mib, m->class_id, m->instance))
		return;
	had = acc_lookup(m->class_id, m->instance, 1);
	memset(&scratch, 0, sizeof scratch);
	switch (m->action) {
	case OMCI_ACT_DELETE:
		acc_drop(had);
		return;
	case OMCI_ACT_CREATE:
		acc_drop(had);   /* (a Create of an id recorded before: the record starts again from it) */
		e = rec_created(m);
		break;
	default:
		(void)rec_configured(mib, m, had, &scratch, &e);
		break;
	}
	/* (g_took stays false: the ledger, omcid_asked.c, says how the OLT was ANSWERED — `as_oem`, the model's rule —, and the record
	 * answers nothing; its `kept` is the default policy's answer from the store) */
	if (e)
		e->rec = 1;
	/* a growth the floor refused: no cause for this frame (entered with none) and no request the store "could not take" — the
	 * OLT's request was answered by the rule (the memory warning omcid_rows logs once stays: the owner's) */
	g_res = OMCID_RES_NONE;
	g_full = full;
}

/* the tests (part C7): the record's entry of (class, instance) under any profile — 0 none, 1 created, 2 configured (a HELD entry,
 * an answer of the default policy, reads 0) — and *rec whether it is record only */
int omcid_accept_recorded(u16 cls, u16 inst, bool *rec)
{
	const struct acc_ent *e = acc_lookup(cls, inst, 2);
	if (rec)
		*rec = e && e->rec;
	return e && (e->kind == ACC_CREATED || e->kind == ACC_CONFIGURED) ? e->kind : 0;
}

/*@ W1435 §2.3, W1334 part M33 (D2): AN INSTANCE A MODEL'S ROWS STATE THAT THE MODULE DOES NOT HOLD ANSWERS EVERY REQUEST AS A HELD
 * INSTANCE OF ITS CLASS DOES — the stock ONT holds it. The store serves its values (acc_takes: the Get family and the Sets the
 * class takes); every other request is answered here as the dispatcher answers it on an instance it holds, before the store and
 * the class (k: the class registered): a Create the instance exists (7), nothing stored, no data-sync step; a request the class
 * has no handler for — a Set or Get next too — the class's 2. 0xff = the store's. A request whose handler would CARRY SOMETHING
 * OUT at an instance the module does not have (a Delete, a Test, a Reboot, Get current data, a software download of a class that
 * takes it) is not carried out: the module cannot (a handler run there would act on the module's own resources, a circuit
 * pack's Reboot on the module), answered 1, the class's processing error — the model's rule over it as over any refusal. (No
 * shipped model states such an id under `refuse`; under `success` the answer is 0 as the held instance's, W1334 part M33.) */
u8 omcid_accept_unheld_answer(const struct me_class *k, u8 action)
{
	if (action == OMCI_ACT_CREATE)
		return (u8)OMCI_MR_INSTANCE_EXISTS;   /* persona-mutant:unheld_create_exists */
	if (!k || !k->actions[action])
		return (u8)OMCI_MR_NOT_SUPPORTED;     /* persona-mutant:unheld_no_handler */
	if (action == OMCI_ACT_GET || action == OMCI_ACT_GET_NEXT || action == OMCI_ACT_SET || action == OMCI_ACT_SET_TABLE)
		return 0xff;
	return (u8)OMCI_MR_PROC_ERR;   /* persona-mutant:unheld_not_carried */
}

/* a row the OLT wrote into a table attribute of an ME the module HOLDS whose class is the model's own (its
 * class keeps no table: omcid_persona.c omcid_persona_tbl_update) — kept in the ME's entry in the store's discipline (arrival
 * order, an identical row once, the entry's bound), read back by the class's table copy. -1 = the store could not grow (the
 * memory floor: a resource refusal, omcid_rows marks it) */ /*@ W1334 part M33 (D4) */
int omcid_accept_rows_put(u16 cls, u16 inst, u8 attr, const u8 *v, u32 len)
{
	struct acc_ent *e = acc_find(cls, inst);
	if (!e && !(e = acc_new(cls, inst, ACC_HELD)))
		return -1;
	row_add(e, attr, v, len);
	return 0;
}

/* ... and the ME gone (mib_me_delete_ex, any cause): an entry holding its rows with it — the next instance at that id starts with
 * no row (an entry holding refused values alone is ended by the OLT's Delete, omcid_accept_after, as before) */
void omcid_accept_rows_gone(u16 cls, u16 inst)
{
	struct acc_ent *e = acc_find(cls, inst);
	if (e && e->kind == ACC_HELD && e->nrows)
		acc_drop(e);   /* persona-mutant:rows_gone */
}

u32 omcid_accept_stored(u32 *full)
{
	u32 n = 0;
	for (u32 i = 0, k = acc_cap(); i < k; i++)
		n += acc_at(i)->kind != ACC_FREE;
	if (full)
		*full = g_full;
	return n;
}

/* the tests: an entry's kind (0 = none) and held mask */
int omcid_accept_kind(u16 cls, u16 inst, u16 *held)
{
	const struct acc_ent *e = acc_find(cls, inst);
	if (held)
		*held = e ? e->held : 0;
	return e ? e->kind : 0;
}

/* THE RECORD's READERS (below): every entry the OLT created or configured, record-only ones included (part C7: under a model's
 * `success` rule as under the default policy) */
/* what the OLT CREATED here that the module could not, read-only — the next
 * stored entity of class cls after prev (NULL = the first) as an ME (its layout's image; a class with no layout is skipped),
 * and its table rows of attribute attr in arrival order (row i; NULL past the last) */ /*@ TASKS #696 (the placement's R5, omcid_place.c) */
/* does the store hold an entity of class cls the OLT created or configured (any layout: the placement's
 * SIP test — omcid models neither ME 150 nor 153, so the OLT's SIP provisioning lives only here) */ /*@ TASKS #717 (W1123) */
bool omcid_accept_class_held(u16 cls)
{
	for (u32 i = 0, n = acc_cap(); i < n; i++)
		if ((acc_at(i)->kind == ACC_CREATED || acc_at(i)->kind == ACC_CONFIGURED) && acc_at(i)->me.class_id == cls)
			return true;
	return false;
}

const struct me *omcid_accept_created_next(u16 cls, const struct me *prev)
{
	bool after = prev == NULL;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (!after) {
			after = &e->me == prev;
			continue;
		}
		if (e->kind == ACC_CREATED && e->me.class_id == cls && e->me.cls)
			return &e->me;
	}
	return NULL;
}

/* the next entry of class cls after prev (NULL = the first) the OLT CREATED or CONFIGURED, with a layout — the
 * values the OLT wrote to an instance the module does not hold (the placement's read of a class that names a service) */ /*@ W1447 part FH */
const struct me *omcid_accept_written_next(u16 cls, const struct me *prev)
{
	bool after = prev == NULL;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (!after) {
			after = &e->me == prev;
			continue;
		}
		if ((e->kind == ACC_CREATED || e->kind == ACC_CONFIGURED) && e->me.class_id == cls && e->me.cls)
			return &e->me;
	}
	return NULL;
}

const u8 *omcid_accept_row_at(const struct me *me, u8 attr, u32 i, u32 *len)
{
	const struct acc_ent *e = me ? acc_lookup(me->class_id, me->instance, 2) : NULL;   /* (the record's reader: part C7) */
	for (u32 k = 0; e && k < e->nrows; k++)
		if (e->rows[k].attr == attr && i-- == 0) {
			if (len)
				*len = e->rows[k].len;
			return e->rowb + e->rows[k].off;
		}
	return NULL;
}

/* the next entity of class cls the OLT CONFIGURED where
 * nothing existed (a Set the default policy stored) after instance prev (-1 = the first): its instance, -1 past the last.
 * *admin = its attribute 1 — a one-byte administrative state (G.988 9.13.1 / 9.13.2) — as the OLT last wrote it (-1 = no write
 * carried it); a class with a layout: the stored image's value */ /*@ W1090 (TASKS #700, the placement's RF video service, omcid_place.c) */
s32 omcid_accept_configured_next(u16 cls, s32 prev, s32 *admin)
{
	bool after = prev < 0;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (e->kind != ACC_CONFIGURED || e->me.class_id != cls)
			continue;
		if (!after) {
			after = (s32)e->me.instance == prev;
			continue;
		}
		if (admin) {
			*admin = -1;
			if (e->me.cls) {
				for (u8 k = 0; k < e->me.cls->nattr; k++)
					if (e->me.cls->attrs[k].number == 1 && e->me.cls->attrs[k].size == 1)
						*admin = e->me.data[e->me.cls->attrs[k].offset];
			} else {
				for (u8 k = 0; k < e->nraw; k++)   /* oldest first: the last write carrying attribute 1 stands */
					if ((e->raw[k].mask & omci_attr_bit(1)) && e->raw[k].len)
						*admin = e->raw[k].v[0];
			}
		}
		return (s32)e->me.instance;
	}
	return -1;
}
