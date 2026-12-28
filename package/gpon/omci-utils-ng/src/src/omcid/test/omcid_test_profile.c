/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_profile.c — TASKS #734 (W1189, the identity redesign): PROFILE_FIELDS and the version-2 `persona` document
 * (omcid_profile.h; ../common/profile_fields.h). Every test is named t_persona_profile_*: OMCID_TEST_ONLY=t_persona runs them
 * with the persona tests (make test-omcid-persona), and every check says "persona profile" (the mutants' group, cli_mutants.py).
 *
 *   t_persona_profile_fields     the table itself: unique ids, the closed class / kind words, one home one field, the value rows
 *                                and their order, what is never exported — and the two interface headers compile beside it
 *   t_persona_profile_devices    ONE DOCUMENT PER SHIPPED DEVICE: every presented row's `from` against a hand table, the values
 *                                the configuration holds, the shape, accept, the Dying Gasp rule, the facts and their reasons
 *   t_persona_profile_stacks     ONE DOCUMENT PER STACK-ONLY IDENTITY (a serial of each maker, an identity no device names),
 *                                and one with neither: the same hand table
 *   t_persona_profile_notjones   the tester's configuration (PTIN / GR241AG / an ONT version, gpon.onu.persona fgw6): base fgw6,
 *                                two changes
 *   t_persona_profile_builds     W1462 FV2 THE BUILD RULE on the G-010G-R (one device, two build variants): the identity's base
 *                                presents the variant of the owner's software version, the default build without one or for a
 *                                version no build names (said: persona.base.build held false), and a device the owner names is
 *                                exactly that device (no rule)
 *   t_persona_profile_changes    a change's four states, the shape's sources and the options each does not read
 *   t_persona_profile_keys       the keys: stable, equal for equal profiles whoever chose them, moved by a model value (both),
 *                                by a label value (key alone); one pinned value (the host and the unit give the same key)
 *   t_persona_profile_classes_fact  the `classes` fact counts and lists CLASSES: a class's entries (per mode / release) once,
 *                                whatever the split (W1372, W1334 §5.4.1)
 *   t_persona_profile_rulings    W1334 §5.5's four rulings and its open point, each on the case that shows it (W1372)
 *   t_persona_profile_facts_tie  facts[].applied is the accessors' own rule: each pure rule of omcid_persona_fact_why against
 *                                the accessor the answer paths call, on every shipped device x stack
 *   t_persona_docs_size_omcid / _persona / _owner   each status document at its worst reachable state, over every shipped
 *                                device, in the writer's worst bytes, within its bound (W1408, W1419 P1); t_persona_docs_publish
 *                                the writer's rule (one over its bound never keeps another from its write)
 */
#include "omcid_test.h"
#include "omcid_config.h"
#include "omcid_profile.h"
#include "omcid_persona.h"
#include "omcid_present.h"   /*@ W1440 S3: the fullest fixture's shown-only instance */
#include "omcid_oltreq.h"    /*@ W1462 FV2: the pretence record the build rule reads */
#include "omcid_library.h"
#include "omcid_olt.h"      /* the kept OLT, the modes */ /*@ W1344 */
#include "omcid_rbjson.h"
#include "omcid_ubusapi.h"   /* the facts the daemon document ends with */ /*@ W1408 */
#include "../common/omng_status.h"
#include "../common/profile_fields.h"
#include "../common/omng_prof_rows.h"
#include "../common/gpon_keys.h"      /* GK_PCELL_ITEM_MAX, the custom profile's item bound */ /*@ W1334 §5.6 */
#include "json/json.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>   /* getenv: OMCID_TEST_PROFILE_DUMP */
#include <errno.h>    /* the fixtures' local profile reader */
#include <sys/stat.h> /* mkdir: the status-json fixtures */

static bool word_in(const char *w, const char *const *set)
{
	for (; w && *set; set++)
		if (str_eq(w, *set))
			return true;
	return false;
}

/*@ a PROFILE_POLICY row of that name (W1334 §5.6, part O3: a setting the custom profile's `list policy` states) */
static bool policy_named(const char *id)
{
	for (u32 r = 0; id && r < PP__N; r++)
		if (str_eq(PROFILE_POLICY[r].name, id))
			return true;
	return false;
}

static void t_persona_profile_fields(void)
{
	static const char *const CLASSES[] = { "label", "model", "family", "change", "router-advice", "delivery", "credential",
					       "hardware", NULL };
	static const char *const KINDS[] = { "value", "shape", "fact", "meta", NULL };
	static const char *const NEVER[] = { "delivery", "credential", "hardware", NULL };
	/*@ W1189 §1.5: the rows of kind value, in table order — W1382 (W1334 §5.5): THE CELL LOOP's rows, the cells no option sets
	 * (257.3, 7.I.2-6) after the ten r683 presented (W1334 part O9c: persona.json carries them as cells[] rows) */
	static const char *const VALUES[] = { "vendor_id", "equipment_id", "ont_version", "sw_version_0", "sw_version_1", "omcc",
					      "tm_option", "ident_pad", "card_identity", "iop_mask", "product_code", "sw_committed_0",
					      "sw_active_0", "sw_valid_0", "sw_product_0", "sw_hash_0", "sw_committed_1", "sw_active_1",
					      "sw_valid_1", "sw_product_1", "sw_hash_1" };
	bool words = true, uniq = true, home = true, exported = true, text = true;
	u32 nv = 0, nlabel = 0, ndel = 0, ncred = 0;
	bool order = true;
	for (u32 i = 0; i < PROFILE_FIELDS_N; i++) {
		const struct profile_field *f = &PROFILE_FIELDS[i];
		words = words && word_in(f->pclass, CLASSES) && word_in(f->kind, KINDS);
		text = text && f->id && f->id[0] && f->module && f->module[0];
		for (u32 k = 0; k < i; k++) {
			uniq = uniq && !str_eq(PROFILE_FIELDS[k].id, f->id);
			home = home && !(f->uci && PROFILE_FIELDS[k].uci && str_eq(PROFILE_FIELDS[k].uci, f->uci));
		}
		/* never in a profile <=> never exported, never a device / stack field, never a document value */
		if (word_in(f->pclass, NEVER))
			exported = exported && !f->exported && !f->lib_device && !f->lib_stack && str_eq(f->kind, "meta");
		else
			exported = exported && f->exported;
		if (str_eq(f->kind, "value")) {
			order = order && nv < ARRAY_LEN(VALUES) && str_eq(f->id, VALUES[nv]) &&
				(f->uci || f->cell || f->form || policy_named(f->id)) &&
				(str_eq(f->pclass, "label") || str_eq(f->pclass, "model")) && omcid_prof_row(f->id) == (int)nv;
			nv++;
		}
		nlabel += str_eq(f->pclass, "label");
		ndel += str_eq(f->pclass, "delivery");
		ncred += str_eq(f->pclass, "credential");
	}
	expect(words && text, "persona profile fields: every row has an id, a class and a kind of the closed lists, and the "
	       "module's own value");
	expect(uniq, "persona profile fields: no id twice");
	expect(home, "persona profile fields: one home, one field (no option is the home of two rows)");
	expect(exported, "persona profile fields: delivery / credential / hardware rows are never exported and never a library "
	       "field; every other row is exported");
	expect(order && nv == ARRAY_LEN(VALUES) && nv <= OMCID_PROF_ROWS && !omcid_prof_row_field(nv),
	       "persona profile fields: the value rows are THE CELL LOOP's rows the document presents, in its order (each with "
	       "an option, a cell, the form of the model's member — the padding, the model's alone since W1334 §5.6 — or a row of "
	       "the policy the custom profile's `list policy` states: the card identity, the IOP mask)");
	expect(nlabel == 5 && ndel == 4 && ncred == 5, "persona profile fields: 5 label rows, 4 delivery rows, 5 credential rows");
	expect(profile_field_find("omcc") && str_eq(profile_field_find("omcc")->uci, "gpon.onu.omcc_version") &&
	       !profile_field_find("nope") && !profile_field_find(NULL), "persona profile fields: a row is found by its id");
	/*@ the row grammar's interface (../common/omng_prof_rows.h; its code is package C1's): the shapes the packages share. 20 bytes
	 * since W1334 O1 (a policy row's `pick` and the value `num` of a num: form): ten bytes, three halfwords, one word */
	expect(OMNG_PROW_MAX == 32u && OMNG_PACT__N == 8 && OMNG_PROW_SWITCH == 4 && OMNG_PA_PRESENT == 3 &&
	       sizeof(struct omng_prow) <= 20u, "persona profile fields: the row grammar's kinds, actions and row size");
}
OMCID_UTEST(t_persona_profile_fields);

/*@ W1334 §5.5 "The fact kinds" (W1410, part O3): PROFILE_FACTS is THE VOCABULARY's one home — one row per kind in the enum's
 * order, the row index IS the kind (omcid_persona.h asserts the count). Each OMCID_PF_* names ITS row: the document's word for it
 * and whether a switch of the custom profile may name it (a model's plain field: no switch) — pinned here kind by kind, so two
 * rows swapped in the table fail (port_scoping/a4_specs/W1334_parts/O3.md: the in-place mutant) */
static void t_persona_fact_kinds(void)
{
	static const struct { u8 kind; const char *word; bool sw; } K[] = {
		{ OMCID_PF_POLICY, "policy", true }, { OMCID_PF_KNOWN, "known_classes", true },
		{ OMCID_PF_ABSENT, "absent_classes", true }, { OMCID_PF_SUCCESS, "success_classes", true },
		{ OMCID_PF_REFUSALS, "refusals", true }, { OMCID_PF_FIXED, "fixed_answers", true },
		{ OMCID_PF_CLASSES, "classes", true }, { OMCID_PF_EXT_LEN, "ext_lengths", true },
		{ OMCID_PF_SINK, "sink_classes", false }, { OMCID_PF_ROUTER, "router_point", false },
		{ OMCID_PF_SWIMG, "sw_images", false }, { OMCID_PF_READINGS, "test_readings", false },
		{ OMCID_PF_ME_TYPES, "me_types", false }, { OMCID_PF_INSTANCES, "instances", true },
	};
	u32 named = 0, sw = 0, parsed = 0;
	expect(ARRAY_LEN(K) == OMCID_PF__N && PROFILE_FACTS_N == OMCID_PF__N,
	       "persona fact kinds: one row of PROFILE_FACTS per kind of the resolver (OMCID_PF__N)");
	for (u32 i = 0; i < ARRAY_LEN(K); i++) {
		struct omng_prow r;
		char item[48];
		bool ok;
		named += K[i].kind == i && str_eq(PROFILE_FACTS[K[i].kind].kind, K[i].word) &&
			 str_eq(omcid_persona_fact_name(K[i].kind), K[i].word);
		sw += PROFILE_FACTS[K[i].kind].sw == K[i].sw && (PROFILE_FACTS[K[i].kind].name != NULL) == K[i].sw;
		snprintf(item, sizeof item, "+family.%s", K[i].word);
		ok = omng_prow_parse(OMNG_PROW_SWITCH, item, &r, NULL, 0);
		parsed += ok == K[i].sw && (!ok || (r.pick == OMNG_SW_KIND && r.word == K[i].kind));
	}
	expect(named == OMCID_PF__N, "persona fact kinds: each OMCID_PF_* names its row — the row at the kind's index carries its "
	       "word, the document's facts[].kind");
	expect(sw == OMCID_PF__N, "persona fact kinds: a switch may name exactly the kinds a statement's evidence decides; a "
	       "model's plain field (sinks, router point, ME 7 picture, test readings, ME types) is no switch and names no text");
	expect(parsed == OMCID_PF__N, "persona fact kinds: +LAYER.KIND parses to the kind itself (the row index), and a plain "
	       "field's word is refused");
}
OMCID_UTEST(t_persona_fact_kinds);

/* ------------------------------------------------------------------------------------------- a document of a configuration */
struct tkv { const char *k, *v; };
static const struct tkv *g_uci, *g_env;
static long t_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct tkv *p = g_uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int t_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user;
	for (const struct tkv *p = g_env; p && p->k; p++)
		if (str_eq(p->k, name)) {
			strlcpy(out, p->v, cap);
			return 0;
		}
	return -16;
}
static bool t_file(void *user, const char *path)
{
	(void)user;
	return str_eq(path, "/etc/mibs/data_1g_8q_us1280_ds512.ini") || str_eq(path, "/etc/mibs/data_1v_8q.ini") ||
	       str_eq(path, "/etc/mibs/custom.ini");
}

static struct omcid_cfg g_c;
static struct omcid_opts g_o;
/*@ (the test renders any persona and owner document the product may write — W1334 part O2: a custom profile's cells grew it past
 * 32 KiB; W1419 P1: the two members side by side, each within its own bound) */
static char g_doc[OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX];
static u32 g_doc_len;
static struct jv g_p, g_ow;   /* the `persona` and the `owner` member of the last document */

/* resolve the configuration, parse its words as the daemon does, render the `persona` and the `owner` member (the daemon's own
 * renderers: persona.json's and owner.json's) */
static bool prof_doc(const struct tkv *uci, const struct tkv *env)
{
	struct omcid_cfg_io io = { NULL, t_uci, t_env, t_file, NULL, 0 };
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	struct omcid_rbjson j;
	strbuf sb;
	g_uci = uci;
	g_env = env;
	g_p = g_ow = (struct jv){ NULL, 0 };
	omcid_cfg_resolve(&g_c, 0, &io);
	argv[0] = (char *)"omcid";
	for (int i = 0; i < g_c.argc; i++)
		argv[i + 1] = (char *)g_c.argv[i];
	if (omcid_opts_parse(&g_o, g_c.argc + 1, argv, NULL))
		return false;
	sb_init(&sb, g_doc, sizeof g_doc);
	sb_putc(&sb, '{');
	{
		const struct omcid_rb_ops *rb = omcid_rbjson_init(&j, &sb, false);
		omcid_profile_render(rb, &g_c, &g_o);
		omcid_profile_owner_render(rb, &g_c, &g_o);
	}
	sb_putc(&sb, '}');
	g_doc_len = (u32)sb.len;
	if (getenv("OMCID_TEST_PROFILE_DUMP"))
		SAY("  PDOC%s %.*s\n", sb.overflow ? " (overflow)" : "", (int)sb.len, g_doc);
	return !sb.overflow && jv_get(jv_at(g_doc, g_doc + sb.len), "persona", &g_p) &&
	       jv_get(jv_at(g_doc, g_doc + sb.len), "owner", &g_ow);
}

/* a member of the last document's `persona` (js) or `owner` (jo) as text ("" = absent; "null" = null; a string unquoted; a
 * number / bool as written) */
static const char *js_in(struct jv root, const char *path)
{
	static char buf[8][200];
	static u32 at;
	char *o = buf[at++ % 8u];
	struct jv v;
	o[0] = 0;
	if (!jv_get(root, path, &v))
		return o;
	if (jv_is(v, '"')) {
		if (!jv_str(v, o, 200))
			o[0] = 0;
	} else {
		u32 n = v.n < 199u ? v.n : 199u;
		memcpy(o, v.p, n);
		o[n] = 0;
	}
	return o;
}
static const char *js(const char *path) { return js_in(g_p, path); }
static const char *jo(const char *path) { return js_in(g_ow, path); }
static bool jeq(const char *path, const char *want) { return str_eq(js(path), want); }
static bool oeq(const char *path, const char *want) { return str_eq(jo(path), want); }
static u32 jcount(const char *path)
{
	struct jv v;
	return jv_get(g_p, path, &v) && jv_is(v, '[') ? jv_count(v) : 0xffffffffu;
}
static u32 ocount(const char *path)
{
	struct jv v;
	return jv_get(g_ow, path, &v) && jv_is(v, '[') ? jv_count(v) : 0xffffffffu;
}
/* a member of the persona.cells[] row named by its id (the shape, the answer rule and the Dying Gasp rule have no
 * carrier but their rows since part O9: `shape`, `accept` and `dying_gasp` left the document) — "" = no such row */ /*@ W1334 part O9 */
static const char *cell_of(const char *id, const char *member)
{
	char path[64];
	u32 cnt = jcount("cells");
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "cells.%u.id", (unsigned)i);
		if (jeq(path, id)) {
			snprintf(path, sizeof path, "cells.%u.%s", (unsigned)i, member);
			return js(path);
		}
	}
	return "";
}
static bool cin(const char *id, const char *want) { return str_eq(cell_of(id, "in_force.value"), want); }
static bool cby(const char *id, const char *want) { return str_eq(cell_of(id, "in_force.from"), want); }

/* persona.cells[] is the one carrier of the rows (presented[] left) — the index of the row of that id, -1 = none */ /*@ W1334 part O9c */
static int cell_ix(const char *id)
{
	char path[40];
	u32 n = jcount("cells");
	for (u32 i = 0; n != 0xffffffffu && i < n; i++) {
		snprintf(path, sizeof path, "cells.%u.id", (unsigned)i);
		if (jeq(path, id))
			return (int)i;
	}
	return -1;
}
/* who gives the row in force, one letter: o the owner (unit or profile), d model, s family, m module; '?' = no row */
static char cell_from(const char *id)
{
	char path[48];
	int i = cell_ix(id);
	if (i < 0)
		return '?';
	snprintf(path, sizeof path, "cells.%d.in_force.from", i);
	/*@ (W1372: the layer words model / family read as the letters d / s, so that one letter is one layer: "model" and "module"
	 * share their first) */
	return jeq(path, "unit") || jeq(path, "profile") ? 'o' : jeq(path, "model") ? 'd' : jeq(path, "family") ? 's' :
	       jeq(path, "module") ? 'm' : '?';
}
/*@ the rows' `from`, one letter each in PROFILE_FIELDS' order of its value rows; "" when a row has no cells[] row. froms(): the
 * nine rows r683 presented that have a row (the identity texts, the OMCC version, the TM option, the card identity, the IOP mask
 * — the padding is persona.base.ident_pad, a model member with no `from`); cell_froms(): the cells W1382 added (257.3, 7.I.2-6) */
static const char *froms_of(u32 from, u32 to)
{
	static char out[2][OMCID_PROF_ROWS + 1];
	static u32 at;
	char *o = out[at++ % 2u];
	u32 n = 0, k = 0;
	const struct profile_field *f;
	for (; (f = omcid_prof_row_field(n)); n++) {
		char c;
		if (n < from || n >= to || str_eq(f->id, "ident_pad"))
			continue;
		if ((c = cell_from(f->id)) == '?')
			return "";
		o[k++] = c;
	}
	o[k] = 0;
	return o;
}
static const char *froms(void) { return froms_of(0, 10); }
static const char *cell_froms(void) { return froms_of(10, OMCID_PROF_ROWS); }

/* a row's member as cells[] carries it, the row named by its id: value / hex / class what is in force, from its layer word
 * (unit and profile read as r683's one word `owner`), base what the layers under the owner give (model.value), runs; the
 * padding (id ident_pad) persona.base.ident_pad. "?" = no such row or member */
static const char *row(const char *id, const char *member)
{
	static char buf[2][96];
	static u32 at;
	char path[64], *o = buf[at++ % 2u];
	int i;
	if (str_eq(id, "ident_pad"))
		return str_eq(member, "value") ? js("base.ident_pad") : "?";
	if ((i = cell_ix(id)) < 0)
		return "?";
	if (str_eq(member, "from")) {
		char c = cell_from(id);
		return c == 'o' ? "owner" : c == 'd' ? "model" : c == 's' ? "family" : c == 'm' ? "module" : "?";
	}
	if (str_eq(member, "value") || str_eq(member, "hex") || str_eq(member, "class"))
		snprintf(path, sizeof path, "cells.%d.in_force.%s", i, member);
	else if (str_eq(member, "base"))
		snprintf(path, sizeof path, "cells.%d.model.value", i);
	else if (str_eq(member, "runs"))
		snprintf(path, sizeof path, "cells.%d.runs", i);
	else
		return "?";
	strlcpy(o, js(path), sizeof buf[0]);
	return o;
}

/* the facts[] entry of that scope and kind (the first): "applied" / its why, and *n = its count; "" = no such entry */
static const char *fact(const char *scope, const char *kind, u32 *n)
{
	char path[64];
	u32 cnt = jcount("facts");
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "facts.%u.scope", (unsigned)i);
		if (!jeq(path, scope))
			continue;
		snprintf(path, sizeof path, "facts.%u.kind", (unsigned)i);
		if (!jeq(path, kind))
			continue;
		if (n) {
			struct jv v;
			s64 x = -1;
			snprintf(path, sizeof path, "facts.%u.n", (unsigned)i);
			*n = jv_get(g_p, path, &v) && jv_s64(v, &x) ? (u32)x : 0xffffffffu;
		}
		snprintf(path, sizeof path, "facts.%u.applied", (unsigned)i);
		if (jeq(path, "true"))
			return "applied";
		snprintf(path, sizeof path, "facts.%u.why", (unsigned)i);
		return js(path);
	}
	return "";
}

/* the owner.changes[] entry of that option: its state ("" = not listed), *why its reason */
static const char *change(const char *uci, const char **why)
{
	char path[64];
	u32 cnt = ocount("changes");
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "changes.%u.uci", (unsigned)i);
		if (!oeq(path, uci))
			continue;
		if (why) {
			snprintf(path, sizeof path, "changes.%u.why", (unsigned)i);
			*why = jo(path);
		}
		snprintf(path, sizeof path, "changes.%u.state", (unsigned)i);
		return jo(path);
	}
	return "";
}

/*@ the state of the owner.changes[] row of list `uci` at place n (W1334 §5.6: the custom profile's lists, one row per item;
 * W1419 P1: an item is named by its list and place — its text only where the validator takes it), *why its reason, *value its
 * value ("null" = refused: not quoted); "" = none */
static const char *change_at(const char *uci, u32 n, const char **why, const char **value)
{
	char path[64], want[16];
	u32 cnt = ocount("changes");
	snprintf(want, sizeof want, "%u", (unsigned)n);
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "changes.%u.uci", (unsigned)i);
		if (!oeq(path, uci))
			continue;
		snprintf(path, sizeof path, "changes.%u.n", (unsigned)i);
		if (!oeq(path, want))
			continue;
		if (why) {
			snprintf(path, sizeof path, "changes.%u.why", (unsigned)i);
			*why = jo(path);
		}
		if (value) {
			snprintf(path, sizeof path, "changes.%u.value", (unsigned)i);
			*value = jo(path);
		}
		snprintf(path, sizeof path, "changes.%u.state", (unsigned)i);
		return jo(path);
	}
	return "";
}

/* the state of the owner.changes[] row of list `uci` whose item (TAKEN by the validator: its text shown) is `value`; "" = none */
static const char *change_item(const char *uci, const char *value, const char **why)
{
	char path[64];
	u32 cnt = ocount("changes");
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "changes.%u.uci", (unsigned)i);
		if (!oeq(path, uci))
			continue;
		snprintf(path, sizeof path, "changes.%u.value", (unsigned)i);
		if (!oeq(path, value))
			continue;
		if (why) {
			snprintf(path, sizeof path, "changes.%u.why", (unsigned)i);
			*why = jo(path);
		}
		snprintf(path, sizeof path, "changes.%u.state", (unsigned)i);
		return jo(path);
	}
	return "";
}

/* the document of a failed check — and, with OMCID_TEST_PROFILE_DUMP set, every document these tests render */
static void dump_on(bool bad)
{
	if (bad || getenv("OMCID_TEST_PROFILE_DUMP"))
		SAY("  %.*s\n", (int)g_doc_len, g_doc);
}

#define ID(v, e) { "gpon.onu.vendor_id", v }, { "gpon.onu.equipment_id", e }
#define END { NULL, NULL }

/* ------------------------------------------------------------------------- ONE DOCUMENT PER SHIPPED DEVICE (the hand table) */
static void t_persona_profile_devices(void)
{
	static const struct tkv fgw6[] = { ID("PTIN", "GR141IG"), END }, sn_ptin[] = { { "nSerial", "PTIN0000A001" }, END };
	static const struct tkv own[] = { { "gpon.onu.persona", "ma5671a_own" }, END }, sn_hwtc[] = { { "nSerial", "HWTC0000B002" }, END };
	static const struct tkv g010[] = { ID("ALCL", "G-010G-R"), END }, sn_alcl[] = { { "nSerial", "ALCL0000C003" }, END };
	/*@ (W1439 part RG: the G-010G-D, the MitraStar and the FG1000R are provisional — chosen by name only; their identity alone
	 * chooses no device) */
	static const struct tkv g010d[] = { ID("ALCL", "__________G-010G-D__"), { "gpon.onu.persona", "g010g_d" }, END };
	static const struct tkv g010d_auto[] = { ID("ALCL", "__________G-010G-D__"), END };
	static const struct tkv mstc[] = { ID("MSTC", "GPT2742GX4X5"), { "gpon.onu.persona", "mstc_gpt2742gx4x5v6" }, END },
				   sn_mstc[] = { { "nSerial", "MSTC0000F006" }, END };
	static const struct tkv mstc_auto[] = { ID("MSTC", "GPT2742GX4X5"), END };
	static const struct tkv mstc_gui[] = { ID("MSTC", "GPT-2742GX4X5v6"), END };
	/*@ the binding rule (the user, 2026-11-16): a device's values are DEFAULTS — every value the owner set stays and wins */
	static const struct tkv mstc_own[] = { ID("MSTC", "GPT2742GX4X5"), { "gpon.onu.ont_version", "OWNERVER" },
					      { "gpon.onu.omcid_version", "OWNSW0" }, { "gpon.onu.omcid_version2", "OWNSW1" },
					      { "gpon.onu.omcc_version", "160" }, { "gpon.onu.persona", "u_own" }, { "gpon.u_own", "profile" },
					      { "gpon.u_own.base", "mstc_gpt2742gx4x5v6" }, { "gpon.u_own.cell", "256.4=1" },
					      { "gpon.onu.uni_type", "veip" }, END };
	static const struct tkv fg1000r[] = { ID("SCOM", "IGD"), { "gpon.onu.persona", "sercomm_fg1000r" }, END },
				      sn_scom[] = { { "nSerial", "SCOM0000E005" }, END };
	static const struct tkv fg1000r_auto[] = { ID("SCOM", "IGD"), END };
	static const struct tkv fg1000r_own[] = { ID("SCOM", "IGD"), { "gpon.onu.ont_version", "OWNHW1" },
						  { "gpon.onu.omcid_version", "V1.03.30.047" },
						  { "gpon.onu.omcid_version2", "V1.03.30.038" }, { "gpon.onu.omcc_version", "160" },
						  { "gpon.onu.persona", "u_own" }, { "gpon.u_own", "profile" },
						  { "gpon.u_own.base", "sercomm_fg1000r" }, { "gpon.u_own.cell", "256.4=1" },
						  { "gpon.onu.uni_type", "veip" }, END };
	static const struct tkv fg1000r_named[] = { { "gpon.onu.persona", "sercomm_fg1000r" }, ID("SCOM", "FGS202"),
						    { "gpon.onu.ont_version", "SCOMFGS202v1" },
						    { "gpon.onu.omcid_version", "SCOMFGS202306" },
						    { "gpon.onu.omcid_version2", "SCOMFGS202306" }, END };
	static const struct tkv f601[] = { ID("ZTEG", "F601"), END }, sn_zteg[] = { { "nSerial", "ZTEG0000D004" }, END };
	static const struct tkv fgs202[] = { ID("SCOM", "FGS202"), END };
	static const struct tkv fgs202_named[] = { { "gpon.onu.persona", "sercomm_fgs202" }, ID("SCOM", "FGS202"), END };
	static const struct tkv gr241[] = { ID("PTIN", "GR241AG"), { "gpon.onu.persona", "gr241" }, END };
	static const struct tkv gr241_auto[] = { ID("PTIN", "GR241AG"), END };
	static const struct tkv gr141dg[] = { ID("PTIN", "GR141DG"), { "gpon.onu.persona", "gr141dg" }, END };
	static const struct tkv gr141dg_auto[] = { ID("PTIN", "GR141DG"), END };
	const struct omcid_library *lib = omcid_library_current();
	u32 n = 0, seen = 0;
	bool ok;

	/* the FGW6: a template device, promiscuous, chosen by the identity */
	ok = prof_doc(fgw6, sn_ptin);
	expect(ok && jeq("v", "2") && jeq("name", "fgw6") && jeq("base.by", "identity") && jeq("base.local", "false") &&
	       jeq("base.matched.device", "fgw6") && jeq("base.identity_match", "true") && jeq("evidence.match", "model") &&
	       jeq("evidence.lines", "1") && jcount("evidence.from") == 2 && jeq("evidence.from.0", "firmware") &&
	       jeq("evidence.from.1", "recording"), "persona profile fgw6: version 2, the base fgw6 chosen by the identity, its "
	       "evidence (model; proven on one line; confirmed from its firmware and a recording, W1208)");
	expect(ok && jcount("router_advice") == 5 && jeq("router_advice.0.kind", "wan_vlan") && jeq("router_advice.0.vid", "12") &&
	       jeq("router_advice.0.tagged", "true") && jeq("router_advice.0.required", "true") &&
	       jeq("router_advice.0.evidence", "model") && jeq("router_advice.0.lines", "1") && jeq("router_advice.0.proto", "") &&
	       jeq("router_advice.1.kind", "wan_proto") && jeq("router_advice.1.proto", "dhcp") &&
	       jeq("router_advice.2.kind", "dhcp_vendor_class") && jeq("router_advice.2.text", "meods00") &&
	       jeq("router_advice.2.required", "false") && jeq("router_advice.3.kind", "igmp_version") &&
	       jeq("router_advice.3.v", "2") && jeq("router_advice.4.kind", "wan_mac_gateway") &&
	       jeq("router_advice.4.evidence", "provisional") && jeq("router_advice.4.vid", "") && jcount("library.local") == 0,
	       "persona profile fgw6: what the router must do outside OMCI — VLAN 12 tagged, DHCP, the vendor class (not required), "
	       "IGMP 2, the gateway's MAC (provisional) — each row with its kind's own members; no local profile");
	expect(ok && str_eq(cell_froms(), "ddddmmdddmm"), "persona profile fgw6: the cells no option sets — its product code (0, its "
	       "upload's: W1334 §5.5) and its ME 7 picture's six flags the model's (7.I.2-4), the images' product codes and hashes "
	       "the module's (it states none)");
	expect(ok && str_eq(froms(), "oodddddmm"), "persona profile fgw6: every row's from — the identity the owner's, the "
	       "ONT version, both software versions, the OMCC version and the TM option the device's, the rest the module's");
	expect(ok && str_eq(row("vendor_id", "value"), "PTIN") && str_eq(row("vendor_id", "hex"), "5054494e") &&
	       str_eq(row("vendor_id", "class"), "diagnostic") && str_eq(row("ont_version", "class"), "personal") &&
	       str_eq(row("ont_version", "value"), "3NTRGW1330r020") && str_eq(row("ont_version", "base"), "3NTRGW1330r020") &&
	       str_eq(row("equipment_id", "base"), "GR141IG"),
	       "persona profile fgw6: the label rows — value, bytes, the report class (the vendor id diagnostic — D40 —, the texts "
	       "personal), the model's value under the owner's (where the OLT reads them and their home are key_forms' static half)");
	expect(ok && str_eq(row("omcc", "value"), "134") && str_eq(row("omcc", "hex"), "86") && str_eq(row("omcc", "runs"), "160") &&
	       str_eq(row("omcc", "base"), "134") && str_eq(row("omcc", "class"), "diagnostic") &&
	       str_eq(row("tm_option", "value"), "1") &&
	       str_eq(row("tm_option", "runs"), "template") && str_eq(row("ident_pad", "value"), "nul") &&
	       str_eq(row("card_identity", "value"), "0") && str_eq(row("iop_mask", "value"), "0") &&
	       str_eq(row("iop_mask", "hex"), "null"),
	       "persona profile fgw6: the model rows — OMCC 134 presented while the module runs 160, the TM option beside the "
	       "template's, class diagnostic");
	expect(ok && cin("shape.template", "fgw6.ini") && cin("shape.uni_type", "pptp") &&
	       cin("shape.pon_slot", "null") && cin("shape.ip_hosts", "null") &&
	       cin("unsupported", "success") && cby("unsupported", "model") && cin("dying_gasp", "on") &&
	       cby("dying_gasp", "model"), "persona profile fgw6: the shape is the device's own template, its port type its "
	       "router point's (W1334 §5.6 R4: the shape lists no unused option); accept and the Dying Gasp rule are the device's");
	expect(ok && jeq("family.name", "broadcom") && jeq("family.by", "model") && jeq("serial_maker_code", "PTIN") &&
	       jeq("family.answers", "promiscuous") && jeq("family.label", "Broadcom BCA") && ocount("changes") == 2 &&
	       oeq("changes_n", "0") &&
	       str_eq(change("gpon.onu.vendor_id", NULL), "same") && str_eq(change("gpon.onu.equipment_id", NULL), "same"),
	       "persona profile fgw6: the stack is the device's own (R2); the identity equal to the base's is no change");
	/*@ (W1334 §5.5, part O3: the policy fact's items in the vocabulary's order — the slots, then the behaviours) */
	expect(ok && str_eq(fact("model", "policy", &n), "applied") && n == 5 && jeq("facts.0.items.0", "table_with_others=all") &&
	       jeq("facts.0.items.1", "ext_vlan_tpid_8100") &&
	       str_eq(fact("model", "classes", &n), "applied") && n == 10 && str_eq(fact("model", "sink_classes", &n), "applied") &&
	       n == 1 && str_eq(fact("model", "router_point", &n), "applied") && n == 1 &&
	       str_eq(fact("model", "sw_images", &n), "applied") && n == 2 && str_eq(fact("model", "test_readings", &n), "applied") &&
	       n == 1 && str_eq(fact("model", "me_types", &n), "applied") && n == 93 && str_eq(fact("family", "policy", NULL), ""),
	       "persona profile fgw6: its facts in force — quirks (by name), classes, the sink, the router point, ME 7, the test "
	       "reading, the ME types");
	dump_on(!ok || !str_eq(froms(), "oodddddmm"));

	/*@ the MA5671A's own firmware: strict, chosen by name. R2: its own stack (lantiq), whatever the serial's maker (HWTC);
	 * R3: with nothing typed the base's samples are presented (until r680: the EEPROM's) */
	ok = prof_doc(own, sn_hwtc);
	expect(ok && jeq("name", "ma5671a_own") && jeq("base.by", "owner") && jeq("base.option.value", "ma5671a_own") &&
	       jeq("base.option.rejected", "false") && jeq("base.matched", "null") && jeq("base.identity_match", "null") &&
	       str_eq(froms(), "dddddddmm"), "persona profile ma5671a_own: chosen by the owner; nothing typed, so the label rows "
	       "are the base's samples, the OMCC version and TM option its own cells (W1334: Huawei's template lines — the module's "
	       "values too), every other model row the module's");
	expect(ok && str_eq(row("tm_option", "value"), "2") && str_eq(row("tm_option", "base"), "2") &&
	       str_eq(row("omcc", "base"), "160"), "persona profile ma5671a_own: its stated cells are the row's base (W1327 S4: "
	       "evidenced, equal to the module's — a value, not an absence)");
	expect(ok && str_eq(row("omcc", "value"), "160") && str_eq(row("omcc", "runs"), "null") &&
	       str_eq(row("vendor_id", "value"), "HWTC") && str_eq(row("vendor_id", "hex"), "48575443") &&
	       str_eq(row("vendor_id", "base"), "HWTC") && str_eq(row("equipment_id", "value"), "MA5671A-G1") &&
	       str_eq(row("ont_version", "value"), "CC4.A") && str_eq(row("sw_version_0", "value"), "V8R017C00S201") &&
	       str_eq(row("sw_version_1", "value"), "V8R017C00S201") && cin("unsupported", "refuse") &&
	       cby("unsupported", "model") &&
	       cin("dying_gasp", "off") && cby("dying_gasp", "model") && cby("shape.template", "model") &&
	       cin("shape.template", "ma5671a_own.ini") && cin("shape.uni_type", "pptp") &&
	       cin("shape.veip_layout", "null") && cin("shape.ip_hosts", "null") && oeq("changes_n", "0") && ocount("changes") == 0,
	       "persona profile ma5671a_own: a pinned base with empty identity options presents the base's samples (image 1 takes "
	       "image 0's); strict, no Dying Gasp; its own text (Huawei's data_1g_8q.ini with the module's queue values, W1364: "
	       "the text gives the IP hosts, the router point its one PPTP); OMCC 160 (its own cell)");
	expect(ok && jeq("family.name", "lantiq") && jeq("family.by", "model") && jeq("serial_maker_code", "HWTC") &&
	       str_eq(fact("model", "classes", &n), "applied") && n == 9 && str_eq(fact("model", "ext_lengths", &n), "applied") &&
	       n == 8 && str_eq(fact("family", "policy", NULL), "") && str_eq(fact("family", "known_classes", NULL), ""),
	       "persona profile ma5671a_own: the stack is the device's own (lantiq), not the serial maker's; its own class facts "
	       "(347 and the eight its decode hands in) and answer lengths apply; the stack states no fact");
	dump_on(!ok || !str_eq(froms(), "dddddddmm"));
	{
		/*@ ... and over an HWTC serial: the family is the model's own (lantiq: no fact), not the serial's (W1334 §5.5: a family
		 * is never the owner's choice either); the OMCC version stays the device's own cell — Huawei's MA5671A presents 0xA0,
		 * the huawei family's 0x85 is its HGUs' */
		static const struct tkv own_hw[] = { { "gpon.onu.persona", "ma5671a_own" }, END };
		ok = prof_doc(own_hw, sn_hwtc);
		expect(ok && jeq("family.name", "lantiq") && jeq("family.by", "model") && str_eq(froms(), "dddddddmm") &&
		       str_eq(row("omcc", "value"), "160") && str_eq(row("omcc", "runs"), "null") &&
		       oeq("changes_n", "0") &&
		       str_eq(fact("family", "policy", NULL), "") && str_eq(fact("family", "known_classes", &n), "") &&
		       str_eq(fact("family", "refusals", NULL), "") && str_eq(fact("family", "classes", NULL), "") &&
		       str_eq(fact("family", "ext_lengths", NULL), ""),
		       "persona profile ma5671a_own: under an HWTC serial the family is the model's own (lantiq: no fact), not the "
		       "serial's; the device's own OMCC version stays, no change is listed");
		dump_on(!ok || !str_eq(froms(), "dddddddmm"));
	}

	/* the G-010G-R: a template device that refines the default policy; its quirk reads as card identity 1 */
	ok = prof_doc(g010, sn_alcl);
	expect(ok && jeq("name", "g010g_r") && jeq("base.by", "identity") && str_eq(froms(), "ooddddddm") &&
	       str_eq(row("sw_version_0", "value"), "3FE49717AOCK38") && str_eq(row("sw_version_1", "value"), "3FE49717AOCK38"),
	       "persona profile g010g_r: the identity the owner's; the ONT version, the software version (its sample, on both "
	       "images), the OMCC version, the TM option and the card identity the device's");
	expect(ok && str_eq(row("card_identity", "value"), "1") && str_eq(row("card_identity", "base"), "1") &&
	       str_eq(row("omcc", "value"), "160") && str_eq(row("omcc", "runs"), "null") && str_eq(row("tm_option", "value"), "2") &&
	       cin("unsupported", "default") && cby("unsupported", "module") && cin("dying_gasp", "on") &&
	       cby("dying_gasp", "model") && cin("shape.template", "g010g_r.ini"),
	       "persona profile g010g_r: every circuit pack carries the presented version (card identity 1, the device's); it "
	       "states no accept rule (the module's); its Dying Gasp rule is its own (on: its firmware's send path, W1327)");
	/*@ (its policy's five items: unknown_class 4, absent_instance 5, absent_action 2 — a slot r683's words could not count, W1334
	 * §5.5 part O3 —, get_undefined 9_masks and, W1462 SW, the behaviour activate_keeps_commit) */
	expect(ok && str_eq(fact("model", "policy", &n), "applied") && n == 5 && str_eq(fact("model", "known_classes", &n), "applied") &&
	       /*@ its OEM's tables' 162 classes (205 entries over both modes: the fact counts classes, W1372) */
	       n == 162 && str_eq(fact("model", "classes", &n), "applied") && n == 162 &&
	       str_eq(fact("family", "ext_lengths", &n), "provisional") && n == 4 && jeq("family.name", "cig") &&
	       jeq("family.by", "model") && jeq("evidence.lines", "2") && jcount("router_advice") == 0 &&
	       jcount("evidence.from") == 1 && jeq("evidence.from.0", "firmware"),
	       "persona profile g010g_r: its class set and class facts apply; the stack's provisional answer lengths are listed "
	       "as held (provisional), not in force; its evidence confirmed from its firmware alone (W1208)");
	dump_on(!ok || !str_eq(froms(), "ooddddddm"));

	/*@ W1303: the G-010G-D — Nokia's own omciMgr, its match the equipment id omciMgr builds (ten '_', the mnemonic, '_'), chosen by
	 * name since W1439 part RG; no
	 * template (its MIB is built in code, not decoded): the module's shape; its class set and layouts from its OEM's tables,
	 * per OLT maker */
	ok = prof_doc(g010d, sn_alcl);
	expect(ok && jeq("name", "g010g_d") && jeq("base.by", "owner") && str_eq(froms(), "ooddddmmm") &&
	       str_eq(row("ont_version", "value"), "3TN01036BBAA01") && str_eq(row("sw_version_0", "value"), "3TN00816JJLJ25") &&
	       str_eq(row("omcc", "value"), "163") && str_eq(row("omcc", "runs"), "160"),
	       "persona profile g010g_d: the identity the owner's; the ONT version, the software version and the OMCC version (0xA3, "
	       "presented while the module runs 160) the device's");
	expect(ok && cin("unsupported", "default") && cby("shape.template", "module") && jeq("family.name", "nokia") &&
	       jeq("family.by", "model") && str_eq(fact("model", "policy", &n), "applied") && n == 3 &&
	       str_eq(fact("model", "known_classes", &n), "applied") && n == 137 &&
	       str_eq(fact("family", "policy", &n), "provisional") && jcount("evidence.from") == 1 &&
	       jeq("evidence.from.0", "firmware"),
	       "persona profile g010g_d: the nokia stack (the device's); its quirks and its 137-class set (the parser's gate and "
	       "tables) apply; the stack's own quirks held (one build: provisional)");
	dump_on(!ok || !str_eq(froms(), "ooddddmmm"));
	ok = prof_doc(g010d_auto, sn_alcl);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.matched", "null"),
	       "persona profile g010g_d: its identity alone chooses no device (provisional since W1439 part RG: by name only)");
	dump_on(!ok || !jeq("base.by", "none"));

	/*@ W1324: the MitraStar GPT-2742GX4X5v6 (Vivo) — MitraStar's own MOS stack, its match the equipment id its Brazilian
	 * firmware presents, chosen by name since W1439 part RG; no template (its MIB is built in code): the module's shape; its class set and layouts from mosapp's
	 * tables, both software images as its firmware presents them */
	ok = prof_doc(mstc, sn_mstc);
	expect(ok && jeq("name", "mstc_gpt2742gx4x5v6") && jeq("base.by", "owner") && str_eq(froms(), "ooddddddm") &&
	       str_eq(row("ont_version", "value"), "GPT2742GX4X5") && str_eq(row("sw_version_0", "value"), "200XNT0b1") &&
	       str_eq(row("sw_version_1", "value"), "100XNT0b1") && str_eq(row("omcc", "value"), "161") &&
	       str_eq(row("tm_option", "value"), "2"),
	       "persona profile mstc_gpt2742gx4x5v6: the identity the owner's; the ONT version, both images' versions (the standby "
	       "one 200XNT0b1, the running one 100XNT0b1), OMCC 0xA1 and TM option 2 the device's");
	expect(ok && cin("unsupported", "default") && cby("shape.template", "module") && jeq("family.name", "mitrastar") &&
	       jeq("family.by", "model") && str_eq(fact("model", "policy", &n), "applied") && n == 3 &&
	       str_eq(fact("model", "known_classes", &n), "applied") && n == 96 &&
	       str_eq(fact("model", "refusals", &n), "applied") && n == 1 &&
	       str_eq(fact("family", "policy", &n), "provisional") && jcount("evidence.from") == 1 &&
	       jeq("evidence.from.0", "firmware"),
	       "persona profile mstc_gpt2742gx4x5v6: the mitrastar stack (the device's); its quirks (the two answers it takes and "
	       "cp_type_any, its cards of types 39 / 40), its 96-class set (mosapp's standard tables) and its ME 332 refusal apply; "
	       "the stack's own quirks held (one build: provisional)");
	dump_on(!ok || !str_eq(froms(), "ooddddddm"));
	{
		/*@ the ME 332 refusal's VALUE (W1331 S6): MOS answers every request to ME 332 with 2 (frontendHandler 0x5e164) — the row,
		 * not only its count: class 332, result 2, the eight actions */
		const struct omcid_persona *md = omcid_persona_device("mstc_gpt2742gx4x5v6");
		const u32 acts = 1u << OMCI_ACT_CREATE | 1u << OMCI_ACT_DELETE | 1u << OMCI_ACT_SET | 1u << OMCI_ACT_GET |
				 1u << OMCI_ACT_GET_NEXT | 1u << OMCI_ACT_GET_CURRENT | 1u << OMCI_ACT_TEST | 1u << OMCI_ACT_SET_TABLE;
		expect(md && md->nrefusals == 1 && md->refusals[0].cls == 332 && md->refusals[0].result == 2 &&
		       md->refusals[0].actions == acts,
		       "persona profile mstc_gpt2742gx4x5v6: its refusal answers every request to ME 332 with 2, as mosapp does");
	}
	ok = prof_doc(mstc_auto, sn_mstc);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.matched", "null"),
	       "persona profile mstc_gpt2742gx4x5v6: its identity alone chooses no device (provisional since W1439 part RG: by name "
	       "only)");
	dump_on(!ok || !jeq("base.by", "none"));
	ok = prof_doc(mstc_gui, sn_mstc);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && str_eq(row("equipment_id", "value"), "GPT-2742GX4X5v6"),
	       "persona profile mstc_gpt2742gx4x5v6: nor does the product model its pages show (GPT-2742GX4X5v6, the identity two "
	       "filed sessions typed); the equipment id stays the owner's text");
	ok = prof_doc(mstc_own, sn_mstc);
	expect(ok && jeq("name", "mstc_gpt2742gx4x5v6") && str_eq(froms(), "ooooooodm") &&
	       str_eq(row("ont_version", "value"), "OWNERVER") && str_eq(row("ont_version", "base"), "GPT2742GX4X5") &&
	       !strncmp(row("sw_version_0", "value"), "OWNSW0", 6) && !strncmp(row("sw_version_1", "value"), "OWNSW1", 6) &&
	       str_eq(row("omcc", "value"), "160") && str_eq(row("omcc", "base"), "161") && str_eq(row("tm_option", "value"), "1") &&
	       cin("shape.uni_type", "veip"),
	       "persona profile mstc_gpt2742gx4x5v6: every value the owner set wins over the device's (its defaults beside them) — "
	       "the ONT version, both software versions, the OMCC version, the TM option and the UNI type");
	dump_on(!ok || !str_eq(froms(), "ooooooodm"));
	/*@ W1323: the Sercomm FG1000R (TIM) — Realtek's omci_app, its match its vendor id and the equipment id its firmware leaves at
	 * the SDK's IGD, chosen by name since W1439 part RG; no template (its MIB builder is not decoded): the module's shape; its class set and layouts from its own
	 * plugins (the Realtek front end's document) */
	ok = prof_doc(fg1000r, sn_scom);
	expect(ok && jeq("name", "sercomm_fg1000r") && jeq("base.by", "owner") && str_eq(froms(), "ooddddddm") &&
	       str_eq(row("ont_version", "value"), "FG1000RV1.0") && str_eq(row("sw_version_0", "value"), "V1.03.30.038") &&
	       str_eq(row("sw_version_1", "value"), "V1.03.30.038") && str_eq(row("omcc", "value"), "128") &&
	       str_eq(row("tm_option", "value"), "2"),
	       "persona profile sercomm_fg1000r: the identity the owner's; the ONT version, both software versions, the OMCC version "
	       "(0x80) and the traffic management option (2) the device's");
	expect(ok && cin("unsupported", "default") && cby("shape.template", "module") && cin("shape.uni_type", "pptp") &&
	       jeq("family.name", "realtek") && jeq("family.by", "model") && str_eq(fact("model", "policy", &n), "applied") && n == 3 &&
	       str_eq(fact("model", "known_classes", &n), "applied") && n == 102 &&
	       str_eq(fact("family", "policy", &n), "provisional") && jcount("evidence.from") == 1 &&
	       jeq("evidence.from.0", "firmware"),
	       "persona profile sercomm_fg1000r: the realtek stack (the device's); its quirks and its 102-class set (the plugins "
	       "that register) apply; the stack's own facts held (one build: provisional)");
	dump_on(!ok || !str_eq(froms(), "ooddddddm"));
	ok = prof_doc(fg1000r_auto, sn_scom);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.matched", "null"),
	       "persona profile sercomm_fg1000r: its identity alone chooses no device (provisional since W1439 part RG: by name only)");
	dump_on(!ok || !jeq("base.by", "none"));
	/*@ the user's rule (2026-11-16): a profile's values are DEFAULTS — what the owner already set wins over the device's, the
	 * device his custom profile's base (a contributor's line ran only after he typed the firmware versions by hand) */
	ok = prof_doc(fg1000r_own, sn_scom);
	expect(ok && jeq("name", "sercomm_fg1000r") && jeq("base.by", "owner") && str_eq(froms(), "ooooooodm") &&
	       str_eq(row("ont_version", "value"), "OWNHW1") && str_eq(row("sw_version_0", "value"), "V1.03.30.047") &&
	       str_eq(row("sw_version_1", "value"), "V1.03.30.038") && str_eq(row("omcc", "value"), "160") &&
	       str_eq(row("tm_option", "value"), "1") && str_eq(row("sw_version_0", "base"), "V1.03.30.038") &&
	       cin("shape.uni_type", "veip"),
	       "persona profile sercomm_fg1000r: every value the owner set wins over the device's (its versions, ONT version, OMCC "
	       "version, TM option, the UNI type); the device's own stays the row's base");
	dump_on(!ok || !str_eq(froms(), "ooooooodm"));
	/* …and when the owner chooses the device BY NAME over an identity that is not its own (a contributor's line typed the FGS202's
	 * values): every value he set still wins; only the unset OMCC version and TM option come from the device */
	ok = prof_doc(fg1000r_named, sn_scom);
	expect(ok && jeq("name", "sercomm_fg1000r") && jeq("base.by", "owner") && str_eq(froms(), "ooooodddm") &&
	       str_eq(row("equipment_id", "value"), "FGS202") && str_eq(row("ont_version", "value"), "SCOMFGS202v1") &&
	       str_eq(row("sw_version_0", "value"), "SCOMFGS202306") && str_eq(row("sw_version_1", "value"), "SCOMFGS202306") &&
	       str_eq(row("omcc", "value"), "128") && str_eq(row("tm_option", "value"), "2") && cin("shape.uni_type", "pptp"),
	       "persona profile sercomm_fg1000r by name: the owner's typed identity and versions win; the device gives only what he "
	       "left unset (OMCC 0x80, TM option 2, the PPTP)");
	dump_on(!ok || !str_eq(froms(), "ooooodddm"));

	/* the Sercomm FGS202 — provisional (the user: until a line confirms it), so its own identity does not choose it; by
	 * name: its own MIB text (the sections of its two modes), strict, its ME 7 picture; no OLT kept -> mode huawei */ /*@ W1344 */
	ok = prof_doc(fgs202, sn_scom);
	expect(ok && !jeq("name", "sercomm_fgs202"),
	       "persona profile sercomm_fgs202: its identity alone does not choose it (provisional: chosen by name only)");
	ok = prof_doc(fgs202_named, sn_scom);
	expect(ok && jeq("name", "sercomm_fgs202") && jeq("base.by", "owner") && jeq("evidence.match", "provisional") &&
	       cin("shape.template", "sercomm_fgs202.ini") && cin("unsupported", "refuse") &&
	       cby("unsupported", "model") && cin("dying_gasp", "off") && str_eq(row("ont_version", "value"), "SCOMFGS202v1") &&
	       str_eq(row("sw_version_0", "value"), "SCOMFGS202305") && str_eq(row("sw_version_1", "value"), "SCOMFGS202306") &&
	       str_eq(row("omcc", "value"), "160") && jeq("mode.from", "model") && jcount("mode.modes") == 2 &&
	       jeq("mode.modes.0", "alu") && jeq("mode.modes.1", "huawei"),
	       "persona profile sercomm_fgs202 by name: its own text, strict, no Dying Gasp, its versions; its modes alu / huawei");
	dump_on(!ok || !jeq("name", "sercomm_fgs202"));

	/*@ the ZTE F601: W1327: its release's software version (both images: image 1 takes image 0's) and its OMCC version 0xA2
	 * (ZTE's OMCI_me_onu2_g_create) are the device's; W1361 §5 (the landing L4): its traffic management option 2 too (the
	 * evidence's cell 256.4); its rows are provisional, so by its identity the module's own MIB stays */
	ok = prof_doc(f601, sn_zteg);
	expect(ok && jeq("name", "zte_f601") && str_eq(froms(), "oomddddmm") && str_eq(row("omcc", "value"), "162") &&
	       str_eq(row("tm_option", "value"), "2") &&
	       str_eq(row("sw_version_0", "value"), "V6.0.10P1T12") && str_eq(row("sw_version_1", "value"), "V6.0.10P1T12") &&
	       str_eq(row("ont_version", "base"), "null") && cby("shape.template", "module") && cin("unsupported", "success") &&
	       str_eq(fact("model", "refusals", &n), "the profile answers by its own rule") && n == 1 &&
	       str_eq(fact("family", "classes", NULL), "provisional") &&
	       jeq("family.name", "zte"), "persona profile zte_f601: the identity the owner's; the software version (V6.0.10P1T12, "
	       "both images), the OMCC version (0xA2) and the TM option (2) the device's; its own answer rule success (W1444 Z6), "
	       "its refusal row yielding to it; the stack's provisional class is named");
	dump_on(!ok || !str_eq(froms(), "oomddddmm"));

	/*@ the GR241 (W1189 package G): a template device of PROVISIONAL evidence — offered by name, never chosen by its identity */
	ok = prof_doc(gr241, sn_ptin);
	expect(ok && jeq("name", "gr241") && jeq("base.by", "owner") && jeq("base.option.value", "gr241") &&
	       jeq("base.matched", "null") && jeq("base.identity_match", "true") && jeq("evidence.match", "provisional") &&
	       jeq("evidence.lines", "0") && str_eq(froms(), "oodddddmm") && str_eq(row("omcc", "value"), "134") &&
	       str_eq(row("ont_version", "base"), "3NTRGW74E0r020") && str_eq(row("equipment_id", "base"), "GR241AG") &&
	       cin("shape.template", "gr241.ini") && cin("unsupported", "success") &&
	       jeq("family.name", "broadcom") && jcount("router_advice") == 5 && jeq("router_advice.0.kind", "wan_vlan") &&
	       jeq("router_advice.0.vid", "12") && jeq("router_advice.4.kind", "wan_mac_gateway"),
	       "persona profile gr241: chosen by the owner (its own identity names no device: provisional evidence), its template, "
	       "its samples, promiscuous, MEO's router advice (W1201 §5)");
	expect(ok && str_eq(fact("model", "policy", &n), "applied") && n == 1 && str_eq(fact("model", "classes", &n), "applied") &&
	       n == 12 && str_eq(fact("model", "sink_classes", &n), "applied") && n == 1 &&
	       str_eq(fact("model", "sw_images", &n), "applied") && n == 2,
	       "persona profile gr241: a device chosen by name applies every fact, whatever its evidence (the pick is the consent)");
	dump_on(!ok || !str_eq(froms(), "oodddddmm"));
	ok = prof_doc(gr241_auto, sn_ptin);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.matched", "null") && jeq("family", "null") &&
	       jeq("serial_maker_code", "PTIN"),
	       "persona profile gr241: its identity alone chooses no device — and its serial's maker code PTIN names no family "
	       "(W1414): the module's own");

	/*@ the GR141DG (W1235; W1439 part PM: MODEL evidence — the OEM's own session 0 OPEN, and a line ran it): a template device
	 * from a recording of the OEM itself, chosen by name or by its identity */
	ok = prof_doc(gr141dg, sn_ptin);
	expect(ok && jeq("name", "gr141dg") && jeq("base.by", "owner") && jeq("base.option.value", "gr141dg") &&
	       jeq("base.identity_match", "true") && jeq("evidence.match", "model") &&
	       jeq("evidence.lines", "0") && jcount("evidence.from") == 1 && jeq("evidence.from.0", "recording") &&
	       str_eq(row("omcc", "value"), "134") && str_eq(row("ont_version", "base"), "3NTRGW3290r020") &&
	       str_eq(row("equipment_id", "base"), "GR141DG") &&
	       cin("shape.template", "gr141dg.ini") && cin("unsupported", "success") && jeq("family.name", "broadcom") &&
	       jcount("router_advice") == 0,
	       "persona profile gr141dg: chosen by the owner (model evidence), confirmed from a recording, "
	       "its template, its samples, promiscuous, no router advice");
	expect(ok && str_eq(fact("model", "policy", &n), "applied") && n == 3 && str_eq(fact("model", "classes", &n), "applied") &&
	       n == 10 && str_eq(fact("model", "sink_classes", &n), "applied") && n == 1 &&
	       str_eq(fact("model", "sw_images", &n), "applied") && n == 2,
	       "persona profile gr141dg: a device chosen by name applies every fact (quirks 3, classes 10, the VEIP sink, both images)");
	dump_on(!ok);
	ok = prof_doc(gr141dg_auto, sn_ptin);
	expect(ok && jeq("name", "gr141dg") && jeq("base.by", "identity") && jeq("base.matched.device", "gr141dg") &&
	       jeq("evidence.match", "model") && jeq("family.name", "broadcom") && cin("shape.template", "gr141dg.ini") &&
	       str_eq(fact("model", "policy", &n), "applied") && n == 3 && str_eq(fact("model", "classes", &n), "applied") &&
	       n == 10,
	       "persona profile gr141dg: its identity alone (PTIN + GR141DG) chooses the device, every fact applied (model evidence, "
	       "W1439 part PM)");

	/*@ W1226: TM's three OEM gateways — firmware-only devices of PROVISIONAL evidence, offered by name: TM's router advice (VLAN
	 * 500 tagged, PPPoE, MTU 1492), the strict-answer quirks. The D-Link is a TEXT model: its own template (with the phone port),
	 * its stack's class set, the VEIP as the router point. The two CWTC models are ROWS models (W1334 §5.3 row L3: W1371's
	 * decodes replace their hand texts): the shape is the module's — its VEIP template data_1v_8q.ini, the port type of their
	 * service point (VEIP) —, no router point fact (lib_dist.py compiles a service point to one only for a model with its own
	 * text; a shape-bound fact, omcid_profile.c prof_shape), the class set and the classes their table document's (W1371: 111
	 * classes in its mode, 109 entries — gen_oem_classes --report), the instances fact the row document's 31 rows. The GN630V's
	 * identity is matched (CWTC / GN630V) yet chooses no device */
	{
		static const struct {
			const char *name, *stack, *tmpl, *omcc, *tm, *froms;
			u32 known, classes, sink, router, inst;
		} TM[] = {
			{ "dlink_dpn_fx3060v", "realtek", "dlink_dpn_fx3060v.ini", "128", "0", "dmmddddmm", 106, 6, 0, 1, 4 },   /*@ W1327: + its V2.0.6;
			   W1443 GD: the 4 rows beside its text (VEIP, T-CONTs, queues, schedulers) are its instances fact */
			{ "cwtc_gn630v", "econet", "data_1v_8q.ini", "160", "2", "ddddddddm", 111, 109, 0, 0, 31 },
			{ "cwtc_sk_g7220", "econet", "data_1v_8q.ini", "160", "2", "dmddddddm", 111, 109, 0, 0, 31 },
		};
		static const struct tkv gn_auto[] = { ID("CWTC", "GN630V"), END };
		char t[240];
		for (u32 i = 0; i < ARRAY_LEN(TM); i++) {
			const struct tkv u[] = { { "gpon.onu.persona", TM[i].name }, END };
			u32 nq = 0, nk = 0, nc = 0, nr = 0, ns = 0, ni = 0;
			ok = prof_doc(u, NULL);
			snprintf(t, sizeof t, "persona profile %s: chosen by name (provisional, firmware), its template %s, stack %s, OMCC %s "
				 "and TM option %s presented, every row's from, TM's router advice", TM[i].name, TM[i].tmpl, TM[i].stack,
				 TM[i].omcc, TM[i].tm);
			expect(ok && jeq("name", TM[i].name) && jeq("base.by", "owner") && jeq("evidence.match", "provisional") &&
			       jeq("evidence.lines", "0") && jcount("evidence.from") == 1 && jeq("evidence.from.0", "firmware") &&
			       cin("shape.template", TM[i].tmpl) && jeq("family.name", TM[i].stack) &&
			       jeq("family.by", "model") && jeq("family.answers", "strict") && str_eq(row("omcc", "value"), TM[i].omcc) &&
			       str_eq(row("tm_option", "value"), TM[i].tm) && str_eq(froms(), TM[i].froms) &&
			       cin("unsupported", "default") &&
			       jcount("router_advice") == 3 && jeq("router_advice.0.kind", "wan_vlan") && jeq("router_advice.0.vid", "500") &&
			       jeq("router_advice.0.tagged", "true") && jeq("router_advice.1.proto", "pppoe") &&
			       jeq("router_advice.2.kind", "mtu") && jeq("router_advice.2.bytes", "1492") &&
			       jeq("router_advice.2.required", "false"), t);
			expect(ok && str_eq(fact("model", "policy", &nq), "applied") && nq == 2 &&
			       str_eq(fact("model", "known_classes", &nk), "applied") && nk == TM[i].known &&
			       str_eq(fact("model", "classes", &nc), "applied") && nc == TM[i].classes &&
			       (TM[i].router ? str_eq(fact("model", "router_point", &nr), "applied") && nr == TM[i].router :
					       str_eq(fact("model", "router_point", NULL), "")) &&
			       (TM[i].sink ? str_eq(fact("model", "sink_classes", &ns), "applied") && ns == TM[i].sink :
					     str_eq(fact("model", "sink_classes", NULL), "")) &&
			       (TM[i].inst ? str_eq(fact("model", "instances", &ni), "applied") && ni == TM[i].inst :
					     str_eq(fact("model", "instances", NULL), "")) &&
			       str_eq(fact("family", "known_classes", NULL), "provisional") &&
			       str_eq(fact("family", "policy", NULL), "provisional"),
			       "persona profile TM device: its own facts applied (quirks, class set, classes, router point or rows, sink); "
			       "the stack's provisional facts held");
			dump_on(!ok || !str_eq(froms(), TM[i].froms) || nk != TM[i].known || nc != TM[i].classes);
		}
		ok = prof_doc(gn_auto, NULL);
		expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.matched", "null"),
		       "persona profile cwtc_gn630v: its identity alone chooses no device (provisional evidence: a line must run on it)");
	}

	/* the LABEL devices (the identity texts of operators' boxes): chosen by name, provisional, the module's own shape; the
	 * device's sample is each label row's base, its OMCC version (where its source gives one) is presented */
	{
		u32 nlabel = 0, bad = 0;
		for (u32 i = 0; i < lib->ndev; i++) {
			const struct omcid_persona *d = &lib->p[i];
			const struct tkv u[] = { { "gpon.onu.persona", d->name }, END };
			/* (R2: the device's own family; R3: its OMCC version, else the family's — a confirmed one: a provisional one is
			 * held — else the module's 160) */
			const struct omcid_persona *st = d->family_name ? omcid_persona_family_named(d->family_name) : NULL;
			bool fo = st && omcid_test_cnum(st, "257.2") >= 0 && omcid_test_cev(st, "257.2") != OMCID_PEV_PROVISIONAL;
			const char *of = omcid_test_cnum(d, "257.2") >= 0 ? "model" : fo ? "family" : "module";
			char omcc[8];
			if (!omcid_test_label_device(d))   /*@ (labels.json's: W1334 part T29) */
				continue;
			nlabel++;
			snprintf(omcc, sizeof omcc, "%d", omcid_test_cnum(d, "257.2") >= 0 ? omcid_test_cnum(d, "257.2") : fo ? omcid_test_cnum(st, "257.2") : 160);
			ok = prof_doc(u, NULL);
			if (!(ok && jeq("name", d->name) && jeq("base.by", "owner") && jeq("evidence.match", "provisional") &&
			      cby("shape.template", "module") && cin("unsupported", "default") && cby("unsupported", "module") &&
			      str_eq(row("vendor_id", "base"), omcid_test_ctext(d, "256.1")) && str_eq(row("vendor_id", "from"), "model") &&
			      str_eq(row("vendor_id", "value"), omcid_test_ctext(d, "256.1")) &&
			      str_eq(row("omcc", "value"), omcc) && str_eq(row("omcc", "from"), of) &&
			      jeq("base.identity_match", "null") && jcount("router_advice") == 0)) {
				bad++;
				SAY("  persona profile label device %s\n", d->name);
				dump_on(true);
			}
		}
		/*@ (W1334 part T21: no floor — a label leaves when its box lands as a model; every one checked, at least one) */
		expect(!bad && nlabel >= 1, "persona profile label devices: each one's document — the owner's pick, provisional, the "
		       "module's shape, its vendor id sample presented (R3) and as the row's base, its OMCC version presented where it "
		       "states one");
		seen = nlabel;
	}
	/* every MODEL device (not a label device) BY RULE from its own entry and model — the hand tables above stay
	 * as known answers of the ones they name, and a landed model needs no hand table: chosen by name, its name, base.by owner,
	 * its grade and evidence.from, its family, every CORE row (ident_cells.py CORE) whose cell its model states as a value —
	 * that value, from the model —, the kind of its mib (base.instances.known) */ /*@ W1334 part T21 */
	{
		static const char *const CORE[] = { "256.1", "256.2", "256.4", "257.1", "257.2", "7.0.1", "7.0.2", "7.0.3", "7.0.4",
						    "7.1.1", "7.1.2", "7.1.3", "7.1.4", NULL };
		u32 nmodel = 0, bad = 0, ncore = 0;
		for (u32 i = 0; i < lib->ndev; i++) {
			const struct omcid_persona *d = &lib->p[i];
			const struct tkv u[] = { { "gpon.onu.persona", d->name }, END };
			const struct profile_field *f;
			const char *w;
			char path[48], want[64];
			u32 bit, k = 0;
			if (omcid_test_label_device(d))
				continue;   /* (a label device: the loop above) */
			nmodel++;
			ok = prof_doc(u, NULL) && jeq("name", d->name) && jeq("base.by", "owner") &&
			     jeq("evidence.match", d->evidence == OMCID_PEV_MODEL ? "model" : d->evidence == OMCID_PEV_MAKER ? "maker" :
				 "provisional") &&
			     (d->family_name ? jeq("family.name", d->family_name) && jeq("family.by", "model") : jeq("family", "null")) &&
			     jeq("base.instances.known", d->rows_named ? "rows" : d->mib ? "text" : "no");
			for (u32 j = 0; (w = omcid_library_evfrom_word(j, &bit)) != NULL; j++) {
				if (!(d->evidence_from & bit))
					continue;
				snprintf(path, sizeof path, "evidence.from.%u", (unsigned)k++);
				ok = ok && jeq(path, w);
			}
			ok = ok && (k ? jcount("evidence.from") == k : jeq("evidence.from", "null"));
			for (u32 r = 0; ok && (f = omcid_prof_row_field(r)) != NULL; r++) {
				const char *x = NULL;
				if (!f->cell || !word_in(f->cell, CORE))
					continue;
				if (str_eq(f->pclass, "label"))
					x = omcid_test_ctext(d, f->cell);
				else if (omcid_test_cnum(d, f->cell) >= 0) {
					snprintf(want, sizeof want, "%d", omcid_test_cnum(d, f->cell));
					x = want;
				}
				if (!x)
					continue;   /* (its cell is not a value: per unit, not known) */
				/* (a text of zeros alone: cells[] carries its empty text, its bytes the field of zeros) */
				ncore++;
				ok = str_eq(row(f->id, "value"), x) && str_eq(row(f->id, "from"), "model");
				if (!ok)
					SAY("  persona profile model device %s: row %s not its model's value %s\n", d->name, f->id, x);
			}
			if (!ok) {
				bad++;
				SAY("  persona profile model device %s\n", d->name);
				dump_on(true);
			}
		}
		expect(!bad && nmodel >= 1 && ncore >= 1, "persona profile model devices: each one's document by rule — chosen by name, "
		       "its grade, what its evidence was confirmed from, its family, every CORE row its model states a value of (that "
		       "value, from the model), the kind of its mib");
		seen += nmodel;
	}
	/* every device of the shipped library has its document above: a label device's or a model device's (both kinds counted) */
	expect(seen == lib->ndev && lib->ndev >= 1, "persona profile devices: every shipped device has its document");
	{
		/* A TEXT MODEL'S SHAPE stands on the SYNTHETIC text model (src/presets/test/lib_rows: synth_text, its
		 * text synth_text.ini, its service point class 11) — never on a shipped device, whose landing may replace its text by
		 * rows (the hand rows above and t_persona_profile_stacks keep only what names their device's own bytes: its template).
		 * Chosen by name: the shape is the model's own text, its port type its service point's, no option it does not use */ /*@ W1334 part T25 */
		static const struct tkv u[] = { { "gpon.onu.persona", "synth_text" }, END };
		const struct omcid_library *sl = omcid_library_refresh("src/presets/test/compiled/personas.json",
								     "src/presets/test/lib_rows/persona/", NULL, omcid_test_lib_read,
								     NULL, NULL);
		ok = sl && sl->loaded && prof_doc(u, NULL);
		expect(ok && jeq("name", "synth_text") && jeq("base.by", "owner") && jeq("base.instances.known", "text") &&
		       cby("shape.template", "model") && cin("shape.template", "synth_text.ini") && cin("shape.uni_type", "pptp") &&
		       cin("shape.pon_slot", "null") && cin("shape.ip_hosts", "null"),
		       "persona profile text model (synthetic): chosen by name, the shape is the model's own text (from model), its "
		       "port type its service point's, no unused option");
		dump_on(!ok || !cby("shape.template", "model"));
		omcid_test_lib_sweep();   /* (the tests' library current again, the synthetic one freed) */
	}
}
OMCID_UTEST(t_persona_profile_devices);

/* ------------------------------------------------------------- ONE DOCUMENT PER STACK-ONLY IDENTITY (and one with neither) */
static void t_persona_profile_stacks(void)
{
	static const struct tkv id[] = { ID("HWTC", "HG8010H"), END };
	static const struct { const char *stack, *serial, *froms, *omcc, *answers; } T[] = {
		{ "huawei", "HWTC0000B002", "oommmsmmm", "133", "strict" },
		{ "zte", "ZTEG0000D004", "oommmmmmm", "160", "promiscuous" },
		{ "fiberhome", "FHTT0000E005", "oommmmmmm", "160", "strict" },
	};
	const struct omcid_library *lib = omcid_library_current();
	char t[200];
	u32 n = 0;
	bool ok;
	for (u32 i = 0; i < ARRAY_LEN(T); i++) {
		const struct tkv env[] = { { "nSerial", T[i].serial }, END };
		ok = prof_doc(id, env);
		snprintf(t, sizeof t, "persona profile stack %s: no device (base none), the stack by the serial's maker code, every "
			 "row's from, OMCC %s, the module's own template", T[i].stack, T[i].omcc);
		expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("base.key", "null") && jeq("base.matched", "null") &&
		       jeq("evidence.match", "null") && jeq("evidence.from", "null") && jeq("family.name", T[i].stack) &&
		       jeq("family.by", "serial") &&
		       jeq("family.answers", T[i].answers) && str_eq(froms(), T[i].froms) && str_eq(row("omcc", "value"), T[i].omcc) &&
		       str_eq(row("vendor_id", "value"), "HWTC") && cby("shape.template", "module") &&
		       cin("unsupported", "default") &&
		       cby("unsupported", "module") && cin("dying_gasp", "on") && cby("dying_gasp", "module") &&
		       oeq("changes_n", "2"), t);
		dump_on(!ok || !str_eq(froms(), T[i].froms));
		if (i == 0)
			expect(ok && str_eq(fact("family", "policy", &n), "applied") && n == 2 &&
			       str_eq(fact("family", "known_classes", &n), "applied") && n == 209 &&
			       str_eq(fact("family", "refusals", &n), "applied") && n == 6 && str_eq(fact("family", "classes", &n), "applied") &&
			       n == 13 && str_eq(fact("family", "ext_lengths", &n), "applied") && n == 7 && str_eq(row("omcc", "runs"), "160"),
			       "persona profile stack huawei: its maker facts are in force (quirks, the class set, refusals, classes, "
			       "answer lengths); OMCC 133 presented while the module runs 160");
		if (str_eq(T[i].stack, "fiberhome"))
			expect(ok && str_eq(fact("family", "known_classes", &n), "provisional") && n == 173 &&
			       str_eq(fact("family", "success_classes", &n), "provisional") && n == 5,
			       "persona profile stack fiberhome: its one image's class sets are listed as held (provisional), not in force");
	}
	{
		/* (a stack with no maker code — lantiq, realtek, econet — is no serial's guess: only a device or the owner names it,
		 * R2) */
		static const char *const NOPRE[] = { "lantiq", "realtek", "econet", "nokia", "cig", "mitrastar", "broadcom" };   /*@ (W1303:
		                                       * ALCL names two families — cig and nokia are named by their devices; W1324: MSTC
		                                       * three; W1414: PTIN three — broadcom is named by its gateways' models) */
		u32 by_serial = 0, named = 0;
		for (u32 i = lib->ndev; i < lib->n; i++)
			by_serial += lib->p[i].nmaker_codes != 0;
		for (u32 i = 0; i < ARRAY_LEN(NOPRE); i++)
			named += omcid_persona_find(NOPRE[i]) && !omcid_persona_find(NOPRE[i])->nmaker_codes;
		expect(by_serial == ARRAY_LEN(T) && lib->n - lib->ndev == ARRAY_LEN(T) + ARRAY_LEN(NOPRE) && named == ARRAY_LEN(NOPRE),
		       "persona profile stacks: every shipped stack a serial's maker code names has its document; the others name none");
	}
	{
		/*@ W1226, W1372 (W1334 §5.5): realtek and econet — one image family each, so every fact is provisional — reach a unit
		 * only as the family of a model that names them (no serial maker code names them, and a family is never the owner's
		 * choice). Under that model chosen by name over an HWTC serial the family
		 * is the model's, not the serial's; its class set and quirks are held (provisional: the pick is consent to the model,
		 * never to its family); the OMCC version is the model's own cell (a text model's shape: the synthetic row of
		 * t_persona_profile_devices, part T25 — a landing may give the host device rows) */
		static const struct { const char *stack, *dev, *omcc; u32 known; } NP[] = { { "realtek", "dlink_dpn_fx3060v", "128", 106 },
											     { "econet", "cwtc_gn630v", "160", 111 } };
		static const struct tkv env[] = { { "nSerial", "HWTC0000B002" }, END };
		for (u32 i = 0; i < ARRAY_LEN(NP); i++) {
			const struct tkv u[] = { ID("HWTC", "HG8010H"), { "gpon.onu.persona", NP[i].dev }, END };
			u32 nk = 0, nq = 0;
			ok = prof_doc(u, env);
			snprintf(t, sizeof t, "persona profile stack %s: the family of its model (%s by name, not the serial's), strict "
				 "shown, its class set and quirks held (provisional), OMCC the model's", NP[i].stack, NP[i].dev);
			expect(ok && jeq("name", NP[i].dev) && jeq("family.name", NP[i].stack) && jeq("family.by", "model") &&
			       jeq("family.answers", "strict") && str_eq(fact("family", "known_classes", &nk), "provisional") &&
			       nk == NP[i].known && str_eq(fact("family", "policy", &nq), "provisional") && nq == 2 &&
			       str_eq(row("omcc", "value"), NP[i].omcc), t);
			dump_on(!ok || nk != NP[i].known);
		}
	}
	{
		/* a serial whose maker code names no family (PTIN: three software stacks under that code) — no
		 * device, no family: the default policy and the module's own values but the owner's identity */ /*@ W1414 (part I3) */
		static const struct tkv env[] = { { "nSerial", "PTIN0000A001" }, END };
		ok = prof_doc(id, env);
		expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("family", "null") && jeq("serial_maker_code", "PTIN") &&
		       str_eq(froms(), "oommmmmmm") && str_eq(row("omcc", "value"), "160") && jcount("facts") == 0 &&
		       cin("unsupported", "default") && cby("unsupported", "module"),
		       "persona profile serial PTIN: no device and no family — the code names none (W1414); every row the module's but "
		       "the owner's identity, no fact");
		dump_on(!ok || !str_eq(froms(), "oommmmmmm"));
	}
	/* neither a device nor a stack: the default policy and the module's own values */
	ok = prof_doc(NULL, NULL);
	expect(ok && jeq("name", "null") && jeq("base.by", "none") && jeq("family", "null") &&
	       jeq("serial_maker_code", "null") && str_eq(froms(), "mmmmmmmmm") && str_eq(cell_froms(), "mmmmmmmmmmm") && jcount("facts") == 0 &&
	       ocount("changes") == 0 && cin("unsupported", "default") && jeq("library.loaded", "true"),
	       "persona profile none: no identity and no serial — every row the module's, no fact, no change");
	dump_on(!ok || !str_eq(froms(), "mmmmmmmmm"));
}
OMCID_UTEST(t_persona_profile_stacks);

/* --------------------------------------------------------------------------------------- the tester's configuration */ /*@ #759 */
static void t_persona_profile_notjones(void)
{
	static const struct tkv u[] = { ID("PTIN", "GR241AG"), { "gpon.onu.ont_version", "3FE56557AAAA" },
					{ "gpon.onu.persona", "fgw6" }, END };
	static const struct tkv env[] = { { "nSerial", "PTIN0000A001" }, END };
	const char *why = NULL;
	bool ok = prof_doc(u, env);
	expect(ok && jeq("name", "fgw6") && jeq("label", "MEO FGW6 (Altice Labs GR141IG)") && jeq("base.by", "owner") &&
	       jeq("base.option.value", "fgw6") && jeq("base.identity_match", "false") && jeq("base.matched", "null"),
	       "persona profile notjones: PTIN / GR241AG with gpon.onu.persona fgw6 reads base fgw6, chosen by the owner, the "
	       "identity not the device's own");
	expect(ok && oeq("changes_n", "2") && ocount("changes") == 3 && str_eq(change("gpon.onu.vendor_id", NULL), "same") &&
	       str_eq(change("gpon.onu.equipment_id", &why), "applied") && str_eq(why, "null") &&
	       str_eq(change("gpon.onu.ont_version", NULL), "applied") && str_eq(change("gpon.onu.persona", NULL), ""),
	       "persona profile notjones: two changes — the equipment ID and the ONT version; the vendor ID is the base's own "
	       "(same), the base choice itself is no change");
	expect(ok && str_eq(froms(), "oooddddmm") && str_eq(row("equipment_id", "value"), "GR241AG") &&
	       str_eq(row("equipment_id", "base"), "GR141IG") && str_eq(row("ont_version", "value"), "3FE56557AAAA") &&
	       str_eq(row("ont_version", "base"), "3NTRGW1330r020") && oeq("changes.1.field", "equipment_id") &&
	       oeq("changes.1.class", "personal") && oeq("changes.1.value", "GR241AG"),
	       "persona profile notjones: the changed rows present the owner's values, the base's beside them");
	dump_on(!ok || !oeq("changes_n", "2"));
}
OMCID_UTEST(t_persona_profile_notjones);

/*@ ------------------------------------------------------------- W1462 FV2: THE BUILD RULE (omcid_profile.c build_pick) */
/* the library's reader with an OLT's pretence record at OMCID_SWDL_STATE_PATH: image 1 active, the OLT's 3FE49717AOCK55 */
static long builds_pretence_rd(void *user, const char *path, char *buf, u32 cap)
{
	if (str_eq(path, OMCID_SWDL_STATE_PATH)) {
		struct omcid_swdl_pretend pr = { .valid = true, .active = 1, .committed = 0, .over = 2 };
		strbuf sb;
		memcpy(pr.ver[1], "3FE49717AOCK55", 14);
		pr.basis_valid[0] = pr.basis_valid[1] = 1;
		sb_init(&sb, buf, cap);
		omcid_swdl_pretend_render(&pr, &sb);
		return sb.overflow ? -EFBIG : (long)sb.len;
	}
	return omcid_test_lib_read(user, path, buf, cap);
}

static void t_persona_profile_builds(void)
{
	static const struct tkv none[] = { ID("ALCL", "__________G-010G-R__"), END };
	static const struct tkv v55[] = { ID("ALCL", "__________G-010G-R__"), { "gpon.onu.omcid_version", "3FE49717AOCK55" }, END };
	static const struct tkv v12[] = { ID("ALCL", "__________G-010G-R__"), { "gpon.onu.omcid_version", "3FE49717AOCK12" }, END };
	static const struct tkv named[] = { ID("ALCL", "__________G-010G-R__"), { "gpon.onu.omcid_version", "3FE49717AOCK55" },
					    { "gpon.onu.persona", "g010g_r_aock67" }, END };
	bool ok = prof_doc(none, NULL);
	expect(ok && jeq("name", "g010g_r") && jeq("base.by", "identity") && jeq("base.build.why", "default") &&
	       jeq("base.build.shape_of", "3FE49717AOCK38") && jeq("base.build.presented", "3FE49717AOCK38") &&
	       jeq("base.build.held", "true"),
	       "persona profile builds: the G-010G-R's identity with no software version presents its default build (AOCK38), "
	       "said: base.build why default");
	dump_on(!ok || !jeq("name", "g010g_r"));
	ok = prof_doc(v55, NULL);
	expect(ok && jeq("name", "g010g_r_aock55") && jeq("base.by", "identity") && jeq("base.build.why", "owner") &&
	       jeq("base.build.presented", "3FE49717AOCK55") && jeq("base.build.shape_of", "3FE49717AOCK55") &&
	       jeq("base.build.held", "true"),
	       "persona profile builds: the owner's software version 3FE49717AOCK55 puts the build variant g010g_r_aock55 in force "
	       "(its shape), the identity still the chooser");
	dump_on(!ok || !jeq("name", "g010g_r_aock55"));
	ok = prof_doc(v12, NULL);
	expect(ok && jeq("name", "g010g_r") && jeq("base.build.why", "owner") && jeq("base.build.presented", "3FE49717AOCK12") &&
	       jeq("base.build.shape_of", "3FE49717AOCK38") && jeq("base.build.held", "false"),
	       "persona profile builds: a version no build of the device names (3FE49717AOCK12) gets the DEFAULT build's shape, said: "
	       "held false — never a guess by number");
	ok = prof_doc(named, NULL);
	expect(ok && jeq("name", "g010g_r_aock67") && jeq("base.by", "owner") && jeq("base.build", "null"),
	       "persona profile builds: a variant the owner names (gpon.onu.persona g010g_r_aock67) is exactly that device, whatever "
	       "his software version — the rule does not run (base.build null)");
	/* the OLT's revealed version: a pretence record read at the library's refresh (through its reader) */
	(void)omcid_test_lib_load(NULL, NULL, builds_pretence_rd, NULL);
	ok = prof_doc(none, NULL);
	expect(ok && jeq("name", "g010g_r_aock55") && jeq("base.build.why", "olt") && jeq("base.build.presented", "3FE49717AOCK55"),
	       "persona profile builds: with no owner's version, the version an OLT's pushed image revealed (its pretence record, "
	       "image 1 active: 3FE49717AOCK55) puts that build's variant in force (why olt)");
	{
		static const struct tkv v67[] = { ID("ALCL", "__________G-010G-R__"), { "gpon.onu.omcid_version", "3FE49717AOCK67" },
						  END };
		ok = prof_doc(v67, NULL);
		expect(ok && jeq("name", "g010g_r_aock67") && jeq("base.build.why", "owner"),
		       "persona profile builds: the owner's version wins over the OLT's revealed one (3FE49717AOCK67 over the pretence's "
		       "AOCK55)");
	}
	omcid_test_lib_base();   /* (the tests' library again: no pretence) */
	ok = prof_doc(none, NULL);
	expect(ok && jeq("name", "g010g_r") && jeq("base.build.why", "default"),
	       "persona profile builds: the tests' library again — no pretence, the default build");
}
OMCID_UTEST(t_persona_profile_builds);

/* ----------------------------------------------------------------------- a change's four states, the shape and its sources */
static void t_persona_profile_changes(void)
{
	static const struct tkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	/* the FGW6 with every kind of option set */
	static const struct tkv a[] = { ID("PTINX", "GR141IG"), { "gpon.onu.omcc_version", "128" },
					{ "gpon.onu.uni_type", "veip" }, { "gpon.onu.pon_slot", "3" },
					{ "gpon.onu.omcid_version", "V1.0" }, { "gpon.onu.ident_pad", "space" },
					{ "gpon.onu.persona", "u_a" }, { "gpon.u_a", "profile" },
					{ "gpon.u_a.base", "fgw6" }, { "gpon.u_a.cell", "256.4=1 257.3=x 256.1=ABCD 256.4=2" }, { "gpon.u_a.policy", "card_identity=nope" }, END };
	/* the module's own VEIP template, prx126, a slot, IP hosts, a software version, an IOP mask */
	static const struct tkv b[] = { { "gpon.onu.uni_type", "veip" }, { "gpon.onu.veip_layout", "prx126" },
					{ "gpon.onu.ip_hosts", "3" }, { "gpon.onu.omcid_version", "V1.0" },
					
					{ "gpon.onu.omcc_version", "999" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=0x10 card_identity=1" }, END };
	/*@ a named template over the FGW6 identity (R4: the shape alone is replaced), a U-Boot IOP mask beside the option's (W1189:
	 * the variable is not read) */
	static const struct tkv c[] = { ID("PTIN", "GR141IG"), { "gpon.onu.mib_file", "custom.ini" }, { "gpon.onu.uni_type", "veip" },
					{ "gpon.onu.pon_slot", "300" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=4" }, END };
	static const struct tkv c_env[] = { { "nSerial", "PTIN0000A001" }, { "omci_iop_mask", "8" }, END };
	/* the module's PPTP template with the options that say what the module does anyway */
	static const struct tkv d[] = { { "gpon.onu.uni_type", "pptp" }, { "gpon.onu.veip_layout", "prx126" },
					{ "gpon.onu.ip_hosts", "1" }, { "gpon.onu.ident_pad", "nul" }, { "gpon.onu.mib_file", "auto.ini" },
					{ "gpon.onu.tm_option", "7" }, END };
	/* the custom profile gpon.onu.persona names does not exist */ /*@ W1334 §5.6 (part O2) */
	static const struct tkv e[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "u_gone" }, { "gpon.onu.ont_version", "OWNV" }, END };
	/* a persona name THE validator refuses (no device of the library) — never quoted */ /*@ W1334 part O5c */
	static const struct tkv nodev[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "no_such_device" }, END };
	const char *why = NULL, *val = NULL;
	bool ok = prof_doc(a, sn);
	expect(ok && str_eq(change("gpon.onu.vendor_id", &why), "refused") && strstr(why, "4-byte field") && !strstr(why, "PTINX") &&
	       str_eq(row("vendor_id", "from"), "model") && str_eq(row("vendor_id", "value"), "PTIN") &&
	       str_eq(change("gpon.u_a.cell", NULL), "same") && str_eq(row("tm_option", "from"), "owner") &&
	       g_c.prof.cell[omcid_prof_row("tm_option")].from == OMCID_BY_PROFILE &&
	       str_eq(change("gpon.onu.omcc_version", NULL), "applied") && str_eq(row("omcc", "value"), "128") &&
	       str_eq(row("omcc", "from"), "owner") && str_eq(row("omcc", "runs"), "null") && str_eq(row("omcc", "base"), "134"),
	       "persona profile changes: a vendor ID that does not fit is refused and named (the next layer applies: the base's "
	       "sample); the custom profile's TM option equal to the base's is the same, and kept in force (C3); an OMCC version "
	       "is applied, the base's beside it");
	{
		/* the custom profile's items — 256.4=1 taken (the first), 257.3=x refused by its form, 256.1 refused
		 * (C1: a common cell is the unit's), 256.4 twice refused; each a change of gpon.u_a.cell in the list's order */ /*@ W1334 §5.6 (part O2) */
		u32 cnt = ocount("changes"), at = 0;
		char st[4][16], wy[4][200], vl[4][32], path[64];
		memset(st, 0, sizeof st);
		memset(wy, 0, sizeof wy);
		memset(vl, 0, sizeof vl);
		for (u32 i = 0; cnt != 0xffffffffu && i < cnt && at < 4u; i++) {
			snprintf(path, sizeof path, "changes.%u.uci", (unsigned)i);
			if (!oeq(path, "gpon.u_a.cell"))
				continue;
			snprintf(path, sizeof path, "changes.%u.state", (unsigned)i);
			strlcpy(st[at], jo(path), sizeof st[at]);
			snprintf(path, sizeof path, "changes.%u.value", (unsigned)i);
			strlcpy(vl[at], jo(path), sizeof vl[at]);
			snprintf(path, sizeof path, "changes.%u.why", (unsigned)i);
			strlcpy(wy[at++], jo(path), sizeof wy[0]);
		}
		expect(ok && at == 4u && str_eq(st[0], "same") && str_eq(st[1], "refused") && strstr(wy[1], "its value is not a number") &&
		       !strstr(wy[1], "=x") && !strstr(wy[2], "ABCD") &&
		       /*@ W1419 P1: a text the validator takes is shown (the first, and the one named twice), a refused one is not */
		       str_eq(vl[0], "256.4=1") && str_eq(vl[1], "null") && str_eq(vl[2], "null") && str_eq(vl[3], "256.4=2") &&
		       str_eq(st[2], "refused") && strstr(wy[2], "set on the unit itself") && str_eq(st[3], "refused") &&
		       strstr(wy[3], "already names it") && g_c.prof.cell[omcid_prof_row("product_code")].from == OMCID_BY_MODEL &&
		       str_eq(row("vendor_id", "from"), "model") &&
		       jeq("base.by", "owner") && jeq("name", "fgw6"),
		       "persona profile changes: the custom profile's cells, item by item — taken, refused by its form, refused as a "
		       "common cell (C1: the unit's), refused as named twice — each why in plain words, never the value, a refused text "
		       "never shown; the section's base "
		       "chooses the model by name");
		if (at != 4u || !str_eq(st[0], "same"))
			SAY("  cells: %u [%s|%s] [%s|%s] [%s|%s] [%s|%s]\n", (unsigned)at, st[0], wy[0], st[1], wy[1], st[2], wy[2], st[3], wy[3]);
		dump_on(!ok || at != 4u);
	}
	expect(ok && str_eq(change("gpon.onu.uni_type", &why), "applied") && str_eq(why, "null") &&
	       str_eq(change("gpon.onu.pon_slot", NULL), "applied") && cby("shape.template", "module") &&
	       cin("shape.template", "data_1v_8q.ini") && cin("shape.uni_type", "veip") && cin("shape.pon_slot", "3") &&
	       str_eq(fact("model", "sink_classes", NULL), "shape not in force") &&
	       str_eq(change("gpon.onu.omcid_version", NULL), "applied") &&
	       str_eq(row("sw_version_0", "from"), "owner") && str_eq(row("sw_version_0", "value"), "V1.0") &&
	       str_eq(change("gpon.onu.ident_pad", NULL), "") && str_eq(row("ident_pad", "value"), "nul") &&
	       str_eq(change_at("gpon.u_a.policy", 0, &why, &val), "refused") && strstr(why, "not one of that row's words") &&
	       str_eq(val, "null") &&
	       oeq("changes_n", "4"),
	       "persona profile changes: W1334 §5.6 R4 — the owner's port type and slot win under the device's own template: his "
	       "VEIP differs from the FGW6's PPTP text, so the module's VEIP template with his slot (the device's sinks not in force); "
	       "a typed software version applies (over the device's ME 7 picture), its own bytes (gpon.onu.ident_pad is read no "
	       "more: no change, the model's padding); a card identity word the custom profile's list does not take is refused");
	dump_on(!ok || !oeq("changes_n", "4"));

	ok = prof_doc(b, NULL);
	expect(ok && cby("shape.template", "module") && cin("shape.template", "data_1v_8q.ini") && cin("shape.uni_type", "veip") &&
	       cin("shape.veip_layout", "prx126") && cin("shape.pon_slot", "14") && cin("shape.ip_hosts", "3") &&
	       str_eq(change("gpon.onu.uni_type", NULL), "applied") && str_eq(change("gpon.onu.veip_layout", NULL), "applied") &&
	       str_eq(change("gpon.onu.ip_hosts", NULL), "applied") && str_eq(change("gpon.onu.omcid_version", NULL), "applied") &&
	       str_eq(row("sw_version_0", "from"), "owner") && str_eq(row("sw_version_1", "from"), "owner") &&
	       str_eq(row("sw_version_0", "value"), "V1.0") && str_eq(change_item("gpon.u_t.policy", "iop_mask=0x10", NULL), "applied") &&
	       str_eq(row("iop_mask", "value"), "16") && str_eq(row("iop_mask", "from"), "owner") &&
	       str_eq(change_item("gpon.u_t.policy", "card_identity=1", NULL), "applied") && str_eq(row("card_identity", "value"), "1") &&
	       str_eq(change("gpon.onu.omcc_version", &why), "refused") && strstr(why, "OMCC") &&
	       str_eq(row("omcc", "from"), "module") && str_eq(row("omcc", "value"), "160") && oeq("changes_n", "6"),
	       "persona profile changes: the module's VEIP template with prx126 (slot 14), three IP hosts, the software versions, "
	       "an IOP mask and card identity 1 applied; an OMCC version the module does not know refused");
	dump_on(!ok || !oeq("changes_n", "6"));

	ok = prof_doc(c, c_env);
	expect(ok && jeq("name", "fgw6") && jeq("base.by", "identity") && jeq("base.matched.device", "fgw6") &&
	       cby("shape.template", "unit") && cin("shape.template", "custom.ini") && cin("shape.uni_type", "null") &&
	       cin("shape.ip_hosts", "1") && str_eq(change("gpon.onu.mib_file", NULL), "applied") &&
	       str_eq(change("gpon.onu.uni_type", &why), "unused") && strstr(why, "named") &&
	       str_eq(change("gpon.onu.pon_slot", &why), "refused") && strstr(why, "0 to 255") &&
	       str_eq(change_item("gpon.u_t.policy", "iop_mask=4", NULL), "applied") &&
	       str_eq(row("iop_mask", "value"), "4") && str_eq(row("iop_mask", "from"), "owner") && cin("unsupported", "success") &&
	       str_eq(row("omcc", "value"), "134") && str_eq(fact("model", "sink_classes", NULL), "shape not in force") &&
	       str_eq(fact("model", "router_point", NULL), "shape not in force") &&
	       str_eq(fact("model", "policy", NULL), "applied") && str_eq(fact("model", "sw_images", NULL), "applied"),
	       "persona profile changes: a named template replaces the SHAPE only (R4) — the base stays in force (its answers, its "
	       "values, its facts), its sinks and router point do not apply; the port type is then unused, a slot out of range "
	       "refused; the boot loader's IOP mask is not read (the option's applies)");
	dump_on(!ok || !cby("shape.template", "unit"));

	ok = prof_doc(d, NULL);
	expect(ok && str_eq(change("gpon.onu.uni_type", NULL), "same") && str_eq(change("gpon.onu.veip_layout", &why), "unused") &&
	       strstr(why, "veip port type") && str_eq(change("gpon.onu.ip_hosts", NULL), "same") &&
	       str_eq(change("gpon.onu.ident_pad", NULL), "") && str_eq(row("ident_pad", "value"), "nul") &&
	       str_eq(change("gpon.onu.mib_file", NULL), "same") && str_eq(change("gpon.onu.tm_option", NULL), "") &&
	       str_eq(row("tm_option", "from"), "module") && oeq("changes_n", "0") && cby("shape.template", "module") &&
	       cin("shape.uni_type", "pptp"),
	       "persona profile changes: options that say what the module does anyway are the same (no change counted); a VEIP "
	       "layout under the PPTP template is unused; the retired gpon.onu.ident_pad and gpon.onu.tm_option are no change (read "
	       "no more, W1334 §5.6)");
	dump_on(!ok || !oeq("changes_n", "0"));

	/* a custom profile's name no section has — refused and named; the model the identity chooses; the
	 * unit's own values kept */ /*@ W1334 §5.6 (part O2) */
	ok = prof_doc(e, sn);
	expect(ok && jeq("base.option.value", "u_gone") && jeq("base.option.rejected", "true") && jeq("base.by", "identity") &&
	       jeq("name", "fgw6") && str_eq(row("ont_version", "value"), "OWNV") && str_eq(row("ont_version", "from"), "owner") &&
	       g_c.prof.base_why == OMCID_BB_SECTION && !g_c.prof.profile,
	       "persona profile changes: gpon.onu.persona names a custom profile no section has — rejected, the identity's model, "
	       "the unit's ONT version kept");
	dump_on(!ok || !jeq("base.option.rejected", "true"));
	ok = prof_doc(nodev, sn);
	expect(ok && jeq("base.option.value", "null") && jeq("base.option.rejected", "true") && jeq("base.by", "identity") &&
	       g_c.prof.base_why == OMCID_BB_NAME && !strstr(g_doc, "no_such_device"),
	       "persona profile changes: gpon.onu.persona naming no device — refused and never quoted (W1334 part O5c: a text THE "
	       "validator refuses is in no document), the identity's model");
}
OMCID_UTEST(t_persona_profile_changes);

/*@ W1334 §5.6 C3 (part O2): an owner's value EQUAL to the model's is KEPT — in force from the owner's layer, its change `same` —
 * and stays the owner's after a switch to a model that differs: the two cases W1343 N4 names (an own-profile cell 256.4 = 2 under
 * ma5671a_own; the owner's uni_type veip under the MitraStar model, gbember's configuration) */
static void t_persona_profile_c3(void)
{
	static const struct tkv sn_hwtc[] = { { "nSerial", "HWTC0000B002" }, END }, sn_mstc[] = { { "nSerial", "MSTC0000F006" }, END };
	static const struct tkv own_eq[] = { { "gpon.onu.persona", "u_c3" }, { "gpon.u_c3", "profile" },
					     { "gpon.u_c3.base", "ma5671a_own" }, { "gpon.u_c3.cell", "256.4=2" }, END };
	static const struct tkv own_sw[] = { { "gpon.onu.persona", "u_c3" }, { "gpon.u_c3", "profile" }, { "gpon.u_c3.base", "fgw6" },
					     { "gpon.u_c3.cell", "256.4=2" }, END };
	/*@ (W1439 part RG: the MitraStar is provisional — chosen by name only) */
	static const struct tkv mstc_eq[] = { ID("MSTC", "GPT2742GX4X5"), { "gpon.onu.persona", "mstc_gpt2742gx4x5v6" },
					      { "gpon.onu.uni_type", "veip" }, END };
	static const struct tkv mstc_sw[] = { ID("MSTC", "GPT2742GX4X5"), { "gpon.onu.persona", "generic" },
					      { "gpon.onu.uni_type", "veip" }, END };
	static const struct tkv own_aside[] = { { "gpon.onu.persona", "u_c3" }, { "gpon.u_c3", "profile" },
						{ "gpon.u_c3.base", "ma5671a_own" }, { "gpon.u_c3.cell", "256.4=2" },
						{ "gpon.u_c3.fact", "-model.tm_option" }, END };
	static const struct tkv unit_aside[] = { { "gpon.onu.persona", "u_c3" }, { "gpon.u_c3", "profile" },
						 { "gpon.u_c3.base", "ma5671a_own" }, { "gpon.onu.vendor_id", "HWTC" },
						 { "gpon.u_c3.fact", "-model.vendor_id" }, END };
	const int tm = omcid_prof_row("tm_option");
	bool ok = prof_doc(own_eq, sn_hwtc);
	expect(ok && jeq("name", "ma5671a_own") && str_eq(change("gpon.u_c3.cell", NULL), "same") &&
	       g_c.prof.cell[tm].from == OMCID_BY_PROFILE && str_eq(row("tm_option", "value"), "2") &&
	       str_eq(row("tm_option", "base"), "2") && g_c.id.tm == 2 && oeq("changes_n", "0"),
	       "persona profile C3: an own-profile cell 256.4 = 2 under ma5671a_own, equal to the model's — kept in force from the "
	       "custom profile, its change `same` (not counted)");
	dump_on(!ok || g_c.prof.cell[tm].from != OMCID_BY_PROFILE);
	ok = prof_doc(own_sw, sn_hwtc);
	expect(ok && jeq("name", "fgw6") && str_eq(change("gpon.u_c3.cell", NULL), "applied") && g_c.id.tm == 2 &&
	       g_c.prof.cell[tm].from == OMCID_BY_PROFILE && str_eq(row("tm_option", "value"), "2") &&
	       str_eq(row("tm_option", "base"), "1"),
	       "persona profile C3: ... after a switch to a model that differs (the FGW6's 1) the owner's 2 is still in force, applied");
	ok = prof_doc(mstc_eq, sn_mstc);
	expect(ok && jeq("name", "mstc_gpt2742gx4x5v6") && str_eq(change("gpon.onu.uni_type", NULL), "same") &&
	       cin("shape.uni_type", "veip"),
	       "persona profile C3: the owner's uni_type veip under the MitraStar model, equal to the model's — kept, `same`");
	ok = prof_doc(mstc_sw, sn_mstc);
	expect(ok && jeq("name", "null") && str_eq(change("gpon.onu.uni_type", NULL), "applied") && cin("shape.uni_type", "veip"),
	       "persona profile C3: ... after a switch to no model (generic: the module's pptp) the owner's veip is still in force, "
	       "applied");
	/*@ W1334 §5.8 W1419 P3 (a): `same` is THE CELL LOOP's — the owner's value against what the layers under him give IN FORCE
	 * (what would apply were his value removed), never against the model's cell whatever its state — and so is the row's model
	 * half (W1334 part O9c: r683's presented[].base, the model's cell whatever its state, left with presented[]). The model's
	 * cell he SET ASIDE, his value equal to it: applied, not same, nothing under him — an item of the custom profile and an
	 * option of the unit */
	ok = prof_doc(own_aside, sn_hwtc);
	expect(ok && jeq("name", "ma5671a_own") && str_eq(change("gpon.u_c3.cell", NULL), "applied") &&
	       str_eq(change("gpon.u_c3.fact", NULL), "applied") && g_c.prof.cell[tm].from == OMCID_BY_PROFILE &&
	       g_c.prof.cell[tm].same == GK_CMP_DIFFERS && !g_c.prof.cell[tm].under && str_eq(row("tm_option", "value"), "2") &&
	       str_eq(row("tm_option", "base"), "null") && g_c.id.tm == 2,
	       "persona profile C3: an own-profile cell 256.4 = 2 equal to ma5671a_own's, the model's cell SET ASIDE (-model.tm_option) "
	       "— nothing under it: applied (the loop's `same`), in force his 2; the row's model half the module's (no value known)");
	dump_on(!ok || !str_eq(change("gpon.u_c3.cell", NULL), "applied"));
	ok = prof_doc(unit_aside, sn_hwtc);
	expect(ok && jeq("name", "ma5671a_own") && str_eq(change("gpon.onu.vendor_id", NULL), "applied") &&
	       g_c.prof.cell[omcid_prof_row("vendor_id")].same == GK_CMP_DIFFERS && str_eq(row("vendor_id", "base"), "null") &&
	       !memcmp(g_c.id.vendor, "HWTC", 4),
	       "persona profile C3: ... the unit's vendor id HWTC equal to the model's, its cell set aside (-model.vendor_id): applied");
}
OMCID_UTEST(t_persona_profile_c3);

/* ------------------------------------------------------------------------------------------------------------- the keys */
static void t_persona_profile_keys(void)
{
	static const struct tkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	static const struct tkv by_id[] = { ID("PTIN", "GR141IG"), END };
	static const struct tkv by_name[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "fgw6" }, END };
	static const struct tkv tm0[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "u_k" }, { "gpon.u_k", "profile" },
					  { "gpon.u_k.cell", "256.4=0" }, END };
	static const struct tkv ver[] = { ID("PTIN", "GR141IG"), { "gpon.onu.ont_version", "OTHERVERSION" }, END };
	static const struct tkv veip[] = { { "gpon.onu.uni_type", "veip" }, END };
	static const struct tkv slot[] = { { "gpon.onu.pon_slot", "5" }, END };
	static const struct tkv other[] = { ID("ZTEG", "F601"), END };
	static const struct tkv generic[] = { ID("ZTEG", "F601"), { "gpon.onu.persona", "generic" }, END };
	static const struct tkv nodev[] = { ID("HWTC", "HG8010H"), END };
	static const struct tkv sn_zte[] = { { "nSerial", "ZTEG0000D004" }, END };
	char key[20], mkey[20], bkey[20];
	bool ok = prof_doc(by_id, sn);
	strlcpy(key, js("key"), sizeof key);
	strlcpy(mkey, js("model_key"), sizeof mkey);
	strlcpy(bkey, js("base.key"), sizeof bkey);
	expect(ok && strlen(key) == 16 && strlen(mkey) == 16 && strlen(bkey) == 16 && !str_eq(key, mkey) && !str_eq(key, bkey) &&
	       strspn(key, "0123456789abcdef") == 16, "persona profile keys: three keys of 16 hex digits, each its own");
	ok = prof_doc(by_id, sn);
	expect(ok && jeq("key", key) && jeq("model_key", mkey) && jeq("base.key", bkey),
	       "persona profile keys: the same configuration gives the same keys");
	ok = prof_doc(by_name, sn);
	expect(ok && jeq("base.by", "owner") && jeq("key", key) && jeq("model_key", mkey) && jeq("base.key", bkey),
	       "persona profile keys: the same profile chosen by name gives the same keys (who chose is not part of them)");
	ok = prof_doc(tm0, sn);
	expect(ok && !jeq("key", key) && !jeq("model_key", mkey) && jeq("base.key", bkey),
	       "persona profile keys: a model value (the TM option) moves key and model_key; the base's own key stays");
	ok = prof_doc(ver, sn);
	expect(ok && !jeq("key", key) && jeq("model_key", mkey) && jeq("base.key", bkey),
	       "persona profile keys: a label value (the ONT version) moves key alone — model_key is the profile without the "
	       "label values");
	ok = prof_doc(other, sn);
	expect(ok && !jeq("key", key) && !jeq("model_key", mkey) && !jeq("base.key", bkey) && !jeq("base.key", "null"),
	       "persona profile keys: another device, other keys");
	/* a fact in force is part of the keys: the F601's one refusal row — the same presented values and shape with the device
	 * and without it (generic) */
	strlcpy(key, js("key"), sizeof key);
	strlcpy(mkey, js("model_key"), sizeof mkey);
	ok = prof_doc(generic, sn);
	expect(ok && jeq("name", "null") && str_eq(froms(), "oommmmmmm") && !jeq("key", key) && !jeq("model_key", mkey),
	       "persona profile keys: a fact in force moves them (the F601's refusal row: the same rows with and without the device)");
	/*@ ... and a name is not: a family with no fact in force gives the key of no family (the PTIN serial's: its code names
	 * none, W1414) */
	ok = prof_doc(nodev, sn);
	strlcpy(key, js("key"), sizeof key);
	strlcpy(mkey, js("model_key"), sizeof mkey);
	ok = ok && jeq("family", "null") && prof_doc(nodev, sn_zte);
	expect(ok && jeq("family.name", "zte") && jeq("key", key) && jeq("model_key", mkey),
	       "persona profile keys: a family with no fact in force gives the key of no family (a family's name is no part of it)");
	/* a fact's CONTENT is part of the keys: the same device, the same rows and shape — one more refusal row (two small
	 * libraries that differ in that row alone) */
	{
		static const char *const LIBK = "{\"format\":4,\"devices\":[{\"name\":\"zte_f601\",\"label\":\"ZTE F601\",\"match\":"
			"[{\"vendor_id\":\"ZTEG\",\"equipment_id_prefix\":\"F601\"}],\"refusals\":[{\"class\":247,\"actions\":[\"test\"]}%s]}],"
			"\"families\":[]}";
		static char text[2][512];
		const struct omcid_library *l[2];
		u32 nref[2] = { 0, 0 };
		bool same = true;
		snprintf(text[0], sizeof text[0], LIBK, "");
		snprintf(text[1], sizeof text[1], LIBK, ",{\"class\":999,\"actions\":[\"get\"],\"result\":4}");
		for (u32 i = 0; i < 2; i++) {
			l[i] = omcid_test_lib_load(text[i], NULL, NULL, NULL);   /* (THE loader: current until the tests' library is again) */
			ok = l[i] && l[i]->loaded;
			if (ok)
				ok = prof_doc(other, sn_zte) && str_eq(fact("model", "refusals", &nref[i]), "applied") &&
				     jeq("name", "zte_f601") && str_eq(froms(), "oommmmmmm");
			omcid_test_lib_base();
			if (!l[i] || !l[i]->loaded)
				break;
			if (i == 0) {
				strlcpy(key, js("key"), sizeof key);
				strlcpy(mkey, js("model_key"), sizeof mkey);
				strlcpy(bkey, js("base.key"), sizeof bkey);
			} else {
				same = jeq("key", key) || jeq("model_key", mkey) || jeq("base.key", bkey);
			}
			if (!ok)
				break;
		}
		expect(ok && nref[0] == 1 && nref[1] == 2 && !same,
		       "persona profile keys: a fact's content moves all three (the F601 with one more refusal row, the same rows "
		       "and shape)");
		if (l[0] && !l[0]->loaded)
			SAY("  %s\n", l[0]->error);
		omcid_test_lib_sweep();
	}
	/* no device, no stack, nothing typed: the keys depend on omcid's own defaults alone — pinned, so that the host build and
	 * the unit's (big-endian) give one value. A change of the canonical form moves it: re-pin it WITH that change */
	ok = prof_doc(NULL, NULL);
	strlcpy(key, js("key"), sizeof key);
	strlcpy(mkey, js("model_key"), sizeof mkey);
	expect(ok && jeq("base.key", "null") && str_eq(key, "fc66f90e28803095") && str_eq(mkey, "6cc31466096d64a0"),
	       "persona profile keys: the module's own profile has the pinned keys (the same on the host and on the unit)");
	if (!str_eq(key, "d21a510dedfb0c5e"))
		SAY("  key %s model_key %s\n", key, mkey);
	ok = prof_doc(veip, NULL);
	expect(ok && !jeq("key", key) && !jeq("model_key", mkey), "persona profile keys: the shape is part of them (another template)");
	ok = prof_doc(slot, NULL);
	expect(ok && !jeq("key", key) && !jeq("model_key", mkey), "persona profile keys: ... and its transforms (a slot)");
}
OMCID_UTEST(t_persona_profile_keys);

/*@ ---------------------------------------------- W1372 (W1334 §5.4.1 THE FIX): the `classes` fact is a set of CLASSES — a class
 * with two entries (one per mode) counts and lists once, and two libraries that differ only in how a class's entries are
 * split render the same fact (the split is the library's representation, not a fact of the ONT) */
static const char *fact_items(const char *scope, const char *kind)
{
	char path[64];
	u32 cnt = jcount("facts");
	for (u32 i = 0; cnt != 0xffffffffu && i < cnt; i++) {
		snprintf(path, sizeof path, "facts.%u.scope", (unsigned)i);
		if (!jeq(path, scope))
			continue;
		snprintf(path, sizeof path, "facts.%u.kind", (unsigned)i);
		if (!jeq(path, kind))
			continue;
		snprintf(path, sizeof path, "facts.%u.items", (unsigned)i);
		return js(path);
	}
	return "";
}

static void t_persona_profile_classes_fact(void)
{
	/* one device, two modes; class 65001 stated as %s (A: an entry for mode a and the default — two entries of one class;
	 * B: one entry), class 65002 once; %s = the rest of the classes list */
	static const char *const LIBC = "{\"format\":4,\"devices\":[{\"name\":\"d_cls\",\"label\":\"D\",\"match\":[{\"vendor_id\":"
		"\"ZZZZ\",\"equipment_id_prefix\":\"Q1\"}],\"modes\":[{\"name\":\"a\",\"when\":{\"olt_vendor\":\"ALCL\"}},{\"name\":"
		"\"b\"}],\"classes\":[%s%s]}],\"families\":[]}";
	static const char *const SPLIT = "{\"class\":65001,\"mode\":\"a\",\"attrs\":[{\"n\":1,\"size\":2,\"access\":\"R\"}]},"
		"{\"class\":65001,\"attrs\":[{\"n\":1,\"size\":2,\"access\":\"R\"}]}";
	static const char *const WHOLE = "{\"class\":65001,\"attrs\":[{\"n\":1,\"size\":2,\"access\":\"R\"}]}";
	static const char *const MORE = ",{\"class\":65002,\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"RW\"}]}";
	static const struct tkv by_name[] = { { "gpon.onu.persona", "d_cls" }, END };
	static char text[3][1024];
	char items[3][64];
	u32 n[3] = { 0xffffffffu, 0xffffffffu, 0xffffffffu };
	bool ok = true;
	snprintf(text[0], sizeof text[0], LIBC, SPLIT, "");      /* two entries of one class, alone */
	snprintf(text[1], sizeof text[1], LIBC, SPLIT, MORE);    /* ... beside another class */
	snprintf(text[2], sizeof text[2], LIBC, WHOLE, MORE);    /* the same classes, 65001 in one entry */
	for (u32 i = 0; i < 3; i++) {
		const struct omcid_library *l = omcid_test_lib_load(text[i], NULL, NULL, NULL);
		bool lok = l && l->loaded;
		if (l && !l->loaded)
			SAY("  %s\n", l->error);
		items[i][0] = 0;
		if (lok && prof_doc(by_name, NULL) && jeq("name", "d_cls") && str_eq(fact("model", "classes", &n[i]), "applied"))
			strlcpy(items[i], fact_items("model", "classes"), sizeof items[i]);
		else
			ok = false;
		omcid_test_lib_base();
	}
	omcid_test_lib_sweep();
	expect(ok && n[0] == 1 && str_eq(items[0], "[65001]"),
	       "persona profile classes fact: two entries of one class (one per mode) are ONE class — n 1, listed once");
	expect(ok && n[1] == 2 && n[2] == 2 && str_eq(items[1], "[65001,65002]") && str_eq(items[1], items[2]),
	       "persona profile classes fact: two libraries that differ only in how a class's entries are split render the "
	       "same fact (n and items)");
	if (!ok || n[0] != 1 || n[1] != 2 || n[2] != 2)
		SAY("  classes fact: n %u %u %u, items %s | %s | %s\n", (unsigned)n[0], (unsigned)n[1], (unsigned)n[2], items[0],
		    items[1], items[2]);
}
OMCID_UTEST(t_persona_profile_classes_fact);

/*@ ------------------------------------------------------------------- W1372 (W1334 §5.5, W1374's ruling): THE FOUR RULINGS
 * and the open point, each through THE loader and resolver — every one reproduces r683 (the sweep, profile_sweep.py, proves it
 * case by case); here each is pinned on the case that shows it, with a mutant that undoes it (cli_mutants.py "persona ruling"):
 *   S1  a family's `answers` is shown, never the answer rule (`unsupported`)
 *   S2  held is decided per LAYER: a model only a name chooses consents to its own provisional statements, never to its
 *       family's; an automatic model's are held whoever chose it (W1440 S1: one presentation)
 *   S3  the family is a RUN-TIME layer: the model's own, else the unit's serial's (the case no unit test pinned before)
 *   S4  the cell loop walks the family too (257.2)
 *   open point  refusals / fixed_answers / ext_lengths are fact kinds of their own, not policy: a model stating only a row
 *               kind keeps its family's policy */
static void t_persona_profile_rulings(void)
{
	static const char LIBR[] = "{\"format\":4,\"devices\":["
		"{\"name\":\"ds2\",\"label\":\"S2\",\"evidence\":\"maker\",\"family\":\"fs2\",\"match\":[{\"vendor_id\":\"RULE\","
		"\"equipment_id_prefix\":\"S2\"}],\"refusals\":[{\"class\":301,\"actions\":[\"get\"],\"evidence\":\"provisional\"}]},"
		"{\"name\":\"dop\",\"label\":\"OP\",\"evidence\":\"maker\",\"family\":\"fop\",\"match\":[{\"vendor_id\":\"RULE\","
		"\"equipment_id_prefix\":\"OP\"}],\"refusals\":[{\"class\":302,\"actions\":[\"set\"]}]},"
		"{\"name\":\"dpf\",\"label\":\"PF\",\"evidence\":\"maker\",\"family\":\"fs2\",\"match\":[{\"vendor_id\":\"RULE\","
		"\"equipment_id_prefix\":\"PF\"}],\"provisional_in_force\":{\"by\":\"owner\",\"date\":\"2026-12-02\"},"
		"\"refusals\":[{\"class\":303,\"actions\":[\"get\"],\"evidence\":\"provisional\"}]}],"
		"\"families\":[{\"name\":\"fs2\",\"label\":\"F S2\",\"maker\":\"M\",\"software\":\"s\",\"maker_codes\":[\"FSFS\"],"
		"\"ext_lengths\":{\"v\":[{\"actions\":[\"create\"],\"len\":3}],\"evidence\":\"provisional\"}},"
		"{\"name\":\"fop\",\"label\":\"F OP\",\"maker\":\"M\",\"software\":\"s\",\"maker_codes\":[\"FOFO\"],"
		"\"policy\":{\"v\":{\"unknown_class\":\"4\"},\"evidence\":\"maker\"}}]}";
	static const struct tkv hw_sn[] = { { "nSerial", "HWTC0000B002" }, END };
	static const struct tkv alcl_sn[] = { { "nSerial", "ALCL0000C003" }, END };
	static const struct tkv none_id[] = { ID("HWTC", "HG8010H"), END };
	static const struct tkv g010_name[] = { { "gpon.onu.persona", "g010g_r" }, END };
	static const struct tkv label_name[] = { { "gpon.onu.persona", "alcl_g_010s_a_8afga95" }, END };
	static const struct tkv eg_name[] = { { "gpon.onu.persona", "hwtc_eg8010hv6" }, END };
	static const struct tkv f601_id[] = { ID("ZTEG", "F601"), END };
	static const struct tkv s2_id[] = { ID("RULE", "S2"), END }, s2_name[] = { { "gpon.onu.persona", "ds2" }, END };
	static const struct tkv s2_sw[] = { { "gpon.onu.persona", "u_s2" }, { "gpon.u_s2", "profile" }, { "gpon.u_s2.base", "ds2" },
					    { "gpon.u_s2.fact", "+model.refusals" }, END };
	static const struct tkv op_id[] = { ID("RULE", "OP"), END };
	static const struct tkv pf_id[] = { ID("RULE", "PF"), END };
	const struct omcid_library *l;
	u32 n = 0;
	bool ok, a, b;
	/* S1 — an HWTC serial, no device: the huawei family's answers read strict, the answer rule stays the module's default */
	ok = prof_doc(none_id, hw_sn);
	expect(ok && jeq("name", "null") && jeq("family.name", "huawei") && jeq("family.by", "serial") &&
	       jeq("family.answers", "strict") && cin("unsupported", "default") && cby("unsupported", "module"),
	       "persona ruling S1: a family's answers is shown (strict), never the answer rule (default, the module's)");
	/* S2 — g010g_r by name: the cig family's provisional ext_lengths stay held */
	ok = prof_doc(g010_name, NULL);
	expect(ok && jeq("name", "g010g_r") && jeq("base.by", "owner") && jeq("family.name", "cig") &&
	       str_eq(fact("family", "ext_lengths", NULL), "provisional"),
	       "persona ruling S2: a pick by name is consent to the model, never to its family (g010g_r: cig's provisional answer "
	       "lengths held)");
	/* S3 — a label device that names no family, by name: under an HWTC serial the family is the serial's (huawei), its maker
	 * statements in force; under ALCL (a code no family names) no family */
	ok = prof_doc(label_name, hw_sn);
	a = ok && jeq("name", "alcl_g_010s_a_8afga95") && jeq("family.name", "huawei") && jeq("family.by", "serial") &&
	    str_eq(fact("family", "known_classes", &n), "applied") && n == 209 && str_eq(fact("family", "refusals", NULL), "applied");
	ok = prof_doc(label_name, alcl_sn);
	b = ok && jeq("name", "alcl_g_010s_a_8afga95") && jeq("family", "null") &&
	    jeq("serial_maker_code", "ALCL") && jcount("facts") == 0;
	expect(a && b, "persona ruling S3: a model that names no family takes the serial's at run time (HWTC: huawei, its maker "
	       "facts in force); a serial no family names gives none");
	/* S4 — hwtc_eg8010hv6 by name (it states no OMCC version): 257.2 from its family, huawei's 133 */
	ok = prof_doc(eg_name, NULL);
	expect(ok && jeq("family.name", "huawei") && jeq("family.by", "model") && str_eq(row("omcc", "value"), "133") &&
	       str_eq(row("omcc", "from"), "family"),
	       "persona ruling S4: the cell loop walks the family layer (hwtc_eg8010hv6: OMCC 133 from huawei)");
	/*@ the open point, closed (W1444 Z6, the coordinator's ruling on the owner's decision of 2026-12-02): zte_f601 by its
	 * identity — its OWN answer rule, success (it takes its family's `answers`: the OEM's rule is its V6 table's class rule,
	 * DATA), so its refusal row yields to it (the profile answers by its own rule), the family's class 347 held (provisional) */
	ok = prof_doc(f601_id, NULL);
	expect(ok && jeq("name", "zte_f601") && cin("unsupported", "success") && cby("unsupported", "model") &&
	       str_eq(fact("model", "refusals", NULL), "the profile answers by its own rule") &&
	       str_eq(fact("family", "classes", &n), "provisional") && n == 1,
	       "persona ruling open point (closed, W1444 Z6): zte_f601 by its identity — its own answer rule success, its refusal "
	       "row yields to it, the family's class 347 held");
	/*@ ... and in a small library: S2's other half (W1440 S1: an automatic model's own provisional statement is held whoever
	 * chose it — by its identity or by name; the owner's +model.KIND applies it; its family's held either way) and the open
	 * point's (a model that states only refusals keeps its family's policy: unknown_class_4 in force) */
	l = omcid_test_lib_load(LIBR, NULL, NULL, NULL);
	ok = l && l->loaded;
	if (l && !l->loaded)
		SAY("  persona ruling: %s\n", l->error);
	a = ok && prof_doc(s2_id, NULL) && jeq("name", "ds2") && str_eq(fact("model", "refusals", NULL), "provisional") &&
	    str_eq(fact("family", "ext_lengths", NULL), "provisional");
	b = ok && prof_doc(s2_name, NULL) && jeq("name", "ds2") && jeq("base.by", "owner") &&
	    str_eq(fact("model", "refusals", NULL), "provisional") && str_eq(fact("family", "ext_lengths", NULL), "provisional");
	expect(a && b, "persona ruling S2: an automatic model's own provisional statement is held by its identity and by name "
	       "alike; its family's stays held either way");
	expect(b, "persona one presentation: an automatic model chosen by name presents what its identity applies (ds2: its "
	       "provisional refusal held both ways — the pick by name is no consent, W1440 S1)");
	ok = ok && prof_doc(s2_sw, NULL) && jeq("name", "ds2") && str_eq(fact("model", "refusals", NULL), "applied") &&
	     str_eq(fact("family", "ext_lengths", NULL), "provisional");
	expect(ok, "persona one presentation: the owner's +model.refusals in a custom profile applies the automatic model's held "
	       "refusal (his explicit word stays his way to apply a held statement); its family's stays held");
	ok = ok && prof_doc(op_id, NULL) && jeq("name", "dop") && str_eq(fact("model", "refusals", NULL), "applied") &&
	     str_eq(fact("family", "policy", NULL), "applied") && strstr(g_doc, "\"unknown_class=4\"") != NULL;
	expect(ok, "persona ruling open point: a model that states only a row kind (refusals) keeps its family's policy "
	       "(unknown_class_4 in force)");
	/*@ W1443 PF: the owner's consent in data — an automatic device whose entry states provisional_in_force applies its model's
	 * provisional statement by its identity (ds2, the same without the member, holds it: above); its family's stays held;
	 * persona.json carries the member */
	a = l && l->loaded && prof_doc(pf_id, NULL) && jeq("name", "dpf") && str_eq(fact("model", "refusals", NULL), "applied") &&
	    str_eq(fact("family", "ext_lengths", NULL), "provisional") && jeq("evidence.provisional_in_force.date", "2026-12-02");
	expect(a, "persona PF: provisional_in_force puts an automatic model's own provisional statement in force by its identity "
	       "(dpf); its family's stays held; persona.evidence.provisional_in_force says so");
	{   /* ... and the loader refuses the member on a device only a name chooses (no match list) */
		static const char BAD[] = "{\"format\":4,\"devices\":[{\"name\":\"dnm\",\"label\":\"NM\",\"evidence\":\"maker\","
			"\"provisional_in_force\":{\"by\":\"owner\",\"date\":\"2026-12-02\"}}],\"families\":[]}";
		const struct omcid_library *lb = omcid_test_lib_load(BAD, NULL, NULL, NULL);
		expect(lb && !lb->loaded && strstr(lb->error, "not automatic"),
		       "persona PF: the loader refuses provisional_in_force on a device that is not automatic");
	}
	omcid_test_lib_base();
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_profile_rulings);

/* ------------------------------------------------- facts[].applied IS the accessors' rule (omcid_persona_fact_why's promise) */
static u8 ext_len_of(const struct omcid_ext_len *t, u32 n, u8 action, u8 result, u8 dflt)
{
	for (u32 i = 0; i < n; i++)
		if ((t[i].actions & (1u << action)) && (!t[i].results || (t[i].results & (1u << result))))
			return t[i].len;
	return dflt;
}

static bool id_in(const u16 *a, u32 n, u32 c)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] == c)
			return true;
	return false;
}

/* a statement of evidence ev of layer document q applies without the owner's word — confirmed, or a
 * model only a name can choose (always the owner's pick); a family's provisional statement and an automatic model's are held */ /*@ W1372 (W1334 §5.5 (A)) */
static bool t_applies(const struct omcid_persona *q, u8 ev)
{
	return q && (ev != OMCID_PEV_PROVISIONAL || (q->kind == OMCID_PK_MODEL && omcid_persona_consents(q)));   /*@ (W1443 PF) */
}

static void t_persona_profile_facts_tie(void)
{
	const struct omcid_library *lib = omcid_library_current();
	const struct omcid_profile *was = omcid_profile_get();
	struct omcid_profile keep, p;
	bool had = was != NULL, quirks = true, known = true, policy = true, classes = true, ext = true, held = true;
	u32 pairs = 0, gated = 0;
	if (had)
		keep = *was;
	for (u32 di = 0; di <= lib->ndev; di++)
		for (u32 si = lib->ndev; si <= lib->n; si++) {
			/*@ (W1303: a device with its OEM table merged, as the resolver makes it the base) */
			const struct omcid_persona *d = di < lib->ndev ? omcid_library_attach(&lib->p[di], NULL, 0) : NULL;
			const struct omcid_persona *s = si < lib->n ? &lib->p[si] : NULL;
			/* the rules, written here over (d, s) alone — the device as the identity chooses it, no owner's row */
			bool own = d && d->unsupported != OMCID_UNSUP_DEFAULT;
			/*@ (W1372: what a layer states AND what applies of it are two questions — every statement under its evidence) */
			bool dq = d && d->policy_set && t_applies(d, d->fact_ev[OMCID_PF_POLICY]);
			static const struct omcid_policy none;
			bool sq = s && s->policy_set && t_applies(s, s->fact_ev[OMCID_PF_POLICY]);
			const struct omcid_persona *q = d && (dq || own) ? d : sq ? s : NULL;
			const struct omcid_policy *qp = dq ? &d->policy : own ? &none : sq ? &s->policy : &none;
			bool dk = d && (d->nknown || d->nabsent) &&
				  t_applies(d, d->fact_ev[d->nknown ? OMCID_PF_KNOWN : OMCID_PF_ABSENT]);
			bool sk = s && (s->nknown || s->nabsent) &&
				  t_applies(s, s->fact_ev[s->nknown ? OMCID_PF_KNOWN : OMCID_PF_ABSENT]);
			const struct omcid_persona *k = dk ? d : sk ? s : NULL;
			bool read, s_cls;
			u32 bit;
			pairs++;
			omcid_profile_of(&p, d, s, false, NULL);
			omcid_profile_set(&p);
			quirks = quirks && omcid_persona_replaces_policy() == own;
			/* the policy: the persona the rule names is the one whose slots and behaviours are in force */
			quirks = quirks && !memcmp(omcid_persona_policy(), qp, sizeof *qp);
			for (u32 i = 0; omcid_library_behaviour_word(i, &bit); i++)
				quirks = quirks && omcid_persona_quirk(bit) == ((qp->behaviours & bit) == bit);
			if (sq) {
				u32 slot = omcid_test_slot(&p, 1, false);
				quirks = quirks && omcid_prof_on(&p, OMCID_PF_POLICY, slot) == (q == s) &&
					 (q == s || omcid_test_why(&p, slot, OMCID_PF_POLICY) == (own ? OMCID_PW_OWN_RULE : OMCID_PW_OWN_FACT));
			}
			if (dq)
				quirks = quirks && omcid_prof_in(&p, OMCID_PF_POLICY, 0, d->fact_ev[OMCID_PF_POLICY]) && q == d;
			(void)q;
			/*@ the class set: read by the default policy, and under an own rule only where the policy answers a class outside
			 * it by a word of its own (unknown_class 4 or 0, or create_unknown_class 4 or 0: W1334 C5) */
			read = !own || qp->slot[OMCID_POL_UNKNOWN_CLASS] != OMCID_UC_DEFAULT ||
			       qp->slot[OMCID_POL_CREATE_UNKNOWN_CLASS] == OMCID_CU_4 ||
			       qp->slot[OMCID_POL_CREATE_UNKNOWN_CLASS] == OMCID_CU_0;
			for (u32 c = 1; c < 700; c++) {
				bool want = true;
				if (read && k && k->nknown)
					want = id_in(k->known, k->nknown, c) || id_in(k->success, k->nsuccess, c);
				else if (read && k)
					want = !id_in(k->absent, k->nabsent, c);
				/*@ W1299 F8: then the class's entry for the OLT seen (here none: not identified) may say the stock ONT has
				 * no such class there (`known` false: the G-010G-R's Huawei-mode classes before an OLT names its maker) */
				if (want && read && omcid_prof_lib_class_now(&p, (u16)c) && omcid_prof_lib_class_now(&p, (u16)c)->unknown)
					want = false;
				known = known && omcid_persona_known((u16)c) == want;
			}
			if (k && k->nknown)
				known = known && omcid_prof_in(&p, OMCID_PF_KNOWN, k == d ? 0u : p.nlayer - 1u, k->fact_ev[OMCID_PF_KNOWN]) == read;
			/*@ the family's set SET ASIDE: under the device's own answer rule that reads no class set, BY THE RULE (own rule — the
			 * reason given first); else under a device stating a set of its own, by its own fact (W1334 part T21: the Leox is the
			 * first model whose own rule reads no class set) */
			if (sk && s->nknown && ((dk && d->nknown) || (own && !read)))
				known = known && !omcid_prof_in(&p, OMCID_PF_KNOWN, p.nlayer - 1u, s->fact_ev[OMCID_PF_KNOWN]) &&
					omcid_test_why(&p, omcid_prof_slot(p.nlayer - 1u, s->fact_ev[OMCID_PF_KNOWN]), OMCID_PF_KNOWN) ==
						(own && !read ? OMCID_PW_OWN_RULE : OMCID_PW_OWN_FACT);
			/* refusals: read by the default policy alone */
			if (d && d->nrefusals && t_applies(d, d->refusals[0].evidence))
				policy = policy && omcid_prof_in(&p, OMCID_PF_REFUSALS, 0, d->refusals[0].evidence) == !own;
			if (s && s->nrefusals && t_applies(s, s->refusals[0].evidence))
				policy = policy && omcid_prof_in(&p, OMCID_PF_REFUSALS, p.nlayer - 1u, s->refusals[0].evidence) == !own;
			for (u32 i = 0; s && i < s->nrefusals; i++)
				for (u8 a = 0; a < 32; a++)
					if ((s->refusals[i].actions & (1u << a)) && own)
						policy = policy && !omcid_persona_refusal(s->refusals[i].cls, a);
			/* the stack's class facts: the device's entry first; shut out by an own rule */
			s_cls = s && s->nclasses && !own && t_applies(s, s->classes[0].evidence);
			if (s && s->nclasses)
				classes = classes && omcid_prof_in(&p, OMCID_PF_CLASSES, p.nlayer - 1u, s->classes[0].evidence) == s_cls;
			for (u32 i = 0; s && i < s->nclasses; i++) {
				const struct omcid_lib_class *got = omcid_persona_class_fact(s->classes[i].cls.class_id);
				bool dev_has = false;
				for (u32 j = 0; d && j < d->nclasses; j++)
					dev_has = dev_has || d->classes[j].cls.class_id == s->classes[i].cls.class_id;
				if (!dev_has)   /*@ (W1334 §5.4.1, part I1: a family entry naming a mode is the fact only in that mode) */
					classes = classes && (got == &s->classes[i]) == (s_cls && omcid_persona_when(s, &s->classes[i]));
				gated += !dev_has && s_cls && s->classes[i].mode && !omcid_persona_when(s, &s->classes[i]) && !got;
			}
			if (d && d->nclasses && t_applies(d, d->classes[0].evidence))
				classes = classes && omcid_prof_in(&p, OMCID_PF_CLASSES, 0, d->classes[0].evidence) &&
					  omcid_persona_class_fact(d->classes[0].cls.class_id) == &d->classes[0];
			/* the extended answer lengths: a Set answered 0 takes the length of the table the rule says is in force */
			{
				static const u8 g988_set = 5;   /* G.988's (omcid_persona.c g988_len): the table when no persona states one */
				struct omci_msg m;
				struct omci_rsp r;
				bool dx = d && d->next_len && t_applies(d, d->fact_ev[OMCID_PF_EXT_LEN]);
				bool sx = s && s->next_len && t_applies(s, s->fact_ev[OMCID_PF_EXT_LEN]);
				const struct omcid_persona *t = d && (dx || own) ? (dx ? d : NULL) : sx ? s : NULL;
				u8 want = t && t->next_len ? ext_len_of(t->ext_len, t->next_len, OMCI_ACT_SET, 0, 1) : g988_set;
				memset(&m, 0, sizeof m);
				memset(&r, 0, sizeof r);
				m.extended = true;
				m.action = OMCI_ACT_SET;
				r.clen = 1;
				omcid_persona_ext_shape(&m, &r);
				ext = ext && r.clen == want;
			}
			/*@ R6 (A): a provisional statement of a layer the owner did not choose by name (an automatic model, every family)
			 * is stated and not in force (W1372: no held twin — the resolver holds it) */
			for (u8 kind = 0; kind < OMCID_PF__N; kind++) {
				if (d && !omcid_persona_consents(d))   /*@ (W1443 PF: the one consent) */
					held = held && !omcid_prof_on(&p, kind, T_DEV_HELD(&p));
				held = held && !omcid_prof_on(&p, kind, T_STK_HELD(&p));
			}
			if (s && s->nknown && s->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL && !(d && (d->nknown || d->nabsent)))
				held = held && omcid_test_why(&p, T_STK_HELD(&p), OMCID_PF_KNOWN) == OMCID_PW_PROVISIONAL;
		}
	omcid_profile_set(had ? &keep : NULL);
	expect(pairs == (lib->ndev + 1) * (lib->n - lib->ndev + 1) && pairs >= 30,
	       "persona profile tie: every shipped device (and none) with every stack (and none)");
	expect(quirks, "persona profile tie: quirks — the persona the rule names is the one omcid_persona_quirk answers from");
	expect(known, "persona profile tie: the class set — the set the rule says is read is omcid_persona_known's");
	expect(policy, "persona profile tie: refusals are in force exactly when the default policy answers");
	expect(classes, "persona profile tie: the stack's class facts are in force exactly when omcid_persona_class_fact gives "
	       "them");
	expect(gated > 0, "persona profile tie: a family entry naming a mode is met out of force outside its mode, no class fact "
	       "(the huawei family's 65422 with no OLT kept: the expectation above is not vacuous)");
	expect(ext, "persona profile tie: the extended answer lengths in force are omcid_persona_ext_shape's table");
	expect(held, "persona profile tie: a fact the library holds back (provisional) is never in force without the owner's word");
}
OMCID_UTEST(t_persona_profile_facts_tie);

/*@ ------------------------------------------------------------------------- THE STATUS DOCUMENTS' SIZES (W1408, W1419 P1) */
/*@ W1334 §5.6 THE STATUS DOCUMENTS (3), (4): each of omcid's three documents fits its bound (omng_status.h: omcid.json
 * OMNG_OMCID_DOC_MAX, persona.json OMNG_PERSONA_DOC_MAX, owner.json OMNG_OWNER_DOC_MAX) at its WORST REACHABLE STATE, over EVERY
 * shipped device (each resolved by name: a shipped model's own texts are exact). The documents are rendered by the daemon's own
 * rule (omcid_config.h omcid_docs_publish: the composition, the bound, the buffer used in turn) through a builder that writes
 * EVERY number at its type's widest and every boolean as the wider `false` (wide_*), from a state built from the caps the code
 * enforces and THE WRITER'S WORST BYTES (omng_status.c: 1 a plain byte, 2 `"` `\`, 6 a two- or three-byte sequence or a byte
 * of none, 12 a four-byte one) — never from typed letters:
 *   omcid.json   every member of the section at its cap: the texts kept AS READ (the identity texts, a refused OMCC version,
 *                the log level, the LCT device: any bytes, 0x01 — six a byte — to their arrays), the loader's error and the
 *                fallback's texts at their arrays, 24 re-registration reasons, 8 live and 8 refused reload keys with their
 *                whole reasons (the module's words: a refused text is never quoted), the transform stage's 96 edits, the OLT
 *                known with every OLT-G string at its width;
 *   persona.json every option of the profile set and every cell of the custom profile at the costliest text THE validator
 *                takes (worst_taken: the costliest of the writer's worst bytes and the form's words the validator admits, at
 *                the most bytes), every row option full, the record full (OMCID_PERSONA_NOTES notes, OMCID_PERSONA_REFUSALS
 *                refusals at the longest class names), not_delivered[] at the model's bound (every class it may list held:
 *                omcid_profile_test_all_held) — rendered WITH a MIB;
 *   owner.json   every option of the owner's and every list of the custom profile at its most, each row at the larger of its
 *                TAKEN form (the costliest text the validator takes: quoted) and its REFUSED form (null, the longest of the
 *                validator's words), one item past each list's most (its row).
 * Each test prints the largest document's bytes by top member. Mutants (cli_mutants.py group "status docs"): one item beyond a
 * cap, the MIB left out, the record left out of the measured document, the bound bypassed by a literal, the second document not
 * written when the first is over its bound, an owner's list item beyond its most, a text filled with plain letters where its
 * taker admits a costlier byte, a refused text quoted. */
static const struct omcid_rb_ops *g_wide_in;
static struct omcid_rb_ops g_wide;
static void w_topen(void *u, const char *n) { g_wide_in->table_open(u, n); }
static void w_tclose(void *u) { g_wide_in->table_close(u); }
static void w_aopen(void *u, const char *n) { g_wide_in->array_open(u, n); }
static void w_aclose(void *u) { g_wide_in->array_close(u); }
static void w_u32(void *u, const char *n, uint32_t v) { (void)v; g_wide_in->u32(u, n, 0xffffffffu); }
static void w_s32(void *u, const char *n, int32_t v) { (void)v; g_wide_in->s32(u, n, (int32_t)0x80000000u); }
static void w_u64(void *u, const char *n, uint64_t v) { (void)v; g_wide_in->u64(u, n, 0xffffffffffffffffull); }
static void w_bool(void *u, const char *n, bool v) { (void)v; g_wide_in->boolean(u, n, false); }
static void w_str(void *u, const char *n, const char *s) { g_wide_in->str(u, n, s); }
static void w_hex(void *u, const char *n, const uint8_t *p, uint32_t k) { g_wide_in->hex(u, n, p, k); }
static void w_null(void *u, const char *n) { g_wide_in->null(u, n); }
static uint32_t w_size(void *u) { return g_wide_in->size(u); }
static void w_mark(void *u, struct omcid_rb_mark *m) { g_wide_in->mark(u, m); }
static void w_rewind(void *u, const struct omcid_rb_mark *m) { g_wide_in->rewind(u, m); }
static const struct omcid_rb_ops *wide_wrap(const struct omcid_rb_ops *in, void *u)
{
	(void)u;
	g_wide_in = in;
	g_wide = (struct omcid_rb_ops){ in->u, w_topen, w_tclose, w_aopen, w_aclose, w_u32, w_s32, w_u64, w_bool, w_str, w_hex,
					w_null, w_size, w_mark, w_rewind };
	return &g_wide;
}

/* the publisher's three outputs, as the writer would hand them to the files */
#define DP_MAX (OMNG_PERSONA_DOC_MAX > OMNG_OWNER_DOC_MAX ? OMNG_PERSONA_DOC_MAX : OMNG_OWNER_DOC_MAX)
struct dpub { char text[OMCID_DOC__N][DP_MAX]; u32 len[OMCID_DOC__N], over_bound[OMCID_DOC__N]; bool put[OMCID_DOC__N],
	      over[OMCID_DOC__N]; };
static struct dpub g_dp;
static u32 dp_which(const char *path) { return str_eq(path, OMNG_OWNER_DOC) ? 2u : str_eq(path, OMNG_PERSONA_DOC) ? 1u : 0u; }
static int dp_put(void *u, const char *path, const char *text, u32 len)
{
	struct dpub *d = u;
	u32 k = dp_which(path);
	memcpy(d->text[k], text, len);
	d->len[k] = len;
	d->put[k] = true;
	return 0;
}
static void dp_over(void *u, const char *path, u32 bound)
{
	struct dpub *d = u;
	d->over[dp_which(path)] = true;
	d->over_bound[dp_which(path)] = bound;
}
static void dp_facts(const struct omcid_rb_ops *rb, void *u)
{
	omcid_api_facts_render(rb, u);
}
/* the facts with every number at its type's widest (the OMCI counters, the clocks: no seam sets them) */
static void dp_facts_wide(const struct omcid_rb_ops *rb, void *u)
{
	omcid_api_facts_render(wide_wrap(rb, NULL), u);
}

/* the three documents as doc_write publishes them, with caps cap[] and the widening builder (wide: the persona's and the
 * owner's; the daemon's facts are widened by their own renderer) */
static u32 docs_publish3(const struct omcid_doc_state *st, struct mib *m, const u32 cap[OMCID_DOC__N], bool wide)
{
	static char buf[DP_MAX];
	const struct omcid_doc_pub pub = { buf, sizeof buf, { cap[0], cap[1], cap[2] }, dp_put, dp_over, &g_dp };
	/* the envelope at its widest: pid_max (4194304), both clocks 10 digits */
	struct omcid_doc_env e = { 4194304, 0xffffffffu, 0xffffffffu, wide ? dp_facts : dp_facts_wide, m, wide ? wide_wrap : NULL,
				   NULL };
	memset(&g_dp, 0, sizeof g_dp);
	return omcid_docs_publish(&pub, &g_c, &g_o, st, &e);
}
static const u32 DOC_CAPS[OMCID_DOC__N] = { OMNG_OMCID_DOC_MAX, OMNG_PERSONA_DOC_MAX, OMNG_OWNER_DOC_MAX };

/* a document's bytes by top member (the envelope's own and the section's members), one line — a document over its bound is
 * rendered whole into a larger buffer for its sizes (the verdict stays the bound's: g_dp) */
static char g_meas[1u << 18];
static u32 doc_sizes(const char *what, u32 k, const struct omcid_doc_state *st, struct mib *m)
{
	static const char *const SEC[OMCID_DOC__N] = { "omcid", "persona", "owner" };
	struct omcid_doc_env e = { 4194304, 0xffffffffu, 0xffffffffu, k ? dp_facts : dp_facts_wide, m, k ? wide_wrap : NULL, NULL };
	strbuf mb;
	sb_init(&mb, g_meas, sizeof g_meas);
	omcid_doc_render(&mb, (enum omcid_doc_kind)k, &g_c, &g_o, st, &e);
	struct jv d = jv_at(g_meas, g_meas + mb.len), s, v;
	struct jit it;
	char line[2048];
	strbuf sb;
	sb_init(&sb, line, sizeof line);
	u32 cap = DOC_CAPS[k] - 1u;
	sb_printf(&sb, "  %s: %u bytes, bound %u (%s %u):", what, (unsigned)mb.len, (unsigned)cap, mb.len <= cap ? "left" : "OVER by",
		  (unsigned)(mb.len <= cap ? cap - mb.len : mb.len - cap));
	if (jv_get(d, SEC[k], &s) && jit_start(s, &it)) {
		struct jv key;
		while (jit_next(&it, &key, &v))
			sb_printf(&sb, " %.*s %u", (int)key.n, key.p, (unsigned)v.n);
	}
	SAY("%s\n", line);
	return (u32)mb.len;
}

static u64 doc_big_now(void) { return 4102444800000ull; }   /* a 13-digit clock: the record's last_s at its widest */

/* the record at its caps: OMCID_PERSONA_NOTES notes and OMCID_PERSONA_REFUSALS refusals at the longest class names omcid knows,
 * then one more of each — the cap must hold (true). The longest names are found once */
static bool record_full(void)
{
	static u16 cls[OMCID_PERSONA_REFUSALS + 1u];
	static u32 nc;
	u32 notes = 0, refs = 0;
	struct omci_msg m;
	struct omci_rsp r;
	struct jv v;
	static bool found;
	for (u32 want = 64; !found && want > 0 && nc < ARRAY_LEN(cls); want--)
		for (u32 c = 1; c < 65535u && nc < ARRAY_LEN(cls); c++) {
			const struct omcid_model_class *mc = omcid_model_find((u16)c);
			if (mc && mc->name && strlen(mc->name) == want)
				cls[nc++] = (u16)c;
		}
	found = true;
	omcid_persona_record_reset();
	omcid_persona_clock_set(doc_big_now);
	memset(&m, 0, sizeof m);
	for (u32 i = 0; i <= OMCID_PERSONA_NOTES; i++) {   /* one beyond the cap */
		m.class_id = (u16)(65000u + i);
		m.instance = (u16)(65000u + i);
		m.action = OMCI_ACT_GET_CURRENT;
		omcid_persona_note(&m, 9);
	}
	for (u32 i = 0; i < nc; i++) {                      /* one beyond the cap */
		memset(&r, 0, sizeof r);
		m.class_id = cls[i];
		m.instance = (u16)(65000u + i);
		m.action = OMCI_ACT_SET;
		r.clen = 1;
		r.content[0] = 1;
		omcid_resource_begin();
		omcid_resource_mark(OMCID_RES_MEMORY);
		(void)omcid_persona_answer(NULL, &m, &r);
	}
	omcid_resource_begin();
	{
		static char rb_buf[OMNG_PERSONA_DOC_MAX];
		struct omcid_rbjson j;
		strbuf sb;
		sb_init(&sb, rb_buf, sizeof rb_buf);
		sb_putc(&sb, '{');
		omcid_persona_record_render(omcid_rbjson_init(&j, &sb, false));
		sb_putc(&sb, '}');
		struct jv d = jv_at(rb_buf, rb_buf + sb.len);
		notes = jv_get(d, "accepted", &v) && jv_is(v, '[') ? jv_count(v) : 0;
		refs = jv_get(d, "refused", &v) && jv_is(v, '[') ? jv_count(v) : 0;
	}
	return nc == ARRAY_LEN(cls) && notes == OMCID_PERSONA_NOTES && refs == OMCID_PERSONA_REFUSALS;
}

/*@ ---- THE WRITER'S WORST BYTES (W1419: §5.6 THE STATUS DOCUMENTS (4)) ---- */
/* the bytes the status writer spends on s (omng_json_str, the quotes left out) */
static u32 jcost(const char *s)
{
	static char b[4096];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	omng_json_str(&sb, s);
	return sb.overflow ? 0xffffffffu : (u32)sb.len - 2u;
}
/* the tokens a text is filled with: an identity text's \xHH escape and escaped backslash (as typed), the bytes the writer spends
 * most on (a control byte, a byte of no sequence, a two-, three- and four-byte sequence, `"`, `\`), then plain characters */
static const char *const WT[] = { "\\x01", "\\\\", "\x01", "\xff", "\xd0\x90", "\xe2\x82\xac", "\xf0\x9f\x98\x80", "\"", "\\",
				  "A", "0" };
/* the costliest text THE validator (gk_check) takes under key: pre + one token of WT repeated as often as max bytes allow, or
 * pre + a word of the form (an enum's or the OMCC versions' words, a range's top) — into out; returns its cost (jcost), 0 when
 * the validator takes none */
static u32 worst_taken(const char *key, const char *pre, u32 max, char *out, u32 cap)
{
	static char form[GK_PERSONA_LIST_MAX + 64];
	char t[512], w[48];
	u32 best = 0, pl = (u32)strlen(pre);
	const char *coord_end = strchr(pre, '=');
	out[0] = 0;
	for (u32 i = 0; i < ARRAY_LEN(WT); i++) {   /* worst-mutant:letters */
		u32 tl = (u32)strlen(WT[i]);
		for (u32 k = (max > pl ? max - pl : 0u) / tl; k > 0; k--) {
			u32 n = pl;
			memcpy(t, pre, pl);
			for (u32 r = 0; r < k && n + tl < sizeof t; r++, n += tl)
				memcpy(t + n, WT[i], tl);
			t[n] = 0;
			if (gk_check(key, t, NULL, NULL, NULL, 0) == GK_OK) {
				u32 c = jcost(t);
				if (c > best) {
					best = c;
					strlcpy(out, t, cap);
				}
				break;
			}
		}
	}
	/* the form's words: the cell's (pre names its coordinate) or the option's */
	form[0] = 0;
	if (coord_end && (size_t)(coord_end - pre) < sizeof w) {
		memcpy(w, pre, (size_t)(coord_end - pre));
		w[coord_end - pre] = 0;
		(void)gk_cell_form(w, form, sizeof form, NULL);
	} else if (gk_row(key)) {
		gk_form_spec(gk_row(key), form, sizeof form);
	}
	{
		const char *f = strchr(form, ':');
		while (f && *f) {
			u32 n = 0;
			f++;
			while (*f && *f != '|' && *f != ',' && *f != ':' && *f != ';' && n + 1u < sizeof w)
				w[n++] = *f++;
			w[n] = 0;
			if (n && pl + n <= max) {
				snprintf(t, sizeof t, "%s%s", pre, w);
				if (gk_check(key, t, NULL, NULL, NULL, 0) == GK_OK && jcost(t) > best) {
					best = jcost(t);
					strlcpy(out, t, cap);
				}
			}
			if (*f != '|' && *f != ',' && *f != ':')
				break;
		}
	}
	return best;
}

/* the classes not_delivered[] may list under the profile resolved last (g_c): the model layer's sinks and its classes with a
 * layout (omcid_profile.c's two loops) */
static u32 model_listable(void)
{
	const struct omcid_profile *p = &g_c.prof;
	int l = omcid_prof_role(p, OMCID_PK_MODEL);
	const struct omcid_persona *q = l >= 0 ? omcid_prof_layer(p, (u32)l) : NULL, *d = p->base;
	u32 n = 0;
	if (!q || !d || !d->mib)
		return 0;
	n += omcid_prof_model_on(p, OMCID_PF_SINK) ? d->nsink : 0u;
	for (u32 i = 0; i < q->nclasses; i++) {
		bool seen = false;
		for (u32 j = 0; j < i; j++)
			seen = seen || q->classes[j].cls.class_id == q->classes[i].cls.class_id;
		n += !seen && q->classes[i].cls.attrs && omcid_prof_in(p, OMCID_PF_CLASSES, (u32)l, q->classes[i].evidence);
	}
	return n;
}

/* the unit's options of what the OLT sees (PROFILE_FIELDS rows exported with an option, but the base choice) and the bytes omcid
 * keeps of each as read (its struct omcid_cfg array less the terminator) */
static const struct { const char *uci; u32 max; } UNIT_OPT[] = {
	{ "gpon.onu.vendor_id", sizeof g_c.vendor_id - 1u }, { "gpon.onu.equipment_id", sizeof g_c.equipment_id - 1u },
	{ "gpon.onu.ont_version", sizeof g_c.ont_version - 1u }, { "gpon.onu.omcid_version", sizeof g_c.omcid_version - 1u },
	{ "gpon.onu.omcid_version2", sizeof g_c.omcid_version2 - 1u }, { "gpon.onu.omcc_version", sizeof g_c.omcc_raw - 1u },
	{ "gpon.onu.mib_file", sizeof g_c.mib_uci - 1u }, { "gpon.onu.uni_type", sizeof g_c.uni_type - 1u },
	{ "gpon.onu.veip_layout", sizeof g_c.veip_layout - 1u }, { "gpon.onu.pon_slot", sizeof g_c.pon_slot - 1u },
	{ "gpon.onu.ip_hosts", sizeof g_c.ip_hosts - 1u },
};
#define BIGNAME "u_wwwwwwwwwwwwwwwwwwwwww"   /* the longest custom profile name (u_ + 22) */
#define BIGSEC "gpon." BIGNAME
/* the unit options' costliest TAKEN texts (worst_taken under each option, at the bytes omcid keeps); n = how many found; false
 * when one is taken in no form, or an identity text's is cheaper than its escapes (\xHH, five bytes a byte: the control) */
static char g_taken[ARRAY_LEN(UNIT_OPT)][128];
static bool unit_taken(void)
{
	bool ok = true;
	for (u32 i = 0; i < ARRAY_LEN(UNIT_OPT); i++) {
		u32 c = worst_taken(UNIT_OPT[i].uci, "", UNIT_OPT[i].max, g_taken[i], sizeof g_taken[i]);
		const struct gpon_key *k = gk_row(UNIT_OPT[i].uci);
		char form[64] = "";
		unsigned w = 0;
		if (k)
			gk_form_spec(k, form, sizeof form);
		ok = ok && c > 0;
		if (sscanf(form, "ident:%u", &w) == 1 && c < 5u * w) {   /* the control: every byte as \xHH */
			SAY("  worst: %s takes %s at %u bytes, its %u escapes cost %u\n", UNIT_OPT[i].uci, g_taken[i], (unsigned)c,
			    w, 5u * w);
			ok = false;
		}
	}
	return ok;
}

/* omcid.json's section at its REACHABLE caps (the state the daemon's doc_write renders: g_doc's members, g_c's texts and the
 * transform stage's edits), each number at its own type's widest */
/*@ an identity text THE validator takes, at its costliest in the writer's text: len bytes of '"' (the field), then "\0" padding to
 * the array's end (cap) — W1334 part O5c: omcid.json quotes a unit's identity text only where the validator takes it */
static bool ident_worst(char *t, size_t cap, u32 len)
{
	size_t n = 0;
	for (u32 i = 0; i < len && n + 1 < cap; i++)
		t[n++] = '"';
	while (n + 2 < cap) {
		t[n++] = '\\';
		t[n++] = '0';
	}
	t[n] = 0;
	return gk_check(len == 4 ? "gpon.onu.vendor_id" : len == 20 ? "gpon.onu.equipment_id" : "gpon.onu.ont_version", t, NULL, NULL,
			NULL, 0) == GK_OK;
}

static void st_worst(struct omcid_doc_state *st, struct mib *m)
{
	static const char *keys[OMCID_DOC_RR_MAX];
	static char mib_path[96];
	u32 nk = 0, ne = 0;
	memset(st, 0, sizeof *st);
	st->mib = m;
	st->loaded = 1;
	st->mes = 0xffffffffu;
	memset(st->error, 'e', sizeof st->error - 1);             /* the loader's message, cut to its array */
	st->ubus = true;
	st->start_kind = "respawn";
	st->start_cycled = true;
	st->start_dg = "state_unreadable";
	st->start_mono_ms = 0xffffffffffffffffull;
	st->rr_count = 0xffffffffu;
	st->rr_have = true;
	st->rr_mono_s = st->rr_ms = 0xffffffffu;
	for (u32 i = 0; i < PROFILE_FIELDS_N && nk < OMCID_DOC_RR_MAX; i++)
		if (PROFILE_FIELDS[i].uci)
			keys[nk++] = PROFILE_FIELDS[i].uci;
	while (nk < OMCID_DOC_RR_MAX)
		keys[nk++] = "gpon.onu.omci_log_to_console";
	st->rr_n = nk;
	for (u32 i = 0; i < nk; i++)
		st->rr_reasons[i] = keys[i];
	memset(st->rr_by, 'b', sizeof st->rr_by - 1);             /* a ubus caller's "by", cut to its array */
	st->rr_result = "partial";
	st->rr_line = "not_restored";
	st->rr_cred = "not_applied";
	st->rr_dg = "state_unreadable";
	st->err_line = 0xffffffffu;
	st->fb_have = true;
	st->fb_when = "reload";
	st->fb_running = "defaults";
	st->fb_mono_s = 0xffffffffu;
	st->fb_rc = (int)0x80000000u;
	st->fb_line = 0xffffffffu;
	memset(st->fb_error, 'f', sizeof st->fb_error - 1);
	memset(st->fb_template, 't', sizeof st->fb_template - 1);
	st->fb_omcc = 0xffffffffu;
	st->log_in_use = "/tmp/log/omcid_debug";
	st->rl_have = st->rl_rereg = true;
	st->rl_mono_s = 0xffffffffu;
	memset(st->rl_by, 'r', sizeof st->rl_by - 1);
	st->rl_nlive = st->rl_nref = OMCID_DOC_RL_MAX;
	for (u32 i = 0; i < OMCID_DOC_RL_MAX; i++) {
		st->rl_live[i] = keys[i % nk];
		st->rl_ref_key[i] = keys[(i + 8u) % nk];
		memset(st->rl_ref_why[i], 'w', sizeof st->rl_ref_why[i] - 1);   /* = omcid_rl_plan's why (the module's words), at its array */
	}
	/*@ the texts kept AS READ — the identity texts (omcid.json identity.*: W1334 part O5c, quoted only where THE validator takes
	 * them: at their costliest TAKEN text, every byte of the field a '"' — two in the writer's text — and the rest of the array
	 * "\0" padding, three for two); a refused OMCC version and log level are named by the validator's words, never their text;
	 * the LCT device: any bytes, cut to its array — the writer's worst byte, six a byte (\u00XX) */
	{
		static bool said;
		bool taken = ident_worst(g_c.vendor_id, sizeof g_c.vendor_id, 4) &
			     ident_worst(g_c.ont_version, sizeof g_c.ont_version, 14) &
			     ident_worst(g_c.equipment_id, sizeof g_c.equipment_id, 20);
		if (!said || !taken)
			expect(taken, "status documents: omcid.json's costliest identity texts are ones THE validator takes (it quotes no "
			       "other: W1334 part O5c)");
		said = true;
	}
	memset(g_c.omcc_raw, 0x01, sizeof g_c.omcc_raw - 1);
	memset(g_c.dbg_raw, 0x01, sizeof g_c.dbg_raw - 1);
	memset(g_c.lct_dev, 0x01, sizeof g_c.lct_dev - 1);
	g_c.lct_dev_set = true;
	g_c.omcc_bad = g_c.dbg_bad = true;
	g_o.iop_mask = 0xffffffffu;
	g_o.lct_port = 254;
	memcpy(mib_path, "/etc/mibs/", 10);
	memset(mib_path + 10, 'f', sizeof mib_path - 15);
	memcpy(mib_path + sizeof mib_path - 5, ".ini", 5);
	g_o.mib_path = mib_path;
	/* the transform stage's edits at OMCID_XF_EDIT_MAX (they share one array), the widest the stage writes: ONU-G's vendor id
	 * and version, ONU2-G's equipment id, then circuit packs' version / vendor id / equipment id (omcid_mibfile.c, me6 all) */
	g_c.xf.builds = 0xffffffffu;
	g_c.xf.edit_trunc = true;
	{
		static const struct { u16 cls; u8 attr, len; } K[] = { { 256, 1, 4 }, { 256, 2, 14 }, { 257, 1, 20 } },
			P[] = { { 6, 4, 14 }, { 6, 5, 4 }, { 6, 9, 20 } };
		for (u32 i = 0; i < 3; i++, ne++)
			g_c.xf.edit[ne] = (struct omcid_xf_edit){ OMCID_XF_EDIT_IDENT, K[i].attr, K[i].len, K[i].cls, 0, 0, { 0 } };
		for (u32 i = 0; ne < OMCID_XF_EDIT_MAX; i++, ne++)
			g_c.xf.edit[ne] = (struct omcid_xf_edit){ OMCID_XF_EDIT_IDENT, P[i % 3].attr, P[i % 3].len, P[i % 3].cls,
								  65535, 65535, { 0 } };
		for (u32 i = 0; i < ne; i++)
			memset(g_c.xf.edit[i].bytes, 0xff, sizeof g_c.xf.edit[i].bytes);
		g_c.xf.nedit = ne;
	}
}

/* omcid.json at its worst, over every shipped device: written, within its bound, every capped list at its cap in the written
 * text; the largest one's sizes printed */
static void t_persona_docs_size_omcid(void)
{
	static const struct tkv sn[] = { { "nSerial", "ALCL0000C003" }, END };
	static const u8 v[14] = { 'V', 'E', 'R', 'S', 'I', 'O', 'N', '1', '4', 'B', 'Y', 'T', 'E', 'S' };
	const struct omcid_library *lib = omcid_library_current();
	static struct mib m;
	struct omcid_doc_state st;
	struct jv d, x;
	u32 big = 0, bigi = 0, n = 0;
	bool ok = lib && lib->ndev > 0;
	mib_init(&m);
	omcid_test_olt_row(&m, "ALCL", v);
	omcid_olt_set(&m);
	omcid_api_ev_session(7, 6);   /* the session's PLOAM state KNOWN: its numbers, never the three nulls (order-independent) */
	for (u32 i = 0; ok && i <= lib->ndev; i++) {
		/* each device by name, then (i == ndev) the largest again for its sizes */
		const struct tkv one[] = { { "gpon.onu.persona", lib->p[i < lib->ndev ? i : bigi].name }, END };
		ok = prof_doc(one, sn);
		st_worst(&st, &m);
		(void)docs_publish3(&st, &m, DOC_CAPS, false);
		d = jv_at(g_dp.text[0], g_dp.text[0] + g_dp.len[0]);
		ok = ok && g_dp.put[0] && !g_dp.over[0] && g_dp.len[0] < OMNG_OMCID_DOC_MAX && !jv_get(d, "omcid.persona", &x) &&
		     jv_get(d, "omcid.session.ploam_state", &x) && !jv_is(x, 'n') &&
		     jv_get(d, "omcid.mib.edits.identity", &x) && jv_count(x) == OMCID_XF_EDIT_MAX &&
		     jv_get(d, "omcid.reregistrations.last.reasons", &x) && jv_count(x) == OMCID_DOC_RR_MAX &&
		     jv_get(d, "omcid.last_reload.refused", &x) && jv_count(x) == OMCID_DOC_RL_MAX && jv_get(d, "omcid.olt.equipment_id", &x);
		if (!ok)
			SAY("  omcid.json at its worst: %s %s (%u bytes)\n", lib->p[i < lib->ndev ? i : bigi].name,
			    g_dp.over[0] ? "OVER its bound" : "fails", (unsigned)g_dp.len[0]);
		if (i < lib->ndev && g_dp.len[0] > big) {
			big = g_dp.len[0];
			bigi = i;
		}
		n += i < lib->ndev;
	}
	if (lib && lib->ndev)
		doc_sizes("omcid.json at its worst", 0, &st, &m);
	SAY("  omcid.json at its worst: %u devices, the largest %s\n", (unsigned)n, lib && lib->ndev ? lib->p[bigi].name : "-");
	expect(ok && n == lib->ndev, "status documents: omcid.json at its worst reachable state, every shipped device (every member "
	       "of the section at its cap, the texts kept as read in the writer's worst bytes, each number at its type's widest) "
	       "is written whole within OMNG_OMCID_DOC_MAX, and holds no persona");
	omcid_olt_reset();
	omcid_olt_unbind();
}
OMCID_UTEST(t_persona_docs_size_omcid);

/* persona.json at its worst, over every shipped device: written, within its bound; the record, the row options and
 * not_delivered[] at their caps in the written text; no owner's change in it (owner.json's) */
/* persona.json at its worst for every device of the library in force (only NULL), or for the one device named only (part O6b:
 * an installed model document at the loader's caps); the largest document's length, 0 when one is not written whole */
static u32 persona_size(const char *only)
{
	static const struct tkv sn[] = { { "nSerial", "ALCL0000C003" }, END };
	static char rows[5][OMCID_CFG_ROWS_TEXT], cells[OMCID_CFG_CELL_TEXT], item[GK_PCELL_ITEM_MAX + 2];
	static struct tkv big[ARRAY_LEN(UNIT_OPT) + 12];
	const struct omcid_library *lib = omcid_library_current();
	struct omcid_doc_state st = { .loaded = 1, .mes = 200 };
	static struct mib m;
	struct jv d, x;
	u32 n, nb = 0, nd = 0, maxlen = 0, maxi = 0, listable_max = 0, nd_max = 0, ncell = 0;
	strbuf sb;
	bool ok = lib && lib->ndev > 0 && unit_taken(), rec = true;
	static char fbuf[GK_PERSONA_LIST_MAX + 64];
	char pw[16], longest[2][48] = { "", "" };
	/* the unit's options at their costliest taken texts (worst_taken), the persona option the longest custom profile name */
	big[nb++] = (struct tkv){ "gpon.onu.persona", BIGNAME };
	big[nb++] = (struct tkv){ BIGSEC, "profile" };
	big[nb++] = (struct tkv){ BIGSEC ".base", NULL };   /* (each device in turn) */
	big[nb++] = (struct tkv){ BIGSEC ".cell", cells };
	for (u32 i = 0; i < ARRAY_LEN(UNIT_OPT); i++)
		big[nb++] = (struct tkv){ UNIT_OPT[i].uci, g_taken[i] };
	/* the custom profile's cells: every cell row of the identity once (the six common ones are the unit's), each at the
	 * costliest value THE validator takes (worst_taken: what persona.cells[] then shows, in force) */
	sb_init(&sb, cells, sizeof cells);
	for (u32 i = 0; i < PROFILE_FIELDS_N; i++) {
		const char *co = PROFILE_FIELDS[i].cell;
		char pre[32];
		bool common = false;
		if (!co || !str_eq(PROFILE_FIELDS[i].kind, "value") || !gk_cell_form(co, fbuf, sizeof fbuf, &common) || common)
			continue;
		snprintf(pre, sizeof pre, "%s=", co);
		if (worst_taken("gpon." BIGNAME ".cell", pre, GK_PCELL_ITEM_MAX, item, sizeof item)) {
			sb_printf(&sb, "%s%s", ncell++ ? " " : "", item);
		}
	}
	ok = ok && !sb.overflow && ncell > 0;
	/* every row option FULL: the grammar's 32 items each, the longest forms */
	sb_init(&sb, rows[OMNG_PROW_ANSWER], sizeof rows[0]);
	for (u32 i = 0; i < 32; i++)
		sb_printf(&sb, "%s%u.get_current_data.%u=9", i ? " " : "", 65000u + i, 65000u + i);
	sb_init(&sb, rows[OMNG_PROW_ATTR], sizeof rows[0]);
	for (u32 i = 0; i < 32; i++)
		sb_printf(&sb, "%s%u.%u=present", i ? " " : "", 65000u + i, 16u);
	sb_init(&sb, rows[OMNG_PROW_CLASS], sizeof rows[0]);
	for (u32 i = 0; i < 32; i++)
		sb_printf(&sb, "%s%u=present", i ? " " : "", 65000u + i);
	/* the policy list: every row of the vocabulary once with its longest word (iop_mask: its largest number), then the two
	 * longest items again — the list's most, 16 */
	sb_init(&sb, rows[OMNG_PROW_POLICY], sizeof rows[0]);
	for (u32 r = 0; r < PP__N; r++) {
		char it[48] = "";
		if (!PROFILE_POLICY[r].words)
			snprintf(it, sizeof it, "%s=4294967295", PROFILE_POLICY[r].name);
		for (u32 i = 0; PROFILE_POLICY[r].words && profile_list_item(PROFILE_POLICY[r].words, i, pw, sizeof pw); i++)
			if (strlen(PROFILE_POLICY[r].name) + 1u + strlen(pw) > strlen(it))
				snprintf(it, sizeof it, "%s=%s", PROFILE_POLICY[r].name, pw);
		sb_printf(&sb, "%s%s", r ? " " : "", it);
		for (u32 k = 0; k < 2; k++)
			if (strlen(it) > strlen(longest[k])) {
				if (!k)
					memcpy(longest[1], longest[0], sizeof longest[1]);
				memcpy(longest[k], it, sizeof longest[k]);
				break;
			}
	}
	sb_printf(&sb, " %s %s", longest[0], longest[1]);
	/* the switches: every KIND with + on the model, then with - on the family, to the list's most (16) */
	sb_init(&sb, rows[OMNG_PROW_SWITCH], sizeof rows[0]);
	n = 0;
	for (u32 i = 0; omng_prow_switch_word(i) && n < 16; i++, n++)
		sb_printf(&sb, "%s+model.%s", n ? " " : "", omng_prow_switch_word(i));
	for (u32 i = 0; omng_prow_switch_word(i) && n < 16; i++, n++)
		sb_printf(&sb, " -family.%s", omng_prow_switch_word(i));
	{
		static const char *const L[] = { ".class", ".attr", ".answer", ".policy", ".fact" };
		static const int K[] = { OMNG_PROW_CLASS, OMNG_PROW_ATTR, OMNG_PROW_ANSWER, OMNG_PROW_POLICY, OMNG_PROW_SWITCH };
		static char key[5][48];
		for (u32 i = 0; i < 5; i++) {
			snprintf(key[i], sizeof key[i], BIGSEC "%s", L[i]);
			big[nb++] = (struct tkv){ key[i], rows[K[i]] };
		}
	}
	big[nb] = (struct tkv){ NULL, NULL };
	mib_init(&m);                                          /* (a MIB build empties the record: before it is filled) */
	st.mib = &m;
	for (u32 i = 0; ok && i <= lib->ndev; i++) {
		/* each device as the custom profile's base, then (i == ndev) the largest again for its sizes */
		const struct omcid_persona *model = &lib->p[i < lib->ndev ? i : maxi];
		u32 listable, nd_now;
		if (only && i < lib->ndev && !str_eq(model->name, only))
			continue;
		big[2].v = model->name;
		ok = prof_doc(big, sn) && g_c.prof.base && str_eq(g_c.prof.base->name, model->name);
		rec = rec && record_full();
		/* not_delivered[] at the model's bound: every class it may list held */
		listable = ok ? model_listable() : 0u;
		omcid_profile_test_all_held(true);
		(void)docs_publish3(&st, &m, DOC_CAPS, true);
		omcid_profile_test_all_held(false);
		d = jv_at(g_dp.text[1], g_dp.text[1] + g_dp.len[1]);
		nd_now = jv_get(d, "persona.not_delivered", &x) ? jv_count(x) : 0u;
		ok = ok && rec && g_dp.put[1] && !g_dp.over[1] && g_dp.len[1] < OMNG_PERSONA_DOC_MAX && g_dp.put[0] && !g_dp.over[0] &&
		     jv_get(d, "persona.accepted", &x) && jv_count(x) == OMCID_PERSONA_NOTES &&
		     jv_get(d, "persona.refused", &x) && jv_count(x) == OMCID_PERSONA_REFUSALS &&
		     !jv_get(d, "persona.changes", &x) && !jv_get(d, "persona.changes_n", &x) && nd_now >= listable &&
		     !jv_get(d, "omcid", &x);
		if (!ok)
			SAY("  persona.json at its worst: %s %s (%u bytes)\n", model->name, g_dp.over[1] ? "OVER its bound" : "fails",
			    (unsigned)g_dp.len[1]);
		if (i < lib->ndev) {
			nd++;
			if (g_dp.len[1] > maxlen) {
				maxlen = g_dp.len[1];
				maxi = i;
			}
			if (listable > listable_max) {
				listable_max = listable;
				nd_max = nd_now;
			}
		}
	}
	if (lib && lib->ndev) {
		omcid_profile_test_all_held(true);
		doc_sizes("persona.json at its worst", 1, &st, &m);
		omcid_profile_test_all_held(false);
		SAY("  persona.json at its worst: %u devices, the largest %s; the most classes not_delivered may list %u (listed %u); %u "
		    "cells of the custom profile\n", (unsigned)nd, lib->p[maxi].name, (unsigned)listable_max, (unsigned)nd_max,
		    (unsigned)ncell);
	}
	expect(rec, "status documents: the record holds OMCID_PERSONA_NOTES notes and OMCID_PERSONA_REFUSALS refusals, one beyond "
	       "each cap not taken");
	if (only)
		expect(ok && nd == 1 && listable_max > 0, "status documents: persona.json at its worst reachable state with an INSTALLED "
		       "model document at the loader's caps in force (the custom profile's base; every option, cell and row option as "
		       "below, the record at its caps, not_delivered at the model's bound with a MIB) is written whole within "
		       "OMNG_PERSONA_DOC_MAX");
	else
		expect(ok && nd == lib->ndev && listable_max > 0, "status documents: persona.json at its worst reachable state, every "
		       "shipped device (every option and every cell of the custom profile at the costliest text the validator takes, "
		       "every row option full, the record at its caps, not_delivered at the model's bound with a MIB, every number at its "
		       "widest) is written whole within OMNG_PERSONA_DOC_MAX, and holds no owner's change");
	omcid_persona_record_reset();
	omcid_persona_clock_set(NULL);
	return ok && rec ? maxlen : 0u;
}
static void t_persona_docs_size_persona(void)
{
	(void)persona_size(NULL);
}
OMCID_UTEST(t_persona_docs_size_persona);

/*@ ---- THE FIXTURE DOCUMENTS (W1334 §5.6 THE STATUS DOCUMENTS (7); part O5a (4)) ----
 * tests/persona_cells/persona.<case>.json ARE THIS RENDERER'S OUTPUT for five cases (the fifth, builds: W1462 FV2) — what the readers (the reboot path, the
 * assistant, the agent, the host tools, the report test, the pages) test against: persona.json as doc_write writes it, over a
 * library of SYNTHETIC models (tests/persona_cells/persona_fixtures.py SYNTHETIC_CODES: no value of a real line or unit).
 * The test renders each case and compares it with the committed file byte for byte; OMCID_PERSONA_FIXTURES=write (re)writes the
 * files (then persona_fixtures.py check judges them: `make test-status-json`).
 *   no_model  no model in force — the one named has a table document that does not load (base.table) —: the family the
 *             serial's maker code names, else the module
 *   model     the model the identity names, its own MIB text the shape, the owner's port type equal to its own (same); its
 *             fidelity entry (W1446 FL)
 *   custom    a custom profile on a model naming no family: unit values over the model's (one refused: no owner half), profile
 *             cells (one over a value not known, one equal by meaning), a named MIB text, policy items, a fact set aside and a
 *             held one applied
 *   fullest   a custom profile on the family's model with every row the owner's at long values, every fact kind switched; the
 *             record holding notes and a refusal, the model's own class set up by the OLT (not_delivered), the family's mode
 *             with the OLT it keeps, a local profile that does not load */
static const char FIXLIB[] =
	"{'format': 4, 'devices': ["
	"{'name': 'synth_sfu', 'label': 'Synthetic SFU', 'oem': 'Synthetic Networks', 'evidence': 'model', "
	"'evidence_from': ['firmware', 'recording'], 'match': [{'vendor_id': 'SYNA', 'equipment_id_prefix': 'SYN-SFU'}], "
	"'provisional_in_force': {'by': 'owner', 'date': '2026-12-02'}, "   /*@ (W1443 PF: a fixture carries the member set) */
	"'fidelity': {'g': 2, 'l': 'runs', 's': 'firmware', 'k': 40, 'i': 3, 'u': 2, 'p': 4, 'z': 1, 'ua': ['263.5', '65400.1'], "
	"'asks': ['synth_get_263']}, "   /*@ (W1446 FL: the model's fidelity entry — a custom profile on it shows it too) */
	"'family': 'synth_fam', 'mib': 'fgw6.ini', 'router_point': 11, 'sink_classes': [329], 'pon_slot': 3, 'ip_hosts': 2, "
	"'classes': [{'class': 65400, 'name': 'Synthetic vendor class', 'attrs': [{'n': 1, 'size': 2, 'access': 'RW'}]}], "
	"'cells': {"
	"'256.1': {'text': 'SYNA'}, '257.1': {'text': 'SYN-SFU-100'}, "
	"'256.2': {'per_unit': 'Each unit holds its own hardware version: the module presents the version of this unit.'}, "
	"'7.0.1': {'text': 'SYNSW-1.0'}, '7.1.1': {'text': 'SYNSW-0.9'}, "
	"'256.4': {'v': 1}, '257.3': {'not_known': 'The decode of the model did not read it; the module presents its own value.'}, "
	"'7.0.2': {'v': 1}, '7.0.3': {'v': 1}, '7.0.4': {'v': 1}, "
	"'7.0.5': {'text': 'SYNPROD-A', 'inferred': 'Read from one image of this model; another release may name another code.'}, "
	"'7.0.6': {'not_known': 'The decode of the model did not read the hashes of the images; the module sends none.'}, "
	"'7.1.2': {'v': 0}, '7.1.3': {'v': 0}, '7.1.4': {'v': 1}, '7.1.5': {'text': 'SYNPROD-A'}}, "
	"'policy': {'unknown_class': '4', 'absent_instance': '5', 'behaviours': ['ext_vlan_tpid_8100']}, "
	"'unsupported': 'refuse', 'dying_gasp': true, 'cp_hw_ver_sync': '1', "
	"'fixed_answers': [{'class': 65300, 'action': 'get', 'result': 0}], "
	"'success_classes': {'v': [65301, 65302], 'evidence': 'provisional'}}, "
	"{'name': 'synth_gw', 'label': 'Synthetic gateway', 'oem': 'Synthetic Networks', 'evidence': 'provisional', "
	"'match': [{'vendor_id': 'SYNA', 'equipment_id_prefix': 'SYN-GW'}], 'module_mib': 'data_1g_8q_us1280_ds512.ini', "
	"'uni_type': 'pptp', 'cells': {'256.1': {'text': 'SYNA'}, '257.1': {'text': 'SYN-GW-200'}, '257.2': {'v': 160}, "
	"'256.4': {'v': 1}, '257.3': {'not_known': 'The decode of the model did not read it; the module presents its own value.'}}, "
	"'iop_mask': 16, "
	"'fixed_answers': [{'class': 65300, 'action': 'get', 'result': 0}], "
	"'success_classes': {'v': [65301, 65302], 'evidence': 'provisional'}}, "
	"{'name': 'synth_tbl', 'label': 'Synthetic ONT', 'oem': 'Synthetic Networks', 'evidence': 'model', "
	"'oem_tables': {'id': 'synth_missing', 'sha256': '0000000000000000000000000000000000000000000000000000000000000000'}}, "
	/*@ (W1462 FV2: a device with two builds — the identity's base and its variant: the case `builds` carries persona.base.build) */
	"{'name': 'synth_ont', 'label': 'Synthetic ONT, two builds', 'oem': 'Synthetic Networks', 'evidence': 'model', "
	"'match': [{'vendor_id': 'SYNA', 'equipment_id_prefix': 'SYN-ONT'}], "
	"'builds': [{'build': 'SYNSW-3.0', 'name': 'synth_ont'}, {'build': 'SYNSW-3.1', 'name': 'synth_ont_b'}], "
	"'module_mib': 'data_1g_8q_us1280_ds512.ini', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'SYNA'}, '257.1': {'text': 'SYN-ONT-300'}, '7.0.1': {'text': 'SYNSW-3.0'}}}, "
	"{'name': 'synth_ont_b', 'label': 'Synthetic ONT, two builds, build 3.1', 'oem': 'Synthetic Networks', 'evidence': 'model', "
	"'build_of': 'synth_ont', 'build': 'SYNSW-3.1', 'module_mib': 'data_1g_8q_us1280_ds512.ini', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'SYNA'}, '257.1': {'text': 'SYN-ONT-300'}, '7.0.1': {'text': 'SYNSW-3.1'}}}"
	"], 'families': ["
	"{'name': 'synth_fam', 'label': 'Synthetic family', 'maker': 'SYNB', 'software': 'Synthetic software family', "
	"'maker_codes': ['SYNB'], 'answers': {'v': 'strict', 'evidence': 'maker'}, "
	"'cells': {'257.2': {'v': 134, 'evidence': 'maker'}}, "
	"'policy': {'v': {'get_undefined': '9_masks'}, 'evidence': 'maker'}, "
	"'known_classes': {'v': [11, 256, 257, 263], 'evidence': 'provisional'}, "
	"'modes': [{'name': 'synth_olt', 'when': {'olt_vendor': 'SYNO'}}, {'name': 'default'}]}"
	"], 'oem_tables': [{'id': 'synth_missing', 'sha256': '0000000000000000000000000000000000000000000000000000000000000000', "
	"'label': 'Synthetic'}], "
	"'fidelity_asks': {'synth_get_263': {'where': 'original', 'family': 'Synthetic', 'cmds': ['synth get 263 1'], "
	"'doc': 'synth-get', 'private': true}}}";
/* the owner's local profiles of the fixtures: one file that does not load (persona.library.local[]) */
#define FX_DIR "FX/"
static long fx_read(void *user, const char *path, char *buf, u32 cap)
{
	if (strncmp(path, FX_DIR, sizeof FX_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (cap < 2)
		return -EFBIG;
	snprintf(buf, cap, "{\"format\": 3}");   /* (a format this firmware does not read: named, it costs no other) */
	return (long)strlen(buf);
}
static long fx_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, FX_DIR))
		return -ENOENT;
	n = snprintf(names, cap, "x_synth_old.json");
	return n < 0 || (u32)n + 1u > cap ? -EFBIG : (long)n + 1;
}

#define FIX_SEC "gpon.u_my_sfu"
static void t_persona_cells_fixtures(void)
{
	static char lib[sizeof FIXLIB], doc[OMNG_PERSONA_DOC_MAX], old[OMNG_PERSONA_DOC_MAX + 1];
	static const struct tkv sn_b[] = { { "nSerial", "SYNB00000001" }, END };
	static const struct tkv sn_u[] = { { "nSerial", "SYNU00000001" }, END };
	static const struct tkv no_model[] = { { "gpon.onu.persona", "synth_tbl" }, END };   /* (its table does not load) */
	static const struct tkv model[] = { ID("SYNA", "SYN-SFU-100"), { "gpon.onu.uni_type", "pptp" }, END };
	/*@ (W1462 FV2: the identity names a device with builds and the owner's software version its variant — base.build in force) */
	static const struct tkv builds[] = { ID("SYNA", "SYN-ONT-300"), { "gpon.onu.omcid_version", "SYNSW-3.1" }, END };
	static const struct tkv custom[] = {
		ID("SYNU", "SYN\\x20ONT\\x20200"), { "gpon.onu.omcc_version", "160" }, { "gpon.onu.mib_file", "own_text.ini" },
		{ "gpon.onu.ont_version", "SYN-VERSION-TOO-LONG" },   /* (refused: 20 bytes for a 14-byte field — never quoted) */
		{ "gpon.onu.persona", "u_my_sfu" }, { FIX_SEC, "profile" }, { FIX_SEC ".label", "My SFU" }, { FIX_SEC ".base", "synth_gw" },
		{ FIX_SEC ".cell", "256.4=2 257.3=0x0101 7.0.5=SYNPROD\\x2dA" },
		{ FIX_SEC ".policy", "unsupported=success dying_gasp=off iop_mask=16" },
		{ FIX_SEC ".fact", "-model.fixed_answers +model.success_classes" }, END };
	static const struct tkv fullest[] = {
		{ "gpon.onu.vendor_id", "\\x53\\x59\\x4e\\x55" },
		{ "gpon.onu.equipment_id", "\\x53\\x59\\x4e\\x2d\\x4f\\x4e\\x54\\x2d\\x30\\x31\\x32\\x33\\x34\\x35\\x36\\x37\\x38\\x39\\x41\\x42" },
		{ "gpon.onu.ont_version", "\\x53\\x59\\x4e\\x48\\x57\\x2d\\x32\\x2d\\x52\\x45\\x56\\x2d\\x42\\x30" },
		{ "gpon.onu.omcid_version", "\\x53\\x59\\x4e\\x53\\x57\\x2d\\x32\\x2e\\x30\\x2e\\x31\\x2d\\x42\\x30" },
		{ "gpon.onu.omcid_version2", "\\x53\\x59\\x4e\\x53\\x57\\x2d\\x32\\x2e\\x30\\x2e\\x30\\x2d\\x42\\x39" },
		{ "gpon.onu.omcc_version", "160" },
		{ "gpon.onu.mib_file", "own_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx.ini" },
		{ "gpon.onu.uni_type", "pptp" }, { "gpon.onu.veip_layout", "prx126" }, { "gpon.onu.pon_slot", "255" },
		{ "gpon.onu.ip_hosts", "10" },
		{ "gpon.onu.persona", "u_my_sfu" }, { FIX_SEC, "profile" }, { FIX_SEC ".label", "My SFU, the second floor" },
		{ FIX_SEC ".base", "synth_sfu" },
		{ FIX_SEC ".cell", "256.4=0 257.3=65535 7.0.2=1 7.0.3=1 7.0.4=1 7.0.5=SYNPROD-B-0123456789ABCDE "
				   "7.0.6=00112233445566778899aabbccddeeff 7.1.2=1 7.1.3=0 7.1.4=1 7.1.5=SYNPROD-B-0123456789ABCDE "
				   "7.1.6=ffeeddccbbaa99887766554433221100" },
		{ FIX_SEC ".policy", "unknown_class=default absent_instance=default get_undefined=9_masks table_with_others=all "
				     "absent_action=2 unsupported=default ext_vlan_tpid_8100=off cp_vendor_from_mib=on cp_type_any=on "
				     "dyn_pwr_later=on ani_g_test_any_select=on ext_pm_any_parent=off vlan_tag_any_mode=off "
				     "card_identity=all iop_mask=4294967295 dying_gasp=off" },
		{ FIX_SEC ".fact", "+model.success_classes -model.fixed_answers +family.known_classes -family.omcc" }, END };
	static const struct { const char *name; const struct tkv *uci, *env; } CASE[] = {
		{ "no_model", no_model, sn_b }, { "model", model, sn_b }, { "custom", custom, sn_u }, { "fullest", fullest, sn_b },
		{ "builds", builds, sn_b } };
	const char *mode = getenv("OMCID_PERSONA_FIXTURES");
	bool write = mode && str_eq(mode, "write"), ok = true, had = omcid_profile_get() != NULL;
	static struct omcid_profile was;
	if (had)
		was = *omcid_profile_get();
	const struct omcid_library *l;
	memcpy(lib, FIXLIB, sizeof FIXLIB);
	for (char *s = lib; *s; s++)
		if (*s == '\'')
			*s = '"';
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(lib, FX_DIR, fx_read, fx_list);
	if (!l || !l->loaded) {
		expect(0, "persona cells fixtures: the fixtures' library loads");
		SAY("  persona cells fixtures: %s\n", l ? l->error : "no memory");
		omcid_test_lib_sweep();
		return;
	}
	omcid_persona_clock_set(doc_big_now);
	for (u32 k = 0; k < ARRAY_LEN(CASE); k++) {
		static struct mib m;
		struct omcid_doc_state st = { .loaded = 1, .mes = 200 };
		const struct omcid_doc_env e = { 1, 3600, 3590, dp_facts, NULL, NULL, NULL };
		char path[96];
		strbuf sb;
		FILE *f;
		size_t n = 0;
		bool same, full;
		mib_init(&m);
		st.mib = &m;
		omcid_persona_record_reset();
		if (!prof_doc(CASE[k].uci, CASE[k].env)) {
			expect(0, "persona cells fixtures: a case resolves");
			ok = false;
			continue;
		}
		full = str_eq(CASE[k].name, "fullest");
		if (full) {   /* (the record: notes on synthetic classes; a write the driver refused; the OLT the family keeps) */
			static const u8 ver[14] = { 'S', 'Y', 'N', 'O', 'L', 'T', '-', '1', ' ', ' ', ' ', ' ', ' ', ' ' };
			struct omci_msg msg;
			struct omci_rsp rsp;
			omcid_profile_set(&g_c.prof);
			for (u32 i = 0; i < 4u; i++) {
				memset(&msg, 0, sizeof msg);
				msg.class_id = (u16)(65500u + i);
				msg.instance = (u16)i;
				msg.action = OMCI_ACT_SET;
				omcid_persona_note(&msg, 0);
			}
			memset(&msg, 0, sizeof msg);
			memset(&rsp, 0, sizeof rsp);
			msg.class_id = 47;
			msg.instance = 257;
			msg.action = OMCI_ACT_SET;
			rsp.clen = 1;
			rsp.content[0] = 1;
			omcid_resource_begin();
			omcid_resource_mark(OMCID_RES_DRIVER);
			(void)omcid_persona_answer(NULL, &msg, &rsp);
			omcid_resource_begin();
			(void)omcid_mib_origin(&m, OMCID_ORIGIN_OLT);   /* (the provider's OLT alone identifies) */
			omcid_test_olt_row(&m, "SYNO", ver);
			omcid_olt_set(&m);
			{   /*@ (W1440 S3: one shown-only instance of the synthetic vendor class, 2 bytes of it value unknown) */
				struct omcid_present_ent pe;
				memset(&pe, 0, sizeof pe);
				pe.kind = OMCID_PRESENT_SHOWN;
				pe.me.class_id = 65400;
				pe.me.instance = 1;
				pe.unknown_bytes = 2;
				(void)omcid_present_add(&pe);
			}
			{   /*@ (W1440 S4c: one bound queue — presented[] with both ids — and one queue shown alone the OLT wrote: a row of
			     * not_run[]) */
				const struct me *q = mib_me_next(&m, 277, NULL) ? mib_me_next(&m, 277, NULL) : mib_me_create(&m, 277, 0x8000, NULL);
				struct omcid_present_ent qe;
				static const u8 w[3] = { 0x01, 0x00, 0x05 };   /* (attribute 8, the weight) */
				memset(&qe, 0, sizeof qe);
				qe.kind = OMCID_PRESENT_SHOWN;
				qe.me.class_id = 277;
				qe.me.instance = 0x8077;
				qe.me.cls = q ? q->cls : NULL;
				qe.run_cls = 277;
				if (q && omcid_present_bind(&m, 277, 0x8070, q->instance, NULL) == 0 && omcid_present_add(&qe) == 0) {
					struct omci_msg sm;
					memset(&sm, 0, sizeof sm);
					sm.action = OMCI_ACT_SET;
					sm.class_id = 277;
					sm.instance = 0x8077;
					sm.content = w;
					sm.content_len = sizeof w;
					omcid_present_take(&m, omcid_present_find(277, 0x8077), &sm);
				}
			}
		}
		omcid_profile_test_all_held(full);
		sb_init(&sb, doc, sizeof doc);
		omcid_doc_render(&sb, OMCID_DOC_PERSONA, &g_c, &g_o, &st, &e);
		omcid_profile_test_all_held(false);
		if (full) {
			omcid_present_reset();
			omcid_olt_reset();
			omcid_olt_unbind();
			omcid_profile_set(had ? &was : NULL);
		}
		snprintf(path, sizeof path, "tests/persona_cells/persona.%s.json", CASE[k].name);
		if (write) {
			f = fopen(path, "w");
			ok = ok && f && !sb.overflow && fwrite(doc, 1, sb.len, f) == sb.len;   /* (the file as doc_write writes it) */
			if (f)
				fclose(f);
			SAY("  persona cells fixtures: wrote %s (%u bytes)\n", path, (unsigned)sb.len);
			continue;
		}
		f = fopen(path, "r");
		if (f) {
			n = fread(old, 1, sizeof old, f);
			fclose(f);
		}
		same = f && !sb.overflow && n == sb.len && !memcmp(old, doc, sb.len);
		if (!same) {
			size_t at = 0;
			while (at < n && at < sb.len && old[at] == doc[at])
				at++;
			SAY("  persona cells fixtures: %s is not this renderer's output (%u bytes rendered, %u committed; first difference at "
			    "byte %u) — OMCID_PERSONA_FIXTURES=write build/host/omcid_test re-makes it\n", path, (unsigned)sb.len,
			    (unsigned)n, (unsigned)at);
			ok = false;
		}
	}
	/*@ a label THE validator refuses (a control byte) is never quoted: null (owner.json names it) — W1419 P1 */
	{
		static const struct tkv bad_label[] = { { "gpon.onu.persona", "u_my_sfu" }, { FIX_SEC, "profile" },
							{ FIX_SEC ".label", "My\x01SFU" }, { FIX_SEC ".base", "synth_gw" }, END };
		expect(prof_doc(bad_label, sn_u) && jeq("base.profile.name", "u_my_sfu") && jeq("base.profile.label", "null") &&
		       jeq("base.profile.base", "synth_gw"),
		       "persona cells: a custom profile's label THE validator refuses is not quoted in base.profile (null)");
	}
	omcid_persona_record_reset();
	omcid_persona_clock_set(NULL);
	omcid_test_lib_sweep();
	expect(ok, "persona cells fixtures: tests/persona_cells/persona.<case>.json are THIS renderer's output for their five cases "
	       "(no_model, model, custom, fullest, builds), byte for byte");
}
OMCID_UTEST(t_persona_cells_fixtures);

/* ---- owner.json at its worst ---- */
/* the owner's settings of one configuration as owner.json renders them (the configuration resolved last: g_c) -> its bytes */
static u32 owner_len(void)
{
	static const struct omcid_doc_env e = { 4194304, 0xffffffffu, 0xffffffffu, NULL, NULL, wide_wrap, NULL };
	strbuf mb;
	sb_init(&mb, g_meas, sizeof g_meas);
	omcid_doc_render(&mb, OMCID_DOC_OWNER, &g_c, &g_o, NULL, &e);
	return mb.overflow ? 0xffffffffu : (u32)mb.len;
}

/* the costliest of the candidate items of list `lst` (gpon.BIGNAME.LST): each laid TWICE (the second a repeat, judged so) under
 * the model `base`, the owner.json that renders the most bytes — into out; its bytes */
static u32 owner_list_worst(const char *lst, const char *const *cand, u32 ncand, const char *base, char *out, u32 cap)
{
	static char two[2 * (GK_PCELL_ITEM_MAX + 2)], key[48];
	const struct tkv sn[] = { { "nSerial", "ALCL0000C003" }, END };
	struct tkv u[] = { { "gpon.onu.persona", BIGNAME }, { BIGSEC, "profile" }, { BIGSEC ".base", base }, { key, two }, END };
	u32 best = 0;
	snprintf(key, sizeof key, BIGSEC ".%s", lst);
	out[0] = 0;
	for (u32 i = 0; i < ncand; i++) {
		u32 n;
		snprintf(two, sizeof two, "%s %s", cand[i], cand[i]);
		if (!prof_doc(u, sn))
			continue;
		n = owner_len();
		if (n != 0xffffffffu && n > best) {
			best = n;
			strlcpy(out, cand[i], cap);
		}
	}
	return best;
}

/* owner.json at its worst, over every shipped device: written, within its bound; every list at its most and one item past it
 * (its row); no refused text quoted; each row at the larger of its taken and its refused form */
static void t_persona_docs_size_owner(void)
{
	static const struct tkv sn[] = { { "nSerial", "ALCL0000C003" }, END };
	static const char *const LISTS[] = { "cell", "class", "attr", "answer", "policy", "fact" };
	/* the items of the five row lists the grammar takes at their longest, then items it refuses — one per refusal of its own */
	static const char *const ROWC[] = {
		"65535=present", "65535=absent", "x", "65535=zz", "70000=present",
		"65535.16=present", "65535.16=rw", "65535.99=r", "65535.1=zz", "65535",
		"65535.get_current_data.65535/0xffff=9", "65535.zz=0", "65535.get.70000=0", "65535.get/0x0=0",
		"65535.create/0x1=0", "65535.get=99",
		"+model.zz", "+zz.policy", "zz", "unsupported=zz", "unsupported=", "iop_mask=zz", "zz=on",
	};
	static char wcell[64][GK_PCELL_ITEM_MAX + 2], tokens[ARRAY_LEN(UNIT_OPT) * 2][128];
	static const char *cand[96];
	static char lists[ARRAY_LEN(LISTS)][OMCID_CFG_CELL_TEXT], worst[ARRAY_LEN(LISTS)][GK_PCELL_ITEM_MAX + 2];
	static struct tkv u[ARRAY_LEN(UNIT_OPT) + 12];
	const struct omcid_library *lib = omcid_library_current();
	static struct mib m;
	struct omcid_doc_state st0 = { .loaded = 1, .mib = &m };
	struct jv d, x, row;
	struct jit it;
	u32 nu = 0, nc = 0, maxlen = 0, maxi = 0, ndev = 0, bad = 0;
	bool ok = lib && lib->ndev > 0 && unit_taken(), quoted = false;
	const char *base0 = ok ? lib->p[0].name : "";
	mib_init(&m);
	/* (1) the unit's options: each at the larger of its taken form (its costliest taken text) and its refused form (a text the
	 * validator refuses at the bytes omcid keeps: null, the validator's words) */
	for (u32 i = 0; ok && i < ARRAY_LEN(UNIT_OPT); i++) {
		struct tkv one[] = { { UNIT_OPT[i].uci, g_taken[i] }, END };
		u32 a, b;
		memset(tokens[2 * i + 1], 0x01, UNIT_OPT[i].max < 127u ? UNIT_OPT[i].max : 127u);
		tokens[2 * i + 1][UNIT_OPT[i].max < 127u ? UNIT_OPT[i].max : 127u] = 0;
		ok = gk_check(UNIT_OPT[i].uci, tokens[2 * i + 1], NULL, NULL, NULL, 0) != GK_OK && prof_doc(one, sn);
		a = owner_len();
		one[0].v = tokens[2 * i + 1];
		ok = ok && prof_doc(one, sn);
		b = owner_len();
		u[nu++] = (struct tkv){ UNIT_OPT[i].uci, a >= b ? g_taken[i] : tokens[2 * i + 1] };
	}
	/* (2) the custom profile's lists: cells — every cell's costliest taken value (worst_taken), the same coordinate with a value
	 * its form refuses, an item that names no cell, a common cell —, the row lists' candidates; each list's costliest */
	for (u32 i = 0; ok && i < PROFILE_FIELDS_N && nc + 2u < ARRAY_LEN(wcell); i++) {
		const char *co = PROFILE_FIELDS[i].cell;
		static char form[GK_PERSONA_LIST_MAX + 64];
		char pre[32];
		if (!co || !str_eq(PROFILE_FIELDS[i].kind, "value") || !gk_cell_form(co, form, sizeof form, NULL))
			continue;
		snprintf(pre, sizeof pre, "%s=", co);
		if (worst_taken(BIGSEC ".cell", pre, GK_PCELL_ITEM_MAX - 1u, wcell[nc], sizeof wcell[0]))
			cand[nc] = wcell[nc], nc++;
		snprintf(wcell[nc], sizeof wcell[0], "%s=\x01", co);
		cand[nc] = wcell[nc], nc++;
	}
	cand[nc++] = "x";
	ok = ok && owner_list_worst("cell", cand, nc, base0, worst[0], sizeof worst[0]);
	for (u32 l = 1; ok && l < ARRAY_LEN(LISTS); l++)
		ok = owner_list_worst(LISTS[l], ROWC, ARRAY_LEN(ROWC), base0, worst[l], sizeof worst[l]) > 0;
	/* each list at its most (the registry's), its costliest item repeated, and one item past it — within the text omcid keeps */
	for (u32 l = 0; ok && l < ARRAY_LEN(LISTS); l++) {
		char key[48];
		const struct gpon_key *g;
		u32 most, room = l ? OMCID_CFG_ROWS_TEXT - 1u : OMCID_CFG_CELL_TEXT - 1u;
		strbuf sb;
		snprintf(key, sizeof key, "gpon.@profile.%s", LISTS[l]);
		g = gk_row(key);
		most = g ? gk_list_max(g) : 0u;
		ok = most > 0;
		sb_init(&sb, lists[l], room + 1u);
		for (u32 k = 0; k < most; k++)
			sb_printf(&sb, "%s%s", k ? " " : "", worst[l]);
		sb_puts(&sb, " x");                        /* (the item past the list's most) */
		if (sb.overflow) {                         /* (it does not fit: the costliest item that does) */
			u32 per = (room - 2u) / most - 1u;
			worst[l][per < strlen(worst[l]) ? per : strlen(worst[l])] = 0;
			sb_init(&sb, lists[l], room + 1u);
			for (u32 k = 0; k < most; k++)
				sb_printf(&sb, "%s%s", k ? " " : "", worst[l]);
			sb_puts(&sb, " x");
			SAY("  owner.json: the list %s holds %u items of %u bytes at most\n", LISTS[l], (unsigned)most, (unsigned)per);
		}
		ok = ok && !sb.overflow;
	}
	{
		static char key[ARRAY_LEN(LISTS)][48];
		u[nu++] = (struct tkv){ "gpon.onu.persona", BIGNAME };
		u[nu++] = (struct tkv){ BIGSEC, "profile" };
		u[nu++] = (struct tkv){ BIGSEC ".base", NULL };
		for (u32 l = 0; l < ARRAY_LEN(LISTS); l++) {
			snprintf(key[l], sizeof key[l], BIGSEC ".%s", LISTS[l]);
			u[nu++] = (struct tkv){ key[l], lists[l] };
		}
		u[nu] = (struct tkv){ NULL, NULL };
	}
	/* (3) every shipped device as the custom profile's base, then (i == ndev) the largest again for its sizes */
	for (u32 i = 0; ok && i <= lib->ndev; i++) {
		const struct omcid_persona *model = &lib->p[i < lib->ndev ? i : maxi];
		u32 rows = 0, over = 0;
		u[nu - ARRAY_LEN(LISTS) - 1u].v = model->name;
		ok = prof_doc(u, sn);
		(void)docs_publish3(&st0, &m, DOC_CAPS, true);
		d = jv_at(g_dp.text[2], g_dp.text[2] + g_dp.len[2]);
		ok = ok && g_dp.put[2] && !g_dp.over[2] && g_dp.len[2] < OMNG_OWNER_DOC_MAX && jv_get(d, "owner.changes", &x) &&
		     jv_get(d, "owner.changes_n", &row) && !jv_get(d, "persona", &row);
		/* every row: a refused state's text is the validator's — taken (quoted) or null; never a text it refuses */
		if (ok && jit_start(x, &it))
			while (jit_next(&it, NULL, &row)) {
				char uci[64] = "", val[256] = "";
				struct jv vv;
				rows++;
				(void)jv_get_str(row, "uci", uci, sizeof uci);
				over += jv_get(row, "n", &vv) && !jv_is(vv, 'n') && jv_get(row, "value", &vv) && jv_is(vv, 'n') &&
					jv_get(row, "why", &vv) && jv_str(vv, val, sizeof val) && strstr(val, "more rows than the option");
				if (jv_get(row, "value", &vv) && !jv_is(vv, 'n') && jv_str(vv, val, sizeof val) &&
				    gk_check(uci, val, NULL, NULL, NULL, 0) != GK_OK)
					quoted = true;
			}
		ok = ok && over == ARRAY_LEN(LISTS) && !quoted && rows >= ARRAY_LEN(UNIT_OPT) + ARRAY_LEN(LISTS);
		if (!ok)
			SAY("  owner.json at its worst: %s %s (%u bytes, %u rows, %u over, quoted %d)\n", model->name,
			    g_dp.over[2] ? "OVER its bound" : "fails", (unsigned)g_dp.len[2], (unsigned)rows, (unsigned)over, quoted);
		if (i < lib->ndev) {
			ndev++;
			if (g_dp.len[2] > maxlen) {
				maxlen = g_dp.len[2];
				maxi = i;
			}
		}
		bad += !ok;
	}
	if (lib && lib->ndev) {
		/* the largest, by member and by list (the rows' bytes per option / list) */
		u32 per[ARRAY_LEN(LISTS) + 1] = { 0 }, cnt[ARRAY_LEN(LISTS) + 1] = { 0 };
		d = jv_at(g_meas, g_meas + doc_sizes("owner.json at its worst", 2, &st0, &m));
		if (jv_get(d, "owner.changes", &x) && jit_start(x, &it))
			while (jit_next(&it, NULL, &row)) {
				char uci[64] = "";
				u32 l = 0;
				(void)jv_get_str(row, "uci", uci, sizeof uci);
				while (l < ARRAY_LEN(LISTS) && !(strncmp(uci, BIGSEC ".", strlen(BIGSEC) + 1u) == 0 &&
								 str_eq(uci + strlen(BIGSEC) + 1u, LISTS[l])))
					l++;
				per[l] += row.n + 1u;
				cnt[l]++;
			}
		SAY("  owner.json at its worst: %u devices, the largest %s; rows by option: unit %u rows %u B", (unsigned)ndev,
		    lib->p[maxi].name, (unsigned)cnt[ARRAY_LEN(LISTS)], (unsigned)per[ARRAY_LEN(LISTS)]);
		for (u32 l = 0; l < ARRAY_LEN(LISTS); l++)
			SAY(" · %s %u rows %u B", LISTS[l], (unsigned)cnt[l], (unsigned)per[l]);
		SAY("\n");
		for (u32 l = 0; l < ARRAY_LEN(LISTS); l++)
			SAY("  owner.json: the %s list's costliest item %s\n", LISTS[l], worst[l]);
	}
	expect(ok && !bad && ndev == lib->ndev, "status documents: owner.json at its worst reachable state, every shipped device "
	       "(every option and every list of the custom profile at its most and one item past it, each row at the larger of its "
	       "taken and its refused form in the writer's worst bytes) is written whole within OMNG_OWNER_DOC_MAX, and quotes no "
	       "text the validator refuses");
}
OMCID_UTEST(t_persona_docs_size_owner);

/*@ ---- library.json (W1334 §5.6 "The picker's list", THE STATUS DOCUMENTS (4); omcid_library.h OMCID_LIB_DOC_MAX) ----
 * A CAPACITY TEST. The bound holds what can EXIST (part O6a, the coordinator's ruling): the shipped library EXACT — compiled
 * into the image, its render a fact of the build — plus OMCID_LIB_LOCAL_MAX installed model documents at THE LOADER'S CAPS.
 * The installed entry at its worst is measured on entries the loader TOOK at every cap, in the status writer's worst bytes,
 * rendered through the widening builder (every number at its type's widest): a text is a two-byte sequence to its bound (LC_U2:
 * three bytes a byte); an identity cell 0x01 as hex to its field (the renderer's \xHH, five a byte); a hex cell its field; a
 * number its form's top; each list at its most. Three entries: a device with its own MIB text and every cell a value, a device
 * stating no shape and every cell not known, and an installed model document — the installed entry's worst takes ITS OWN
 * render for the members it withholds and the largest of the three for the members whose value is the model's state. Each cap
 * is pinned from the other side: one more is refused, by name. The room left is printed in bytes and as models at the shipped
 * average: a landing that eats it fails here (a decision then, like the flash headroom). Mutants (cli_mutants.py, "status
 * documents"): one item beyond a cap (the loader's operators), a text filled with plain letters (this test's fill) */
#define LC_U2 "\xc3\xa9"                       /* (U+00E9: no control character — the loader's text rule takes it) */
#define LC_NAME_A "lcap_a_xxxxxxxxxxxxxxxxx"     /* the names at 24 characters */
#define LC_NAME_B "lcap_b_xxxxxxxxxxxxxxxxx"
#define LC_NAME_X "x_lcap_xxxxxxxxxxxxxxxxx"
#define LC_FAM    "lcap_family_xxxxxxxxxxxx"
#define LC_DIR    "LC/"
static char g_lc_local[16384];
static long lc_read(void *user, const char *path, char *buf, u32 cap)
{
	u32 n = (u32)strlen(g_lc_local);
	if (strncmp(path, LC_DIR, sizeof LC_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (n + 1u > cap)
		return -EFBIG;
	memcpy(buf, g_lc_local, n + 1u);
	return (long)n;
}
static long lc_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, LC_DIR))
		return -ENOENT;
	n = snprintf(names, cap, "%s.json", LC_NAME_X);
	return n < 0 || (u32)n + 1u > cap ? -EFBIG : (long)n + 1;
}
static void lc_text(strbuf *sb, const char *key, u32 bytes)   /* "key": a text of `bytes` bytes in two-byte sequences (+ one a) */
{
	sb_printf(sb, "\"%s\": \"", key);
	for (u32 i = 0; i + 2u <= bytes; i += 2)
		sb_puts(sb, LC_U2);   /* worst-mutant:lib_letters */
	if (bytes & 1u)
		sb_putc(sb, 'a');
	sb_puts(sb, "\", ");
}
/* the extra beyond a cap (struct lc_over): which member gets one more */
enum { LC_OK = 0, LC_LABEL, LC_OEM, LC_OPS, LC_OPTEXT, LC_LINES, LC_FLABEL, LC_FMAKER, LC_FSOFT, LC_LNAME, LC__N };
/* a value cell's `inferred` words of `bytes` bytes in the writer's worst bytes (0: none): two-byte sequences (three bytes a byte
 * in the writer's text), an odd byte a quote (two) */
static u32 g_lc_worded;   /* the cells lc_cells gave words (the installed test's control) */
static void lc_words(strbuf *sb, u32 bytes)
{
	if (!bytes)
		return;
	sb_puts(sb, ", \"inferred\": \"");
	for (u32 i = 0; i + 2u <= bytes; i += 2)
		sb_puts(sb, LC_U2);   /* worst-mutant:words_letters */
	if (bytes & 1u)
		sb_puts(sb, "\\\"");
	sb_puts(sb, "\"");
	g_lc_worded++;
}
/* a device's cells: every value row of the tables that names a cell, in its value state at the costliest value of its form
 * (vals) or not known; false = a form this test cannot fill (said) */
static bool lc_cells(strbuf *sb, bool vals, u32 words)
{
	static char form[GK_PERSONA_LIST_MAX + 64];
	const struct profile_field *f;
	bool first = true;
	sb_puts(sb, "\"cells\": {");
	for (u32 i = 0; (f = omcid_prof_row_field(i)) != NULL; i++) {
		unsigned w = 0;
		if (!f->cell)
			continue;
		sb_printf(sb, "%s\"%s\": ", first ? "" : ", ", f->cell);
		first = false;
		if (!vals) {
			sb_puts(sb, "{\"not_known\": \"x\"}");
			continue;
		}
		if (!gk_cell_form(f->cell, form, sizeof form, NULL))
			return false;
		if (sscanf(form, "ident:%u", &w) == 1 || sscanf(form, "hex:%u", &w) == 1) {
			/* a model's text cell is printable characters or ANY bytes as hex: 0x01 to its field — an identity row renders
			 * it \x01 (five bytes a byte), a hex row its digits */
			sb_puts(sb, "{\"hex\": \"");
			for (u32 k = 0; k < w; k++)
				sb_puts(sb, "01");
			sb_puts(sb, "\"");
			lc_words(sb, words);
			sb_puts(sb, "}");
		} else if (strchr(form, ':') && form[strcspn(form, ":") + 1] >= '0' && form[strcspn(form, ":") + 1] <= '9') {
			/* a number form (enum:, num:, omcc:): its widest number — an enum's longest word, a range's top */
			unsigned long best = 0, x;
			const char *q = strchr(form, ':');
			while (q && *q) {
				x = strtoul(q + 1, (char **)&q, 10);
				best = x > best ? x : best;
				q = strpbrk(q, "|:,");
			}
			sb_printf(sb, "{\"v\": %lu", best);
			lc_words(sb, words);
			sb_puts(sb, "}");
		} else {
			SAY("  library.json size: the form %s of cell %s is not one this test fills\n", form, f->cell);
			return false;
		}
	}
	sb_puts(sb, "}");
	return true;
}
/* the synthetic library at the loader's caps (over: one member past its cap) into out; the installed document into g_lc_local */
static bool lc_library(char *out, u32 cap, int over)
{
	strbuf sb;
	bool ok = true;
	sb_init(&sb, out, cap);
	sb_puts(&sb, "{\"format\": 4, \"devices\": [");
	for (u32 d = 0; d < 2; d++) {
		sb_printf(&sb, "%s{\"name\": \"%s\", ", d ? ", " : "", d ? LC_NAME_B : LC_NAME_A);
		lc_text(&sb, "label", 80u + (over == LC_LABEL));
		lc_text(&sb, "oem", 200u + (over == LC_OEM));
		sb_puts(&sb, "\"evidence\": \"provisional\", \"evidence_from\": [\"firmware\", \"recording\"], \"lines\": [");
		for (u32 k = 0; k < 16u + (over == LC_LINES); k++)
			sb_printf(&sb, "%s{}", k ? ", " : "");
		sb_puts(&sb, "], \"operators\": [");
		for (u32 k = 0; k < 16u + (over == LC_OPS); k++) {
			sb_puts(&sb, k ? ", \"" : "\"");
			for (u32 b = 0; b < 40u; b += 2)
				sb_puts(&sb, LC_U2);
			sb_puts(&sb, over == LC_OPTEXT ? "a\"" : "\"");
		}
		sb_printf(&sb, "], \"family\": \"%s\", %s", LC_FAM, d ? "" : "\"mib\": \"fgw6.ini\", ");
		ok = ok && lc_cells(&sb, !d, 0);
		sb_puts(&sb, "}");
	}
	sb_printf(&sb, "], \"families\": [{\"name\": \"%s\", ", LC_FAM);
	lc_text(&sb, "label", 80u + (over == LC_FLABEL));
	lc_text(&sb, "maker", 80u + (over == LC_FMAKER));
	sb.len -= 2;   /* (the last ", ") */
	sb_puts(&sb, ", ");
	lc_text(&sb, "software", 120u + (over == LC_FSOFT));
	sb.len -= 2;
	sb_puts(&sb, "}]}");
	/* the installed model document: its own name, label and family; no shape (the module's port type: the longest words) */
	{
		strbuf lb;
		sb_init(&lb, g_lc_local, sizeof g_lc_local);
		sb_printf(&lb, "{\"format\": 4, \"device\": {\"name\": \"%s\", \"model\": \"%s\", ", LC_NAME_X, LC_NAME_X);
		lc_text(&lb, "label", 80u + (over == LC_LNAME));
		lc_text(&lb, "oem", 200u);
		sb_printf(&lb, "\"evidence\": \"provisional\"}, \"model\": {\"id\": \"%s\", \"family\": \"%s\"}}", LC_NAME_X, LC_FAM);
		ok = ok && sb_ok(&lb);
	}
	out[sb.len] = 0;
	return ok && sb_ok(&sb);
}
/* the member-by-member largest of entries e[0..n): {key bytes: the largest value} — a `cells` list row by row, the larger state */
struct lc_mem { char key[32]; u32 v; u32 rows[OMCID_PROF_ROWS]; u32 nrows; };
static u32 lc_worst(const struct jv *e, u32 n, struct lc_mem *m, u32 *nm)
{
	u32 total = 2;   /* { } */
	*nm = 0;
	for (u32 i = 0; i < n; i++) {
		struct jit it;
		struct jv key, v;
		bool more = jit_start(e[i], &it);
		while (more && jit_next(&it, &key, &v)) {
			struct lc_mem *x;
			u32 j = 0, kl = key.n >= 2u ? key.n - 2u : 0u;   /* (the key without its quotes) */
			for (; j < *nm && !(strlen(m[j].key) == kl && !memcmp(m[j].key, key.p + 1, kl)); j++)
				;
			if (j == *nm) {
				if (*nm == 24u)
					return 0;
				memset(&m[j], 0, sizeof m[j]);
				snprintf(m[j].key, sizeof m[j].key, "%.*s", (int)kl, key.p + 1);
				(*nm)++;
			}
			x = &m[j];
			if (str_eq(x->key, "cells") && jv_is(v, '[')) {
				struct jit ci;
				struct jv cv;
				u32 r = 0;
				for (bool cm = jit_start(v, &ci); cm && r < OMCID_PROF_ROWS && jit_next(&ci, NULL, &cv); r++)
					x->rows[r] = cv.n > x->rows[r] ? cv.n : x->rows[r];
				x->nrows = r > x->nrows ? r : x->nrows;
			} else if (v.n > x->v) {
				x->v = v.n;
			}
		}
	}
	for (u32 j = 0; j < *nm; j++) {
		if (str_eq(m[j].key, "cells")) {
			m[j].v = 2u + (m[j].nrows ? m[j].nrows - 1u : 0u);   /* [ ] and the commas */
			for (u32 r = 0; r < m[j].nrows; r++)
				m[j].v += m[j].rows[r];
		}
		total += (u32)strlen(m[j].key) + 3u + m[j].v;   /* "key": value */
	}
	return total + (*nm ? *nm - 1u : 0u);
}
/* the installed entry at its worst: its own members (mx, the entry as rendered) — each at the largest of the three (m) where its
 * value is the model's state, at its own where the installed entry withholds the member */
static u32 lc_installed_worst(const struct lc_mem *m, u32 nm, const struct lc_mem *mx, u32 nx)
{
	static const char *const WITHHELD[] = { "oem", "evidence_from", "lines", "operators", "auto", "installed", "cells",
						"router_advice", NULL };
	u32 total = 2u + (nx ? nx - 1u : 0u);
	for (u32 k = 0; k < nx; k++) {
		bool held = false;
		u32 v = mx[k].v;
		for (u32 w = 0; WITHHELD[w]; w++)
			held = held || str_eq(WITHHELD[w], mx[k].key);
		for (u32 j = 0; !held && j < nm; j++)
			if (str_eq(m[j].key, mx[k].key) && m[j].v > v)
				v = m[j].v;
		total += (u32)strlen(mx[k].key) + 3u + v;
	}
	return total;
}

/* the entry of `name` among the document's devices (i: its place), or a jv of n 0 */
static struct jv lc_entry(struct jv d, const char *name)
{
	char path[32], nm[48];
	struct jv e;
	for (u32 k = 0;; k++) {
		snprintf(path, sizeof path, "devices.%u", (unsigned)k);
		if (!jv_get(d, path, &e))
			return (struct jv){ NULL, 0 };
		if (jv_get_str(e, "name", nm, sizeof nm) && str_eq(nm, name))
			return e;
	}
}
static void t_persona_docs_size_library(void)
{
	static const char *const OVER[LC__N] = { "", "a label", "an oem text", "an operator", "an operator's text", "a line",
						 "a family's label", "a family's maker", "a family's software text",
						 "an installed model's label" };
	static char text[65536], doc[1u << 17], one[1u << 12];
	const struct omcid_library *l;
	struct omcid_rbjson j;
	struct jv d, e[3], v, fam;
	struct lc_mem m[24], mx[24];
	u32 nm = 0, nx = 0, ent = 0, fsz = 0, frame = 0, nref = 0, ident_ok = 0, nid = 0, inst = 0, reach = 0, room = 0, avg = 0;
	u64 worst = 0;
	bool ok;
	strbuf sb;
	char line[2048];
	/* the library at every cap */
	ok = lc_library(text, sizeof text, LC_OK);
	omcid_test_lib_sweep();
	l = ok ? omcid_test_lib_load(text, LC_DIR, lc_read, lc_list) : NULL;
	ok = ok && l && l->loaded && l->ndev == 3 && l->n == 4 && l->nlocal == 1 && l->local[0].loaded;
	if (!ok)
		SAY("  library.json size: the library at the loader's caps does not load: %s\n",
		    !l ? "(not built)" : l->nlocal && !l->local[0].loaded ? l->local[0].error : l->error);
	if (ok) {
		sb_init(&sb, doc, sizeof doc);
		sb_putc(&sb, '{');
		omcid_profile_library_render(wide_wrap(omcid_rbjson_init(&j, &sb, false), NULL), l);
		sb_putc(&sb, '}');
		d = jv_at(doc, doc + sb.len);
		e[0] = lc_entry(d, LC_NAME_A);
		e[1] = lc_entry(d, LC_NAME_B);
		e[2] = lc_entry(d, LC_NAME_X);
		ok = sb_ok(&sb) && e[0].n && e[1].n && e[2].n && jv_get(d, "families.0", &fam);
		ent = ok ? lc_worst(e, 3, m, &nm) : 0;
		inst = ok && lc_worst(&e[2], 1, mx, &nx) ? lc_installed_worst(m, nm, mx, nx) : 0u;
		fsz = ok ? fam.n : 0;
		/* the controls: the texts reached the writer's worst bytes (a label of 80 bytes costs 240 + its quotes), and every
		 * identity cell five bytes a byte of its field */
		ok = ok && ent && jv_get(e[0], "label", &v) && v.n == 2u + 3u * 80u;
		for (u32 k = 0; ok; k++) {
			static char form[GK_PERSONA_LIST_MAX + 64];
			char path[32], id[40];
			unsigned w = 0;
			int row;
			snprintf(path, sizeof path, "cells.%u.id", (unsigned)k);
			if (!jv_get_str(e[0], path, id, sizeof id))
				break;
			row = omcid_prof_row(id);
			if (row < 0 || !gk_cell_form(omcid_prof_row_field((u32)row)->cell, form, sizeof form, NULL) ||
			    sscanf(form, "ident:%u", &w) != 1)
				continue;
			snprintf(path, sizeof path, "cells.%u.value", (unsigned)k);
			ok = jv_get(e[0], path, &v) && v.n == 2u + 5u * w;
			nid++;
			ident_ok += ok;
		}
		/* the frame: the document of no library (its version, the empty lists, the action words) */
		sb_init(&sb, one, sizeof one);
		sb_putc(&sb, '{');
		omcid_profile_library_render(wide_wrap(omcid_rbjson_init(&j, &sb, false), NULL), NULL);
		sb_putc(&sb, '}');
		frame = sb_ok(&sb) ? (u32)sb.len : 0u;
		/* (no bound: a shipped model is exact — what EVERY slot at the caps would cost, printed for the record) */
		worst = (u64)frame + (u64)OMCID_LIB_DEV_MAX * (ent + 1u) - 1u + (u64)OMCID_LIB_STK_MAX * (fsz + 1u) - 1u + 1u;   /* + "\n" */
		sb_init(&sb, line, sizeof line);
		sb_printf(&sb, "  library.json at the loader's caps: an installed model's entry %u bytes (", (unsigned)inst);
		for (u32 k = 0; k < nx; k++)
			sb_printf(&sb, "%s%s %u", k ? ", " : "", mx[k].key, (unsigned)mx[k].v);
		sb_printf(&sb, " as rendered); a shipped-form entry %u bytes (", (unsigned)ent);
		for (u32 k = 0; k < nm; k++)
			sb_printf(&sb, "%s%s %u", k ? ", " : "", m[k].key, (unsigned)m[k].v);
		sb_printf(&sb, "), a family %u, the frame %u — every slot at the caps would be %llu bytes", (unsigned)fsz,
			  (unsigned)frame, (unsigned long long)worst);
		SAY("%s\n", line);
#if !defined(__mips__)
		{   /* the synthetic library's document as the daemon writes it, for status_check.py (test-status-json) */
			const char *dir = getenv("OMCID_STATUS_JSON");
			if (dir && *dir) {
				char path[512];
				FILE *f;
				sb_init(&sb, doc, sizeof doc);
				sb_putc(&sb, '{');
				omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), l);
				sb_puts(&sb, "}\n");
				snprintf(path, sizeof path, "%s/library", dir);
				(void)mkdir(path, 0755);
				snprintf(path, sizeof path, "%s/library/library.synthetic.json", dir);
				f = fopen(path, "wb");
				expect(sb_ok(&sb) && f && fwrite(doc, 1, sb.len, f) == sb.len, "status documents: library.json of the library "
				       "at the loader's caps written for status_check.py");
				if (f)
					fclose(f);
			}
		}
#endif
	}
	/* each cap from the other side: one more is refused, the refusal naming the member (a shipped library refused whole; an
	 * installed document by itself) — measured only once the library at the caps loads */
	for (int o = LC_LABEL; ok && o < LC__N; o++) {
		static const char *const WORD[LC__N] = { "", "label", "oem", "operators", "operators", "lines", "label", "maker",
							 "software", "label" };
		bool built = lc_library(text, sizeof text, o), refused;
		omcid_test_lib_sweep();
		l = built ? omcid_test_lib_load(text, LC_DIR, lc_read, lc_list) : NULL;
		refused = built && l && (o == LC_LNAME ? l->loaded && l->nlocal == 1 && !l->local[0].loaded &&
								strstr(l->local[0].error, WORD[o]) :
								!l->loaded && strstr(l->error, WORD[o]));
		nref += refused;
		if (!refused)
			SAY("  library.json size: one more than its cap (%s) was not refused by name: %s\n", OVER[o],
			    !l ? "(not built)" : o == LC_LNAME && l->nlocal ? l->local[0].error : l->error);
	}
	/* the shipped library's own document, exact (as written) */
	{
		const struct omcid_library *s;
		u32 big = 0, nd = 0, cells = 0, ents = 0;
		char bigname[40] = "";
		omcid_test_lib_sweep();
		s = omcid_test_library();
		sb_init(&sb, doc, sizeof doc);
		sb_putc(&sb, '{');
		omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), s);
		sb_puts(&sb, "}\n");
		d = jv_at(doc, doc + sb.len);
		for (;; nd++) {
			char path[32];
			snprintf(path, sizeof path, "devices.%u", (unsigned)nd);
			if (!jv_get(d, path, &v))
				break;
			if (v.n > big) {
				big = v.n;
				(void)jv_get_str(v, "name", bigname, sizeof bigname);
			}
			cells += jv_get(v, "cells", &fam) ? fam.n : 0u;
			ents += v.n + 1u;
		}
		/* WHAT CAN EXIST: the shipped document (its "}\n" included) + the installed entries at their worst, each with its comma */
		reach = (u32)sb.len + OMCID_LIB_LOCAL_MAX * (inst + 1u);
		room = reach <= OMCID_LIB_DOC_MAX - 1u ? OMCID_LIB_DOC_MAX - 1u - reach : 0u;
		avg = nd ? ents / nd : 0u;
		SAY("  library.json of the shipped library: %u bytes (%u devices, the largest entry %s %u bytes, %u on average; cells %u "
		    "bytes); with %u installed model documents at the loader's caps: %u bytes of %u — %u bytes left, about %u more models "
		    "at the shipped average\n", (unsigned)sb.len, (unsigned)nd, bigname, (unsigned)big, (unsigned)avg, (unsigned)cells,
		    (unsigned)OMCID_LIB_LOCAL_MAX, (unsigned)reach, (unsigned)(OMCID_LIB_DOC_MAX - 1u), (unsigned)room,
		    (unsigned)(avg ? room / avg : 0u));
		ok = ok && sb_ok(&sb) && nd == s->ndev && inst;
	}
	expect(ok && nref == LC__N - 1 && nid && ident_ok == nid,
	       "status documents: library.json's installed entry measured at the loader's caps in the writer's worst bytes (each cap "
	       "refuses one more, by name; every text three bytes a byte, every identity cell five)");
	expect(ok && reach <= OMCID_LIB_DOC_MAX - 1u,
	       "status documents: library.json's CAPACITY — the shipped library exact plus OMCID_LIB_LOCAL_MAX installed model "
	       "documents at the loader's caps fit OMCID_LIB_DOC_MAX (a landing that does not fit is a decision: the bound, or the "
	       "models)");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_docs_size_library);

/*@ ---- AN INSTALLED MODEL DOCUMENT AT THE LOADER'S CAPS (W1334 §5.6 THE STATUS DOCUMENTS (4); part O6b (0)) ----
 * persona.json with an installed model document in force: the document at every cap the loader enforces on it, its texts at
 * their bounds in two-byte sequences (LC_U2, three bytes a byte in the writer's text), its class table at what the MIB registers,
 * every list at its most, and EVERY ROW KIND SPREAD OVER ITS EVIDENCE GRADES (part O6b's second reader, F2): facts[] renders
 * a row kind once per grade, each entry listing FACT_ROWS_LISTED rows (omcid_profile.c facts_render) — the refusals 16 widest
 * a grade, the fixed answers and the class entries a third a grade, the rows document a row of each of its two grades —
 * rendered by the persona test's own worst state (persona_size: every option and cell of the custom
 * profile, the record full, not_delivered with a MIB). A family and an OEM table the document names are SHIPPED (exact): each
 * shipped family, and each shipped OEM table, is tried in turn; the largest is printed by member */
#define IC_NAME "x_icap_xxxxxxxxxxxxxxxxx"     /* a local name at 24 characters */
#define IC_DIR  "IC/"
struct ic_at {
	u32 classes, ids, refusals, fixed, ext, advice;
	u32 words;                                  /* each value cell's `inferred` words (bytes; lc_words) */
	bool rows;                                  /* a ROWS model — its rows document inline (mib_rows_text),
						     * its words at OMCID_INST_WORDS_MAX in two-byte sequences */ /*@ W1334 part O6b */
	const char *rows_in_force;                  /*@ its rows_in_force as written (NULL: every row's class — W1431 §4, part O6d:
						     * the rows document never comes without the member) */
	const char *family;                         /* a shipped family's name (NULL: none) */
	const struct omcid_persona *tab;            /* a shipped device whose OEM table the document names (NULL: none: own modes) */
};
static char g_ic_doc[OMCID_LIB_LOCAL_TEXT_MAX + 2u];
static const char *const IC_FILES[] = { IC_NAME, "x_icb0", "x_icb1", "x_icb2", "x_icz0", "x_icz1", "x_icz2", "x_icz3",
					 "Not A Model Document Of This Module At All.json" };
static long ic_read(void *user, const char *path, char *buf, u32 cap)
{
	u32 n = (u32)strlen(g_ic_doc);
	if (strncmp(path, IC_DIR, sizeof IC_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (!strncmp(path, IC_DIR "x_icb", sizeof IC_DIR + 4) && strstr(path, ".json")) {
		/* a refused document: its label one byte past the loader's bound */
		strbuf sb;
		sb_init(&sb, buf, cap);
		sb_printf(&sb, "{\"format\": 4, \"device\": {\"name\": \"%.6s\", \"model\": \"%.6s\", ", path + sizeof IC_DIR - 1,
			  path + sizeof IC_DIR - 1);
		lc_text(&sb, "label", OMCID_LIB_LABEL_MAX + 1u);
		sb_printf(&sb, "\"evidence\": \"provisional\"}, \"model\": {\"id\": \"%.6s\"}}", path + sizeof IC_DIR - 1);
		return sb_ok(&sb) ? (long)sb.len : -EFBIG;
	}
	if (n + 1u > cap)
		return -EFBIG;
	memcpy(buf, g_ic_doc, n + 1u);
	return (long)n;
}
static long ic_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, IC_DIR))
		return -ENOENT;
	n = 0;
	for (u32 i = 0; i < ARRAY_LEN(IC_FILES); i++) {
		int k = snprintf(names + n, cap - (u32)n, strstr(IC_FILES[i], ".json") ? "%s" : "%s.json", IC_FILES[i]);
		if (k < 0 || (u32)(n + k) + 1u > cap)
			return -EFBIG;
		n += k + 1;
	}
	return n;
}
static void ic_ids(strbuf *sb, const char *key, u32 n, u32 first)
{
	sb_printf(sb, "\"%s\": {\"v\": [", key);
	for (u32 i = 0; i < n; i++)
		sb_printf(sb, "%s%u", i ? ", " : "", 65535u - first - i);
	sb_puts(sb, "]}, ");
}
static const char *const IC_EV[3] = { "model", "maker", "provisional" };   /* (the evidence grades, OMCID_PEV_*) */
static bool ic_doc(const struct ic_at *a)
{
	static char form[64];
	strbuf sb;
	u32 nsink = 0;
	bool ok = true;
	g_lc_worded = 0;
	sb_init(&sb, g_ic_doc, sizeof g_ic_doc - 1u);
	sb_printf(&sb, "{\"format\": 4, \"device\": {\"name\": \"%s\", \"model\": \"%s\", ", IC_NAME, IC_NAME);
	lc_text(&sb, "label", OMCID_LIB_LABEL_MAX);
	lc_text(&sb, "oem", 200u);
	/* the entry's lists at their most, every text at its bound (THE TEXTS CHECK): match 32 identities, lines 16, operators 16 */
	sb_puts(&sb, "\"evidence\": \"provisional\", \"match\": [");
	for (u32 i = 0; i < 32u; i++) {   /* (vendor_id exactly 4 bytes; the prefixes told apart by their last two letters) */
		sb_printf(&sb, "%s{\"vendor_id\": \"" LC_U2 LC_U2 "\", \"equipment_id_prefix\": \"", i ? ", " : "");
		for (u32 k = 0; k < 9u; k++)
			sb_puts(&sb, LC_U2);
		sb_printf(&sb, "%c%c\"}", 'A' + (int)(i / 26u), 'A' + (int)(i % 26u));
	}
	sb_puts(&sb, "], \"lines\": [");
	for (u32 i = 0; i < 16u; i++) {   /* (country: two capital letters, the loader's rule) */
		sb_puts(&sb, i ? ", {" : "{");
		lc_text(&sb, "operator", 40u);
		sb_puts(&sb, "\"country\": \"ZZ\", \"olt_vendor\": \"" LC_U2 LC_U2 "\", ");
		lc_text(&sb, "image", 24u);
		sb.len -= 2u;   /* (lc_text's ", ") */
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "], \"operators\": [");
	for (u32 i = 0; i < 16u; i++) {
		sb_puts(&sb, i ? ", \"" : "\"");
		for (u32 k = 0; k < 20u; k++)
			sb_puts(&sb, LC_U2);
		sb_puts(&sb, "\"");
	}
	sb_puts(&sb, "], \"router_advice\": [");
	for (u32 i = 0; i < a->advice; i++) {
		sb_printf(&sb, "%s{\"kind\": \"dhcp_vendor_class\", \"required\": true, \"lines\": 255, ", i ? ", " : "");
		sb_puts(&sb, "\"text\": \"");   /* plain characters: the costliest, a quote (two bytes in the writer's text) */
		for (u32 k = 0; k < 32u; k++)
			sb_puts(&sb, "\\\"");
		sb_puts(&sb, "\"}");
	}
	/*@ its own template inline (W1334 part O6b: ONE file) — the FGW6's text, as the export writes it */
	{
		static char tmpl[OMCID_LIB_TMPL_MAX], p[512];
		snprintf(p, sizeof p, "%sfgw6.ini", omcid_test_lib_tmpl());
		if (omcid_test_lib_read(NULL, p, tmpl, sizeof tmpl) <= 0)
			return false;
		sb_printf(&sb, "]}, \"model\": {\"id\": \"%s\", \"mib_text\": ", IC_NAME);
		omng_json_str(&sb, tmpl);
		sb_puts(&sb, ", ");
	}
	if (a->rows) {
		/*@ the compiled rows document as a JSON string (its quotes escaped): one row, the words at their bound — a byte of a
		 * two-byte sequence is three in the writer's text. (W1334 part M34: its rows give instances of two of the document's own
		 * classes, 60000 and 60001 — never one its text states: the loader refuses a class stated by the text and by the rows, as
		 * the compile does; until then they were classes 2 and 6, both lines of the FGW6's text. Listed by their ids alone: a
		 * row of a class the original lacks that nothing makes is refused by name — omcid_library.c rows_owned) */
		sb_puts(&sb, "\"mib_rows_text\": \"{\\\"format\\\": \\\"model-instances-1\\\", \\\"id\\\": \\\"icap\\\", "
			"\\\"texts\\\": {}, \\\"instances\\\": {\\\"ids_alone\\\": [60000, 60001], "
			"\\\"rows\\\": [{\\\"class\\\": 60000, \\\"evidence\\\": "
			"\\\"model\\\", \\\"ids\\\": [0]}, {\\\"class\\\": 60001, \\\"evidence\\\": \\\"provisional\\\", "
			"\\\"ids\\\": [0]}], \\\"values_not_decoded\\\": \\\"");
		for (u32 i = 0; i < OMCID_INST_WORDS_MAX / 2u; i++)
			sb_puts(&sb, "\xc3\xa9");
		/*@ (W1431 §1.2, part M27: the document carries its text, mib_text, so its rows say they stand beside it) */
		sb_puts(&sb, "\\\", \\\"beside_text\\\": true}}\", ");
		sb_printf(&sb, "\"rows_in_force\": %s, ", a->rows_in_force ? a->rows_in_force : "[\"model\", \"provisional\"]");
	}
	if (a->family)
		sb_printf(&sb, "\"family\": \"%s\", ", a->family);
	if (a->tab) {
		sb_printf(&sb, "\"oem_tables\": {\"id\": \"%s\", \"sha256\": \"", a->tab->oem_id);
		for (u32 i = 0; i < sizeof a->tab->oem_sha; i++)
			sb_printf(&sb, "%02x", a->tab->oem_sha[i]);
		sb_puts(&sb, "\"}, ");
	} else {
		sb_puts(&sb, "\"modes\": [");
		for (u32 i = 0; i < 8u; i++)
			sb_printf(&sb, "%s{\"name\": \"mode_%011u\"%s}", i ? ", " : "", (unsigned)i,
				  i < 7u ? ", \"when\": {\"olt_identified\": true, \"olt_vendor\": \"ZZZZ\"}" : "");
		/* (a mode whose MIB the model does not know: its name at OMCID_LIB_MODE_WORD_MAX) */
		sb_printf(&sb, "], \"mib_not_known\": [\"mode_%011u\"], ", 0u);
	}
	ok = ok && lc_cells(&sb, true, a->words);
	sb_puts(&sb, ", \"policy\": {");
	for (u32 k = 0; k < OMCID_POL__N; k++) {
		const char *w;
		char b[32] = "";   /* (the word function's buffer is the next call's: the longest word copied) */
		for (u32 v = 1; (w = omcid_library_pol_word(k, v)) != NULL; v++)
			if (strlen(w) >= strlen(b))
				snprintf(b, sizeof b, "%s", w);
		if (b[0])
			sb_printf(&sb, "\"%s\": \"%s\", ", omcid_library_pol_name(k), b);
	}
	sb_puts(&sb, "\"behaviours\": [");
	for (u32 w = 0; w < PP_BEH_N; w++)
		sb_printf(&sb, "%s\"%s\"", w ? ", " : "", PROFILE_POLICY[PP_BEH0 + w].name);
	sb_puts(&sb, "]}, \"classes\": [");
	for (u32 i = 0; i < a->classes; i++) {
		sb_printf(&sb, "%s{\"class\": %u, ", i ? ", " : "", 60000u + i);
		lc_text(&sb, "name", 63u);
		sb_printf(&sb, "\"evidence\": \"%s\", \"attrs\": [{\"n\": 1, ", IC_EV[i % 3u]);
		lc_text(&sb, "name", 63u);   /* worst-mutant:attr_name */
		sb_puts(&sb, "\"size\": 1, \"access\": \"R\"}]}");
	}
	sb_puts(&sb, "], ");
	ic_ids(&sb, "absent_classes", a->ids, 0);
	ic_ids(&sb, "success_classes", a->ids, 0);
	sb_puts(&sb, "\"sink_classes\": [");
	for (u32 id = 1; id < 65535u && nsink < a->ids; id++)
		if (omcid_model_find((u16)id))
			sb_printf(&sb, "%s%u", nsink++ ? ", " : "", id);
	sb_puts(&sb, "], \"refusals\": [");
	/* (each grade's facts[] entry shows FACT_ROWS_LISTED rows: those the widest, 16 a grade; the rest the least) */
	for (u32 i = 0; i < a->refusals; i++)
		sb_printf(&sb, i < 48u ? "%s{\"class\": %u, \"actions\": [\"create\", \"delete\", \"set\", \"get\", \"get_next\", "
			  "\"get_current_data\", \"test\", \"set_table\"], \"result\": 6, \"evidence\": \"%s\"}" :
			  "%s{\"class\": %u, \"actions\": [\"get\"], \"evidence\": \"%s\"}", i ? ", " : "", 50000u + i,
			  IC_EV[i < 48u ? i / 16u : 2u]);
	sb_puts(&sb, "], \"fixed_answers\": [");
	for (u32 i = 0; i < a->fixed; i++)   /* (a third a grade: every one of the 32 listed) */
		sb_printf(&sb, "%s{\"class\": %u, \"action\": \"get_current_data\", \"instance\": 65535, \"mask\": 65535, "
			  "\"result\": 9, \"evidence\": \"%s\"}", i ? ", " : "", 65535u - i, IC_EV[i % 3u]);
	sb_puts(&sb, "], \"ext_lengths\": {\"v\": [");
	for (u32 i = 0; i < a->ext; i++)
		sb_printf(&sb, "%s{\"actions\": [\"get\"], \"result\": [%u], \"len\": %u}", i ? ", " : "", i % 10u, 64u);
	sb_puts(&sb, "]}}}");
	(void)form;
	g_ic_doc[sb.len] = 0;
	return ok && sb_ok(&sb);
}
/* a cell's words at the loader's bound: vstr's buffer, 255 bytes (omcid_library.c cells_of; THE TEXTS CHECK below fails by name
 * if the loader's bound is another) — in the writer's text 127 two-byte sequences of six bytes and a quote of two, in quotes */
#define IC_CELL_WORDS 255u
#define IC_CELL_WORDS_OUT (2u + 6u * (IC_CELL_WORDS / 2u) + 2u * (IC_CELL_WORDS & 1u))
/* the cells of persona.json (d) whose model half carries `inferred`: *full = those at IC_CELL_WORDS_OUT */
static u32 ic_cells_worded(struct jv d, u32 *full)
{
	struct jv cells, row, x;
	struct jit it;
	u32 n = 0;
	*full = 0;
	if (!jv_get(d, "persona.cells", &cells) || !jv_is(cells, '['))
		return 0;
	(void)jit_start(cells, &it);
	while (jit_next(&it, NULL, &row))
		if (jv_get(row, "model.inferred", &x) && jv_is(x, '"')) {
			n++;
			*full += x.n == IC_CELL_WORDS_OUT;
		}
	return n;
}
/* THE TEXTS CHECK's register: the loader's text takers (omcid_library.c vstr — `what` with digits as N, at its bound) the
 * synthetic installed document does NOT hand a text at that bound, each with its reason: `eff` NULL = not reached at all; else
 * reached, at the tighter bound another rule of the loader sets (eff() — the document must reach THAT). Every other taker the
 * run reaches must be reached by the document AT its bound; a NOT-reached row the document reaches is stale; a taker reached
 * elsewhere and named nowhere fails by name */
static u32 ic_name_max(void) { return OMCID_LIB_NAME_MAX; }
static u32 ic_family_max(void)   /* the longest shipped family's name */
{
	const struct omcid_library *s = omcid_test_library();
	u32 m = 0;
	for (u32 k = s ? s->ndev : 0u; s && k < s->n; k++)
		m = (u32)strlen(s->p[k].name) > m ? (u32)strlen(s->p[k].name) : m;
	return m;
}
static const struct { const char *what; u32 bound; u32 (*eff)(void); const char *why; } IC_TEXTS[] = {
	{ "cells: per_unit / not_known", 255u, NULL, "a cell without a value: its words cost what a value's `inferred` costs, "
	  "without the value — each cell is one state, and the costliest is a value with its words" },   /* ic-register:per_unit */
	{ "mib", OMCID_LIB_MIB_FILE_MAX, NULL, "a profile document carries its template inline (mib_text): `mib` is refused there" },
	{ "maker", 80u, NULL, "an OEM table document's: a profile document names a shipped table by its id and sha256" },
	{ "software", 120u, NULL, "an OEM table document's: a profile document names a shipped table by its id and sha256" },
	{ "maker code", 4u, NULL, "a family document's: a profile document names a shipped family" },
	{ "id", 40u, ic_name_max, "a profile document's model id is its device's name (one device, one model), a name of at most "
	  "OMCID_LIB_NAME_MAX" },
	{ "family", OMCID_LIB_NAME_MAX, ic_family_max, "a profile document names a SHIPPED family: the longest shipped name" },
	{ "by", 8u, NULL, "provisional_in_force's (W1443 PF): a profile document never states it — the loader refuses it on a local "
	  "profile" },
	{ "date", 10u, NULL, "provisional_in_force's (W1443 PF): a profile document never states it — the loader refuses it on a local "
	  "profile" },
	/*@ (W1446 FL: the library's asks table — `fidelity_asks`, the shipped index's top level: a profile document carries none) */
	{ "family", 48u, NULL, "fidelity_asks' (W1446 FL): the shipped library's asks table — a profile document carries none" },
	{ "doc", 32u, NULL, "fidelity_asks' (W1446 FL): the shipped library's asks table — a profile document carries none" },
	{ "a command", 200u, NULL, "fidelity_asks' (W1446 FL): the shipped library's asks table — a profile document carries none" },
	{ "fidelity: ua", 17u, NULL, "a device's `fidelity` (W1446 FL): the shipped library's entry — a profile document carries none (refused)" },
	/*@ (W1462 FV2: a device's builds and a build variant's values over its base's text — the shipped library's alone) */
	{ "build_of", 40u, NULL, "a build variant's entry (W1462 FV2): the shipped library's — a profile document carries none (refused)" },
	{ "build", OMCID_BUILD_MAX, NULL, "a build variant's entry (W1462 FV2): the shipped library's — a profile document carries "
	  "none (refused)" },
	{ "builds: build", OMCID_BUILD_MAX, NULL, "a device's builds (W1462 FV2): the shipped library's — a profile document carries "
	  "none (refused)" },
	{ "builds: name", 40u, NULL, "a device's builds (W1462 FV2): the shipped library's — a profile document carries none (refused)" },
	{ "written", 254u, NULL, "a build variant's mib_values (W1462 FV2): laid over its shipped base's text — a profile document carries "
	  "its template inline, laid already, and no mib_values (refused)" },
};
static void t_persona_docs_size_installed(void)
{
	static const struct ic_at CAPS = { .classes = OMCID_LIB_CLASSES_MAX, .ids = OMCID_LIB_CLASS_IDS_MAX, .refusals = 256u,
					   .fixed = OMNG_PROW_MAX, .ext = 32u, .advice = 8u, .rows = true,
					   .words = IC_CELL_WORDS };
	const struct omcid_library *ship, *l;
	struct ic_at a = CAPS, aw = CAPS;
	u32 worst = 0, runs = 0, refused = 0, ctl = 0, wctl = 0, beyond = 0, held_len = 0, t_reached = 0, t_under = 0,
	    t_unreg = 0, t_stale = 0;
	bool xref = false, xctl = false;
	char worst_case[160] = "", why[OMCID_LIB_WHY_MAX] = "";
	omcid_test_lib_sweep();
	ship = omcid_test_library();
	omcid_lib_texts_reset();
	/* each shipped family (and none), then each shipped OEM table with the first of them */
	for (u32 k = 0; ship && k <= ship->n; k++) {
		u32 len;
		a = CAPS;
		if (k < ship->ndev) {
			if (!ship->p[k].oem_id)
				continue;
			a.tab = &ship->p[k];
			a.family = ship->p[k].family_name;
		} else if (k < ship->n) {
			a.family = ship->p[k].name;
		}
		if (!ic_doc(&a)) {
			SAY("  installed at the caps: the document does not fit the text bound (%u bytes)\n", (unsigned)strlen(g_ic_doc));
			refused++;
			continue;
		}
		l = omcid_test_lib_load(NULL, IC_DIR, ic_read, ic_list);
		if (!l || l->nlocal != OMCID_LIB_LOCAL_SHOWN || !l->local[0].loaded || l->local_more != 1u) {
			snprintf(why, sizeof why, "%s", l && l->nlocal ? l->local[0].error : "(no library, or local[] not at its worst)");
			SAY("  installed at the caps (%s): not loaded: %s\n", a.tab ? a.tab->name : a.family ? a.family : "-", why);
			refused++;
			continue;
		}
		len = persona_size(IC_NAME);
		runs++;
		{   /*@ the control: the texts reached the writer's worst bytes (a label of 80 bytes: 240 and its quotes), and the rows
			 * document inline is the one in force (W1334 part O6b: its words, 1,024 bytes of two-byte sequences: 3,072) */
			struct jv d = jv_at(g_dp.text[1], g_dp.text[1] + g_dp.len[1]), x, y;
			u32 full, nw = ic_cells_worded(d, &full);
			ctl += jv_get(d, "persona.label", &x) && x.n == 2u + 3u * OMCID_LIB_LABEL_MAX &&
			       jv_get(d, "persona.base.instances.words", &y) && y.n == 2u + 3u * OMCID_INST_WORDS_MAX;
			/* each cell the document gave words shows them whole in the writer's worst bytes (2 + 764 bytes at 255) */
			wctl += g_lc_worded && nw == g_lc_worded && full == nw;
			if (!(g_lc_worded && nw == g_lc_worded && full == nw))
				SAY("  installed at the caps: the cells' words: %u written, %u shown, %u of them whole (%u bytes)\n",
				    (unsigned)g_lc_worded, (unsigned)nw, (unsigned)full, (unsigned)IC_CELL_WORDS_OUT);
		}
		SAY("  installed at the caps (%s %s, text %u bytes): persona.json %u bytes\n", a.tab ? "table of" : "family",
		    a.tab ? a.tab->name : a.family ? a.family : "-", (unsigned)strlen(g_ic_doc), (unsigned)len);
		if (!len || len > worst) {
			aw = a;
			worst = len ? len : 0xffffffffu;
			snprintf(worst_case, sizeof worst_case, "%s %s", a.tab ? "table of" : "family",
				 a.tab ? a.tab->name : a.family ? a.family : "-");
		}
		omcid_test_lib_sweep();
	}
	SAY("  installed at the caps: %u runs, %u not loaded; the largest persona.json %u bytes (%s) — %u bytes left of "
	    "OMNG_PERSONA_DOC_MAX - 1\n", (unsigned)runs, (unsigned)refused, (unsigned)worst, worst_case,
	    (unsigned)(worst < OMNG_PERSONA_DOC_MAX ? OMNG_PERSONA_DOC_MAX - 1u - worst : 0u));
	/*@ THE TEXTS CHECK (W1334 part O6b (8)): every text taker of the loader the synthetic document reached was handed a text AT
	 * its bound — the measurement fills no text short; a taker the run reached that the document did not is named in the
	 * register with its reason */
	for (u32 i = 0; i < omcid_lib_ntexts; i++) {
		const struct omcid_lib_text *t = &omcid_lib_texts[i];
		static char m[400];
		u32 r = 0, want;
		while (r < ARRAY_LEN(IC_TEXTS) && !(str_eq(IC_TEXTS[r].what, t->what) && IC_TEXTS[r].bound == t->bound))
			r++;
		want = r < ARRAY_LEN(IC_TEXTS) && IC_TEXTS[r].eff ? IC_TEXTS[r].eff() : t->bound;
		if (t->prof_reached) {
			t_reached++;
			if (t->prof != want) {
				t_under++;
				snprintf(m, sizeof m, "status documents: the texts check — the loader's text taker \"%s\" (at most %u bytes, "
					 "here %u) was handed %u bytes at its longest by the installed document at the caps", t->what,
					 (unsigned)t->bound, (unsigned)want, (unsigned)t->prof);
				expect(0, m);
			}
			if (r < ARRAY_LEN(IC_TEXTS) && !IC_TEXTS[r].eff) {
				t_stale++;
				snprintf(m, sizeof m, "status documents: the texts check — the register names the text taker \"%s\" (%u) "
					 "as not reached, and the installed document reaches it", t->what, (unsigned)t->bound);
				expect(0, m);
			}
		} else if (r == ARRAY_LEN(IC_TEXTS) || IC_TEXTS[r].eff) {
			t_unreg++;
			snprintf(m, sizeof m, "status documents: the texts check — the loader's text taker \"%s\" (at most %u bytes) "
				 "is reached by the run and not by the installed document, and the register does not say why", t->what,
				 (unsigned)t->bound);
			expect(0, m);
		}
	}
	SAY("  installed at the caps: the texts check — %u takers known to the run, %u reached by the document at their bound, %u "
	    "under it, %u in the register\n", (unsigned)omcid_lib_ntexts, (unsigned)(t_reached - t_under), (unsigned)t_under,
	    (unsigned)ARRAY_LEN(IC_TEXTS));
	/* the largest case again with its rows HELD BY THE PROFILE (rows_in_force [] —
	 * an export of a profile whose rows were not in force): its rows' fact carries the longest reason, its words still shown */ /*@ W1334 part O6b (the coordinator's ruling) */
	aw.rows_in_force = "[]";
	if (worst && ic_doc(&aw) && (l = omcid_test_lib_load(NULL, IC_DIR, ic_read, ic_list)) && l->nlocal && l->local[0].loaded) {
		held_len = persona_size(IC_NAME);
		SAY("  installed at the caps, its rows held by the profile (rows_in_force []): persona.json %u bytes\n",
		    (unsigned)held_len);
		/* the class entries an export may write (the loader's OMCID_LIB_CLASSES_MAX): the custom profile of that state adds 32
		 * class rows over the model's 32 entries — refused by name; the model alone, at its 32, exports */
		{
			static char xb[OMCID_LIB_EXPORT_MAX], crow[32u * 16u];
			static const struct tkv u1[] = { { "gpon.onu.persona", IC_NAME }, END }, s1[] = { { "nSerial", "ALCL0000C003" }, END };
			struct tkv u2[] = { { "gpon.onu.persona", "u_xc" }, { "gpon.u_xc", "profile" }, { "gpon.u_xc.base", IC_NAME },
					    { "gpon.u_xc.attr", crow }, END };
			strbuf sb;
			char xw[200] = "";
			sb_init(&sb, crow, sizeof crow);
			for (u32 id = 1, k = 0; id < 65535u && k < 32u; id++)   /* (an attribute row over 32 classes omcid models: each a
										 * class entry of the export, beside the model's own 32) */
				if (omcid_model_find((u16)id))
					sb_printf(&sb, "%s%u.1=absent", k++ ? " " : "", id);
			sb_init(&sb, xb, sizeof xb);
			xref = prof_doc(u2, s1) && omcid_profile_export(&g_c, &sb, xw, sizeof xw) != 0 &&
			       strstr(xw, "class entries, more than a model document");
			if (!xref)
				SAY("  installed at the caps: the export of 64 class entries: %s\n", xw[0] ? xw : "not refused");
			sb_init(&sb, xb, sizeof xb);
			xctl = prof_doc(u1, s1) && omcid_profile_export(&g_c, &sb, xw, sizeof xw) == 0;
			if (!xctl)
				SAY("  installed at the caps: the model alone does not export: %s\n", xw);
		}
	}
	omcid_test_lib_sweep();
	/* each cap this test sets from the other side: one more is refused, the document by itself, naming the member */
	for (u32 o = 0; o < 2u; o++) {
		static const char *const WORD[2] = { "classes must be", "class ids" };
		const struct omcid_library *lb;
		a = CAPS;
		a.classes += o == 0;
		a.ids += o == 1;
		lb = ic_doc(&a) ? omcid_test_lib_load(NULL, IC_DIR, ic_read, ic_list) : NULL;
		if (lb && lb->loaded && lb->nlocal && !lb->local[0].loaded && strstr(lb->local[0].error, WORD[o]))
			beyond++;
		else
			SAY("  installed at the caps: one more %s than its cap was not refused by name: %s\n", WORD[o],
			    lb && lb->nlocal ? lb->local[0].error : "(not built)");
		omcid_test_lib_sweep();
	}
	expect(runs && !refused && ctl == runs && beyond == 2u, "status documents: an installed model document at the loader's caps "
	       "(a rows model, its rows document inline) loads under each shipped family and OEM table, its texts in the writer's "
	       "worst bytes, its rows in force, and one more class entry or "
	       "class id than its cap is refused by name, the document alone");
	expect(runs && !refused && worst && worst < OMNG_PERSONA_DOC_MAX && held_len && held_len < OMNG_PERSONA_DOC_MAX,
	       "status documents: persona.json with an installed model document (a rows model) at every cap of the loader in force, "
	       "under each shipped family and OEM table — and the largest again with its rows held by the profile (rows_in_force "
	       "[]) — is written whole within OMNG_PERSONA_DOC_MAX");
	expect(runs && wctl == runs, "status documents: every cell of the installed model document at the caps states a value with "
	       "its words at the loader's bound in the writer's worst bytes, and persona.json shows each whole");
	/* (a register row whose taker no document of the run reaches stays: it states the taker the document leaves out) */
	expect(!omcid_lib_texts_over && t_reached && !t_under && !t_unreg && !t_stale,
	       "status documents: the texts check — every text taker of the loader the run reaches is handed a text at its bound by "
	       "the installed document at the caps, or is in the register with its reason (each failing taker is named above)");
	expect(xref && xctl, "persona resolve export: a profile stating more class entries than a model document holds (the model's "
	       "32 and an owner's attribute row over 32 more classes) is refused by name; the model alone, at its 32, exports");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_docs_size_installed);
/* ---- AN INSTALLED ROWS MODEL: its compiled rows document INLINE (model.mib_rows_text), read for the persona
 * in force from the file again; a document whose rows text is past its bound, or that names `mib_rows`, loses ITSELF by name —
 * never the library or another document; the file changed after the load = the model not in force, said */ /*@ W1334 part O6b */
#define LR_DIR "LR/"
static u32 g_lr_pad;   /* the good document's rows text: its length (padded with blanks, a JSON document's own) */
static bool g_lr_changed;
static void lr_doc(strbuf *sb, const char *name, u32 len, bool flag, const char *extra)
{
	static const char HEAD[] = "{\\\"format\\\": \\\"model-instances-1\\\", \\\"id\\\": \\\"lr_model\\\", \\\"texts\\\": {}, "
				   "\\\"instances\\\": {\\\"rows\\\": [{\\\"class\\\": 2, \\\"evidence\\\": \\\"model\\\", \\\"ids\\\": [0]}], "
				   "\\\"values_not_decoded\\\": \\\"lr words\\\"}";
	/*@ (W1443 RT: x_lr_unrowed's one row is provisional — its rows_in_force names `model`, which no row is: `provisional` naming
	 * no row is the consent an export carries, attached — profile_roundtrip's gr241 case) */
	static const char HEADP[] = "{\\\"format\\\": \\\"model-instances-1\\\", \\\"id\\\": \\\"lr_model\\\", \\\"texts\\\": {}, "
				    "\\\"instances\\\": {\\\"rows\\\": [{\\\"class\\\": 2, \\\"evidence\\\": \\\"provisional\\\", \\\"ids\\\": [0]}], "
				    "\\\"values_not_decoded\\\": \\\"lr words\\\"}";
	const char *head = str_eq(name, "x_lr_unrowed") ? HEADP : HEAD;
	/* (HEAD's decoded length: every \\\" one byte) */
	u32 dec = 0;
	for (const char *q = head; *q; q++)
		dec += *q != '\\';
	sb_printf(sb, "{\"format\": 4, \"device\": {\"name\": \"%s\", \"model\": \"%s\", \"label\": \"LR %s\", "
		  "\"evidence\": \"provisional\"}, \"model\": {\"id\": \"%s\", %s", name, name, name + 2, name, extra ? extra : "");
	if (extra && !len) {   /* (the member alone, no rows document: extra is the model's last member) */
		sb_puts(sb, "}}");
		return;
	}
	if (flag) {
		sb_puts(sb, "\"mib_rows\": true}}");
		return;
	}
	sb_puts(sb, "\"mib_rows_text\": \"");
	sb_puts(sb, head);
	for (u32 i = dec + 1u; i < len; i++)
		sb_putc(sb, ' ');
	sb_puts(sb, "}\"}}");
}
static long lr_read(void *user, const char *path, char *buf, u32 cap)
{
	strbuf sb;
	if (strncmp(path, LR_DIR, sizeof LR_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	sb_init(&sb, buf, cap);
	if (strstr(path, "x_lr_good.json")) {
		lr_doc(&sb, "x_lr_good", g_lr_pad, false, "\"rows_in_force\": [\"model\"], ");
		if (g_lr_changed)
			sb_putc(&sb, ' ');
	} else if (strstr(path, "x_lr_long.json")) {
		lr_doc(&sb, "x_lr_long", OMCID_LIB_ROWS_TEXT_MAX + 1u, false, NULL);
	} else if (strstr(path, "x_lr_flag.json")) {
		lr_doc(&sb, "x_lr_flag", 0, true, NULL);
	} else if (strstr(path, "x_lr_word.json")) {   /*@ (W1334 part O6b: rows_in_force, the four ways it is refused) */
		lr_doc(&sb, "x_lr_word", 200, false, "\"rows_in_force\": [\"maker\"], ");
	} else if (strstr(path, "x_lr_twice.json")) {
		lr_doc(&sb, "x_lr_twice", 200, false, "\"rows_in_force\": [\"model\", \"model\"], ");
	} else if (strstr(path, "x_lr_alone.json")) {
		lr_doc(&sb, "x_lr_alone", 0, false, "\"rows_in_force\": [\"model\"]");
	} else if (strstr(path, "x_lr_unrowed.json")) {
		lr_doc(&sb, "x_lr_unrowed", 200, false, "\"rows_in_force\": [\"model\", \"provisional\"], ");
	} else if (strstr(path, "x_lr_bare.json")) {   /*@ (W1431 §4, part O6d: the rows document without the member) */
		lr_doc(&sb, "x_lr_bare", 200, false, NULL);
	} else {
		return -ENOENT;
	}
	return sb_ok(&sb) && sb.len < cap ? (long)sb.len : -EFBIG;
}
static bool g_lr_ev;   /* the second directory: rows_in_force's documents */
static long lr_list(void *user, const char *dir, char *names, u32 cap)
{
	static const char N1[] = "x_lr_bare.json\0x_lr_flag.json\0x_lr_good.json\0x_lr_long.json";
	static const char N2[] = "x_lr_alone.json\0x_lr_twice.json\0x_lr_unrowed.json\0x_lr_word.json";
	const char *N = g_lr_ev ? N2 : N1;
	u32 nlen = g_lr_ev ? (u32)sizeof N2 : (u32)sizeof N1;
	(void)user;
	if (!str_eq(dir, LR_DIR))
		return -ENOENT;
	if (cap < nlen)
		return -EFBIG;
	memcpy(names, N, nlen);
	return (long)nlen;
}
static void t_persona_local_rows(void)
{
	const struct omcid_library *l;
	const struct omcid_persona *d = NULL, *a;
	char why[OMCID_LIB_WHY_MAX] = "";
	bool good = false, flag = false, lng = false, changed = false, bare = false;
	omcid_test_lib_sweep();
	g_lr_pad = OMCID_LIB_ROWS_TEXT_MAX;   /* the rows text AT its bound: taken */
	g_lr_changed = false;
	l = omcid_test_lib_load(NULL, LR_DIR, lr_read, lr_list);
	for (u32 i = 0; l && i < l->nlocal; i++) {
		const struct omcid_lib_local *r = &l->local[i];
		good |= str_eq(r->file, "x_lr_good.json") && r->loaded;
		flag |= str_eq(r->file, "x_lr_flag.json") && !r->loaded && strstr(r->error, "mib_rows: a profile document carries");
		lng |= str_eq(r->file, "x_lr_long.json") && !r->loaded && strstr(r->error, "mib_rows_text must be");
		bare |= str_eq(r->file, "x_lr_bare.json") && !r->loaded &&   /* ONE SPELLING */ /*@ W1431 §4 (part O6d) */
			strstr(r->error, "does not say which of its rows apply (rows_in_force)");
		if (!r->loaded)
			SAY("  installed rows: %s refused: %s\n", r->file, r->error);
	}
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, "x_lr_good"))
			d = &l->p[i];
	a = d ? omcid_library_attach(d, why, sizeof why) : NULL;
	if (!a)
		SAY("  installed rows: x_lr_good not attached: %s\n", why);
	expect(l && l->loaded && bare, "installed rows: mib_rows_text without rows_in_force — the document refused by name (its rows "
	       "do not say which of them apply), the library and the other documents loaded");
	expect(l && l->loaded && l->ndev > 1u && good && flag && lng && a && a->inst && a->inst->nrows == 1u && a->inst->words &&
	       str_eq(a->inst->words, "lr words"),
	       "installed rows: a model document carrying its rows document inline (mib_rows_text, at its bound) is in force with "
	       "those rows; one past the bound and one naming mib_rows are each refused by name, the library and the other "
	       "document loaded");
	/* the file changed after the library read it: the rows are not read from a text the library did not check */
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(NULL, LR_DIR, lr_read, lr_list);
	d = NULL;
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, "x_lr_good"))
			d = &l->p[i];
	g_lr_changed = true;
	a = d ? omcid_library_attach(d, why, sizeof why) : NULL;
	changed = d && !a && strstr(why, "changed since the library read them");
	g_lr_changed = false;
	expect(changed, "installed rows: the document changed after the library read it — its rows are not read, said");
	/* rows_in_force — a word that is no evidence class, a class named twice, the
	 * member without the rows document it speaks of: each document refused by name at the load; a class no row of the
	 * document is: the model not in force at the attach (the rows are read there), said */ /*@ W1334 part O6b (the coordinator's ruling) */
	omcid_test_lib_sweep();
	g_lr_ev = true;
	l = omcid_test_lib_load(NULL, LR_DIR, lr_read, lr_list);
	{
		bool word = false, twice = false, alone = false, unrowed = false;
		d = NULL;
		for (u32 i = 0; l && i < l->nlocal; i++) {
			const struct omcid_lib_local *r = &l->local[i];
			word |= str_eq(r->file, "x_lr_word.json") && !r->loaded && strstr(r->error, "rows_in_force \"maker\" is not one");
			twice |= str_eq(r->file, "x_lr_twice.json") && !r->loaded && strstr(r->error, "rows_in_force: \"model\" twice");
			alone |= str_eq(r->file, "x_lr_alone.json") && !r->loaded && strstr(r->error, "rows_in_force: only beside");
			if (!r->loaded)
				SAY("  installed rows: %s refused: %s\n", r->file, r->error);
		}
		for (u32 i = 0; l && i < l->n; i++)
			if (str_eq(l->p[i].name, "x_lr_unrowed"))
				d = &l->p[i];
		why[0] = 0;
		a = d ? omcid_library_attach(d, why, sizeof why) : NULL;
		unrowed = d && d->rows_on_stated && d->rows_on == 3u && !a &&
			  strstr(why, "rows_in_force names model, which no row of the document is");
		if (!unrowed)
			SAY("  installed rows: x_lr_unrowed %s: %s\n", d ? "attached" : "not loaded", why);
		expect(l && l->loaded && word && twice && alone && unrowed,
		       "installed rows: rows_in_force naming a word that is no evidence class, a class twice, or standing without "
		       "mib_rows_text — each document refused by name, the library loaded; naming `model` that no row of its document is "
		       "— the model not in force, said (W1443 RT: `provisional` naming no row is an export's consent)");
	}
	g_lr_ev = false;
	omcid_test_lib_sweep();
	(void)omcid_test_lib_load(NULL, NULL, NULL, NULL);
}
OMCID_UTEST(t_persona_local_rows);
/* the writer's rule (omcid_docs_publish): one document over its bound is not written and never keeps another from its write,
 * whichever it is; the bound is each document's own */
static void t_persona_docs_publish(void)
{
	static const struct tkv u[] = { ID("ALCL", "G-010G-R"), END }, sn[] = { { "nSerial", "ALCL0000C003" }, END };
	struct omcid_doc_state st = { .loaded = 1, .mes = 200 };
	static struct mib m;
	u32 n[OMCID_DOC__N + 1];
	bool ok = prof_doc(u, sn);
	mib_init(&m);
	st.mib = &m;
	n[0] = docs_publish3(&st, &m, DOC_CAPS, false);
	ok = ok && n[0] == 3 && g_dp.put[0] && g_dp.put[1] && g_dp.put[2];
	for (u32 k = 0; k < OMCID_DOC__N; k++) {
		u32 cap[OMCID_DOC__N] = { DOC_CAPS[0], DOC_CAPS[1], DOC_CAPS[2] };
		cap[k] = 64;
		n[k + 1] = docs_publish3(&st, &m, cap, false);
		ok = ok && n[k + 1] == 2 && g_dp.over[k] && g_dp.over_bound[k] == 63 && !g_dp.put[k];
		for (u32 j = 0; j < OMCID_DOC__N; j++)
			ok = ok && (j == k || g_dp.put[j]);
	}
	expect(ok, "status documents: all three written (3); each one over its bound -> not written, the other two still written "
	       "(2), whichever it is");
}
OMCID_UTEST(t_persona_docs_publish);

/*@ W1299 F1, W1344: the profile's keys never move with the OLT — the G-010G-R states classes per mode (CIG's mode: the OLT it
 * kept) and per release (libmib's table switch: this session's OLT-G row), and a Save & Apply under any OLT must plan no
 * re-registration for it */
static void t_persona_w1299_keys_olt(void)
{
	static const struct tkv u[] = { ID("ALCL", "G-010G-R"), END }, sn[] = { { "nSerial", "ALCL0000C003" }, END };
	static const u8 v0406[14] = { 4, 6 }, v0408[14] = { 4, 8 };
	static const struct { const char *vendor; const u8 *version; } olt[] = { { "ALCL", v0406 }, { "ALCL", v0408 },
										  { "HWTC", v0406 } };
	static struct mib m;
	char key[4][OMCID_PROFILE_KEY_HEX + 1];
	bool ok;
	omcid_olt_reset();
	ok = prof_doc(u, sn) && g_c.prof.base && str_eq(g_c.prof.base->name, "g010g_r");
	omcid_profile_set(&g_c.prof);
	mib_init(&m);
	strlcpy(key[0], g_c.prof.key, sizeof key[0]);
	strlcpy(key[1], g_c.prof.model_key, sizeof key[1]);
	strlcpy(key[2], g_c.prof.rereg_key, sizeof key[2]);
	strlcpy(key[3], g_c.prof.answer_key, sizeof key[3]);
	for (u32 i = 0; i < ARRAY_LEN(olt); i++) {
		omcid_test_olt_row(&m, olt[i].vendor, olt[i].version);   /* the row (the release) ... */
		omcid_olt_set(&m);                                       /* ... the kept OLT ... */
		mib_reset(&m);                                           /* ... the mode fixed at a build */
		ok = ok && prof_doc(u, sn) && str_eq(key[0], g_c.prof.key) && str_eq(key[1], g_c.prof.model_key) &&
		     str_eq(key[2], g_c.prof.rereg_key) && str_eq(key[3], g_c.prof.answer_key);
	}
	omcid_olt_reset();
	omcid_olt_unbind();
	omcid_profile_set(NULL);
	expect(ok && key[2][0], "w1299 keys: the G-010G-R's key / model_key / rereg_key / answer_key are the same under no OLT, "
	       "ALCL 04 06, ALCL 04 08 and a Huawei OLT (the class facts per mode and release hashed whole, never the entry in "
	       "force)");
}
OMCID_UTEST(t_persona_w1299_keys_olt);

/*@ ------------------------------------------------------------------------- W1230: THE DRAFT (the profile builder's preview) */
#include "../common/omng_draft.h"
#include "omcid_asked.h"

static struct omng_draft g_dr;
static struct omcid_cfg g_dc;
static struct omcid_opts g_do;
static char g_ddoc[OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX];
static u32 g_ddoc_len;

/* the draft's document: the draft over the base table, with the serial's maker code the base resolves to (as the daemon
 * passes the running configuration's). false = the draft refused or the resolve refused it (why) */
static bool draft_doc(const struct tkv *uci, const struct tkv *env, const char *json, char *why, u32 cap)
{
	struct omcid_cfg_io io = { NULL, t_uci, t_env, t_file, NULL, 0 };
	char prefix[5];
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	struct omcid_rbjson j;
	strbuf sb;
	if (!prof_doc(uci, env))
		return false;
	strlcpy(prefix, g_c.serial_prefix, sizeof prefix);
	if (omng_draft_parse(json, (u32)strlen(json), &g_dr, why, cap) != 0)
		return false;
	g_uci = uci;
	g_env = NULL;   /* the draft resolve reads no credential: the serial's maker code is the caller's */
	if (omcid_cfg_resolve_draft(&g_dc, 0, &io, &g_dr, prefix, why, cap) != 0)
		return false;
	argv[0] = (char *)"omcid";
	for (int i = 0; i < g_dc.argc; i++)
		argv[i + 1] = (char *)g_dc.argv[i];
	if (omcid_opts_parse(&g_do, g_dc.argc + 1, argv, NULL))
		return false;
	sb_init(&sb, g_ddoc, sizeof g_ddoc);
	sb_putc(&sb, '{');
	{
		const struct omcid_rb_ops *rb = omcid_rbjson_init(&j, &sb, false);
		omcid_profile_render(rb, &g_dc, &g_do);
		omcid_profile_owner_render(rb, &g_dc, &g_do);   /* (prof_doc's two members: the draft's answer carries both) */
	}
	sb_putc(&sb, '}');
	g_ddoc_len = (u32)sb.len;
	return !sb.overflow;
}

/*@ the base table with the draft's options applied as a Save would (set, or removed when unset; the section of a custom profile
 * the draft sets made when none is saved — W1334 §5.6 —, a saved one keeping its kind: a Save sets options, part O5b) */
static struct tkv g_merged[96];
static const struct tkv *merged(const struct tkv *base, const struct omng_draft *d)
{
	static char sec[40];
	u32 n = 0;
	bool saved = false;
	snprintf(sec, sizeof sec, "gpon.%s", d->section);
	for (const struct tkv *p = base; p->k && n + 1 < ARRAY_LEN(g_merged); p++) {
		saved = saved || (d->section[0] && str_eq(p->k, sec));
		if (!omng_draft_find(d, p->k))
			g_merged[n++] = *p;
	}
	if (d->section[0] && !saved && n + 1 < ARRAY_LEN(g_merged))
		g_merged[n++] = (struct tkv){ sec, "profile" };
	for (u32 i = 0; i < d->n && n + 1 < ARRAY_LEN(g_merged); i++)
		if (d->kv[i].val[0])
			g_merged[n++] = (struct tkv){ d->kv[i].key, d->kv[i].val };
	g_merged[n] = (struct tkv)END;
	return g_merged;
}

/* resolve(draft over base) == resolve(base with the draft saved): the two `persona` documents byte for byte */
static bool draft_same(const char *what, const struct tkv *base, const struct tkv *env, const char *json)
{
	static struct omng_draft d2;
	char why[200] = "", t[240];
	bool ok = draft_doc(base, env, json, why, sizeof why);
	if (ok) {
		(void)omng_draft_parse(json, (u32)strlen(json), &d2, NULL, 0);
		ok = prof_doc(merged(base, &d2), env) && g_doc_len == g_ddoc_len && !memcmp(g_doc, g_ddoc, g_doc_len);
		if (!ok)
			SAY("  saved:  %.*s\n  draft:  %.*s\n", (int)g_doc_len, g_doc, (int)g_ddoc_len, g_ddoc);
	} else {
		SAY("  persona profile draft (%s): refused: %s\n", what, why);
	}
	snprintf(t, sizeof t, "persona profile draft: %s — the draft resolves to the document the same options SAVED resolve to", what);
	expect(ok, t);
	return ok;
}

static void t_persona_profile_draft(void)
{
	static const struct tkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	static const struct tkv fgw6[] = { ID("PTIN", "GR141IG"), 
					   { "gpon.onu.omcc_version", "160" }, { "gpon.onu.ont_version", "MYVERSION" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "unknown_class=4" }, END };
	static const struct tkv plain[] = { ID("ABCD", "MY-EQUIP"), END };
	static const char words_json[] = "{\"gpon.onu.omcc_version\":\"162\",\"gpon.u_t.policy\":\"\",\"gpon.u_t.answer\":"
					 "[\"84.set=0\",\"257.get.0=6\"]}";
	char why[200], vend[160], buf[512];
	const char *w[16];
	int nw;
	u32 ok = 0;
	ok += draft_same("an empty draft", fgw6, sn, "{}");
	ok += draft_same("a custom profile on a base by name, two answer rows, a traffic management option (its cell 256.4)", fgw6, sn,
			 "{\"gpon.onu.persona\":\"u_d\",\"gpon.u_d.base\":\"fgw6\",\"gpon.u_d.answer\":[\"84.set.65535=0\","
			 "\"65530.get=0\"],\"gpon.u_d.cell\":[\"256.4=2\"]}");
	ok += draft_same("two options unset (a list and a scalar)", fgw6, sn,
			 "{\"gpon.u_t.policy\":[],\"gpon.onu.omcc_version\":\"\"}");
	ok += draft_same("a value the profile refuses (it is named, as when saved)", fgw6, sn,
			 "{\"gpon.u_t.policy\":\"unsupported=banana\",\"gpon.u_t.class\":\"99999=absent 336=absent\"}");
	ok += draft_same("a list as one text, blanks around and between", fgw6, sn,
			 "{\"gpon.u_t.policy\":\"  unknown_class=4   cp_type_any=off \"}");
	ok += draft_same("a fact of the family set aside over a plain identity (W1334 §5.5: a family is no owner's option)", plain, sn,
			 "{\"gpon.onu.persona\":\"u_d\",\"gpon.u_d.fact\":[\"-family.refusals\"],"
			 "\"gpon.onu.uni_type\":\"veip\",\"gpon.onu.ip_hosts\":\"3\"}");
	ok += draft_same("the label values typed", plain, sn,
			 "{\"gpon.onu.vendor_id\":\"PTIN\",\"gpon.onu.equipment_id\":\"GR141IG\",\"gpon.onu.ont_version\":\"V1\\\\x20\"}");
	expect(ok == 7, "persona profile draft: every draft above resolves as saved");
	/* THE ANSWER (omcid_profile_draft_render): same / checks / the reload's plan / persona / suggest, against the base in force */
	{
		static struct omcid_cfg now;
		static struct omcid_opts now_o;
		static char ans[65536];
		struct omcid_rbjson j;
		struct jv doc, v;
		strbuf sb;
		bool good = prof_doc(fgw6, sn);
		omcid_cfg_copy(&now, &g_c);
		now_o = g_o;
		good = good && draft_doc(fgw6, sn, "{\"gpon.onu.persona\":\"u_t\",\"gpon.u_t.cell\":[\"256.4=2\"],"
					 "\"gpon.u_t.answer\":[\"65530.get=0\"],\"gpon.u_t.policy\":\"unknown_class=4 unsupported=banana\"}",
					 why, sizeof why);
		sb_init(&sb, ans, sizeof ans);
		sb_putc(&sb, '{');
		if (good)
			omcid_profile_draft_render(omcid_rbjson_init(&j, &sb, false), &now, &now_o, &g_dc, &g_do, &g_dr, NULL);
		sb_putc(&sb, '}');
		good = good && !sb.overflow && jv_strict(ans, (u32)sb.len, 16, true, &doc);
		expect(good && jv_get(doc, "ok", &v) && jv_is(v, 't') && jv_get(doc, "same", &v) && jv_is(v, 'f') &&
		       jv_get(doc, "persona.v", &v) && jv_get(doc, "suggest", &v) && jv_get(doc, "suggest_more", &v),
		       "persona profile draft: the answer — ok, not the same as in force, the version-2 document, the suggestions");
		expect(good && jv_get(doc, "checks", &v) && jv_count(v) == 5 && jv_get(doc, "checks.0.uci", &v) &&
		       strstr(ans, "{\"uci\":\"gpon.onu.persona\",\"item\":null,\"ok\":true,\"why\":null}") &&
		       strstr(ans, "{\"uci\":\"gpon.u_t.cell\",\"item\":\"256.4=2\",\"ok\":true,\"why\":null}") &&
		       strstr(ans, "{\"uci\":\"gpon.u_t.answer\",\"item\":\"65530.get=0\",\"ok\":true,\"why\":null}") &&
		       strstr(ans, "{\"uci\":\"gpon.u_t.policy\",\"item\":\"unknown_class=4\",\"ok\":true,\"why\":null}") &&
		       strstr(ans, "{\"uci\":\"gpon.u_t.policy\",\"item\":\"unsupported=banana\",\"ok\":false,\"why\":"
			      "\"gpon.u_t.policy: the row \\\"unsupported=banana\\\" is refused"),
		       "persona profile draft: checks — THE validator's verdict per option of the draft and per item of a list (the "
		       "refused answer rule named beside its taken sibling; the custom profile the draft makes exists; a scalar's item null)");
		expect(good && strstr(ans, "\"plan\":{\"reregister\":[\"cell\"],\"live\":[\"answer\"],\"refused\":["),
		       "persona profile draft: plan — the reload's own plan: the traffic management option (the custom profile's cell) "
		       "re-registers, the answer row applies at once");
		if (!good)
			SAY("  %.*s\n", (int)sb.len, ans);
		good = prof_doc(fgw6, sn) && draft_doc(fgw6, sn, "{}", why, sizeof why);
		sb_init(&sb, ans, sizeof ans);
		sb_putc(&sb, '{');
		if (good)
			omcid_profile_draft_render(omcid_rbjson_init(&j, &sb, false), &now, &now_o, &g_dc, &g_do, &g_dr, NULL);
		sb_putc(&sb, '}');
		expect(good && strstr(ans, "\"same\":true") && strstr(ans, "\"plan\":{\"reregister\":[],\"live\":[],\"refused\":[]}"),
		       "persona profile draft: an empty draft is the profile in force — same, and a plan with nothing to do");
	}
	/* a value longer than the field omcid reads it into would be CUT: refused, naming the option — never resolved */
	memset(vend, 'A', 120);
	vend[120] = 0;
	snprintf(buf, sizeof buf, "{\"gpon.onu.vendor_id\":\"%s\"}", vend);
	why[0] = 0;
	expect(!draft_doc(plain, sn, buf, why, sizeof why) && strstr(why, "gpon.onu.vendor_id") && strstr(why, "at most"),
	       "persona profile draft: a value longer than omcid's field is refused naming the option, never cut");
	/* THE draft reader's refusals: an option outside the identity, twice, a list for a scalar, too many items, a blank in an
	 * item, a control character, a number, no object */
	{
		static const char *const bad[][2] = {
			{ "{\"gpon.onu.nSerial\":\"PTIN0000A001\"}", "gpon.onu.nSerial is not an option of the identity" },
			{ "{\"gpon.onu.uvlan\":\"10\"}", "gpon.onu.uvlan is not an option of the identity" },
			{ "{\"gpon.onu.persona\":\"a\",\"gpon.onu.persona\":\"b\"}", "given twice" },
			{ "{\"gpon.onu.omcc_version\":[\"160\"]}", "takes one value, not a list" },
			{ "{\"gpon.u_t.policy\":[\"a=1\",\"b=1\",\"c=1\",\"d=1\",\"e=1\",\"f=1\",\"g=1\",\"h=1\",\"i=1\",\"j=1\",\"k=1\","
			  "\"l=1\",\"m=1\",\"n=1\",\"o=1\",\"p=1\",\"q=1\"]}", "at most 16 items" },
			{ "{\"gpon.u_t.answer\":[\"84.set =0\"]}", "empty or holds a blank" },
			/*@ (W1334 §5.6, part O3: r683's option is no option of the identity — the custom profile's lists are) */
			{ "{\"gpon.onu.persona_quirk\":[\"+unknown_class_4\"]}", "gpon.onu.persona_quirk is not an option of the identity" },
			{ "{\"gpon.onu.ont_version\":\"V1\\u0001\"}", "control character" },
			{ "{\"gpon.onu.omcc_version\":160}", "the value is a text" },
			{ "[1]", "not one JSON object" },
		};
		u32 good = 0;
		for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
			why[0] = 0;
			if (omng_draft_parse(bad[i][0], (u32)strlen(bad[i][0]), &g_dr, why, sizeof why) == -1 && strstr(why, bad[i][1]) &&
			    g_dr.n == 0)
				good++;
			else
				SAY("  persona profile draft: %s -> %s\n", bad[i][0], why);
		}
		expect(good == ARRAY_LEN(bad), "persona profile draft: the reader refuses an option outside the identity, one given twice, "
		       "a list for a scalar, a list over its maximum, a blank inside an item, a control character, a value that is no text");
	}
	expect(omng_draft_olt_keys() + omng_draft_profile_keys() <= OMNG_DRAFT_KEYS && omng_draft_olt_keys() >= 10u &&
	       omng_draft_profile_keys() == 8u,
	       "persona profile draft: every identity option of the registry fits one draft — the unit's and one custom profile's");
	/* the journal's words: a scalar, an unset option, a list item by item */
	nw = omng_draft_parse(words_json, (u32)strlen(words_json), &g_dr, why, sizeof why) == 0 ?
	     omng_draft_words(&g_dr, buf, sizeof buf, w, ARRAY_LEN(w)) : -1;
	expect(nw == 5 && str_eq(w[0], "uci:gpon.onu.omcc_version=162") && str_eq(w[1], "uci:gpon.u_t.policy=") &&
	       str_eq(w[2], "uci:gpon.u_t.answer=") && str_eq(w[3], "uci:gpon.u_t.answer+=84.set=0") &&
	       str_eq(w[4], "uci:gpon.u_t.answer+=257.get.0=6"),
	       "persona profile draft: the journal's words — a scalar set, an option unset, a list emptied then item by item");
}
OMCID_UTEST(t_persona_profile_draft);

/*@ ---------------------------------- W1334 §5.6 (part O5b): THE DRAFT'S ANSWER — `profile_resolve {set: DRAFT}` with a section */
/* the draft's answer (omcid_profile_draft_render) over the base table, against the base in force, with the MIB m; false = the
 * draft or its resolve refused (why) */
static char g_ans[OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX + 16384];
static u32 g_ans_len;
static bool draft_answer(const struct tkv *base, const struct tkv *env, const char *json, const struct mib *m, char *why, u32 cap)
{
	static struct omcid_cfg now;
	static struct omcid_opts now_o;
	struct omcid_rbjson j;
	strbuf sb;
	g_ans_len = 0;
	if (!prof_doc(base, env))
		return false;
	omcid_cfg_copy(&now, &g_c);
	now_o = g_o;
	if (!draft_doc(base, env, json, why, cap))
		return false;
	sb_init(&sb, g_ans, sizeof g_ans);
	sb_putc(&sb, '{');
	omcid_profile_draft_render(omcid_rbjson_init(&j, &sb, false), &now, &now_o, &g_dc, &g_do, &g_dr, m);
	sb_putc(&sb, '}');
	g_ans_len = (u32)sb.len;
	return !sb.overflow;
}

/* member path of document text t[0..n) as its bytes (false: absent) */
static bool span_of(const char *t, u32 n, const char *path, struct jv *v)
{
	struct jv doc;
	return jv_strict(t, n, 32, true, &doc) && jv_get(doc, path, v);
}

static bool span_eq(struct jv a, struct jv b)
{
	return a.n == b.n && !memcmp(a.p, b.p, a.n);
}

static bool span_has(struct jv a, const char *needle)
{
	size_t l = strlen(needle);
	for (u32 i = 0; a.p && i + l <= a.n; i++)
		if (!memcmp(a.p + i, needle, l))
			return true;
	return false;
}

/* the checks[] row i of the last answer: "uci|item|ok|why-prefix" */
static const char *chk_row_text(u32 i)
{
	static char out[400];
	char path[32], uci[64] = "", item[200] = "", wh[200] = "";
	struct jv v, b;
	bool ok = false;
	snprintf(path, sizeof path, "checks.%u", (unsigned)i);
	if (!span_of(g_ans, g_ans_len, path, &v))
		return "";
	(void)jv_get_str(v, "uci", uci, sizeof uci);
	if (!jv_get_str(v, "item", item, sizeof item))
		snprintf(item, sizeof item, "-");
	(void)(jv_get(v, "ok", &b) && jv_bool(b, &ok));
	(void)jv_get_str(v, "why", wh, sizeof wh);
	snprintf(out, sizeof out, "%s|%s|%s|%s", uci, item, ok ? "ok" : "no", wh);
	return out;
}

static void t_persona_profile_draft_answer(void)
{
	static const struct tkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	static const struct tkv fgw6[] = { ID("PTIN", "GR141IG"), { "gpon.onu.omcc_version", "160" }, { "gpon.onu.persona", "u_t" },
					   { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "unknown_class=4" }, END };
	static const struct tkv saved_t[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					      { "gpon.u_t.label", "Mine" }, { "gpon.u_t.base", "generic" },
					      { "gpon.u_t.cell", "256.4=2" }, END };
	static const struct tkv other_kind[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "u_k" }, { "gpon.u_k", "onu" },
						 { "gpon.u_k.base", "generic" }, END };
	static const struct tkv nopersona[] = { ID("PTIN", "GR141IG"), END };
	static const char draft1[] = "{\"gpon.onu.persona\":\"u_d\",\"gpon.u_d.base\":\"fgw6\",\"gpon.u_d.label\":\"Draft\","
				     "\"gpon.u_d.cell\":[\"256.4=2\"],\"gpon.u_d.policy\":[\"unknown_class=4\"],"
				     "\"gpon.onu.ont_version\":\"V2\"}";
	static struct omng_draft d1;
	static struct mib m;
	static char saved_doc[OMNG_PERSONA_DOC_MAX + 1024], saved_own[OMNG_OWNER_DOC_MAX + 1024];
	struct omcid_doc_state st = { .loaded = 1, .mes = 1 };
	const struct omcid_doc_env e = { 1, 10, 10, NULL, NULL, NULL, NULL };
	struct jv ac, sc, ap, sp, ao, so, x;
	char why[300] = "";
	u32 cls = 0, nrows = 0;
	bool good;
	strbuf sb;
	/* (1) THE ROW'S PROOF: the draft's cells[] == the status's once the same options are SAVED — the answer's `persona` and
	 * `owner` against persona.json's and owner.json's renders (omcid_doc_render) of the saved table, with one MIB the OLT has
	 * set up: an ME of a class the draft's model lists (persona.not_delivered reads the MIB: the answer is given the same) */
	mib_init(&m);
	good = prof_doc(merged(fgw6, (omng_draft_parse(draft1, (u32)strlen(draft1), &d1, NULL, 0), &d1)), sn);
	{
		const struct omcid_profile *p = &g_c.prof;
		int l = omcid_prof_role(p, OMCID_PK_MODEL);
		const struct omcid_persona *q = l >= 0 ? omcid_prof_layer(p, (u32)l) : NULL;
		enum omci_result r;
		/* (the first class the model lists that this MIB holds an ME of — mib_init's default instances — or registers) */
		for (u32 i = 0; good && q && p->base && p->base->mib && !cls && i < q->nclasses; i++)
			if (q->classes[i].cls.attrs && omcid_prof_in(p, OMCID_PF_CLASSES, (u32)l, q->classes[i].evidence) &&
			    (mib_me_next(&m, q->classes[i].cls.class_id, NULL) || mib_me_create(&m, q->classes[i].cls.class_id, 1, &r)))
				cls = q->classes[i].cls.class_id;
		for (u32 i = 0; good && !cls && p->base && p->base->mib && omcid_prof_model_on(p, OMCID_PF_SINK) && i < p->base->nsink; i++)
			if (mib_me_next(&m, p->base->sink[i], NULL) || mib_me_create(&m, p->base->sink[i], 1, &r))
				cls = p->base->sink[i];
		if (!cls)
			SAY("  persona profile draft answer: model layer %d, %u classes, %u sinks, base mib %d\n", l,
			    q ? (unsigned)q->nclasses : 0u, p->base ? (unsigned)p->base->nsink : 0u, p->base && p->base->mib);
		good = good && cls;
	}
	st.mib = &m;
	sb_init(&sb, saved_doc, sizeof saved_doc);
	if (good)
		omcid_doc_render(&sb, OMCID_DOC_PERSONA, &g_c, &g_o, &st, &e);
	good = good && !sb.overflow && span_of(saved_doc, (u32)sb.len, "persona.cells", &sc) && span_of(saved_doc, (u32)sb.len,
		"persona", &sp);
	{
		strbuf ob;
		sb_init(&ob, saved_own, sizeof saved_own);
		if (good)
			omcid_doc_render(&ob, OMCID_DOC_OWNER, &g_c, &g_o, &st, &e);
		good = good && !ob.overflow && span_of(saved_own, (u32)ob.len, "owner", &so);
	}
	good = good && draft_answer(fgw6, sn, draft1, &m, why, sizeof why) && span_of(g_ans, g_ans_len, "persona.cells", &ac) &&
	       span_of(g_ans, g_ans_len, "persona", &ap) && span_of(g_ans, g_ans_len, "owner", &ao);
	nrows = good ? jv_count(ac) : 0u;
	expect(good && nrows > 30u && span_eq(ac, sc),
	       "persona profile draft answer: its persona.cells[] == persona.json's once the same options are saved (one case: a "
	       "custom profile on a shipped model, a cell, a policy item, a label and a unit value)");
	expect(good && span_eq(ap, sp) && span_eq(ao, so),
	       "persona profile draft answer: its whole persona and owner members == persona.json's and owner.json's, saved");
	if (good && (!span_eq(ac, sc) || !span_eq(ap, sp) || !span_eq(ao, so)))
		SAY("  draft:  %.*s\n  saved:  %.*s\n", (int)g_ans_len, g_ans, (int)sb.len, saved_doc);
	if (!good)
		SAY("  persona profile draft answer (1): cls %u, why %s\n", (unsigned)cls, why);
	/* ... its controls: the input moved (the draft's cells differ from the base in force's), the MIB reached the answer
	 * (not_delivered names the class set up, and a render without the MIB does not) */
	{
		struct jv bc;
		char cs[16];
		bool base_ok = prof_doc(fgw6, sn) && jv_get(g_p, "cells", &bc);
		snprintf(cs, sizeof cs, "\"class\":%u", (unsigned)cls);
		expect(good && base_ok && !span_eq(ac, bc) && span_of(g_ans, g_ans_len, "persona.not_delivered", &x) &&
		       span_has(x, cs) && jv_get(g_p, "not_delivered", &x) && !span_has(x, cs),
		       "persona profile draft answer: the controls — the draft moved cells[] from the base in force, and the MIB reached "
		       "persona.not_delivered (absent from a render without it)");
	}
	/* (2) a key of ANOTHER section refused, named (the draft's own gpon.onu.persona, else the saved one's): no answer */
	why[0] = 0;
	expect(!draft_answer(fgw6, sn, "{\"gpon.u_x.cell\":[\"256.4=2\"]}", &m, why, sizeof why) && strstr(why, "gpon.u_x.cell") &&
	       strstr(why, "(u_t)") && strstr(why, "not u_x"),
	       "persona profile draft answer: a key of another section than the saved gpon.onu.persona's is refused, named");
	why[0] = 0;
	expect(!draft_answer(fgw6, sn, "{\"gpon.onu.persona\":\"auto\",\"gpon.u_t.cell\":[\"256.4=2\"]}", &m, why, sizeof why) &&
	       strstr(why, "gpon.u_t.cell") && strstr(why, "(auto)"),
	       "persona profile draft answer: the draft's own gpon.onu.persona decides — the saved section is then another one");
	why[0] = 0;
	expect(!draft_answer(nopersona, sn, "{\"gpon.u_x.cell\":[\"256.4=2\"]}", &m, why, sizeof why) && strstr(why, "(none)"),
	       "persona profile draft answer: no gpon.onu.persona saved or drafted — a section's key is refused, named");
	why[0] = 0;
	expect(draft_answer(fgw6, sn, "{\"gpon.onu.persona\":\"u_x\",\"gpon.u_x.cell\":[\"256.4=2\"]}", &m, why, sizeof why) &&
	       draft_answer(fgw6, sn, "{\"gpon.u_t.cell\":[\"256.4=2\"]}", &m, why, sizeof why),
	       "persona profile draft answer: the section the draft's own (else the saved) gpon.onu.persona names is taken");
	/* (3) laid over the SAVED section as a Save lays it: "" unsets its scalars (base, label) and a list; a saved section of
	 * another kind keeps its kind (no custom profile, as saved) */
	{
		u32 n0 = 0;
		bool moved;
		static char d0[OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX];
		if (prof_doc(saved_t, sn)) {
			n0 = g_doc_len;
			memcpy(d0, g_doc, g_doc_len);
		}
		moved = draft_same("a saved section's base, label and cell unset (\"\" and [])", saved_t, sn,
				   "{\"gpon.u_t.base\":\"\",\"gpon.u_t.label\":\"\",\"gpon.u_t.cell\":[]}") &&
			(g_ddoc_len != n0 || memcmp(g_ddoc, d0, n0));
		expect(moved, "persona profile draft answer: \"\" / [] unset a saved section's options (the document moved from the "
		       "saved one's)");
		draft_same("a saved section of another kind: its kind kept (no custom profile, as saved)", other_kind, sn,
			   "{\"gpon.u_k.cell\":[\"256.4=2\"]}");
		expect(g_dc.prof.base_why == OMCID_BB_SECTION && !g_dc.prof.profile,
		       "persona profile draft answer: a draft over a saved section of another kind resolves as saved — no custom profile");
	}
	/* (4) checks[] item by item: a list's items each judged (the later of two naming one NAME refused), a custom profile's base
	 * naming a shipped device taken (the daemon's validator knows its library) */
	good = draft_answer(fgw6, sn, "{\"gpon.u_t.policy\":\"dying_gasp=on dying_gasp=off\",\"gpon.u_t.base\":\"fgw6\"}", &m,
			    why, sizeof why);
	expect(good && str_eq(chk_row_text(0), "gpon.u_t.policy|dying_gasp=on|ok|") &&
	       str_eq(chk_row_text(1), "gpon.u_t.policy|dying_gasp=off|no|gpon.u_t.policy: dying_gasp is named twice (at most once in "
		      "a list)") &&
	       str_eq(chk_row_text(2), "gpon.u_t.base|-|ok|") && !chk_row_text(3)[0],
	       "persona profile draft answer: checks[] — a list item by item (the later of two naming one row refused, named), a "
	       "custom profile's base naming a shipped model taken");
	if (!good || !chk_row_text(2)[0])
		SAY("  %.*s\n", (int)g_ans_len, g_ans);
	mib_free(&m);
}
OMCID_UTEST(t_persona_profile_draft_answer);

/*@ ------------------------------------------------------------------- W1230: THE SUGGESTED ANSWERS (the builder's "From this line") */
static void ask(u16 cls, u8 action, u16 inst, u8 result, u8 own, bool served)
{
	struct omcid_asked_obs o;
	memset(&o, 0, sizeof o);
	o.cls = cls;
	o.action = action;
	o.inst = inst;
	o.result = result;
	o.own = own;
	o.served = served;
	o.cause = OMCID_RES_NONE;
	omcid_asked_note(&o);
}

static char g_sdoc[16384];
static struct jv g_sug;
/* the suggestions of the profile the table resolves to (g_c, prof_doc's) */
static u32 suggest_of(const struct tkv *uci, const struct tkv *env)
{
	struct omcid_rbjson j;
	strbuf sb;
	struct jv doc;
	g_sug = (struct jv){ NULL, 0 };
	if (!prof_doc(uci, env))
		return 0xffffffffu;
	sb_init(&sb, g_sdoc, sizeof g_sdoc);
	sb_putc(&sb, '{');
	omcid_profile_suggest_render(omcid_rbjson_init(&j, &sb, false), &g_c.prof);
	sb_putc(&sb, '}');
	if (sb.overflow || !jv_strict(g_sdoc, (u32)sb.len, 8, true, &doc) || !jv_get(doc, "suggest", &g_sug) || !jv_is(g_sug, '['))
		return 0xffffffffu;
	return jv_count(g_sug);
}
/* member m of the suggestion whose row is `row` ("" = no such suggestion; "null" = null) */
static const char *sug(const char *row, const char *m)
{
	static char out[4][96];
	static u32 at;
	char *o = out[at++ % 4u];
	struct jit it;
	struct jv x, v;
	o[0] = 0;
	if (!g_sug.n || !jit_start(g_sug, &it))
		return o;
	while (jit_next(&it, NULL, &x)) {
		char r[40];
		if (!jv_get_str(x, "row", r, sizeof r) || !str_eq(r, row))
			continue;
		if (!jv_get(x, m, &v))
			return o;
		if (jv_is(v, '"'))
			(void)jv_str(v, o, 96);
		else
			snprintf(o, 96, "%.*s", (int)(v.n < 95u ? v.n : 95u), v.p);
		return o;
	}
	return o;
}

static void t_persona_profile_suggest(void)
{
	static const struct tkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	/* the GR241 by name, its fixed answers SET ASIDE: the library states 84.set.65535=0 for it, not in force */
	static const struct tkv aside[] = { ID("PTIN", "GR241AG"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "gr241" }, { "gpon.u_t.fact", "-model.fixed_answers" }, END };
	/* ... in force (chosen by name: the pick is the consent) and an owner's row answering ME 65530's Get */
	static const struct tkv inforce[] = { ID("PTIN", "GR241AG"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "gr241" }, { "gpon.u_t.answer", "65530.get=0" }, END };
	u32 n;
	char first[40] = "";
	omcid_asked_reset();
	ask(84, OMCI_ACT_SET, 65535, OMCI_MR_PARAM_ERR, OMCI_MR_PARAM_ERR, false);      /* refused; the library has an answer */
	ask(65530, OMCI_ACT_GET, 0, OMCI_MR_UNKNOWN_ME, OMCI_MR_UNKNOWN_ME, false);     /* refused; nothing in the library */
	ask(2, OMCI_ACT_MIB_RESET, 0, OMCI_MR_OK, OMCI_MR_OK, false);                   /* ... and the OLT reset the MIB after it */
	ask(65400, OMCI_ACT_SET, 1, OMCI_MR_OK, OMCI_MR_UNKNOWN_ME, true);              /* kept: the module's own path said 4 */
	ask(65401, OMCI_ACT_GET, 2, OMCI_MR_OK, OMCI_MR_OK, true);                      /* kept, and nothing to offer */
	ask(256, OMCI_ACT_GET, 0, OMCI_MR_OK, OMCI_MR_OK, false);                       /* carried out */
	ask(84, OMCI_ACT_SET, 65535, OMCI_MR_PARAM_ERR, OMCI_MR_PARAM_ERR, false);      /* again: one row, n 2 (asked more often
											 * than 65530, which the OLT reset after) */
	n = suggest_of(aside, sn);
	if (g_sug.n) {
		struct jit it;
		struct jv x;
		if (jit_start(g_sug, &it) && jit_next(&it, NULL, &x))
			(void)jv_get_str(x, "row", first, sizeof first);
	}
	expect(n == 3 && str_eq(first, "65530.get.0=0"),
	       "persona profile suggest: three requests to answer — the one the OLT reset the MIB after first; nothing for a request "
	       "carried out, or kept with no refusal behind it");
	expect(str_eq(sug("65530.get.0=0", "answer"), "refused") && str_eq(sug("65530.get.0=0", "evidence"), "null") &&
	       str_eq(sug("65530.get.0=0", "source"), "null") && str_eq(sug("65530.get.0=0", "n"), "1") &&
	       str_eq(sug("84.set.65535=0", "n"), "2") &&
	       str_eq(sug("65530.get.0=0", "reset"), "1") && str_eq(sug("65530.get.0=0", "inst"), "0"),
	       "persona profile suggest: a refusal with no evidence is offered as done (0), its evidence null, how often and the OLT's "
	       "reaction counted");
	expect(str_eq(sug("84.set.65535=0", "evidence"), "provisional") && str_eq(sug("84.set.65535=0", "source"), "model") &&
	       sug("84.set.65535=0", "not_in_force")[0] && !str_eq(sug("84.set.65535=0", "not_in_force"), "null"),
	       "persona profile suggest: the library's own answer, set aside, is offered with its evidence and why it is not in force");
	expect(str_eq(sug("65400.set.1=4", "answer"), "kept") && str_eq(sug("65400.set.1=4", "evidence"), "null"),
	       "persona profile suggest: a request kept without effect is offered as the refusal the module's own path gave");
	n = suggest_of(inforce, sn);
	expect(n == 1 && sug("84.set.65535=0", "row")[0] == 0 && sug("65530.get.0=0", "row")[0] == 0 &&
	       str_eq(sug("65400.set.1=4", "row"), "65400.set.1=4"),
	       "persona profile suggest: nothing for a request the stock ONT's fact in force answers, or an owner's row answers");
	/* a refusal the stock ONT documents, in force (the Huawei stack's refusal of ME 350's Create, an HWTC serial): the module
	 * refuses as the stock ONT does — nothing offered; that refusal set aside: offered with the stack's evidence */
	{
		static const struct tkv hw[] = { { "nSerial", "HWTC0000B002" }, END };
		static const struct tkv hw_on[] = { ID("HWTC", "HG8010H"), END };
		static const struct tkv hw_aside[] = { ID("HWTC", "HG8010H"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "-family.refusals" }, END };
		omcid_asked_reset();
		ask(350, OMCI_ACT_CREATE, 1, OMCI_MR_NOT_SUPPORTED, OMCI_MR_NOT_SUPPORTED, false);
		n = suggest_of(hw_on, hw);
		expect(n == 0, "persona profile suggest: nothing for a refusal the stock ONT documents and the module applies (it "
		       "refuses too)");
		n = suggest_of(hw_aside, hw);
		expect(n == 1 && str_eq(sug("350.create.1=2", "evidence"), "maker") && str_eq(sug("350.create.1=2", "source"), "family"),
		       "persona profile suggest: that refusal set aside is offered as the stock ONT's own answer, with the stack's evidence");
	}
	omcid_asked_reset();
	n = suggest_of(aside, sn);
	expect(n == 0, "persona profile suggest: an empty ledger offers nothing");
}
OMCID_UTEST(t_persona_profile_suggest);
