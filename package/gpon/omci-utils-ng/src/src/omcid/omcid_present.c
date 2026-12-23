/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_present.c — THE PRESENTATION TABLE (W1440 S3; the rules: omcid_present.h). PURE tier. */
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_present.h"
#include "omcid_olt.h"     /* omcid_mode_of: the mode the build reads the texts in */
#include "omcid_rows.h"    /* the table grows in one mapping, under the memory floor */
#include "omcid_table.h"   /* a layout's table attributes (omcid_present_tbl) */
#include "omcid_config.h"  /*@ W1446 ED1 (4): the identity in force — the unit's own card values (omcid_ident_get) */
#include "omcid_oltreq.h"  /* omcid_oltreq_log: their count at the build */
#include "sysglue/omcid_rb.h"
#include "base/base.h"
#include <stdio.h>
#include <string.h>

static struct omcid_rows g_tab;   /* the entries: slot i at (struct omcid_present_ent *)g_tab.p + i */
static u32 g_n;

static struct omcid_present_ent *ent(u32 i) { return (struct omcid_present_ent *)g_tab.p + i; }

static void bound_reset(void);                                /*@ (W1440 S4c, below: the BOUND entries and their records) */
static void bind_plan(struct mib *mib);                       /*@ (W1440 S4c, below: THE BINDING RULE) */
static void bound_render(const struct omcid_rb_ops *rb);
static void take_note(const struct omcid_present_ent *e, u16 mask);   /*@ (W1440 S4c: a QoS entity shown alone, written) */
static bool shown_up(u16 id);                                 /*@ (W1443 BF, below: a shown queue's direction) */
static void over_build(struct mib *mib);                      /*@ (W1443 SV, below: THE SHOWN VALUES) */
static void over_rsp(const struct mib *mib, const struct me_class *k, const struct omci_msg *m, struct omci_rsp *r);
static u16 unit_lay(u16 cls, u16 id, const struct me_class *k, u8 *img);   /*@ (W1446 ED1 (4), ED3: below) */
static u32 g_unit_shown;                                      /*@ (W1446 ED1 (4): the unit's own values shown at this build) */
static u32 g_nudef;                                           /*@ (W1446 ED3: the shown cards' defaults kept, below) */
static u32 g_nov;

void omcid_present_reset(void)
{
	omcid_rows_free(&g_tab);   /* emptied with the MIB, the memory given back */
	g_n = 0;
	g_nov = 0;                 /*@ (W1443 SV: the shown values and the OLT's writes go with the MIB) */
	g_unit_shown = 0;
	g_nudef = 0;
	bound_reset();
}

u32 omcid_present_count(void) { return g_n; }

const struct omcid_present_ent *omcid_present_at(u32 i) { return i < g_n ? ent(i) : NULL; }

struct omcid_present_ent *omcid_present_find(u16 cls, u16 inst)
{
	for (u32 i = 0; i < g_n; i++)
		if (ent(i)->me.class_id == cls && ent(i)->me.instance == inst)
			return ent(i);
	return NULL;
}

static const struct me_attr *attr_n(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}

/* G.988 Table 9.1.5-1: the G-PON plug-in unit types (243 GPON1244155 … 249 GPON24882488) — what makes a card the ANI side */
bool omcid_present_pon_type(u8 type)
{
	return type >= 243u && type <= 249u;
}

int omcid_present_ani_id(void)
{
	u32 nr = omcid_persona_inst_nrows();
	for (u32 i = 0; i < nr; i++) {
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, NULL);
		if (!r || (r->cls != 5 && r->cls != 6) || !omcid_persona_module_gives(r->cls))
			continue;
		for (u16 j = 0; j < r->nidv; j++)
			for (u16 v = 0; v < r->idv[j].nvals; v++) {
				const struct omcid_inst_val *x = &r->idv[j].vals[v];
				if (x->attr == 1 && x->len == 1 && omcid_present_pon_type(x->bytes[0]))
					return (int)r->idv[j].id;
			}
	}
	return -1;
}

/*@ the classes whose stated ids get a SHOWN entry where the module holds none: a class in its ids alone (the model gives its ids,
 * the module its bytes — never a class the module's own code makes beside a parent: an OLT's parent comes first), and of the
 * engine-owned the UNI, the VEIP and the LCT (design §2.6 / §2.7: further UNIs, a VEIP beside the PPTP or the reverse, the OEM's
 * LCT). Never the QoS classes 262 / 277 / 278 (S4: BOUND entries) nor the self-description 287-289 (no stored instance) */
static bool shown_class(u16 cls)
{
	if (cls == 11 || cls == 83 || cls == 329)
		return true;
	if (omcid_engine_owned(cls) || omcid_module_made(cls))
		return false;
	return omcid_persona_module_gives(cls);
}

/*@ the layout a SHOWN instance is stored and answered on: the class entry in force's where it is the model's own class of another
 * layout than omcid's (`replaces`: W1444 Z4 — the module holds no instance of a shown-only class, so its bytes are the model's
 * alone and the model's class lays them out; lib_dist.py template_of compiles such an entry only for a class no module template
 * holds, e.g. ZTE's 242 / 253 over omcid's one-attribute placeholder), else the class's store-only stand-in (omcid_model.c — no
 * getter, no update, no driver), else the class entry in force's (a class omcid does not model); none = no entry */
static const struct me_class *layout_of(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	const struct omcid_lib_class *lc = omcid_persona_layout(cls);
	if (mc && lc && lc->cls.attrs && !lc->restated && !lc->added && !lc->unknown)
		return &lc->cls;
	if (mc && mc->fallback)
		return mc->fallback;
	return lc && lc->cls.attrs ? &lc->cls : NULL;
}

/* an engine-owned row carries its upload statement in its line's `?` (lib_dist.py: a list row of any class not in its ids alone
 * carries none) — the generated texts in force, read in the build's mode */
static bool text_hides(u16 cls, u16 inst)
{
	const struct omcid_persona *b = omcid_persona_get();
	int mode = omcid_mode_of(b);
	for (u8 k = 0; k < 2u; k++) {
		u32 len = 0, pos = 0;
		const char *t = omcid_persona_inst_text(k ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL, &len);
		int use = 1;
		while (t && pos < len) {
			const char *s = t + pos, *e = memchr(s, '\n', len - pos);
			u32 n = e ? (u32)(e - s) : len - pos;
			char buf[32];
			unsigned c = 0, i = 0;
			pos += n + 1u;
			if (n && s[0] == '[') {
				use = omcid_mibfile_section(s, n, b, mode) == 1;
				continue;
			}
			if (!use || n < 4u || s[0] != '?')
				continue;
			memcpy(buf, s, n < sizeof buf - 1u ? n : sizeof buf - 1u);
			buf[n < sizeof buf - 1u ? n : sizeof buf - 1u] = 0;
			if (sscanf(buf, "? %u %u", &c, &i) == 2 && c == cls && i == inst)
				return true;
		}
	}
	return false;
}

/* THE IMAGE (omcid_present.h): the class entry's defaults, the row's values over them; what neither gives is zero, and the bytes of
 * those attributes the class UPLOADS under the model are VALUE UNKNOWN (the OLT reads them; lib_dist.py counts the same at the
 * compile). false = the class has no layout */
static bool image_build(struct mib *mib, const struct omcid_inst_row *r, u16 id, struct omcid_present_ent *e, const struct me_class *k)
{
	if (!k)
		k = layout_of(r->cls);   /*@ (k given: a QoS entity shown alone is laid on the engine's own layout — W1440 S4c) */
	const struct omcid_inst_idval *iv = NULL, *gv = NULL;
	u16 named = 0, gnamed = 0, have;
	if (!k)
		return false;
	memset(e, 0, sizeof *e);
	e->kind = OMCID_PRESENT_SHOWN;
	e->me.class_id = r->cls;
	e->me.instance = id;
	e->me.cls = k;
	e->me.origin = OMCID_ORIGIN_ONU;
	for (u16 j = 0; j < r->nidv && !iv; j++)
		if (r->idv[j].id == id)
			iv = &r->idv[j];
	for (u16 v = 0; iv && v < iv->nvals; v++) {
		const struct me_attr *a = attr_n(k, iv->vals[v].attr);
		if (a && a->size == iv->vals[v].len && a->offset + a->size <= OMCID_ME_DATA_MAX)
			named |= omci_attr_bit(a->number);
	}
	/*@ (W1443 SV: an attribute the row states for a Get alone is uploaded as it too — one stated, the other follows; the Get
	 * answer itself is the shown values' — over_rsp) */
	for (u16 j = 0; j < r->ngdv && !gv; j++)
		if (r->gdv[j].id == id)
			gv = &r->gdv[j];
	for (u16 v = 0; gv && v < gv->nvals; v++) {
		const struct me_attr *a = attr_n(k, gv->vals[v].attr);
		if (a && a->size == gv->vals[v].len && a->offset + a->size <= OMCID_ME_DATA_MAX && !(named & omci_attr_bit(a->number)))
			gnamed |= omci_attr_bit(a->number);
	}
	named |= gnamed;
	have = omcid_persona_image_of(omcid_persona_class_fact(r->cls), k, r->cls, id, named, e->me.data);
	for (u16 v = 0; iv && v < iv->nvals; v++) {
		const struct me_attr *a = attr_n(k, iv->vals[v].attr);
		if (a && (named & omci_attr_bit(a->number)))
			memcpy(e->me.data + a->offset, iv->vals[v].bytes, a->size);
	}
	for (u16 v = 0; gv && v < gv->nvals; v++) {
		const struct me_attr *a = attr_n(k, gv->vals[v].attr);
		if (a && (gnamed & omci_attr_bit(a->number)))
			memcpy(e->me.data + a->offset, gv->vals[v].bytes, a->size);
	}
	have |= named;
	for (u8 i = 0; i < k->nattr; i++) {
		struct omcid_attr_shown sh;
		u16 bit = omci_attr_bit(k->attrs[i].number);
		if (have & bit)
			continue;
		omcid_attr_shown(mib, k, k->attrs[i].number, &sh);
		if (sh.uploaded) {
			e->unknown |= bit;
			e->unknown_bytes = (u16)(e->unknown_bytes + k->attrs[i].size);
		}
	}
	return true;
}

int omcid_present_add(const struct omcid_present_ent *e)
{
	if (omcid_rows_fit(&g_tab, (g_n + 1u) * (u32)sizeof *e, "the presentation table") != 0)
		return -1;   /* the memory floor: this instance and the rest not presented */
	*ent(g_n++) = *e;
	return 0;
}

/*@ the module's LCT ME 83 under a model whose rows in force state class 83: hidden (never uploaded) at an id none of them states —
 * the module's management port keeps running; the OEM's 83 at each stated id the module does not hold is a SHOWN entry (the
 * build above), uploaded unless its row withholds it (design §2.7) */
static void lct_hide(struct mib *mib)
{
	u32 nr = omcid_persona_inst_nrows();
	for (struct me *me = mib_me_next(mib, 83, NULL); me; me = mib_me_next(mib, 83, me)) {
		bool stated = false;
		for (u32 i = 0; i < nr && !stated; i++) {
			const struct omcid_inst_row *r = omcid_persona_shown_row(i, NULL);
			for (u16 j = 0; r && r->cls == 83 && j < r->nids && !stated; j++)
				stated = r->ids[j] == me->instance;
		}
		if (!stated)
			me->flags |= OMCI_ME_F_NO_UPLOAD;
	}
}

void omcid_present_build(struct omci_ctx *ctx, struct mib *mib)
{
	u32 nr = omcid_persona_inst_nrows();
	bool autom = !omcid_persona_consent_of(omcid_persona_get()), says83 = false;   /*@ (W1443 PF: the one consent) */
	(void)ctx;
	omcid_present_reset();
	if (!mib)
		return;
	for (u32 i = 0; i < nr; i++) {
		bool hid = false;
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, &hid);
		if (!r)
			continue;
		says83 = says83 || r->cls == 83;
		if (!shown_class(r->cls))
			continue;
		for (u16 j = 0; j < r->nids; j++) {
			struct omcid_present_ent e;
			u16 id = r->ids[j];
			if (mib_me_find(mib, r->cls, id) || omcid_present_find(r->cls, id))
				continue;   /* the engine's instance at the same id: no entry (today's path) */
			if (!image_build(mib, r, id, &e, NULL))
				continue;
			{   /*@ W1446 ED1 (4), ED3: the unit's own values at this card — values, no longer unknown (THE UNIT'S OWN VALUES) */
				u16 laid = omcid_card_lay(omcid_ident_get(), r->cls, e.me.cls, e.me.data);   /*@ (W1446 IDR: the derivation, then) */
				laid |= unit_lay(r->cls, id, e.me.cls, e.me.data);
				for (u8 a = 0; laid && a < e.me.cls->nattr; a++) {
					u16 bit = omci_attr_bit(e.me.cls->attrs[a].number);
					if ((laid & bit) && (e.unknown & bit)) {
						e.unknown &= (u16)~bit;
						e.unknown_bytes = (u16)(e.unknown_bytes - e.me.cls->attrs[a].size);
					}
				}
			}
			if (e.unknown && autom)
				continue;   /* value unknown is presented on a device chosen by name alone */ /*@ D7 */
			{   /*@ never uploaded: its row says so in the mode in force; for a class not engine-owned also where the module's
			     * class rule never uploads the class. An engine-owned class's flags are the rule of the MODULE's own instance
			     * (stock2 never uploads ITS LCT 83), not the OEM's: the OEM's 83 at an id the module does not hold follows
			     * its row alone (W1441 BR; design §2.7) — the one home of a shown entry's upload (omcid_mib.c
			     * shown_uploaded reads `hidden`) */
				struct omcid_attr_shown cs;
				omcid_attr_shown(mib, e.me.cls, 0, &cs);
				e.hidden = hid || (omcid_engine_owned(r->cls) ? text_hides(r->cls, id) : !cs.uploaded);
			}
			if (omcid_present_add(&e) != 0)   /* persona-mutant:present_not_engine (a SHOWN entry is never an engine MIB instance) */
				break;
		}
	}
	if (says83)
		lct_hide(mib);
	over_build(mib);   /*@ W1443 SV: the model's values on the instances the module holds (and a shown entry's Get values) */
	{   /*@ W1446 ED1 (4): how many of the unit's own card values this build shows — counted, never a value */
		const struct omcid_ident *uid = omcid_ident_get();
		if (uid && uid->unit_n)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The unit's own card values: %u of %u shown; the rest set aside (the model in "
					 "force presents no such card)",
					 (unsigned)g_unit_shown, (unsigned)uid->unit_n);
	}
	bind_plan(mib);   /*@ W1440 S4c: the model's T-CONTs, queues and schedulers onto the module's plan (none stated: nothing) */
	/* class, then instance: the upload's order and the iterator's */
	for (u32 i = 1; i < g_n; i++)
		for (u32 j = i; j > 0; j--) {
			struct omcid_present_ent *a = ent(j - 1), *b = ent(j), t;
			if (a->me.class_id < b->me.class_id || (a->me.class_id == b->me.class_id && a->me.instance < b->me.instance))
				break;
			t = *a;
			*a = *b;
			*b = t;
		}
}

void omcid_present_drop(u16 cls, u16 inst)
{
	struct omcid_present_ent *e = omcid_present_find(cls, inst);
	u32 i;
	if (!e)
		return;
	i = (u32)(e - ent(0));
	memmove(ent(i), ent(i + 1u), (size_t)(g_n - i - 1u) * sizeof *e);
	g_n--;
}

void omcid_present_get(struct omci_ctx *ctx, struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m,
		       struct omci_rsp *r)
{
	struct omci_msg cm = *m;
	u8 cc[OMCI_EXT_CONTENT_MAX];
	if (m->content_len >= 2 && m->content_len <= sizeof cc) {
		/* (the mask a held instance's Get is handed: the model's success rule's cut, else the mask asked) */
		memcpy(cc, m->content, m->content_len);
		set_be16(cc, omcid_persona_get_mask(mib, &e->me, (u16)get_be16(m->content)));
		cm.content = cc;
	}
	(void)omci_generic_get(ctx, mib, &e->me, &cm, r);
	over_rsp(mib, e->me.cls, m, r);   /*@ (W1443 SV: what the OEM answers a Get where it is not what it uploads) */
}

bool omcid_present_tbl(const struct omcid_present_ent *e, u16 mask)
{
	return e->me.cls->tbl && (e->me.cls->tbl->tbl_mask & mask);
}

void omcid_present_take(struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask = 0;
	enum omci_result res = OMCI_MR_OK;
	struct omci_rsp scratch;
	memset(&scratch, 0, sizeof scratch);
	if (!omcid_set_front(mib, &e->me, m, &scratch, &mask, stage, &res))
		return;   /* the layout refuses it (a read-only or undefined attribute): the image keeps what it held */
	for (u8 i = 0; i < e->me.cls->nattr; i++) {
		const struct me_attr *a = &e->me.cls->attrs[i];
		if ((mask & omci_attr_bit(a->number)) && !omcid_present_tbl(e, omci_attr_bit(a->number)))
			memcpy(e->me.data + a->offset, stage + a->offset, a->size);
	}
	take_note(e, mask);   /*@ (W1440 S4c: no hardware behind it — "configured, not run as asked") */
}

void omcid_present_render(const struct omcid_rb_ops *rb)
{
	rb->array_open(rb->u, "presented");
	for (u32 i = 0; i < g_n; i++) {
		const struct omcid_present_ent *e = ent(i);
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", e->me.class_id);
		rb->u32(rb->u, "instance", e->me.instance);
		rb->str(rb->u, "kind", e->kind == OMCID_PRESENT_BOUND ? "bound" : "shown");
		rb->boolean(rb->u, "uploaded", !e->hidden);
		rb->u32(rb->u, "value_unknown", e->unknown_bytes);
		rb->null(rb->u, "engine");   /*@ (W1440 S4c: a bound entity's alone — STATUS_SCHEMA rule 3, every key present) */
		rb->null(rb->u, "hw");
		rb->table_close(rb->u);
	}
	bound_render(rb);
	rb->array_close(rb->u);
}


/*@ ==== W1443 SV: THE SHOWN VALUES — a model's values on an instance the MODULE holds (design W1443 SV A-F; omcid_present.h). The
 * engine's instance, its handlers and everything it programs are untouched: what the model states is laid over the ANSWER at the
 * OMCI boundary — the upload copy (omcid_mib.c me_image) and a Get's answer (omcid_dispatch.c finish; a shown entry's from
 * omcid_present_get) —, never on the instance. Per attribute: the row's upload value (id_values; else its Get value — one stated,
 * the other follows) in the upload, its Get value (id_get_values; else the upload value; never where the row's get_own names the
 * attribute — the module's own there) in a Get answer. A READ-ONLY attribute (the
 * class's own attribute table) is always the model's; a WRITABLE one the model's until the OLT writes that attribute of that
 * instance (a Set answered done, the Create's own values) — from then on the engine's, which holds what the OLT wrote, exactly as
 * today. The entries and their "written" masks are built with the MIB and emptied with it (a MIB reset starts them empty). A
 * Get next of a table, an AVC and an alarm are not in scope. ONE entry per (class, instance): a row in force of a class the module
 * gives (omcid_persona_module_gives: engine-owned — the UNI 11 / VEIP 329 —, or decoded in its ids alone), never a QoS class
 * (THE BINDING's), stating a value at an id the module holds; and a SHOWN entry's whose row states Get values (its image is the
 * upload's) */
#define OVER_MAX 64u
static struct over {
	u16 cls, inst;
	u16 wrote;                            /* the writable attributes the OLT wrote: answered from the engine from then on */
	u16 gown;                             /* the attributes a Get answers from the module's own (the row's get_own) */
	const struct omcid_inst_idval *up;    /* the row's values at the id (the upload; NULL none) */
	const struct omcid_inst_idval *get;   /* its Get values at the id (NULL none) */
	u16 own;                              /*@ W1446 ED1 (4): the per-unit attributes the unit's own values show (unit_mask) */
} g_ov[OVER_MAX];

static const struct omcid_inst_idval *row_at(const struct omcid_inst_idval *a, u16 n, u16 id)
{
	for (u16 j = 0; j < n; j++)
		if (a[j].id == id)
			return &a[j];
	return NULL;
}

static struct over *over_of(u16 cls, u16 inst)
{
	for (u32 i = 0; i < g_nov; i++)
		if (g_ov[i].cls == cls && g_ov[i].inst == inst)
			return &g_ov[i];
	return NULL;
}

static void over_build(struct mib *mib)
{
	u32 nr = omcid_persona_inst_nrows();
	const struct omcid_ident *uid;
	for (u32 i = 0; i < nr; i++) {
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, NULL);
		if (!r || r->parent || (!r->nidv && !r->ngdv) || r->cls == 262 || r->cls == 277 || r->cls == 278 ||
		    !(omcid_persona_module_gives(r->cls) || omcid_shown_over_owned(r->cls)))   /*@ (W1444 S4: 264 on a line) */
			continue;
		for (u16 j = 0; j < r->nids; j++) {
			u16 id = r->ids[j];
			const struct omcid_inst_idval *up = row_at(r->idv, r->nidv, id), *get = row_at(r->gdv, r->ngdv, id);
			const struct omcid_present_ent *e = omcid_present_find(r->cls, id);
			if (over_of(r->cls, id) || !(mib_me_find(mib, r->cls, id) ? up || get : e && e->kind == OMCID_PRESENT_SHOWN && get))
				continue;   /* (a shown entry's upload values are its image already) */
			if (g_nov >= OVER_MAX)
				goto unit;   /* (past OVER_MAX the rest are not shown — the shipped library's largest needs 13) */
			g_ov[g_nov++] = (struct over){ r->cls, id, 0, r->gown, up, get, 0 };
		}
	}
unit:
	uid = omcid_ident_get();
	/*@ W1446 ED1 (4), ED3 (TASKS #871): THE UNIT'S OWN VALUES on the cards the MODULE holds — the RULE (ED3, the coordinator's of
	 * 2026-12-03): the six kinds ARE the definition. A value of gpon.onu.unit_cell is shown on ANY instance of its class the model in
	 * force presents, over whatever the model states there (the model's value is the default of a unit that sets none) — whether or
	 * not a row marks the attribute per_unit (until ED3 a row's `unit` mask gated it: the household's model marks only 6.I.3, and no
	 * model's rows were written with this in mind). On an instance the module holds (a module-made card included): its entry's
	 * `own` mask, in the upload and in a Get, at the OMCI boundary (the instance keeps its bytes). A SHOWN card took its values at
	 * its image (the build above, unit_lay). A value whose card the model in force does not present: set aside, counted */
	for (u32 i = 0; uid && i < uid->unit_n; i++) {
		const struct gk_ucell *u = &uid->unit[i];
		const struct me *me = mib_me_find(mib, u->cls, u->inst);
		const struct me_attr *a = me ? attr_n(me->cls, u->attr) : NULL;
		struct over *o;
		if (!a || a->size != u->len || (u32)a->offset + a->size > OMCID_ME_DATA_MAX)
			continue;
		if (!(o = over_of(u->cls, u->inst))) {
			if (g_nov >= OVER_MAX)
				return;
			o = &g_ov[g_nov++];
			*o = (struct over){ u->cls, u->inst, 0, 0, NULL, NULL, 0 };
		}
		if (!(o->own & omci_attr_bit(u->attr)))
			g_unit_shown++;
		o->own |= omci_attr_bit(u->attr);
	}
}

/*@ W1446 ED1 (4): the unit's own value at (cls, inst, attr) — gpon.onu.unit_cell as the identity in force holds it (NULL: none) */
static const struct gk_ucell *unit_at(u16 cls, u16 inst, u8 attr)
{
	const struct omcid_ident *id = omcid_ident_get();
	for (u32 i = 0; id && i < id->unit_n; i++)
		if (id->unit[i].cls == cls && id->unit[i].inst == inst && id->unit[i].attr == attr)
			return &id->unit[i];
	return NULL;
}

/*@ W1446 ED3: a SHOWN card's bytes at an attribute before the unit's value was laid there — the model's default, which the pages show
 * beside the unit's value (omcid_present_unit_render); one per value laid, at most the option's items */
static struct { u16 cls, inst; u8 attr, len; u8 b[20]; } g_udef[OMCID_UNIT_MAX];

/* a SHOWN entry's image (no instance of the module's behind it): every unit value at (cls, id) whose attribute layout k holds at its
 * width, laid — the model's bytes there kept as its default first. The attributes laid */
static u16 unit_lay(u16 cls, u16 id, const struct me_class *k, u8 *img)
{
	const struct omcid_ident *uid = omcid_ident_get();
	u16 m = 0;
	for (u32 i = 0; uid && k && i < uid->unit_n; i++) {
		const struct gk_ucell *u = &uid->unit[i];
		const struct me_attr *a = u->cls == cls && u->inst == id ? attr_n(k, u->attr) : NULL;
		if (!a || a->size != u->len || (u32)a->offset + a->size > OMCID_ME_DATA_MAX || (m & omci_attr_bit(u->attr)))
			continue;
		if (g_nudef < OMCID_UNIT_MAX) {
			g_udef[g_nudef].cls = cls;
			g_udef[g_nudef].inst = id;
			g_udef[g_nudef].attr = u->attr;
			g_udef[g_nudef].len = u->len;
			memcpy(g_udef[g_nudef++].b, img + a->offset, a->size);
		}
		memcpy(img + a->offset, u->b, a->size);
		m |= omci_attr_bit(u->attr);
		g_unit_shown++;
	}
	return m;
}

/*@ W1446 ED3: ONE READ for the editor's identity group (omcid_present.h; ubus `omcid unit_cells`) */
static void hex_put(const struct omcid_rb_ops *rb, const char *k, const u8 *b, u32 n)
{
	char h[2u * 20u + 1u];
	for (u32 i = 0; i < n && i < 20u; i++)
		snprintf(h + 2u * i, 3, "%02x", b[i]);
	h[2u * (n < 20u ? n : 20u)] = 0;
	rb->str(rb->u, k, h);
}

static void cell_put(const struct omcid_rb_ops *rb, u16 cls, u16 inst, const struct me_attr *a, const char *from, const u8 *def)
{
	const struct gk_ucell *u = unit_at(cls, inst, a->number);
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "class", cls);
	rb->u32(rb->u, "instance", inst);
	rb->u32(rb->u, "attr", a->number);
	rb->u32(rb->u, "size", a->size);
	rb->str(rb->u, "from", from);
	hex_put(rb, "default", def, a->size);
	if (u && u->len == a->size)
		hex_put(rb, "unit", u->b, u->len);
	else
		rb->null(rb->u, "unit");
	rb->table_close(rb->u);
}

void omcid_present_unit_render(struct omci_ctx *ctx, struct mib *mib, const struct omcid_rb_ops *rb)
{
	const struct omcid_ident *uid = omcid_ident_get();
	static u8 data[OMCID_ME_DATA_MAX];
	unsigned c, at, w;
	u32 aside = 0;
	rb->array_open(rb->u, "kinds");
	for (u32 i = 0; gk_ucell_kind(i, &c, &at, &w); i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", c);
		rb->u32(rb->u, "attr", at);
		rb->u32(rb->u, "size", w);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* every card the model in force presents: the module's (its bytes through THE ACCESSOR — what a Get reads without the unit's
	 * value), then the shown ones (their image, the model's bytes kept where a unit value was laid) — at each kind its layout holds
	 * at the kind's width */
	rb->array_open(rb->u, "cells");
	for (u16 cls = 5; mib && cls <= 6; cls++) {
		for (struct me *me = mib_me_next(mib, cls, NULL); me; me = mib_me_next(mib, cls, me)) {
			(void)omcid_me_data_read(ctx, mib, me, data);
			for (u32 i = 0; gk_ucell_kind(i, &c, &at, &w); i++) {
				const struct me_attr *a = c == cls ? attr_n(me->cls, (u8)at) : NULL;
				if (a && a->size == w && (u32)a->offset + a->size <= OMCID_ME_DATA_MAX)
					cell_put(rb, cls, me->instance, a, "module", data + a->offset);
			}
		}
		for (u32 j = 0; j < g_n; j++) {
			const struct omcid_present_ent *e = ent(j);
			if (e->kind != OMCID_PRESENT_SHOWN || e->me.class_id != cls)
				continue;
			for (u32 i = 0; gk_ucell_kind(i, &c, &at, &w); i++) {
				const struct me_attr *a = c == cls ? attr_n(e->me.cls, (u8)at) : NULL;
				const u8 *def;
				if (!a || a->size != w || (u32)a->offset + a->size > OMCID_ME_DATA_MAX)
					continue;
				def = e->me.data + a->offset;
				for (u32 k = 0; k < g_nudef; k++)
					if (g_udef[k].cls == cls && g_udef[k].inst == e->me.instance && g_udef[k].attr == at)
						def = g_udef[k].b;
				cell_put(rb, cls, e->me.instance, a, "shown", def);
			}
		}
	}
	rb->array_close(rb->u);
	/* the unit's values whose card the model in force does not present: their coordinates (set aside, counted) */
	rb->array_open(rb->u, "set_aside");
	for (u32 i = 0; uid && i < uid->unit_n; i++) {
		const struct gk_ucell *u = &uid->unit[i];
		const struct omcid_present_ent *e = omcid_present_find(u->cls, u->inst);
		if ((mib && mib_me_find(mib, u->cls, u->inst)) || (e && e->kind == OMCID_PRESENT_SHOWN))
			continue;
		aside++;
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", u->cls);
		rb->u32(rb->u, "instance", u->inst);
		rb->u32(rb->u, "attr", u->attr);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->u32(rb->u, "taken", uid ? uid->unit_n : 0u);
	rb->u32(rb->u, "refused", uid ? uid->unit_refused : 0u);
	rb->u32(rb->u, "shown", g_unit_shown);
	rb->u32(rb->u, "set_aside_n", aside);
}

/* the bytes the OLT reads of attribute a (layout k) of entry o — get: in a Get answer, else in the upload — or NULL: the answer's
 * own. Writable as the OLT is shown it (omcid_attr_shown: the stock ONT's class where the profile states it) */
static const u8 *over_val(const struct mib *mib, const struct me_class *k, const struct over *o, const struct me_attr *a, bool get)
{
	const struct omcid_inst_idval *first = get ? o->get : o->up, *second = get ? o->up : o->get;
	struct omcid_attr_shown sh;
	omcid_attr_shown(mib, k, a->number, &sh);
	if ((o->own & omci_attr_bit(a->number)) && !(sh.writable && (o->wrote & omci_attr_bit(a->number)))) {
		const struct gk_ucell *u = unit_at(o->cls, o->inst, a->number);   /*@ W1446 ED1 (4): the unit's own, upload and Get alike */
		if (u && u->len == a->size)
			return u->b;
	}
	if ((sh.writable && (o->wrote & omci_attr_bit(a->number))) || (get && (o->gown & omci_attr_bit(a->number))))
		return NULL;   /* (the OLT wrote it: the engine's, as today; or the row's get_own: a Get reads the module's own) */
	for (u32 t = 0; t < 2u; t++) {
		const struct omcid_inst_idval *iv = t ? second : first;
		for (u16 v = 0; iv && v < iv->nvals; v++)
			if (iv->vals[v].attr == a->number && iv->vals[v].len == a->size)
				return iv->vals[v].bytes;
	}
	return NULL;
}

void omcid_present_over_upload(const struct mib *mib, const struct me *me, u8 *data)
{
	const struct over *o = g_nov && me && me->cls ? over_of(me->class_id, me->instance) : NULL;
	for (u8 i = 0; o && i < me->cls->nattr; i++) {
		const struct me_attr *a = &me->cls->attrs[i];
		const u8 *v = a->offset + a->size <= OMCID_ME_DATA_MAX ? over_val(mib, me->cls, o, a, false) : NULL;
		if (v)
			memcpy(data + a->offset, v, a->size);
	}
}

/* a Get's answer r to m (the request as the OLT sent it: no QoS class here, so its ids are the engine's) on layout k */
static void over_rsp(const struct mib *mib, const struct me_class *k, const struct omci_msg *m, struct omci_rsp *r)
{
	const struct over *o;
	u32 cur, vo = m->extended ? 7u : 3u;
	u16 mask;
	if (!g_nov || !k || m->action != OMCI_ACT_GET || r->clen <= vo ||
	    (r->content[0] != OMCI_MR_OK && r->content[0] != OMCI_MR_ATTR_FAILED) || (o = over_of(m->class_id, m->instance)) == NULL)
		return;
	mask = (u16)get_be16(r->content + 1);
	cur = vo;
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *a = (mask & omci_attr_bit(n)) ? attr_n(k, n) : NULL;
		const u8 *v;
		if (!a)
			continue;
		if (cur + a->size > r->clen)
			return;
		if ((v = over_val(mib, k, o, a, true)) != NULL)
			memcpy(r->content + cur, v, a->size);
		cur += a->size;
	}
}

void omcid_present_over_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r)
{
	const struct me *me;
	if (!g_nov || !mib || !m)
		return;
	me = mib_me_find(mib, m->class_id, m->instance);
	over_rsp(mib, me ? me->cls : NULL, m, r);
}

void omcid_present_over_taken(const struct omci_msg *m, const struct omci_rsp *r)
{
	struct over *o;
	if (!g_nov || !m || !r->clen || r->content[0] != OMCI_MR_OK || (o = over_of(m->class_id, m->instance)) == NULL)
		return;
	if (m->action == OMCI_ACT_SET && m->content_len >= 2)
		o->wrote |= (u16)get_be16(m->content);
	else if (m->action == OMCI_ACT_CREATE)
		o->wrote = 0xffffu;   /* (the OLT made the instance: every value from then on the one it gave or the class's) */
}

/*@ ==== W1440 S4b + S4c: THE BOUNDARY AND THE BINDING (omcid_present.h "THE BOUNDARY", "THE BINDING") — the OLT's ids and pointer
 * values converted for BOUND entries, and the rule that makes them from a model's rows. The ONE place that converts between a
 * shown id and an engine id (the lint: tools/present_ptr_check.py). Every function below is a no-op while the table holds no
 * BOUND entry: a model that binds nothing runs byte for byte as before. */
#include "omcid_alarm.h"   /* OMCID_MT_ALARM / _AVC, OMCID_ALARM_REC_SIZE: the notifications and Get all alarms next's records */
#include "omcid_equip.h"   /*@ omci_api_onu_id_get: the default allocation's Alloc-ID (W1443 EA2) */

/*@ THE POINTER TABLE (design §2.2; omcid_present.h). Checked against the class descriptor tables by tools/present_ptr_check.py:
 * every attribute there whose value names a T-CONT 262, a priority queue 277 or a traffic scheduler 278 is a row here or a named,
 * reasoned exclusion there. The rows stand between the two markers (the check reads them). */
/*@ the whole value · the high 16 bits where the queue is UPSTREAM (its related port a T-CONT of the model, else its id's bit 15 —
 * W1443 BF, queue_dirs) · 268 attribute 4: a priority queue, or the T-CONT itself (THE RULING 3 of W1440 §11: where the PRESENTED
 * traffic management option — ONU-G attribute 4 as the OLT reads it — is 1, or where it is 2 and the value equals attribute 2's:
 * the engine's own option-2 test, omcid_me_datapath.c omcid_gemctp_us_queue; under the presented option 0 always the queue — an
 * id that is both, the FG1000R's 0x8000, W1443 BF; the equality is judged on the OLT's values coming in and on the engine's going
 * out, so it survives a binding that numbers T-CONTs and queues apart) */
enum { PA_WHOLE = 0, PA_HIGH_US, PA_TM };
static const struct { u16 cls; u8 attr, size; u16 target; u8 how; } g_ptr[] = {
	/* present-ptr-table-begin */
	{ 268, 2, 2, 262, PA_WHOLE },    /* GEM port network CTP: T-CONT pointer */
	{ 268, 4, 2, 277, PA_TM },       /* GEM port network CTP: traffic management pointer upstream — a priority queue as the engine
					  * reads it (omcid_api_gem.c: its low byte is the queue index), the T-CONT under the presented
					  * option 1 or where it equals attribute 2 (PA_TM) */
	{ 268, 7, 2, 277, PA_WHOLE },    /* GEM port network CTP: priority queue pointer downstream */
	{ 277, 6, 4, 262, PA_HIGH_US },  /* priority queue: related port — bytes 1-2 the T-CONT where the queue is upstream; where it is
					  * downstream the UNI (not converted: the module's UNI already stands at the OEM's id); bytes 3-4
					  * the priority (never converted) */
	{ 277, 7, 2, 278, PA_WHOLE },    /* priority queue: traffic scheduler pointer */
	{ 278, 1, 2, 262, PA_WHOLE },    /* traffic scheduler: T-CONT pointer */
	{ 278, 2, 2, 278, PA_WHOLE },    /* traffic scheduler: traffic scheduler pointer (the parent) */
	/* present-ptr-table-end */
};

/*@ A BOUND ENTRY (W1440 S4c, the brief's (e): LEAN — S4b's carried a whole struct me, 428 B; 8 T-CONTs x 8 queues + schedulers =
 * 90 entries, ~38 KiB): the ids, the row's stated values (a pointer into the attached model's compiled rows, held with the persona
 * in force — and a persona change rebuilds the MIB, which empties this table first: omcid_mib.c mib_reset_ex) and the OLT's
 * writes, at the ENGINE layout's offsets (its data_size bounded by BND_DATA: 277's 38, the largest of the three classes —
 * omcid_me_qos.c pq_attrs; a larger layout is not bound, omcid_present_bind refuses it). What the OLT reads of attribute n:
 * its write (wrote), else the row's value (stated), else the engine instance's, pointer values converted. */
#define BND_DATA 38u
struct omcid_present_bnd {
	u16 cls, shown, engine;
	u16 stated;                            /* attributes the row states at the shown id (answered from its values) */
	u16 wrote;                             /* attributes the OLT wrote and was answered done for (answered from w) */
	const struct omcid_inst_idval *row;    /* the row's values at the shown id; NULL = none */
	u8  w[BND_DATA];
};
static struct omcid_rows g_btab;
static u32 g_nb;
static bool g_engaged;   /* the model's rows engaged THE BINDING RULE: 262 / 277 / 278 show the OLT their entries alone */
static u32 g_refused;    /* forwarded Sets the engine refused (each also in the record below) */

/*@ "CONFIGURED, NOT RUN AS ASKED" (W1440 S4c, design §2.5 D5, the ruling 5): ONE list — what the OLT configured on a presented QoS
 * entity that the module stores and answers but does not run as asked. Emptied with the MIB; at most NR_MAX entries (one per
 * {class, instance, why}, the attributes OR'ed), the rest counted. Shown in the Service Map document (omcid_svc.c) and in
 * persona.json (the QoS page's data). */
enum { NR_REFUSED = 1, NR_STORED, NR_SHOWN, NR_CARRIED, NR_NOWHERE };
static const char *const g_nr_why[] = { NULL, "refused", "stored", "shown_only", "carried", "nowhere" };
#define NR_MAX 96u
static struct { u16 cls, inst, attrs; u8 why; } g_nr[NR_MAX];
static u32 g_nnr, g_nr_over;

static struct omcid_present_bnd *bnd(u32 i) { return (struct omcid_present_bnd *)g_btab.p + i; }

/*@ THE GEM PORT NETWORK CTP'S POINTERS AS THE OLT WROTE THEM (W1440 S4c, the coordinator's ruling 3 (i) / (ii)): under a binding a
 * CTP's attributes 2, 4 and 7 reach the engine converted — to an engine id, to the queue a pointer is carried on, to `nowhere`,
 * and the engine itself rewrites attribute 4 to the T-CONT's first queue (risk 10). The OLT reads back what it wrote: each
 * value it was answered done for is kept here (the frame's own bytes) and answered in place of the engine's; the substitution
 * is a line of the record. Emptied with the MIB; a Delete answered done drops its CTP */
#define CTP_MAX 128u
static struct { u16 inst, mask, v[3]; } g_ctp[CTP_MAX];   /* v: attributes 2, 4, 7 */
static u32 g_nctp;
static s32 ctp_slot(u8 n) { return n == 2 ? 0 : n == 4 ? 1 : n == 7 ? 2 : -1; }
static bool ctp_val(u16 inst, u8 n, u16 *v)
{
	s32 k = ctp_slot(n);
	for (u32 i = 0; k >= 0 && i < g_nctp; i++)
		if (g_ctp[i].inst == inst && (g_ctp[i].mask & omci_attr_bit(n))) {
			*v = g_ctp[i].v[k];
			return true;
		}
	return false;
}

static void bound_reset(void)
{
	omcid_rows_free(&g_btab);
	g_nb = 0;
	g_engaged = false;
	g_nnr = g_nr_over = 0;
	g_nctp = 0;
}

static void nr_note(u16 cls, u16 inst, u16 attrs, u8 why)
{
	for (u32 i = 0; i < g_nnr; i++)
		if (g_nr[i].cls == cls && g_nr[i].inst == inst && g_nr[i].why == why) {
			g_nr[i].attrs |= attrs;
			return;
		}
	if (g_nnr >= NR_MAX) {
		g_nr_over++;
		return;
	}
	g_nr[g_nnr].cls = cls;
	g_nr[g_nnr].inst = inst;
	g_nr[g_nnr].attrs = attrs;
	g_nr[g_nnr++].why = why;
}

bool omcid_present_active(void) { return g_nb != 0; }

/*@ a class whose engine instances the OLT sees only through entries: any class with a BOUND entry, and every QoS class once the
 * rule engaged (a plan entity with no shown partner stays inside the engine — design §2.5 "FEWER") */
static bool presented_class(u16 cls)
{
	if (g_engaged && (cls == 262 || cls == 277 || cls == 278))
		return true;
	for (u32 i = 0; i < g_nb; i++)
		if (bnd(i)->cls == cls)
			return true;
	return false;
}

static struct omcid_present_bnd *by_shown(u16 cls, u16 shown)
{
	for (u32 i = 0; i < g_nb; i++)
		if (bnd(i)->cls == cls && bnd(i)->shown == shown)
			return bnd(i);
	return NULL;
}

static struct omcid_present_bnd *by_run(u16 cls, u16 engine)
{
	for (u32 i = 0; i < g_nb; i++)
		if (bnd(i)->cls == cls && bnd(i)->engine == engine)
			return bnd(i);
	return NULL;
}

/*@ a QoS entity SHOWN ALONE (no plan partner): a SHOWN entry of a presented class; run_id = the engine queue a pointer to it is
 * CARRIED on (design §2.5 MORE queues), 0 = none */
static const struct omcid_present_ent *shown_qos(u16 cls, u16 shown)
{
	const struct omcid_present_ent *e = omcid_present_find(cls, shown);
	return e && e->kind == OMCID_PRESENT_SHOWN && e->run_cls == cls ? e : NULL;
}

struct omcid_present_bnd *omcid_present_bound_of(u16 cls, u16 engine)
{
	return g_nb ? by_run(cls, engine) : NULL;
}

u32 omcid_present_refusals(void) { return g_refused; }

/* the conversion's context: the MIB, the presented option 1, and the OLT's {class, instance, attribute} a pointer belongs to (the
 * record of a pointer the module cannot run as asked) */
struct pctx {
	struct mib *mib;
	bool opt1;
	u16 cls, inst;
};

/* ONU-G (256 #0) attribute 4 as the OLT reads it is 1 (rate controlled): G.988 has 268 attribute 4 name a T-CONT */
static bool tm_presented_1(struct mib *mib)
{
	const struct me *g = mib ? mib_me_find(mib, 256, 0) : NULL;
	const struct me_attr *a = g ? attr_n(g->cls, 4) : NULL;
	return a && a->size == 1 && a->offset < OMCID_ME_DATA_MAX && g->data[a->offset] == 1u;
}

/*@ W1443 BF: ONU-G attribute 4 as the OLT reads it is 0 (priority controlled): 268 attribute 4 names a priority queue, even where its
 * value equals attribute 2's (an id that is both a T-CONT and a queue: the FG1000R's 0x8000) — the model's own option decides;
 * 2 (both) keeps the engine's equality test, 1 names the T-CONT */
static bool tm_presented_0(struct mib *mib)
{
	const struct me *g = mib ? mib_me_find(mib, 256, 0) : NULL;
	const struct me_attr *a = g ? attr_n(g->cls, 4) : NULL;
	return a && a->size == 1 && a->offset < OMCID_ME_DATA_MAX && g->data[a->offset] == 0u;
}

/* an id of class cls no engine instance and no entry holds — what a pointer the module cannot run becomes on its way in, so that
 * the engine meets no instance there (its own answer to a pointer at nothing: the GEM port network CTP's and the scheduler's
 * validates refuse it), never an engine-internal instance */
static u16 nowhere(struct mib *mib, u16 cls)
{
	for (u16 v = 0xfffeu; v > 0u; v--)
		if (!mib_me_find(mib, cls, v) && !by_shown(cls, v) && !omcid_present_find(cls, v))
			return v;
	return 0xfffeu;
}

/* a pointer value shown -> engine (THE RULING 4): a BOUND shown entity's id -> its engine id; a QoS entity shown alone -> the
 * engine queue it is carried on, else nowhere; an id of an engine-INTERNAL instance (a presented class's id the model does not
 * show) -> nowhere — each recorded. Anything else (0xffff, an id no instance holds) unchanged: what the engine does with it is
 * today's */
static u16 ptr_in(const struct pctx *c, u8 attr, u16 target, u16 v)
{
	const struct omcid_present_bnd *e;
	const struct omcid_present_ent *s;
	if (v == 0xffffu)
		return v;
	if ((e = by_shown(target, v)) != NULL)
		return e->engine;
	if (!presented_class(target))
		return v;
	if ((s = shown_qos(target, v)) != NULL) {
		nr_note(c->cls, c->inst, omci_attr_bit(attr), s->run_id ? NR_CARRIED : NR_NOWHERE);
		return s->run_id ? s->run_id : nowhere(c->mib, target);
	}
	if (v != 0u && c->mib && mib_me_find(c->mib, target, v)) {
		nr_note(c->cls, c->inst, omci_attr_bit(attr), NR_NOWHERE);
		return nowhere(c->mib, target);
	}
	return v;
}

static u16 ptr_out(u16 target, u16 v)
{
	const struct omcid_present_bnd *e = v == 0xffffu ? NULL : by_run(target, v);
	return e ? e->shown : v;
}

/* the pointer value of attribute (cls, a) at p, converted in place (in: shown -> engine, else engine -> shown); upstream = the
 * queue is upstream (its id's bit 15); t2 = the GEM port network CTP's T-CONT pointer in the same space as p (-1 unknown) */
static void ptr_conv(const struct pctx *c, u16 cls, u8 a, u8 size, bool upstream, s32 t2, u8 *p, bool in)
{
	for (u32 i = 0; i < ARRAY_LEN(g_ptr); i++) {
		u16 tgt = g_ptr[i].target, v = (u16)get_be16(p);
		if (g_ptr[i].cls != cls || g_ptr[i].attr != a || g_ptr[i].size != size)
			continue;
		if (g_ptr[i].how == PA_HIGH_US && !upstream)
			return;
		if (g_ptr[i].how == PA_TM && c->opt1 && !in) {
			/* (option 1 presented: the OLT named the T-CONT; the engine, running option 2, stored the T-CONT's first queue
			 * there — omcid_me_datapath.c gemctp_update. The OLT reads the T-CONT its CTP names) */
			if (by_run(262, v))
				set_be16(p, ptr_out(262, v));
			else if (t2 >= 0)
				set_be16(p, ptr_out(262, (u16)t2));
			else
				set_be16(p, ptr_out(277, v));
			return;
		}
		if (g_ptr[i].how == PA_TM && (c->opt1 || (t2 >= 0 && v == (u16)t2 && !tm_presented_0(c->mib))))
			tgt = 262;   /*@ (the T-CONT itself: converted as attribute 2 is — never under the presented option 0, W1443 BF) */
		set_be16(p, in ? ptr_in(c, a, tgt, v) : ptr_out(tgt, v));
		return;
	}
}

/* the offset in a record's values of attribute n (attributes of mask in attribute order on layout k, len bytes), -1 = not there */
static s32 val_at(const struct me_class *k, u16 mask, u8 n, u32 len)
{
	u32 cur = 0;
	for (u8 b = 1; k && b <= 16; b++) {
		const struct me_attr *a = (mask & omci_attr_bit(b)) ? attr_n(k, b) : NULL;
		if (!a)
			continue;
		if (cur + a->size > len)
			return -1;
		if (b == n)
			return (s32)cur;
		cur += a->size;
	}
	return -1;
}

/* the GEM port network CTP's T-CONT pointer (attribute 2) for PA_TM: the record's own (p, at its value offset), else the engine
 * instance's stored one (edata: its layout k) — converted out to the OLT's space where `shown` asks; -1 = none */
static s32 tcont_of(const struct me_class *k, u16 mask, const u8 *p, u32 len, const u8 *edata, bool shown)
{
	s32 o = val_at(k, mask, 2, len);
	const struct me_attr *a2 = attr_n(k, 2);
	u16 v;
	if (o >= 0)
		return (s32)get_be16(p + o);
	if (!edata || !a2 || a2->size != 2 || a2->offset + 2u > OMCID_ME_DATA_MAX)
		return -1;
	v = (u16)get_be16(edata + a2->offset);
	return shown ? (s32)ptr_out(262, v) : (s32)v;
}

/* what the OLT reads of attribute n of a bound entity (layout k = the engine's): its write, else the row's value; NULL = the
 * engine instance's (converted) */
static const u8 *bnd_val(const struct omcid_present_bnd *e, const struct me_class *k, u8 n)
{
	const struct me_attr *a = attr_n(k, n);
	u16 bit = omci_attr_bit(n);
	if (!a || a->offset + a->size > BND_DATA)
		return NULL;
	if (e->wrote & bit)
		return e->w + a->offset;
	for (u16 v = 0; (e->stated & bit) && e->row && v < e->row->nvals; v++)
		if (e->row->vals[v].attr == n && e->row->vals[v].len == a->size)
			return e->row->vals[v].bytes;
	return NULL;
}

int omcid_present_bind(struct mib *mib, u16 cls, u16 shown, u16 engine, const struct omcid_inst_idval *row)
{
	struct omcid_present_bnd e;
	const struct me *run = mib ? mib_me_find(mib, cls, engine) : NULL;
	if (!run || !run->cls || run->cls->data_size > BND_DATA || by_shown(cls, shown) || by_run(cls, engine) ||
	    omcid_present_find(cls, shown))
		return -1;   /* no engine instance there (or a layout over the bound), or the shown id / the engine instance already presented */
	if (omcid_rows_fit(&g_btab, (g_nb + 1u) * (u32)sizeof e, "the presentation table") != 0)
		return -1;   /* the memory floor */
	memset(&e, 0, sizeof e);
	e.cls = cls;
	e.shown = shown;
	e.engine = engine;
	e.row = row;
	for (u16 v = 0; row && v < row->nvals; v++) {
		const struct me_attr *a = attr_n(run->cls, row->vals[v].attr);
		if (a && a->size == row->vals[v].len && a->offset + a->size <= BND_DATA)
			e.stated |= omci_attr_bit(a->number);
	}
	*bnd(g_nb++) = e;
	return 0;
}

int omcid_present_rebind(struct mib *mib, u16 cls, u16 shown, u16 engine)
{
	struct omcid_present_bnd *e = by_shown(cls, shown), *o = by_run(cls, engine);
	const struct me *run = mib ? mib_me_find(mib, cls, engine) : NULL;
	if (!e || !run || !run->cls || run->cls->data_size > BND_DATA || (o && o != e))
		return -1;
	e->engine = engine;
	return 0;
}

void omcid_present_seal(struct mib *mib)
{
	static const u16 Q[3] = { 262, 277, 278 };
	for (u32 i = 0; mib && i < g_nb + 3u; i++) {
		u16 cls = i < g_nb ? bnd(i)->cls : Q[i - g_nb];
		bool first = presented_class(cls);
		for (u32 j = 0; j < i && first; j++)
			first = (j < g_nb ? bnd(j)->cls : Q[j - g_nb]) != cls;
		if (!first)
			continue;   /* (each presented class once) */
		for (struct me *me = mib_me_next(mib, cls, NULL); me; me = mib_me_next(mib, cls, me)) {
			if (by_run(cls, me->instance)) {
				if (me->flags & OMCID_ME_F_PRESENT_INTERNAL)
					me->flags &= ~(OMCID_ME_F_PRESENT_INTERNAL | OMCI_ME_F_NO_UPLOAD);
			} else if (!(me->flags & OMCI_ME_F_NO_UPLOAD)) {
				me->flags |= OMCID_ME_F_PRESENT_INTERNAL | OMCI_ME_F_NO_UPLOAD;   /* never uploaded, no alarm, no AVC */
			}
		}
	}
}

bool omcid_present_internal(const struct me *me)
{
	return me && (me->flags & OMCID_ME_F_PRESENT_INTERNAL) != 0;
}

int omcid_present_in_id(struct mib *mib, u16 cls, u16 shown, u16 *engine)
{
	const struct omcid_present_bnd *e;
	*engine = shown;
	if (!g_nb || !presented_class(cls))
		return OMCID_PIN_PASS;
	if ((e = by_shown(cls, shown)) != NULL) {
		*engine = e->engine;
		return OMCID_PIN_MAPPED;
	}
	/* a presented class shows the OLT its entries alone: an engine instance at an id no entry shows is not the OLT's */
	return mib && mib_me_find(mib, cls, shown) ? OMCID_PIN_INTERNAL : OMCID_PIN_PASS;
}

/* true = the engine backs the instance (cls, inst) as the OLT sees it: either the engine's own instance at that id, or the
 * engine instance a BOUND entry runs. A SHOWN-only entry and an engine instance the seal made internal are not the OLT's */
bool omcid_present_held(struct mib *mib, u16 cls, u16 inst)
{
	const struct omcid_present_ent *e;
	u16 eng;
	int pv;
	if (!mib)
		return false;
	if ((e = omcid_present_find(cls, inst)) != NULL && e->kind == OMCID_PRESENT_SHOWN)
		return false;
	pv = omcid_present_in_id(mib, cls, inst, &eng);
	if (pv == OMCID_PIN_MAPPED)
		return mib_me_find(mib, cls, eng) != NULL;
	if (pv == OMCID_PIN_INTERNAL)
		return false;
	return mib_me_find(mib, cls, inst) != NULL;
}

/* true = the OLT sees (cls, inst): a SHOWN entry, a BOUND entry's engine instance, or an engine instance it sees directly */
bool omcid_present_olt_has(struct mib *mib, u16 cls, u16 inst)
{
	const struct omcid_present_ent *e = omcid_present_find(cls, inst);
	return (e && e->kind == OMCID_PRESENT_SHOWN) || omcid_present_held(mib, cls, inst);
}

/* true = the OLT sees (cls, inst) through a SHOWN entry alone: nothing on the engine runs it */
bool omcid_present_shown_only(u16 cls, u16 inst)
{
	const struct omcid_present_ent *e = omcid_present_find(cls, inst);
	return e && e->kind == OMCID_PRESENT_SHOWN;
}

bool omcid_present_in_content(struct mib *mib, const struct me_class *k, const struct me *me, const struct omci_msg *em, u16 shown,
			      u8 *buf, u32 cap)
{
	struct pctx c;
	u16 mask;
	u32 cur;
	s32 t2 = -1;
	bool up = shown_up(shown), any = false;   /*@ (W1443 BF: a queue's direction by its related port) */
	if (!k || (em->action != OMCI_ACT_CREATE && em->action != OMCI_ACT_SET) || em->content_len > cap || !omcid_present_active())
		return false;
	for (u32 i = 0; i < ARRAY_LEN(g_ptr) && !any; i++)
		any = g_ptr[i].cls == em->class_id;
	if (!any)
		return false;
	c.mib = mib;
	c.opt1 = tm_presented_1(c.mib);
	c.cls = em->class_id;
	c.inst = shown;
	memcpy(buf, em->content, em->content_len);
	if (em->action == OMCI_ACT_CREATE) {
		mask = dp_sbc_layout(k);   /* THE CREATE'S LAYOUT: the set-by-create attributes positionally (dp_sbc_parse's walk) */
		cur = 0;
	} else {
		if (em->content_len < 2)
			return false;
		mask = (u16)get_be16(em->content);   /* a Set: its mask, then the values in attribute order */
		cur = 2;
	}
	if (em->class_id == 268)   /* (the OLT's T-CONT pointer: this request's, else the instance's as the OLT reads it) */
		t2 = tcont_of(k, mask, buf + cur, em->content_len - cur, me && me->cls == k ? me->data : NULL, true);
	for (u8 i = 0; i < k->nattr; i++) {
		const struct me_attr *a = &k->attrs[i];
		if (!(mask & omci_attr_bit(a->number)))
			continue;
		if (cur + a->size > em->content_len)
			break;
		ptr_conv(&c, em->class_id, a->number, a->size, up, t2, buf + cur, true);
		cur += a->size;
	}
	return true;
}

/* one record's values (a Get answer's, an upload record's, an AVC's): attributes of mask in attribute order on layout k, len bytes
 * at p — a bound entry's write or stated value where it has one (what the OLT reads of it), any other pointer value engine ->
 * shown */
static void values_out(const struct pctx *c, const struct me_class *k, u16 cls, u16 engine, u16 mask, u8 *p, u32 len,
		       const u8 *edata)
{
	const struct omcid_present_bnd *e = by_run(cls, engine);
	s32 t2 = cls == 268 ? tcont_of(k, mask, p, len, edata, false) : -1;   /* (the engine's T-CONT pointer, before conversion) */
	u32 cur = 0;
	for (u8 n = 1; k && n <= 16; n++) {
		const struct me_attr *a = (mask & omci_attr_bit(n)) ? attr_n(k, n) : NULL;
		const u8 *img;
		if (!a)
			continue;
		if (cur + a->size > len)
			return;
		u16 ov;
		if (e && (img = bnd_val(e, k, n)) != NULL)
			memcpy(p + cur, img, a->size);
		else if (cls == 268 && a->size == 2 && ctp_val(engine, n, &ov))
			set_be16(p + cur, ov);   /* (the CTP's pointer as the OLT wrote it) */
		else
			ptr_conv(c, cls, n, a->size, (engine & 0x8000u) != 0, t2, p + cur, false);
		cur += a->size;
	}
}

void omcid_present_out(struct mib *mib, const struct omci_msg *em, struct omci_rsp *r)
{
	if (!mib || !em || !r->clen || !omcid_present_active())
		return;
	if (em->class_id == 2 && em->action == OMCI_ACT_GET_ALL_ALARMS_NEXT) {
		for (u32 o = 0; o + OMCID_ALARM_REC_SIZE <= r->clen; o += OMCID_ALARM_REC_SIZE) {
			const struct omcid_present_bnd *e = by_run((u16)get_be16(r->content + o), (u16)get_be16(r->content + o + 2));
			if (e)
				set_be16(r->content + o + 2, e->shown);
		}
		return;
	}
	if (em->action == OMCI_ACT_GET && r->clen >= 3u && (r->content[0] == OMCI_MR_OK || r->content[0] == OMCI_MR_ATTR_FAILED)) {
		/* a Get answer: result, attribute mask, (extended: the optional and execution masks), the values */
		const struct me *me = mib_me_find(mib, em->class_id, em->instance);
		const struct me_class *k = me ? me->cls : mib_class_lookup(mib, em->class_id);
		struct pctx c = { mib, tm_presented_1(mib), em->class_id, em->instance };
		u32 vo = em->extended ? 7u : 3u;
		if (r->clen > vo)
			values_out(&c, k, em->class_id, em->instance, (u16)get_be16(r->content + 1), r->content + vo, r->clen - vo,
				   me && me->cls == k ? me->data : NULL);
	}
}

/*@ THE UPLOAD (W1440 S4c): the snapshot is taken in the OLT's space — an entry of an engine instance is converted as it is packed
 * (omcid_mib.c, every entry of an instance of a class of THE POINTER TABLE or a bound one): its values as values_out answers them,
 * a bound entity's instance its shown id. (S4b converted each upload-next answer instead; a QoS entity SHOWN ALONE, packed at its
 * shown id, may share its number with a bound engine instance, which an answer-time conversion cannot tell apart) */
void omcid_present_snap(struct mib *mib, const struct me *me, u16 mask, u8 *values, u32 len, u16 *inst)
{
	struct pctx c = { mib, false, 0, 0 };
	const struct omcid_present_bnd *e;
	if (!g_nb || !me)
		return;
	c.opt1 = tm_presented_1(mib);
	c.cls = me->class_id;
	c.inst = me->instance;
	values_out(&c, me->cls, me->class_id, me->instance, mask, values, len, me->data);
	if ((e = by_run(me->class_id, me->instance)) != NULL)
		*inst = e->shown;
}

/* the attributes the engine's own Set path STORES and does not run as written (DATA: omcid_me_datapath.c tcont_update — the
 * T-CONT's policy goes to the driver at its create only; omcid_me_qos.c pq_update — a queue's allocated size reaches no driver
 * call, its related port and scheduler pointer are handed at its create only, and a scheduler pointer of 0 forces the weight to
 * 0). A traffic scheduler's 1-3 are read-only to the engine (refused, NR_REFUSED); its 4 is run */
static u16 stored_only(u16 cls)
{
	return cls == 262 ? 0x2000u : cls == 277 ? (u16)(0x2000u | 0x0400u | 0x0200u) : 0u;
}

/* a GEM port network CTP's Create / Set / Delete answered done: its pointers as the frame carries them kept (ctp_val) */
static void ctp_taken(struct mib *mib, const struct omci_msg *m, const struct omci_rsp *r)
{
	const struct me_class *k = mib_class_lookup(mib, 268);
	u32 i, cur;
	u16 mask;
	if (!k || !r->clen || r->content[0] != OMCI_MR_OK)
		return;
	for (i = 0; i < g_nctp && g_ctp[i].inst != m->instance; i++)
		;
	if (m->action == OMCI_ACT_DELETE) {
		if (i < g_nctp)
			g_ctp[i] = g_ctp[--g_nctp];
		return;
	}
	if (m->action == OMCI_ACT_CREATE) {
		mask = dp_sbc_layout(k);
		cur = 0;
	} else if (m->action == OMCI_ACT_SET && m->content_len >= 2) {
		mask = (u16)get_be16(m->content);
		cur = 2;
	} else {
		return;
	}
	if (i == g_nctp) {
		if (g_nctp >= CTP_MAX)
			return;   /* (past the bound: the engine's values converted, as before) */
		memset(&g_ctp[g_nctp++], 0, sizeof g_ctp[0]);
		g_ctp[i].inst = m->instance;
	}
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *a = (mask & omci_attr_bit(n)) ? attr_n(k, n) : NULL;
		if (!a)
			continue;
		if (cur + a->size > m->content_len)
			break;
		if (ctp_slot(n) >= 0 && a->size == 2) {
			g_ctp[i].v[ctp_slot(n)] = (u16)get_be16(m->content + cur);
			g_ctp[i].mask |= omci_attr_bit(n);
		}
		cur += a->size;
	}
}

void omcid_present_set_taken(struct mib *mib, struct omcid_present_bnd *e, const struct omci_msg *m, u8 engine_result,
			     const struct omci_rsp *r)
{
	const struct me *run;
	u16 mask;
	u32 cur = 2;
	if (!g_nb)
		return;
	if (m->class_id == 268) {
		ctp_taken(mib, m, r);
		return;
	}
	if (!e || m->action != OMCI_ACT_SET || m->content_len < 2)
		return;
	mask = (u16)get_be16(m->content);
	if (engine_result != OMCI_MR_OK)
		g_refused++;   /* the engine refused it: the answer is its path's (the answer rule's over it, as for any instance) */
	if (!r->clen || r->content[0] != OMCI_MR_OK || (run = mib_me_find(mib, e->cls, e->engine)) == NULL || !run->cls)
		return;        /* answered refused: the OLT holds it unwritten — nothing configured, the image keeps what it held */
	/* answered done: CONFIGURED — and not run as asked where the engine refused it, or stores it without running it */
	if (engine_result != OMCI_MR_OK)
		nr_note(e->cls, e->shown, mask, NR_REFUSED);
	else if (mask & stored_only(e->cls))
		nr_note(e->cls, e->shown, mask & stored_only(e->cls), NR_STORED);
	/* THE BRIEF'S (d): the shown image takes what the OLT was ANSWERED done for — the values as written (shown ids) */
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *a = (mask & omci_attr_bit(n)) ? attr_n(run->cls, n) : NULL;
		if (!a)
			continue;
		if (cur + a->size > m->content_len)
			break;
		if (a->offset + a->size <= BND_DATA) {
			memcpy(e->w + a->offset, m->content + cur, a->size);
			e->wrote |= omci_attr_bit(n);
		}
		cur += a->size;
	}
}

void omcid_present_rsp_out(struct mib *mib, struct omci_rsp *r)
{
	const struct omcid_present_bnd *e;
	const struct me *run;
	if (!g_nb || (e = by_run(r->class_id, r->instance)) == NULL)
		return;
	run = mib ? mib_me_find(mib, e->cls, e->engine) : NULL;
	if (r->mt == OMCID_MT_AVC && r->clen >= 2 && run && run->cls) {
		struct pctx c = { mib, tm_presented_1(mib), r->class_id, r->instance };
		u16 mask = (u16)get_be16(r->content);
		for (u8 n = 1; n <= 16; n++)
			if (mask == omci_attr_bit(n)) {
				const struct me_attr *a = attr_n(run->cls, n);
				if (a && 2u + a->size <= r->clen)
					values_out(&c, run->cls, r->class_id, r->instance, mask, r->content + 2, a->size, run->data);
			}
	}
	r->instance = e->shown;
}

/* ---- THE UPLOAD'S WALK of a presented class (omcid_mib.c): in the OLT's order — shown ids ascending — each item a bound
 * entity's engine instance or a QoS entity shown alone ---- */
bool omcid_present_class_on(u16 cls)
{
	return g_nb && presented_class(cls);
}

u16 omcid_present_shown_id(u16 cls, u16 engine)
{
	const struct omcid_present_bnd *e = g_nb ? by_run(cls, engine) : NULL;
	return e ? e->shown : engine;
}

/*@ ==== THE BINDING RULE (W1440 S4c; design §2.4, §2.5 and the RULINGS 1, 2, 4 of §11) — run at each MIB build after the table's
 * SHOWN entries, on the MIB the template built (the PLAN: the shape in force, which may be the owner's own template — read here,
 * never from constants):
 *   ENGAGED only by the model's DATA: rows in force of 277 / 278 whose `id_values` state, at EVERY id of theirs, 277 attributes 6
 *     (4 bytes) and 7 (2) and 278 attributes 1 and 2 (2 each). A model whose rows do not — every shipped model today — is left
 *     EXACTLY as before (the engine's own entities shown). A partial statement engages nothing (my decision, W1440 S4C.md §3:
 *     a queue bound and its neighbour not would leave the engine's own ids beside the OEM's).
 *   THE UPLOADED FIRST (W1441 BR): every ranking below is made over the entities the OLT is shown in the upload in the mode in
 *     force; one its row withholds (not_uploaded) binds only onto what is left after them (the FG1000R's 64 never-uploaded cfg
 *     queues once took the plan's lowest queue of every T-CONT from its uploaded queue).
 *   A T-CONT IN USE on the OEM is SHOWN ALONE: never bound, nothing driven (an OLT Set is kept in its image); its scheduler and
 *     the queues naming it are shown alone with it (an unbound T-CONT's). In use: its row states attribute 1, the Alloc-ID —
 *     never unassigned, mib_rows.check; the household's 0x8000 = 0x0001, a constant of its firmware (W1442 EA): its image the
 *     stated bytes —, or names it among default_alloc_ids — the default allocation's, the unit's ONU-ID (W1443 EA2, the Huawei
 *     firmwares' 0x8000): its attribute 1 the engine's own ONU-ID, written at each MIB upload (THE DEFAULT ALLOCATION'S
 *     T-CONT, below).
 *   The other T-CONTs (262) by ascending shown id, ordinal to ordinal, onto the plan's T-CONTs by ascending id FROM ITS FIRST —
 *     the uploaded ones, then the withheld ones; a plan T-CONT left over is engine-internal (the seal).
 *   A T-CONT's scheduler (278: its attribute 1 names a bound shown T-CONT, its attribute 2 null — 0 or 0xffff) onto the plan's
 *     first scheduler of the bound plan T-CONT whose own attribute 2 is null: the first such the upload shows, else the first it
 *     withholds; further schedulers of a T-CONT, deeper ones and downstream ones are SHOWN ALONE.
 *   A queue's DIRECTION (W1443 BF): where its row states attribute 6, the related port decides — a T-CONT the model shows: upstream;
 *     a UNI of the model (a row's 11 / 329, or the MIB's): downstream; else its id's bit 15.
 *   An upstream queue (277) by (its T-CONT's binding — attribute 6's high half —, the ordinal of its priority —
 *     attribute 6's low half, ties by id — within that T-CONT): the highest on the plan T-CONT's highest, the lowest on its
 *     lowest, the rest in order from the highest (THE RULING 2: ZTEG and HWTC put the service on the lowest, ALCL uses all
 *     eight). One shown queue: on the plan's highest (the T-CONT's first queue — where the engine's own option-2 rule puts a
 *     CTP that names the T-CONT). More shown queues than the plan T-CONT has: those between the ends are SHOWN ALONE and a
 *     pointer to one is CARRIED on the plan's lowest (design §2.5 D5: recorded). The withheld queues of the T-CONT then go by
 *     the same rule onto the plan queues no uploaded one took, in plan order; with none left they are SHOWN ALONE and carried
 *     on the plan's lowest.
 *   A downstream queue of the module's UNI (its attribute 6 names the UNI 11 / 329 the MIB holds at that id) by priority ordinal
 *     onto the plan's downstream queues of that UNI, by the same rule (the uploaded first); a queue of a UNI the module lacks is
 *     SHOWN ALONE.
 *   Every other shown QoS id is SHOWN ALONE. Then the seal: every engine instance of 262 / 277 / 278 no entry runs is
 *     engine-internal (never uploaded, no alarm, never the OLT's).
 *   AT RUN TIME, a T-CONT past the plan's (shown alone at the build) binds ON FIRST USE (W1443 BF, below: BIND ON FIRST USE). */
#define BQ_MAX 512u
struct sh {
	const struct omcid_inst_row *r;
	const struct omcid_inst_idval *iv;
	u16 id, a, b;       /* 278: attributes 1, 2 */
	u32 rp;             /* 277: attribute 6 */
	u16 eng;            /* bound onto (0 = not), or (carry) the engine queue a pointer to it is carried on */
	bool bound, carry, hid;   /* (hid: its row withholds it from the upload in the mode in force) */
	bool use;                 /* 262: in use on the OEM — its row states attribute 1 (the Alloc-ID), or names the id among its
				   * default_alloc_ids (dal) — shown alone */
	bool dal;                 /*@ 262: its Alloc-ID is the default allocation's (W1443 EA2: the engine's own ONU-ID, at each upload) */
	bool dal_snap;            /* (EA2: a snapshot laid dal_v; the image takes it at the OLT's upload — _upload_seen) */
	u16 dal_v, dal_keep;      /* (EA2: the snapshot's Alloc-ID; the image's, given back after the snapshot) */
	bool up;                  /* 277: upstream — its related port a T-CONT of the model, downstream a UNI of it, else id bit 15 */
};
static struct sh g_sh[3][BQ_MAX];   /* [0] T-CONTs, [1] queues, [2] schedulers — the build's scratch */
static u32 g_nsh[3];
struct pl { u16 id; u32 key; };
static struct pl g_pl[BQ_MAX];

static const struct omcid_inst_idval *idv_of(const struct omcid_inst_row *r, u16 id)
{
	for (u16 j = 0; j < r->nidv; j++)
		if (r->idv[j].id == id)
			return &r->idv[j];
	return NULL;
}

static const u8 *iv_val(const struct omcid_inst_idval *iv, u8 attr, u8 len)
{
	for (u16 v = 0; iv && v < iv->nvals; v++)
		if (iv->vals[v].attr == attr && iv->vals[v].len == len)
			return iv->vals[v].bytes;
	return NULL;
}

/* the engine instance's attribute n as a number (its layout's size, 1 / 2 / 4) */
static u32 eattr(const struct me *me, u8 n)
{
	const struct me_attr *a = attr_n(me->cls, n);
	u32 v = 0;
	if (!a || a->offset + a->size > OMCID_ME_DATA_MAX || a->size > 4)
		return 0;
	for (u8 b = 0; b < a->size; b++)
		v = v << 8 | me->data[a->offset + b];
	return v;
}

static bool null_ptr(u16 v) { return v == 0u || v == 0xffffu; }

/* the rows in force of 277 / 278 / 262 into g_sh: false = the rule does not engage (no queue nor scheduler stated, one id short of
 * an attribute the rule needs, or more than BQ_MAX) */
static bool shown_collect(void)
{
	u32 nr = omcid_persona_inst_nrows();
	bool any = false;
	memset(g_nsh, 0, sizeof g_nsh);
	for (u32 i = 0; i < nr; i++) {
		bool hid = false;
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, &hid);
		u32 k = !r ? 3u : r->cls == 262 ? 0u : r->cls == 277 ? 1u : r->cls == 278 ? 2u : 3u;
		if (k == 3u)
			continue;
		for (u16 j = 0; j < r->nids; j++) {
			struct sh *s;
			const u8 *x, *y;
			bool dup = false;
			for (u32 q = 0; q < g_nsh[k] && !dup; q++)
				dup = g_sh[k][q].id == r->ids[j];
			if (dup)
				continue;
			if (g_nsh[k] >= BQ_MAX)
				return false;
			s = &g_sh[k][g_nsh[k]++];
			memset(s, 0, sizeof *s);
			s->r = r;
			s->hid = hid;
			s->id = r->ids[j];
			s->iv = idv_of(r, s->id);
			if (k == 0u) {
				for (u16 d = 0; d < r->ndalloc && !s->dal; d++)
					s->dal = r->dalloc[d] == s->id;
				s->use = s->dal || iv_val(s->iv, 1, 2) != NULL;   /* (its Alloc-ID stated: in use on the OEM — never
										   * unassigned, mib_rows.check refuses that) */
			}
			else if (k == 1u) {
				if (!(x = iv_val(s->iv, 6, 4)) || !iv_val(s->iv, 7, 2))
					return false;
				s->rp = (u32)get_be16(x) << 16 | get_be16(x + 2);
				any = true;
			} else if (k == 2u) {
				if (!(x = iv_val(s->iv, 1, 2)) || !(y = iv_val(s->iv, 2, 2)))
					return false;
				s->a = (u16)get_be16(x);
				s->b = (u16)get_be16(y);
				any = true;
			}
		}
	}
	return any;
}

/* the plan's instances of cls the test keeps, in (key, id) order -> how many (g_pl) */
static u32 plan_list(struct mib *mib, u16 cls, bool (*keep)(const struct me *, u32), u32 arg, u32 (*key)(const struct me *))
{
	u32 n = 0;
	for (const struct me *me = mib_me_next(mib, cls, NULL); me && n < BQ_MAX; me = mib_me_next(mib, cls, me))
		if (!keep || keep(me, arg)) {
			u32 i = n++;
			struct pl x = { me->instance, key ? key(me) : 0u };
			while (i > 0 && (g_pl[i - 1].key > x.key || (g_pl[i - 1].key == x.key && g_pl[i - 1].id > x.id))) {
				g_pl[i] = g_pl[i - 1];
				i--;
			}
			g_pl[i] = x;
		}
	return n;
}

static bool us_queue_of(const struct me *me, u32 tcont) { return (me->instance & 0x8000u) && (eattr(me, 6) >> 16) == tcont; }
static bool ds_queue_of(const struct me *me, u32 uni) { return !(me->instance & 0x8000u) && (eattr(me, 6) >> 16) == uni; }
static u32 prio_key(const struct me *me) { return eattr(me, 6) & 0xffffu; }

/* the shown queues sh[] (already in priority order, n of them) onto the plan list g_pl[np] by THE RULING 2; a queue not bound is
 * carried on `carry` (0: none — shown alone, carried nowhere) */
static void queues_map(struct mib *mib, struct sh **sh, u32 n, u32 np, u16 carry)
{
	for (u32 i = 0; i < n; i++) {
		u32 j = n == 1u ? 0u : i == n - 1u ? np - 1u : i;
		if (!np || (n > 1u && i < n - 1u && i >= np - 1u)) {
			if (carry) {   /* (between the ends beyond the plan's queues, or none left: shown alone, carried) */
				sh[i]->carry = true;
				sh[i]->eng = carry;
			}
			continue;
		}
		if (omcid_present_bind(mib, 277, sh[i]->id, g_pl[j].id, sh[i]->iv) == 0) {
			sh[i]->bound = true;
			sh[i]->eng = g_pl[j].id;
		}
	}
}

/* the shown queues of one T-CONT (up) or one UNI (!up) into sh[], by (priority, id) -> how many; hid: -1 every one, 0 those the
 * upload shows, 1 those it withholds */
static u32 queues_of(bool up, u32 owner, int hid, struct sh **out)
{
	u32 n = 0;
	for (u32 q = 0; q < g_nsh[1] && n < BQ_MAX; q++) {
		struct sh *s = &g_sh[1][q], *t;
		u32 i;
		if (s->up != up || (s->rp >> 16) != owner || (hid >= 0 && s->hid != (hid == 1)))
			continue;
		for (i = n++; i > 0; i--) {
			t = out[i - 1];
			if ((t->rp & 0xffffu) < (s->rp & 0xffffu) || ((t->rp & 0xffffu) == (s->rp & 0xffffu) && t->id < s->id))
				break;
			out[i] = t;
		}
		out[i] = s;
	}
	return n;
}

static struct sh *g_qs[BQ_MAX];

/* one owner's shown queues (a bound T-CONT's upstream ones, a UNI's downstream ones) onto the plan list g_pl[np]: first those the
 * upload SHOWS, by THE RULING 2 over the whole list; then those it withholds, by the same rule over the plan queues left after
 * them; one with none left is carried on the plan's lowest, as a queue between the ends is */
static void owner_map(struct mib *mib, bool up, u32 owner, u32 np)
{
	u16 low = np ? g_pl[np - 1u].id : 0u;
	u32 n = queues_of(up, owner, 0, g_qs), nl = 0;
	queues_map(mib, g_qs, n, np, low);
	if (!(n = queues_of(up, owner, 1, g_qs)))
		return;
	for (u32 i = 0; i < np; i++) {   /* (the plan's queues no shown queue of this owner is bound on, in plan order) */
		bool used = false;
		for (u32 q = 0; q < g_nsh[1] && !used; q++)
			used = g_sh[1][q].bound && g_sh[1][q].eng == g_pl[i].id;
		if (!used)
			g_pl[nl++] = g_pl[i];
	}
	queues_map(mib, g_qs, n, nl, low);
}

/* the module's UNI as its plan's downstream queues name it: the one UNI (11 / 329 the MIB holds) they all name, else -1 */
static s32 module_uni(struct mib *mib)
{
	s32 u = -1;
	for (const struct me *me = mib_me_next(mib, 277, NULL); me; me = mib_me_next(mib, 277, me)) {
		u16 x = (u16)(eattr(me, 6) >> 16);
		if ((me->instance & 0x8000u) || (!mib_me_find(mib, 11, x) && !mib_me_find(mib, 329, x)))
			continue;
		if (u >= 0 && u != (s32)x)
			return -1;
		u = x;
	}
	return u;
}

/* a row of the model in force states a UNI (11 / 329) at id */
static bool uni_stated(u16 id)
{
	u32 nr = omcid_persona_inst_nrows();
	for (u32 i = 0; i < nr; i++) {
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, NULL);
		for (u16 j = 0; r && (r->cls == 11 || r->cls == 329) && j < r->nids; j++)
			if (r->ids[j] == id)
				return true;
	}
	return false;
}

/*@ a shown queue's direction (W1443 BF): where its row states 277 attribute 6, the related port decides — a T-CONT the model
 * shows -> upstream, a UNI of the model (a row's 11 / 329, or the MIB's) -> downstream; else its id's bit 15 */
static void queue_dirs(struct mib *mib)
{
	for (u32 q = 0; q < g_nsh[1]; q++) {
		struct sh *s = &g_sh[1][q];
		u16 o = (u16)(s->rp >> 16);
		bool tc = false;
		for (u32 t = 0; t < g_nsh[0] && !tc; t++)
			tc = g_sh[0][t].id == o;
		s->up = tc ? true : (uni_stated(o) || mib_me_find(mib, 11, o) || mib_me_find(mib, 329, o)) ? false
										     : (s->id & 0x8000u) != 0;
	}
}

static bool shown_up(u16 id)
{
	for (u32 q = 0; g_engaged && q < g_nsh[1]; q++)
		if (g_sh[1][q].id == id)
			return g_sh[1][q].up;
	return (id & 0x8000u) != 0;
}

static const u16 g_cl[3] = { 262, 277, 278 };

/* a bound T-CONT's scheduler (the first the upload shows, else the first it withholds; the rest shown alone) and its upstream
 * queues (owner_map) onto its plan T-CONT's */
static void tcont_attach(struct mib *mib, struct sh *tc)
{
	struct sh *x = NULL;
	for (u32 pass = 0; pass < 2u && !x; pass++)
		for (u32 s = 0; s < g_nsh[2] && !x; s++)
			if (!g_sh[2][s].bound && g_sh[2][s].hid == (pass == 1u) && g_sh[2][s].a == tc->id && null_ptr(g_sh[2][s].b))
				x = &g_sh[2][s];
	for (const struct me *me = mib_me_next(mib, 278, NULL); x && me; me = mib_me_next(mib, 278, me))
		if (eattr(me, 1) == tc->eng && null_ptr((u16)eattr(me, 2)) && !by_run(278, me->instance)) {
			if (omcid_present_bind(mib, 278, x->id, me->instance, x->iv) == 0) {
				x->bound = true;
				x->eng = me->instance;
			}
			break;
		}
	owner_map(mib, true, tc->id, plan_list(mib, 277, us_queue_of, tc->eng, prio_key));
}

/* a shown QoS id with no plan partner: SHOWN ALONE, on the engine's own layout (no engine instance: nothing driven); w / wrote: the
 * OLT's writes it carries over (a binding given up at first use) */
static bool alloc_set(u16 v);
static s32 unassigned_of(u16 id);   /*@ (W1444 UM, below: the model's marker, else the engine's unassigned value) */
static s32 g_unassigned = -1;   /* the Alloc-ID the engine's own T-CONTs read unassigned at the build (-1: none read) */

static void alone_add(struct mib *mib, u32 k, const struct sh *s, bool autom, const u8 *w, u16 wrote)
{
	struct omcid_present_ent e;
	const struct me_class *lay = mib_class_lookup(mib, g_cl[k]);
	const struct me_attr *a1 = k == 0u ? attr_n(lay, 1) : NULL;
	if (s->bound || !lay || !image_build(mib, s->r, s->id, &e, lay))
		return;
	/*@ (W1443 BF, from RL: a T-CONT shown alone whose row states no Alloc-ID presents the UNASSIGNED one, as the engine's own T-CONTs
	 * read it — the OEM uploads unassigned for every T-CONT; a zero reads as an allocation — never a row's value: EA) */
	if (a1 && a1->size == 2 && a1->offset + 2u <= OMCID_ME_DATA_MAX && unassigned_of(s->id) >= 0 && !iv_val(s->iv, 1, 2)) {
		set_be16(e.me.data + a1->offset, (u16)unassigned_of(s->id));   /*@ (the model's marker where it states one: W1444 UM) */
		if (e.unknown & omci_attr_bit(1)) {
			e.unknown &= (u16)~omci_attr_bit(1);
			e.unknown_bytes = (u16)(e.unknown_bytes - 2u);
		}
	}
	if (e.unknown && autom)
		return;   /* value unknown is presented on a device chosen by name alone */ /*@ D7 */
	for (u8 i = 0; w && i < lay->nattr; i++)
		if ((wrote & omci_attr_bit(lay->attrs[i].number)) && lay->attrs[i].offset + lay->attrs[i].size <= BND_DATA)
			memcpy(e.me.data + lay->attrs[i].offset, w + lay->attrs[i].offset, lay->attrs[i].size);
	e.run_cls = g_cl[k];                  /* (a QoS entity shown alone: shown_qos) */
	e.hidden = e.hidden || s->hid;
	e.run_id = s->carry ? s->eng : 0u;    /* (the engine queue a pointer to it is carried on) */
	(void)omcid_present_add(&e);
}

static void bind_plan(struct mib *mib)
{
	bool autom, ds_claimed = false;
	u32 np;
	if (!mib || !shown_collect())
		return;   /* THE DATA DOES NOT ENGAGE THE RULE: today's presentation, byte for byte */
	g_engaged = true;
	autom = !omcid_persona_consent_of(omcid_persona_get());   /*@ (W1443 PF: the one consent) */
	queue_dirs(mib);
	{   /* the engine's unassigned Alloc-ID: what its first T-CONT reads at the build, where that is an unassigned value */
		const struct me *t = mib_me_next(mib, 262, NULL);
		g_unassigned = t && !alloc_set((u16)eattr(t, 1)) ? (s32)eattr(t, 1) : -1;
	}
	/* T-CONTs: those the upload shows by ascending shown id, then those it withholds by ascending id, onto the plan's by ascending
	 * id from its first — a T-CONT IN USE on the OEM (its row states attribute 1) skipped: shown alone */
	for (u32 i = 1; i < g_nsh[0]; i++)
		for (u32 j = i; j > 0 && (g_sh[0][j - 1].hid > g_sh[0][j].hid ||
					  (g_sh[0][j - 1].hid == g_sh[0][j].hid && g_sh[0][j - 1].id > g_sh[0][j].id)); j--) {
			struct sh t = g_sh[0][j - 1];
			g_sh[0][j - 1] = g_sh[0][j];
			g_sh[0][j] = t;
		}
	np = plan_list(mib, 262, NULL, 0, NULL);
	for (u32 i = 0, p = 0; i < g_nsh[0] && p < np; i++) {
		if (g_sh[0][i].use)
			continue;
		if (omcid_present_bind(mib, 262, g_sh[0][i].id, g_pl[p].id, g_sh[0][i].iv) == 0) {
			g_sh[0][i].bound = true;
			g_sh[0][i].eng = g_pl[p].id;
		}
		p++;
	}
	/* per bound T-CONT: its scheduler, then its upstream queues */
	for (u32 t = 0; t < g_nsh[0]; t++)
		if (g_sh[0][t].bound)
			tcont_attach(mib, &g_sh[0][t]);
	/*@ downstream queues of the module's UNI — first those naming it; then (W1440 S4c, the coordinator's ruling on the household)
	 * the queues of ONE UNI id no instance holds — neither the module's MIB nor a row of the model in force (the household's
	 * 0x0000: its ONT's one PPTP is 0x0101) — onto the downstream queues of the module's UNI, where no shown queue names that UNI
	 * itself. That such queues are the UNI's is the model's INFERENCE (they name no instance) */
	for (u32 pass = 0; pass < 2u; pass++)
		for (u32 q = 0; q < g_nsh[1]; q++) {
			u32 uni = g_sh[1][q].rp >> 16, onto = uni;
			bool held = mib_me_find(mib, 11, (u16)uni) || mib_me_find(mib, 329, (u16)uni);
			if (g_sh[1][q].up || g_sh[1][q].bound || g_sh[1][q].carry)
				continue;
			if (pass == 0u && !held)
				continue;
			if (pass == 1u) {
				s32 mu = module_uni(mib);
				if (held || uni_stated((u16)uni) || mu < 0 || queues_of(false, (u32)mu, -1, g_qs) || ds_claimed)
					continue;
				onto = (u32)mu;
				ds_claimed = true;
			}
			owner_map(mib, false, uni, plan_list(mib, 277, ds_queue_of, onto, prio_key));
		}
	/* every shown QoS id with no plan partner: SHOWN ALONE */
	for (u32 k = 0; k < 3u; k++)
		for (u32 i = 0; i < g_nsh[k]; i++)
			alone_add(mib, k, &g_sh[k][i], autom, NULL, 0);
	omcid_present_seal(mib);
	/* a bound entity its row withholds from the upload (an OEM's not_uploaded): bound, addressed, never uploaded */
	for (u32 k = 0; k < 3u; k++)
		for (u32 i = 0; i < g_nsh[k]; i++) {
			struct me *me = g_sh[k][i].bound && g_sh[k][i].hid ? mib_me_find(mib, g_cl[k], g_sh[k][i].eng) : NULL;
			if (me)
				me->flags |= OMCI_ME_F_NO_UPLOAD;
		}
}

/*@ ==== THE DEFAULT ALLOCATION'S T-CONT (W1443 EA2; part HE: the Huawei firmwares set T-CONT 0x8000's Alloc-ID to the unit's ONU-ID
 * at EVERY MIB upload — the default allocation — and answer a Get from that MIB: unassigned before the first upload). A shown
 * T-CONT its row names among default_alloc_ids is IN USE (shown alone, as EA's). When the upload's snapshot is taken
 * (omcid_mib.c mib_copy_ex: at a MIB rebuild, or at the upload where the data sync is not 0) the snapshot carries the ONU-ID the
 * engine is ranged with (FIO_GTC_STATUS_GET's onu_id, the read the ANI-G response time already makes; unassigned where the read
 * fails or no ONU-ID is assigned, > 253) — _upload_begin lays it, _upload_end gives the image back — and the IMAGE a Get answers
 * takes it only when the OLT's MIB upload request arrives (_upload_seen, omcid_me_base.c): unassigned until the OLT's first
 * upload, the ONU-ID after it, as the OEM's. An OLT Set is kept in the image (EA) until the next upload writes it again, as the
 * OEM's does. No such row: no read */
void omcid_present_upload_begin(struct omci_ctx *ctx)
{
	u32 v = 0;
	bool any = false, ok;
	for (u32 t = 0; g_engaged && t < g_nsh[0] && !any; t++)
		any = g_sh[0][t].dal && !g_sh[0][t].bound;
	if (!any || !ctx)
		return;
	ok = omci_api_onu_id_get(ctx, &v) == 0 && v <= 253u;
	for (u32 t = 0; t < g_nsh[0]; t++) {
		struct sh *s = &g_sh[0][t];
		struct omcid_present_ent *e = s->dal && !s->bound ? omcid_present_find(262, s->id) : NULL;
		const struct me_attr *a1 = e ? attr_n(e->me.cls, 1) : NULL;
		s32 un = unassigned_of(s->id);
		if (!a1 || a1->size != 2 || a1->offset + 2u > OMCID_ME_DATA_MAX || (!ok && un < 0))
			continue;
		s->dal_keep = (u16)get_be16(e->me.data + a1->offset);   /* (the image as a Get reads it, given back at _upload_end) */
		s->dal_v = ok ? (u16)v : (u16)un;
		s->dal_snap = true;
		set_be16(e->me.data + a1->offset, s->dal_v);
	}
}

void omcid_present_upload_end(void)
{
	for (u32 t = 0; g_engaged && t < g_nsh[0]; t++) {
		struct sh *s = &g_sh[0][t];
		struct omcid_present_ent *e = s->dal && s->dal_snap && !s->bound ? omcid_present_find(262, s->id) : NULL;
		const struct me_attr *a1 = e ? attr_n(e->me.cls, 1) : NULL;
		if (a1 && a1->size == 2 && a1->offset + 2u <= OMCID_ME_DATA_MAX)
			set_be16(e->me.data + a1->offset, s->dal_keep);
	}
}

void omcid_present_upload_seen(void)
{
	for (u32 t = 0; g_engaged && t < g_nsh[0]; t++) {
		struct sh *s = &g_sh[0][t];
		struct omcid_present_ent *e = s->dal && s->dal_snap && !s->bound ? omcid_present_find(262, s->id) : NULL;
		const struct me_attr *a1 = e ? attr_n(e->me.cls, 1) : NULL;
		if (a1 && a1->size == 2 && a1->offset + 2u <= OMCID_ME_DATA_MAX)
			set_be16(e->me.data + a1->offset, s->dal_v);
	}
}

/*@ ==== THE OEM'S "NO ALLOC-ID" MARKER (W1444 UM; the R694 ruling): G.988 allows 0x00ff and 0xffff for an unassigned T-CONT, and
 * which one a firmware writes is a constant of that firmware (fgw6's recording uploads 0xffff, the engine holds 0x00ff). A model
 * states it on its T-CONT rows (`unassigned_alloc_id`, per mode as every row). While a shown T-CONT is unassigned — its attribute
 * 1 as the OLT would read it is 0x00ff or 0xffff — the upload and a Get read the marker instead: an engine instance's through
 * _marker_upload (omcid_mib.c me_image) and _marker_out (omcid_dispatch.c finish, after the egress), a T-CONT shown alone through
 * its image (alone_add, the default allocation's fallback). The moment the OLT sets an Alloc-ID the value is no longer unassigned
 * and the marker is gone; nothing reaches the engine or the driver. INFERENCE: an Alloc-ID the OLT writes back to unassigned
 * reads the marker again (the firmware's own value of an unassigned T-CONT). Not "in use": a stated attribute 1 is (EA), and the
 * compiler refuses both on one row */
static s32 marker_of(u16 id)
{
	u32 nr = omcid_persona_inst_nrows();
	for (u32 i = 0; i < nr; i++) {
		const struct omcid_inst_row *r = omcid_persona_shown_row(i, NULL);
		for (u16 j = 0; r && r->cls == 262 && j < r->nids; j++)
			if (r->ids[j] == id)
				return r->has_unalloc ? (s32)r->unalloc : -1;   /* (the first row in force giving the id, as THE RULE reads it) */
	}
	return -1;
}

static s32 unassigned_of(u16 id)
{
	s32 m = marker_of(id);
	return m >= 0 ? m : g_unassigned;
}

void omcid_present_marker_upload(const struct mib *mib, const struct me *me, u8 *data)
{
	const struct me_attr *a1 = me && me->class_id == 262 && me->cls ? attr_n(me->cls, 1) : NULL;
	s32 m;
	(void)mib;
	if (!a1 || a1->size != 2 || a1->offset + 2u > OMCID_ME_DATA_MAX || alloc_set((u16)get_be16(data + a1->offset)))
		return;
	if ((m = marker_of(omcid_present_shown_id(262, me->instance))) >= 0)
		set_be16(data + a1->offset, (u16)m);
}

void omcid_present_marker_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r)
{
	const struct me_class *k = mib && m && m->class_id == 262 && m->action == OMCI_ACT_GET ? mib_class_lookup(mib, 262) : NULL;
	u32 cur = m && m->extended ? 7u : 3u;
	s32 mk;
	u16 mask;
	if (!k || r->clen <= cur || (r->content[0] != OMCI_MR_OK && r->content[0] != OMCI_MR_ATTR_FAILED))
		return;
	mask = (u16)get_be16(r->content + 1);
	if (!(mask & omci_attr_bit(1)) || cur + 2u > r->clen || alloc_set((u16)get_be16(r->content + cur)) ||
	    (mk = marker_of(m->instance)) < 0)
		return;   /* (attribute 1 is the first value of the answer) */
	set_be16(r->content + cur, (u16)mk);
}

/*@ ==== BIND ON FIRST USE (W1443 BF; design §2.5 "MORE T-CONTs", D5) — past the plan's T-CONTs the start-up binding above leaves
 * the later shown T-CONTs SHOWN ALONE. When the OLT first USES one — its Alloc-ID Set to a value that is not unassigned, or a
 * GEM port network CTP Create naming it or one of its upstream queues — it is bound, before the request runs, onto a plan T-CONT
 * no shown T-CONT is USING: first one no shown T-CONT is bound on, else the first whose bound partner the OLT does not use
 * (USED: its engine Alloc-ID not unassigned, or a CTP of the MIB names it or one of its queues). The partner given up and its
 * scheduler and queues become SHOWN ALONE (their written values kept in their images); the T-CONT's own scheduler and queues
 * bind with it by the rule above. A release needs no step: a plan T-CONT the OLT unassigns and nothing names is free again.
 * No free plan T-CONT: the request is REFUSED — the resource refusal (omcid_persona.h THE RESOURCE REFUSAL: its cause marked,
 * never answered done under a strict persona or the default policy) — and RECORDED (`refused`, not_run). THE REPLAY: what the
 * OLT wrote to the newly bound entities while they were shown alone (each image's written attributes, the record's
 * `shown_only` line) is applied to the engine entities through their class's Set, one request an entity — T-CONT, scheduler,
 * then queues; an image keeps each attribute's LAST value, not the order of the writes. The models whose shown T-CONTs fit
 * the plan never reach here: nothing of them is shown alone but an in-use T-CONT, which never binds */
static bool alloc_set(u16 v) { return v != 0x00ffu && v != 0xffffu; }

static bool tcont_used(struct mib *mib, u16 eng)
{
	const struct me *t = mib_me_find(mib, 262, eng);
	const struct omcid_present_bnd *b = by_run(262, eng);
	const struct me_attr *a1 = t ? attr_n(t->cls, 1) : NULL;
	bool wrote = b && a1 && a1->size == 2 && a1->offset + 2u <= BND_DATA && (b->wrote & omci_attr_bit(1));
	/* (the Alloc-ID the OLT was last answered done for — what it believes, even where the engine refused it — else the engine's) */
	if (wrote ? alloc_set((u16)get_be16(b->w + a1->offset)) : t && alloc_set((u16)eattr(t, 1)))
		return true;
	for (const struct me *c = mib_me_next(mib, 268, NULL); c; c = mib_me_next(mib, 268, c)) {
		const struct me *q = mib_me_find(mib, 277, (u16)eattr(c, 4));
		if (eattr(c, 2) == eng || eattr(c, 4) == eng || (q && us_queue_of(q, eng)))
			return true;
	}
	return false;
}

/* the written attributes of a shown-alone entity (its record line `shown_only`), and the line dropped (dropit) */
static u16 shown_wrote(u16 cls, u16 inst, bool dropit)
{
	for (u32 i = 0; i < g_nnr; i++)
		if (g_nr[i].cls == cls && g_nr[i].inst == inst && g_nr[i].why == NR_SHOWN) {
			u16 a = g_nr[i].attrs;
			if (dropit)
				g_nr[i] = g_nr[--g_nnr];
			return a;
		}
	return 0;
}

/* the presentation table into class, then instance order (the upload's walk and the iterator read it so) */
static void tab_order(void)
{
	for (u32 i = 1; i < g_n; i++)
		for (u32 j = i; j > 0 && (ent(j - 1)->me.class_id > ent(j)->me.class_id ||
					  (ent(j - 1)->me.class_id == ent(j)->me.class_id && ent(j - 1)->me.instance > ent(j)->me.instance));
		     j--) {
			struct omcid_present_ent t = *ent(j - 1);
			*ent(j - 1) = *ent(j);
			*ent(j) = t;
		}
}

/* the g_sh entities that hang on shown T-CONT tc (itself, its schedulers, its upstream queues): k, index */
static bool of_tcont(u32 k, const struct sh *s, u16 tc)
{
	return k == 0u ? s->id == tc : k == 2u ? s->a == tc : s->up && (u16)(s->rp >> 16) == tc;
}

/* the engine instance of class k the plan T-CONT eng carries: itself, its schedulers, its upstream queues */
static bool on_plan(u32 k, const struct me *me, u16 eng)
{
	return k == 0u ? me->instance == eng : k == 2u ? eattr(me, 1) == eng : us_queue_of(me, eng);
}

/* a SET of class cls on engine instance me carrying the attributes of mask from image data (the OLT's values: pointers converted
 * in) — through the class's own Set, as an OLT request would run there -> its result */
static u8 replay_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask, const u8 *data)
{
	me_action_fn h = me->cls ? me->cls->actions[OMCI_ACT_SET] : NULL;
	struct pctx c = { mib, tm_presented_1(mib), me->class_id, me->instance };
	u8 buf[OMCI_EXT_CONTENT_MAX];
	struct omci_msg m;
	struct omci_rsp r;
	struct omci_ctx *prev = mib->ctx;
	u32 cur = 2;
	u16 sent = 0;
	enum omci_result hr;
	if (!h)
		return (u8)OMCI_MR_NOT_SUPPORTED;
	for (u8 i = 0; i < me->cls->nattr; i++) {
		const struct me_attr *a = &me->cls->attrs[i];
		if (!(mask & omci_attr_bit(a->number)) || cur + a->size > 2u + 30u || a->offset + a->size > OMCID_ME_DATA_MAX)
			continue;   /* (one baseline Set: 30 value bytes) */
		memcpy(buf + cur, data + a->offset, a->size);
		ptr_conv(&c, me->class_id, a->number, a->size, (me->instance & 0x8000u) != 0, -1, buf + cur, true);
		sent |= omci_attr_bit(a->number);
		cur += a->size;
	}
	if (!sent)
		return (u8)OMCI_MR_OK;
	set_be16(buf, sent);
	memset(&m, 0, sizeof m);
	m.dev_id = 0x0a;
	m.class_id = me->class_id;
	m.instance = me->instance;
	m.action = OMCI_ACT_SET;
	m.mt = OMCI_ACT_SET;
	m.content = buf;
	m.content_len = (u16)cur;
	omci_rsp_start(&r, &m);
	mib_lock(mib);
	if (ctx)
		mib->ctx = ctx;
	hr = h(ctx, mib, me, &m, &r);
	mib->ctx = prev;
	mib_unlock(mib);
	return r.clen ? r.content[0] : (u8)hr;
}

#define FU_MAX 64u
static struct { u32 k; u16 id, wrote; u8 data[OMCID_ME_DATA_MAX]; } g_fu[FU_MAX];

/* shown T-CONT t (g_sh[0] index) onto a free plan T-CONT: 0, or -1 none free */
static int first_bind(struct omci_ctx *ctx, struct mib *mib, struct sh *tc)
{
	bool autom = !omcid_persona_consent_of(omcid_persona_get());   /*@ (W1443 PF: the one consent) */
	u32 np = plan_list(mib, 262, NULL, 0, NULL), nfu = 0;
	s32 pick = -1;
	struct sh *old = NULL;
	for (u32 pass = 0; pass < 2u && pick < 0; pass++)
		for (u32 p = 0; p < np && pick < 0; p++) {
			const struct omcid_present_bnd *b = by_run(262, g_pl[p].id);
			if ((pass == 0u) != !b || tcont_used(mib, g_pl[p].id))
				continue;
			pick = (s32)p;
			for (u32 t = 0; b && t < g_nsh[0] && !old; t++)
				if (g_sh[0][t].bound && g_sh[0][t].id == b->shown)
					old = &g_sh[0][t];
		}
	if (pick < 0)
		return -1;
	tc->eng = g_pl[pick].id;
	/* the partner given up: its entities and the plan's leave the binding, shown alone with what the OLT wrote */
	for (u32 k = 0; k < 3u; k++)
		for (struct me *me = mib_me_next(mib, g_cl[k], NULL); me; me = mib_me_next(mib, g_cl[k], me)) {
			struct omcid_present_bnd *b;
			if (!on_plan(k, me, tc->eng))
				continue;
			if ((b = by_run(g_cl[k], me->instance)) != NULL) {
				struct omcid_present_bnd keep = *b;
				for (u32 i = 0; i < g_nsh[k]; i++) {
					struct sh *s = &g_sh[k][i];
					if (!s->bound || s->id != keep.shown)
						continue;
					if (s->hid)
						me->flags &= ~OMCI_ME_F_NO_UPLOAD;   /* (bound and withheld: its mark was ours) */
					s->bound = s->carry = false;
					s->eng = 0;
					*b = *bnd(--g_nb);   /* (the binding leaves) */
					alone_add(mib, k, s, autom, keep.w, keep.wrote);
					break;
				}
			}
			if (!(me->flags & OMCI_ME_F_NO_UPLOAD))
				me->flags |= OMCID_ME_F_PRESENT_INTERNAL | OMCI_ME_F_NO_UPLOAD;
		}
	/* the given-up partner's queues carried on the plan's (shown alone, run_id): carried nowhere now */
	for (u32 q = 0; old && q < g_nsh[1]; q++) {
		struct sh *s = &g_sh[1][q];
		struct omcid_present_ent *e;
		if (s->carry && of_tcont(1, s, old->id) && (e = omcid_present_find(277, s->id)) != NULL) {
			s->carry = false;
			s->eng = 0;
			e->run_id = 0;
		}
	}
	/* the T-CONT's own entities: their shown-alone entries leave (their images and writes kept for the replay) */
	for (u32 k = 0; k < 3u; k++)
		for (u32 i = 0; i < g_nsh[k]; i++) {
			struct sh *s = &g_sh[k][i];
			struct omcid_present_ent *e;
			if (!of_tcont(k, s, tc->id) || s->bound)
				continue;
			s->carry = false;
			if ((e = omcid_present_find(g_cl[k], s->id)) != NULL && e->run_cls == g_cl[k]) {
				if (nfu < FU_MAX) {
					g_fu[nfu].k = k;
					g_fu[nfu].id = s->id;
					g_fu[nfu].wrote = shown_wrote(g_cl[k], s->id, false);
					memcpy(g_fu[nfu++].data, e->me.data, OMCID_ME_DATA_MAX);
				}
				omcid_present_drop(g_cl[k], s->id);
			}
		}
	if (omcid_present_bind(mib, 262, tc->id, tc->eng, tc->iv) == 0)
		tc->bound = true;
	if (tc->bound)
		tcont_attach(mib, tc);
	for (u32 k = 0; k < 3u; k++)
		for (u32 i = 0; i < g_nsh[k]; i++)
			if (of_tcont(k, &g_sh[k][i], tc->id) && !g_sh[k][i].bound)
				alone_add(mib, k, &g_sh[k][i], autom, NULL, 0);
	omcid_present_seal(mib);
	for (u32 k = 0; k < 3u; k++)
		for (u32 i = 0; i < g_nsh[k]; i++) {
			struct me *me = of_tcont(k, &g_sh[k][i], tc->id) && g_sh[k][i].bound && g_sh[k][i].hid ?
					mib_me_find(mib, g_cl[k], g_sh[k][i].eng) : NULL;
			if (me)
				me->flags |= OMCI_ME_F_NO_UPLOAD;
		}
	tab_order();
	/* THE REPLAY: the OLT's writes to the entities while shown alone, onto the engine's, in the order T-CONT, scheduler, queues */
	for (u32 o = 0; o < 3u; o++)
		for (u32 f = 0; f < nfu; f++) {
			static const u32 ORDER[3] = { 0, 2, 1 };   /* (T-CONT, scheduler, queues) */
			struct omcid_present_bnd *b = g_fu[f].k == ORDER[o] ? by_shown(g_cl[g_fu[f].k], g_fu[f].id) : NULL;
			struct me *me = b ? mib_me_find(mib, b->cls, b->engine) : NULL;
			u8 res;
			if (!me || !g_fu[f].wrote)
				continue;
			res = replay_set(ctx, mib, me, g_fu[f].wrote, g_fu[f].data);
			(void)shown_wrote(b->cls, b->shown, true);
			if (res != OMCI_MR_OK) {
				g_refused++;
				nr_note(b->cls, b->shown, g_fu[f].wrote, NR_REFUSED);
			} else if (g_fu[f].wrote & stored_only(b->cls)) {
				nr_note(b->cls, b->shown, g_fu[f].wrote & stored_only(b->cls), NR_STORED);   /* (as a bound Set's) */
			}
			for (u8 i = 0; i < me->cls->nattr; i++) {   /* (the OLT reads back what it wrote, as for a bound entity's Set) */
				const struct me_attr *a = &me->cls->attrs[i];
				if ((g_fu[f].wrote & omci_attr_bit(a->number)) && a->offset + a->size <= BND_DATA) {
					memcpy(b->w + a->offset, g_fu[f].data + a->offset, a->size);
					b->wrote |= omci_attr_bit(a->number);
				}
			}
		}
	return tc->bound ? 0 : -1;
}

/* the shown T-CONT a request USES that is shown alone (never one in use on the OEM), else NULL */
static struct sh *first_target(struct mib *mib, const struct omci_msg *m, u16 *attrs)
{
	u16 t = 0;
	bool have = false;
	if (m->class_id == 262 && m->action == OMCI_ACT_SET && m->content_len >= 4 && (get_be16(m->content) & 0x8000u) &&
	    alloc_set((u16)get_be16(m->content + 2))) {
		t = m->instance;
		have = true;
		*attrs = omci_attr_bit(1);
	} else if (m->class_id == 268 && m->action == OMCI_ACT_CREATE) {
		const struct me_class *k = mib_class_lookup(mib, 268);
		u16 mask = k ? dp_sbc_layout(k) : 0, v2 = 0, v4 = 0;
		bool h2 = false, h4 = false;
		u32 cur = 0;
		for (u8 i = 0; k && i < k->nattr; i++) {
			const struct me_attr *a = &k->attrs[i];
			if (!(mask & omci_attr_bit(a->number)))
				continue;
			if (cur + a->size > m->content_len)
				break;
			if (a->number == 2 && a->size == 2) {
				v2 = (u16)get_be16(m->content + cur);
				h2 = true;
			} else if (a->number == 4 && a->size == 2) {
				v4 = (u16)get_be16(m->content + cur);
				h4 = true;
			}
			cur += a->size;
		}
		for (u32 i = 0; h2 && i < g_nsh[0] && !have; i++)
			if (g_sh[0][i].id == v2 && !g_sh[0][i].bound && !g_sh[0][i].use) {
				t = v2;
				have = true;
				*attrs = omci_attr_bit(2);
			}
		for (u32 q = 0; h4 && !have && q < g_nsh[1]; q++)
			if (g_sh[1][q].id == v4 && g_sh[1][q].up) {
				t = (u16)(g_sh[1][q].rp >> 16);
				have = true;
				*attrs = omci_attr_bit(4);
			}
	}
	for (u32 i = 0; have && i < g_nsh[0]; i++)
		if (g_sh[0][i].id == t)
			return !g_sh[0][i].bound && !g_sh[0][i].use ? &g_sh[0][i] : NULL;
	return NULL;
}

u8 omcid_present_first_use(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m)
{
	struct sh *tc;
	u16 attrs = 0;
	if (!g_engaged || !mib || !(tc = first_target(mib, m, &attrs)))
		return (u8)OMCI_MR_OK;
	if (first_bind(ctx, mib, tc) == 0)
		return (u8)OMCI_MR_OK;
	nr_note(m->class_id, m->instance, attrs, NR_REFUSED);   /* (no free plan T-CONT: configured, never run) */
	omcid_resource_mark(OMCID_RES_DRIVER);
	return (u8)OMCI_MR_PROC_ERR;
}

/*@ persona.json presented[] (STATUS_SCHEMA.md §24.1): a bound entity's row — its shown id, and BOTH ids a human reads (W1440 D12):
 * `engine` the module's instance, `hw` the hardware index the engine programs from it (omcid_api_qos.c / omcid_api_gem.c: a
 * queue's egress queue index, a scheduler's index and a T-CONT's egress port are the engine id's low byte) */
static void bound_render(const struct omcid_rb_ops *rb)
{
	u16 cls, shown, engine;
	for (u32 i = 0; omcid_present_bound_at(i, &cls, &shown, &engine); i++) {   /* (the one reader of the binding as built) */
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", cls);
		rb->u32(rb->u, "instance", shown);
		rb->str(rb->u, "kind", "bound");
		rb->boolean(rb->u, "uploaded", true);
		rb->u32(rb->u, "value_unknown", 0);
		rb->u32(rb->u, "engine", engine);
		rb->u32(rb->u, "hw", engine & 0xffu);
		rb->table_close(rb->u);
	}
}

/*@ THE RECORD "configured, not run as asked" (above), as the members `not_run` [{class, instance, attrs: [n…], why}] and
 * `not_run_more` (the entries past its bound) — always present (STATUS_SCHEMA rule 3), empty while no binding is in force and the
 * engine carried nothing (W1439 part FHB: omcid_present_not_run_carried below) */
void omcid_present_not_run_render(const struct omcid_rb_ops *rb)
{
	rb->array_open(rb->u, "not_run");
	for (u32 i = 0; i < g_nnr; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", g_nr[i].cls);
		rb->u32(rb->u, "instance", g_nr[i].inst);
		rb->array_open(rb->u, "attrs");
		for (u8 n = 1; n <= 16; n++)
			if (g_nr[i].attrs & omci_attr_bit(n))
				rb->u32(rb->u, NULL, n);
		rb->array_close(rb->u);
		rb->str(rb->u, "why", g_nr_why[g_nr[i].why]);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->u32(rb->u, "not_run_more", g_nr_over);
}

/* THE ENGINE'S OWN CARRIES go into the one list too, with or without a binding (omcid_me_datapath.c: a GEM port
 * network CTP whose upstream queue the module neither holds nor shows runs on its T-CONT's first queue; a GEM interworking TP whose
 * option stock2 has no arm for runs as a TP of no option's walk), why `carried` */ /*@ W1439 part FHB */
void omcid_present_not_run_carried(u16 cls, u16 inst, u16 attrs) { nr_note(cls, inst, attrs, NR_CARRIED); }

/* v is the id ptr_in sent a pointer to (nowhere: a QoS entity shown alone that nothing carries, an engine-internal
 * id) — the engine's carry rules leave such a pointer to the refusal it was sent there for. The id is the same while the MIB holds
 * the same instances of cls (nowhere: the highest id nothing holds); an OLT naming that very id under a binding meets the refusal
 * too */ /*@ W1439 part FHB */
bool omcid_present_nowhere(struct mib *mib, u16 cls, u16 v)
{
	return g_nb && mib && presented_class(cls) && v == nowhere(mib, cls);
}

/* the binding as built (omcid_mibdump's `bind` lines, the gate's comparison with mibdump_rows.py's rule): BOUND entry i -> false
 * past the last */
bool omcid_present_bound_at(u32 i, u16 *cls, u16 *shown, u16 *engine)
{
	if (i >= g_nb)
		return false;
	*cls = bnd(i)->cls;
	*shown = bnd(i)->shown;
	*engine = bnd(i)->engine;
	return true;
}

/* the Service Map's both ids (omcid_place.c): the OLT's id of an engine instance of a bound class, -1 = it is not bound */
s32 omcid_present_olt_id(u16 cls, u16 engine)
{
	const struct omcid_present_bnd *e = g_nb ? by_run(cls, engine) : NULL;
	return e ? (s32)e->shown : -1;
}

static void take_note(const struct omcid_present_ent *e, u16 mask)
{
	if (e && e->kind == OMCID_PRESENT_SHOWN && e->run_cls == e->me.class_id && g_nb)
		nr_note(e->me.class_id, e->me.instance, mask, NR_SHOWN);
}
