/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_rows.c — A MODEL'S OWN INSTANCES (W1334 §5.3 3b; §5.8 part M1b): THE loader reads a model's compiled rows
 * (omcid_library.h THE COMPILED ROWS) for the persona in force alone, holds them with its attached copy and frees them with
 * it; the resolver judges the kind `instances` as every kind of its one table (omcid_profile.c UNIT); the status shows
 * persona.base.instances; the MIB built from them (part M2: t_persona_inst_build, _companion, _driven, _text_shared) and the
 * companions a `parent` row makes (part M3a: t_persona_inst_parent; hidden with their parent instance, part M29:
 * t_persona_inst_parent_hidden) and the module's own (part M3b: t_persona_inst_module;
 * part M6: laid at the accessor, the make side walked — t_persona_inst_module_accessor; the loader's text bound: t_persona_inst_
 * text_bound; part M7: an escaped character's one reading, t_persona_inst_text_escape; the text rule, t_persona_inst_text_rule),
 * the class's initial image laid (part M4b: t_persona_image), a restatement on the layout it names (part M4f:
 * t_persona_layout), a restatement whose list was not whole leaving omcid's not-read attributes standing (part M20:
 * t_persona_inst_not_read; on a mode-dependent document, a not-read writable table carried out: t_persona_inst_not_read_309).
 * On the SYNTHETIC library —
 * src/presets/test/compiled/, what src/presets/lib_dist.py compiles src/presets/test/lib_rows/ to (`make test-library`
 * --check's it): ten models, six with rows (synth_rows: an AUTOMATIC device on a two-mode table document, model and
 * provisional rows; synth_rows_cfg2; synth_vnd: no table document, values_not_decoded; synth_file_rows: a text beside rows;
 * synth_rows_nk: rows and no text, its own modes a / b, mode b's MIB stated NOT KNOWN — W1416; synth_hand: rows of a class the
 * model itself defines, its own class entry — part M11: t_persona_inst_hand) and four without (synth_text:
 * a text; synth_text_cfg: a text stating configuration + builds and mode b not known — W1416; synth_nd: nothing known;
 * synth_nd_tab: its mib not decoded beside a table document of its own build, synth_tables_nd — part M4e). Every
 * check is named "persona instances …" (test/cli_mutants.py IN):
 *   form       every member of each compiled document read back EQUAL to it: the parsed rows written in the compiler's own
 *              form, byte for byte, its SHA-256 the document's — and the known answers of what a row NAMES (a stated zero, two
 *              ids naming two attributes)
 *   refusals   each refusal of the document by its own words, the refused document planted; the model then not in force
 *   alone      a library load reads no model's rows; the model in force reads its own once; what they hold; freed when the
 *              persona changes
 *   kind       held on an automatic device while provisional, in force by name, by the owner's switch (+device.instances),
 *              set aside by it (-device.instances); persona.base.instances; facts[]; a model without rows says so
 *   not known  (W1334 §5.8 part M1c, W1416) THE loader takes `mib_not_known` beside rows and no text, and beside a text that
 *              states configuration + builds: in the mode stated not known what names no mode is the MIB, a row of the other
 *              mode is not, persona.mode.mib_known false — true in the mode the model knows
 * t_persona_life_rows: the daemon's sequence (the running profile's hold, a persona change, the sweep) with a rows model in
 * force and then dropped — under ASan no freed memory is read and the rows are gone. */
#include "omcid_test.h"
#include "omcid_config.h"
#include "omcid_sec.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_profile.h"
#include "omcid_rbjson.h"
#include "omcid_olt.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin: the OLT's requests */
#include "omcid_oltreq.h"   /* a companion not made is said (its hook read) */ /*@ W1334 part M3a */
#include "omcid_present.h"  /*@ W1441 BR: the OEM's LCT 83, a SHOWN entry */
#include "omcid_equip.h"    /* the OMCC store (omcid_omcc_version_set), the PSM request ME 336 drives */ /*@ W1334 part M4f */
#include "omcid_misc.h"    /* the misc group's get-hook site (omcid_misc_read_hook) */ /*@ W1334 part M7 (b) */
#include "omng_status.h"   /* the export's JSON writer (omng_json_str), its escapes read back by the loader */ /*@ W1334 part M7 (a0) */
#include "omcid_validate.h"   /* the validate records registered (omcid_vd_class) */ /*@ W1334 part M4f */
#include "omcid_cli.h"        /* the module's own create and set (omcid_core_create / _attr_set) */ /*@ W1334 part M18 */
#include "omcid_place.h"      /* the management port's row (omcid_place_row_untag) */ /*@ W1334 part M18 */
#include "omcid_overlay.h"    /* the VLAN group's rows (omcid_ev_row_find) */ /*@ W1334 part M18 */
#include "omcid_asked.h"      /* what an OLT write on the class is recorded as (omcid_asked_classify) */ /*@ W1334 part M18 */
#include "omcid_mcast.h"      /*@ W1334 part M20's fix: the multicast operations profile's rows (omci_mcast_mop) */
#include "json/json.h"
#include "sha256/sha256.h"
#include "str/str.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
static bool poisoned(const void *p) { return p && __asan_address_is_poisoned(p); }
#define ASAN_ON true    /* (freed memory is poisoned: a freed copy is SEEN freed) */
#else
static bool poisoned(const void *p) { (void)p; return false; }
#define ASAN_ON false   /* (off the host the freed-memory checks cannot see and say nothing) */
#endif

#define SYN_DIR  "src/presets/test/compiled/"
#define SYN_TMPL "src/presets/test/lib_rows/persona/"

/* ---- the synthetic library, through THE loader: the disk, or a planted document at its path ---- */
static const char *g_pl_path, *g_pl_text;
static const char *g_pl2_path, *g_pl2_text;   /* a second planted document (a table and a rows document) */ /*@ W1334 part M4b */
static const char *g_pl3_path, *g_pl3_text;   /* a third (a table, the index and a rows document) */ /*@ W1334 part M22 */
static long g_pl_ret;            /* != 0: the reader's answer at g_pl_path (-ENOENT, -EFBIG) */
/*@ W1440 S1: the reader serves the library with synth_rows and synth_slot BY NAME ONLY (omcid_test_syn_by_name) unless g_auto —
 * set by kdoc for a configuration that names the test's own key T_AUTO (an identity build: the compiled library's automatic
 * pair, the debt shape) */
static bool g_auto;
#define T_AUTO { "test.automatic", "1" }
static u32 g_reads;              /* the rows documents read */
/* an INSTALLED copy — one local profile file NX_DIR <g_nx_name>.json (an export laid out as the installer
 * writes it), read by the loader beside the library while g_nx_name is set */ /*@ W1334 part O6c */
#define NX_DIR "NXLOCAL/"
static char g_nx_json[OMCID_LIB_LOCAL_TEXT_MAX], g_nx_name[40];
static long s_read_raw(void *user, const char *path, char *buf, u32 cap);
static long s_read(void *user, const char *path, char *buf, u32 cap)
{
	long n = s_read_raw(user, path, buf, cap);
	if (n > 0 && !g_auto && str_eq(path, SYN_DIR "personas.json")) {
		(void)omcid_test_syn_by_name(buf, cap);   /* (a planted text that lost an entry is served as planted) */
		return (long)strlen(buf);
	}
	return n;
}
static long s_read_raw(void *user, const char *path, char *buf, u32 cap)
{
	if (strstr(path, "/mib_rows/"))
		g_reads++;
	if (g_nx_name[0] && !strncmp(path, NX_DIR, sizeof NX_DIR - 1)) {
		size_t n = strlen(g_nx_json);
		if (strncmp(path + sizeof NX_DIR - 1, g_nx_name, strlen(g_nx_name)) ||
		    !str_eq(path + sizeof NX_DIR - 1 + strlen(g_nx_name), ".json"))
			return -ENOENT;
		if (n >= cap)
			return -EFBIG;
		memcpy(buf, g_nx_json, n + 1);
		return (long)n;
	}
	if (g_pl_path && str_eq(path, g_pl_path)) {
		size_t n;
		if (g_pl_ret)
			return g_pl_ret;
		n = strlen(g_pl_text);
		if (n >= cap)
			return -EFBIG;
		memcpy(buf, g_pl_text, n + 1);
		return (long)n;
	}
	if (g_pl2_path && str_eq(path, g_pl2_path)) {
		size_t n = strlen(g_pl2_text);
		if (n >= cap)
			return -EFBIG;
		memcpy(buf, g_pl2_text, n + 1);
		return (long)n;
	}
	if (g_pl3_path && str_eq(path, g_pl3_path)) {
		size_t n = strlen(g_pl3_text);
		if (n >= cap)
			return -EFBIG;
		memcpy(buf, g_pl3_text, n + 1);
		return (long)n;
	}
	return omcid_test_lib_read(user, path, buf, cap);
}

static long nx_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, NX_DIR))
		return -ENOENT;
	n = snprintf(names, cap, "%s.json", g_nx_name);
	if (n < 0 || (u32)n + 1u > cap)
		return -EFBIG;
	return (long)n + 1;
}

static const struct omcid_library *syn(void)
{
	return omcid_library_refresh(SYN_DIR "personas.json", SYN_TMPL, g_nx_name[0] ? NX_DIR : NULL, s_read,
				     g_nx_name[0] ? nx_list : NULL, NULL);
}

static const struct omcid_persona *syn_dev(const struct omcid_library *l, const char *name)
{
	for (u32 i = 0; l && i < l->ndev; i++)
		if (str_eq(l->p[i].name, name))
			return &l->p[i];
	return NULL;
}

/* the tests' library current again, no running profile, every other library and copy freed (the daemon's sweep) */
static void syn_end(void)
{
	g_pl_path = g_pl_text = NULL;
	g_pl2_path = g_pl2_text = NULL;
	g_pl3_path = g_pl3_text = NULL;
	g_pl_ret = 0;
	g_nx_name[0] = 0;
	g_auto = false;
	omcid_test_persona_set(NULL);
	omcid_test_lib_sweep();
}

/* ---- the parsed rows written back in the compiler's own form (lib_dist.py rows_compile, json.dumps compact) ---- */
static void j_str(strbuf *sb, const char *s, u32 n)
{
	sb_putc(sb, '"');
	for (u32 i = 0; i < n; i++) {
		u8 ch = (u8)s[i];
		if (ch == '"' || ch == '\\')
			sb_printf(sb, "\\%c", ch);
		else if (ch == '\n')
			sb_puts(sb, "\\n");
		else if (ch < 0x20)
			sb_printf(sb, "\\u%04x", ch);
		else
			sb_putc(sb, (char)ch);
	}
	sb_putc(sb, '"');
}

static void j_attrs(strbuf *sb, const char *key, u16 mask)
{
	bool first = true;
	if (key)
		sb_printf(sb, ",\"%s\":", key);
	sb_putc(sb, '[');
	for (u8 n = 1; n <= 16; n++)
		if (mask & omci_attr_bit(n)) {
			sb_printf(sb, "%s%u", first ? "" : ",", (unsigned)n);
			first = false;
		}
	sb_putc(sb, ']');
}

static void j_modes(strbuf *sb, const char *key, const struct omcid_persona *p, u8 bits)
{
	bool first = true;
	sb_printf(sb, ",\"%s\":[", key);
	for (u8 k = 0; k < p->nmodes; k++)
		if (bits & (1u << k)) {
			sb_printf(sb, "%s\"%s\"", first ? "" : ",", p->modes[k].name);
			first = false;
		}
	sb_putc(sb, ']');
}

static void j_ids(strbuf *sb, const char *key, const u16 *a, u32 n)
{
	sb_printf(sb, ",\"%s\":[", key);
	for (u32 i = 0; i < n; i++)
		sb_printf(sb, "%s%u", i ? "," : "", (unsigned)a[i]);
	sb_putc(sb, ']');
}

/*@ a row's values per id in the compiler's form (W1441 CR: the common ones once, then per id the others) */
static void j_idv(strbuf *sb, const char *mc, const char *mv, const struct omcid_inst_idval *idv, u16 nidv,
		  const struct omcid_inst_val *icv, u16 nicv)
{
	u16 cm = 0;
	bool nov = true;
	if (!nidv)
		return;
	if (nicv) {
		sb_printf(sb, ",\"%s\":{", mc);
		for (u16 v = 0; v < nicv; v++) {
			cm |= omci_attr_bit(icv[v].attr);
			sb_printf(sb, "%s\"%u\":\"", v ? "," : "", (unsigned)icv[v].attr);
			for (u8 b = 0; b < icv[v].len; b++)
				sb_printf(sb, "%02x", icv[v].bytes[b]);
			sb_putc(sb, '"');
		}
		sb_putc(sb, '}');
	}
	for (u16 k = 0; k < nidv; k++) {
		bool one = false;
		for (u16 v = 0; v < idv[k].nvals; v++) {
			if (cm & omci_attr_bit(idv[k].vals[v].attr))
				continue;
			if (!one) {
				if (nov)
					sb_printf(sb, ",\"%s\":{", mv);
				sb_printf(sb, "%s\"%u\":{", nov ? "" : ",", (unsigned)idv[k].id);
			}
			sb_printf(sb, "%s\"%u\":\"", one ? "," : "", (unsigned)idv[k].vals[v].attr);
			for (u8 b = 0; b < idv[k].vals[v].len; b++)
				sb_printf(sb, "%02x", idv[k].vals[v].bytes[b]);
			sb_putc(sb, '"');
			one = true;
			nov = false;
		}
		if (one)
			sb_putc(sb, '}');
	}
	if (!nov)
		sb_putc(sb, '}');
}

static void inst_doc(strbuf *sb, const struct omcid_persona *p)
{
	static const char *const EV[2] = { "model", "provisional" };
	const struct omcid_inst *in = p->inst;
	bool first = true;
	sb_printf(sb, "{\"format\":\"model-instances-1\",\"id\":\"%s\",\"texts\":{", p->model_id);
	for (u32 e = 0; e < 2u; e++)
		if (in->text[e]) {
			sb_printf(sb, "%s\"%s\":", first ? "" : ",", EV[e]);
			j_str(sb, in->text[e], in->text_len[e]);
			first = false;
		}
	sb_puts(sb, "},\"instances\":{\"rows\":[");
	for (u32 i = 0; i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		sb_printf(sb, "%s{\"class\":%u,\"evidence\":\"%s\"", i ? "," : "", (unsigned)r->cls,
			  r->evidence == OMCID_PEV_PROVISIONAL ? "provisional" : "model");
		if (r->parent) {
			sb_puts(sb, ",\"parents\":[");
			for (u16 k = 0; k < r->nparents; k++) {
				sb_printf(sb, "%s{\"class\":%u", k ? "," : "", (unsigned)r->parents[k].cls);
				if (r->parents[k].nexcept)
					j_ids(sb, "except_ids", r->parents[k].except, r->parents[k].nexcept);
				sb_putc(sb, '}');
			}
			sb_putc(sb, ']');
		} else {
			j_ids(sb, "ids", r->ids, r->nids);
		}
		if (r->modes)
			j_modes(sb, "modes", p, r->modes);
		if (r->nvals) {
			sb_puts(sb, ",\"values\":{");
			for (u16 k = 0; k < r->nvals; k++) {
				sb_printf(sb, "%s\"%u\":\"", k ? "," : "", (unsigned)r->vals[k].attr);
				for (u8 b = 0; b < r->vals[k].len; b++)
					sb_printf(sb, "%02x", r->vals[k].bytes[b]);
				sb_putc(sb, '"');
			}
			sb_putc(sb, '}');
		}
		if (r->named)
			j_attrs(sb, "named", r->named);
		if (r->unit)
			j_attrs(sb, "unit", r->unit);   /*@ (W1334 part M10) */
		if (r->nbyid) {
			sb_puts(sb, ",\"named_by_id\":{");
			for (u16 k = 0; k < r->nbyid; k++) {
				sb_printf(sb, "%s\"%u\":", k ? "," : "", (unsigned)r->byid[k].id);
				j_attrs(sb, NULL, r->byid[k].named);
			}
			sb_putc(sb, '}');
		}
		if (r->not_uploaded)
			sb_puts(sb, ",\"not_uploaded\":true");
		if (r->nu_modes)
			j_modes(sb, "not_uploaded_in", p, r->nu_modes);
		/*@ (W1440 S3: an ids-alone list row's values per id; W1441 CR: the common ones once, id_common; W1443 SV: its Get values) */
		j_idv(sb, "id_common", "id_values", r->idv, r->nidv, r->icv, r->nicv);
		j_idv(sb, "id_get_common", "id_get_values", r->gdv, r->ngdv, r->gcv, r->ngcv);
		if (r->gown)
			j_attrs(sb, "get_own", r->gown);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	if (in->nnot_created)
		j_ids(sb, "not_created", in->not_created, in->nnot_created);
	if (in->nnot_decoded)
		j_ids(sb, "not_decoded", in->not_decoded, in->nnot_decoded);
	if (in->nids_alone)
		j_ids(sb, "ids_alone", in->ids_alone, in->nids_alone);   /*@ (W1334 part M9) */
	if (in->value_unknown)
		sb_printf(sb, ",\"value_unknown\":%u", (unsigned)in->value_unknown);   /*@ (W1440 S3J) */
	if (in->words) {
		sb_puts(sb, ",\"values_not_decoded\":");
		j_str(sb, in->words, (u32)strlen(in->words));
	}
	if (in->beside_text)
		sb_puts(sb, ",\"beside_text\":true");   /*@ (W1431 §1.2, part M27) */
	sb_putc(sb, '}');
	if (in->nplans) {   /*@ (W1440 part S2: the upload plans, each record packed back as the compiler packs it) */
		sb_puts(sb, ",\"upload\":[");
		for (u32 i = 0; i < in->nplans; i++) {
			const struct omcid_upload_plan *pl = &in->plans[i];
			sb_puts(sb, i ? ",{" : "{");
			if (pl->modes) {
				bool f1 = true;
				sb_puts(sb, "\"modes\":[");
				for (u8 k = 0; k < p->nmodes; k++)
					if (pl->modes & (1u << k)) {
						sb_printf(sb, "%s\"%s\"", f1 ? "" : ",", p->modes[k].name);
						f1 = false;
					}
				sb_puts(sb, "],");
			}
			sb_printf(sb, "\"evidence\":\"%s\"", pl->evidence == OMCID_PEV_PROVISIONAL ? "provisional" : "model");
			if (pl->unknown)
				sb_printf(sb, ",\"unknown\":%u", (unsigned)pl->unknown);
			sb_puts(sb, ",\"records\":\"");
			for (u32 k = 0; k < pl->nrecs; k++) {
				const struct omcid_upload_rec *r = &pl->recs[k];
				sb_printf(sb, "%04x%04x%04x%02x%02x", (unsigned)r->cls, (unsigned)r->inst, (unsigned)r->mask, (unsigned)r->kind,
					  (unsigned)r->len);
				for (u8 b = 0; b < r->len; b++)
					sb_printf(sb, "%02x", r->body[b]);
			}
			sb_puts(sb, "\"}");
		}
		sb_putc(sb, ']');
	}
	sb_puts(sb, "}\n");
}

/* =================================================================================================== the form */
static void t_persona_inst_form(void)
{
	static const char *const M[] = { "synth_rows", "synth_rows_cfg2", "synth_vnd", "synth_file_rows", "synth_rows_nk",
					 "synth_hand" };
	static char want[OMCID_LIB_ROWS_TEXT_MAX], got[OMCID_LIB_ROWS_TEXT_MAX];
	const struct omcid_library *l;
	const struct omcid_persona *sr = NULL;
	u32 eq = 0, rows = 0, shas = 0;
	syn_end();
	l = syn();
	/* (ten models since part M11: synth_hand, rows of a class the model itself defines; twelve since part M25: synth_slot1) */
	expect(l && l->loaded && l->ndev == 12, "persona instances form: the synthetic library loads with THE loader (twelve models)");
	if (l && !l->loaded)
		SAY("  persona instances form: %s\n", l->error);
	for (u32 i = 0; i < ARRAY_LEN(M); i++) {
		const struct omcid_persona *e = syn_dev(l, M[i]), *d;
		char path[128], why[192] = "";
		long n;
		strbuf sb;
		snprintf(path, sizeof path, SYN_DIR "mib_rows/%s.json", M[i]);
		n = omcid_test_lib_read(NULL, path, want, sizeof want);
		d = e ? omcid_library_attach(e, why, sizeof why) : NULL;
		if (!e || !e->rows_named || e->inst || !d || !d->inst || n <= 0) {
			SAY("  persona instances form: %s: %s\n", M[i], !e ? "not in the library" : !e->rows_named ? "no mib_rows" :
			    e->inst ? "the library's entry holds rows" : !d ? why : n <= 0 ? "no document on the disk" : "no rows attached");
			continue;
		}
		sb_init(&sb, got, sizeof got);
		inst_doc(&sb, d);
		{   /* (and the one derived member: the document's SHA-256, what persona.base.key covers) */
			struct sha256 h;
			u8 sha[SHA256_LEN];
			sha256_init(&h);
			sha256_update(&h, want, (size_t)n);
			sha256_final(&h, sha);
			shas += !memcmp(sha, d->inst->sha, SHA256_LEN);
		}
		if (sb_ok(&sb) && sb.len == (size_t)n && !memcmp(got, want, (size_t)n))
			eq++;
		else
			SAY("  persona instances form: %s\n    the document %.*s    read back    %.*s", M[i], (int)n, want, (int)sb.len, got);
		rows += d->inst->nrows;
		if (str_eq(M[i], "synth_rows"))
			sr = d;
	}
	expect(eq == ARRAY_LEN(M) && rows >= 15 && shas == ARRAY_LEN(M),
	       "persona instances form: every member of each compiled rows document (six models) read back EQUAL to the document — "
	       "the parsed rows written in the compiler's own form, byte for byte — and its SHA-256 the document's");
	/* the known answers of what a row NAMES (lib_dist.py's own, rows_selftest): 65400 #1 states 3 = 0000 (a stated zero,
	 * against the class's default 0102) and #2 states 2 — two ids, two attributes; the row names 1 (values) and 4 (per_unit);
	 * the parent row of 46 names 2, 5 and 7, all values (part M3b: 7 = 0002 — a byte the module's own 46 does not hold); a row
	 * naming nothing names nothing */
	expect(sr && sr->inst->nrows == 15 && sr->inst->rows[0].named == (omci_attr_bit(1) | omci_attr_bit(4)) &&
	       sr->inst->rows[0].unit == omci_attr_bit(4) && !sr->inst->rows[7].unit &&
	       sr->inst->rows[0].nbyid == 2 && sr->inst->rows[0].byid[0].id == 1 &&
	       sr->inst->rows[0].byid[0].named == omci_attr_bit(3) && sr->inst->rows[0].byid[1].id == 2 &&
	       sr->inst->rows[0].byid[1].named == omci_attr_bit(2) && !sr->inst->rows[1].named && !sr->inst->rows[1].nbyid &&
	       sr->inst->rows[7].parent && sr->inst->rows[7].named == (omci_attr_bit(2) | omci_attr_bit(5) | omci_attr_bit(7)) &&
	       sr->inst->rows[7].nvals == 3 && sr->inst->rows[7].vals[0].len == 2 && !sr->inst->rows[7].vals[0].bytes[0] &&
	       !sr->inst->rows[7].vals[0].bytes[1] && sr->inst->rows[7].vals[2].attr == 7 && sr->inst->rows[7].vals[2].len == 2 &&
	       !sr->inst->rows[7].vals[2].bytes[0] && sr->inst->rows[7].vals[2].bytes[1] == 2 && sr->inst->rows[1].modes == 2u &&
	       sr->inst->rows[8].not_uploaded &&
	       sr->inst->rows[8].nu_modes == 2u && !sr->inst->rows[7].not_uploaded && !sr->inst->rows[7].nu_modes &&
	       sr->inst->nnot_created == 1 && sr->inst->not_created[0] == 53 && sr->inst->text[0] && sr->inst->text[1],
	       "persona instances form: what a row NAMES — a stated zero by id (65400 #1: 3), two ids naming two attributes, values "
	       "and per_unit (1, 4), of them per unit (`unit`: 4; 46 none), a parent row's values (46: 2 = 0000, 5 = 00, 7 = 0002), mode b, not_uploaded with "
	       "not_uploaded_in (305: b), not_created");
	syn_end();
}
OMCID_UTEST(t_persona_inst_form);

/* =================================================================================================== the refusals */
/* the model synth_rows (modes a, b: its table document's), one row, a text of one line — the documents below break one rule */
#define R_HEAD "{\"format\":\"model-instances-1\",\"id\":\"synth_rows\",\"texts\":{\"model\":\"[common]\\n7 0\\n\"},"
#define R_DOC_OK R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0]}]}}"
static char g_big[OMCID_LIB_ROWS_TEXT_MAX + 512];   /* (the control document + its blanks + the NUL) */

static void t_persona_inst_refusals(void)
{
	static const struct { const char *what, *text; long ret; const char *said; } R[] = {
		{ "control: a document of one row", R_DOC_OK, 0, NULL },
		{ "a truncated document", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,", 0, "not one JSON object" },
		{ "an unknown member", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],\"colour\":1}]}}",
		  0, "unknown field \"colour\"" },
		{ "a named attribute past 16", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"named\":[2,17]}]}}", 0, "named must be a whole number 1-16" },
		{ "a document over its bound", g_big, 0, "larger than the loader reads" },
		{ "the document absent", NULL, -ENOENT, "are absent" },
		{ "another model's document", "{\"format\":\"model-instances-1\",\"id\":\"synth_vnd\",\"texts\":{},\"instances\":"
		  "{\"rows\":[]}}", 0, "not the one the index names" },
		{ "another form", "{\"format\":\"model-instances-2\",\"id\":\"synth_rows\",\"texts\":{},\"instances\":{\"rows\":[]}}", 0,
		  "format is" },
		{ "an id twice", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1,0]}]}}", 0,
		  "id 0 twice" },
		{ "a mode the model does not have", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"modes\":[\"c\"]}]}}", 0, "is not one of the model's modes" },
		{ "a value not named", R_HEAD "\"instances\":{\"rows\":[{\"class\":46,\"evidence\":\"model\",\"parents\":[{\"class\":"
		  "45}],\"values\":{\"2\":\"0000\"}}]}}", 0, "has a value and is not named" },
		{ "values on a list row", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"values\":{\"2\":\"01\"},\"named\":[2]}]}}", 0, "unknown field \"values\"" },
		{ "named_by_id naming an id not the row's", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\","
		  "\"ids\":[0],\"named_by_id\":{\"1\":[2]}}]}}", 0, "not one of its ids" },
		{ "named descending", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"named\":[3,2]}]}}", 0, "ascending" },
		/* `unit` within `named`, never at a value */ /*@ W1334 part M10 */
		{ "control: unit within named", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"named\":[2,3],\"unit\":[3]}]}}", 0, NULL },
		{ "unit naming an attribute the row does not name", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":"
		  "\"model\",\"ids\":[0],\"named\":[2],\"unit\":[3]}]}}", 0, "unit names an attribute the row does not name" },
		{ "unit descending", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0],"
		  "\"named\":[2,3],\"unit\":[3,2]}]}}", 0, "ascending" },
		{ "a value at a per-unit attribute", R_HEAD "\"instances\":{\"rows\":[{\"class\":46,\"evidence\":\"model\","
		  "\"parents\":[{\"class\":45}],\"values\":{\"2\":\"0000\"},\"named\":[2],\"unit\":[2]}]}}", 0,
		  "has a value and is per unit" },
		{ "an evidence word of another kind", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"maker\","
		  "\"ids\":[0]}]}}", 0, "evidence \"maker\" is not one of its words" },
		{ "a text without a section header (the model has modes)", "{\"format\":\"model-instances-1\",\"id\":\"synth_rows\","
		  "\"texts\":{\"model\":\"7 0\\n\"},\"instances\":{\"rows\":[]}}", 0, "begins with a section header" },
		{ "a text section naming a mode the model lacks", "{\"format\":\"model-instances-1\",\"id\":\"synth_rows\",\"texts\":"
		  "{\"model\":\"[mode c]\\n7 0\\n\"},\"instances\":{\"rows\":[]}}", 0, "is not [common] or [mode" },
		{ "not_uploaded_in without not_uploaded", R_HEAD "\"instances\":{\"rows\":[{\"class\":46,\"evidence\":\"model\","
		  "\"parents\":[{\"class\":45}],\"not_uploaded_in\":[\"b\"]}]}}", 0, "not_uploaded_in without not_uploaded" },
		{ "a row that is neither a list nor a parent row", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":"
		  "\"model\"}]}}", 0, "exactly one of ids" },
		/* the classes in their ids alone — bounded, ascending, each a class a row states */ /*@ W1334 part M9 */
		{ "ids_alone naming a class no row states", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\","
		  "\"ids\":[0]}],\"ids_alone\":[9]}}", 0, "ids_alone names class 9, which no row states" },
		{ "ids_alone not ascending", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0]},"
		  "{\"class\":2,\"evidence\":\"model\",\"ids\":[0]}],\"ids_alone\":[7,2]}}", 0, "ids_alone is ascending" },
		{ "ids_alone empty", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[0]}],"
		  "\"ids_alone\":[]}}", 0, "ids_alone is a list of 1-" },
		/* a list row's upload statement — the ids-alone rows' alone, `true` alone, within its modes */ /*@ W1435 §3.2 (part M32 (3)) */
		{ "control: not_uploaded on a list row in its ids alone", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":"
		  "\"model\",\"ids\":[0],\"not_uploaded\":true,\"not_uploaded_in\":[\"b\"]}],\"ids_alone\":[7]}}", 0, NULL },
		{ "not_uploaded on a list row not in its ids alone", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":"
		  "\"model\",\"ids\":[0],\"not_uploaded\":true}]}}", 0, "not_uploaded on a list row of a class not in ids_alone" },
		{ "not_uploaded naming ids on a list row", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\","
		  "\"ids\":[0],\"not_uploaded\":[0]}],\"ids_alone\":[7]}}", 0, "a list of ids is not carried" },
		{ "a list row's not_uploaded_in outside its modes", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":"
		  "\"model\",\"ids\":[0],\"modes\":[\"b\"],\"not_uploaded\":true,\"not_uploaded_in\":[\"a\"]}],\"ids_alone\":[7]}}",
		  0, "not_uploaded_in names a mode the row does not hold in" },
		/*@ W1441 CR: id_common beside id_values — never one attribute in both */
		{ "control: id_common beside id_values", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\","
		  "\"ids\":[0,1],\"id_common\":{\"1\":\"01\"},\"id_values\":{\"1\":{\"2\":\"02\"}}}],\"ids_alone\":[7]}}", 0, NULL },
		{ "an attribute in id_common and at an id", R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\","
		  "\"ids\":[0,1],\"id_common\":{\"1\":\"01\"},\"id_values\":{\"1\":{\"1\":\"02\"}}}],\"ids_alone\":[7]}}", 0,
		  "id_values states attribute 1 at id 1, which id_common states for every id" },
	};
	u32 ok = 0, said = 0;
	/* a document past OMCID_LIB_ROWS_TEXT_MAX: the control's, blanks before its last brace */
	{
		size_t n = strlen(R_DOC_OK);
		memcpy(g_big, R_DOC_OK, n - 1);
		memset(g_big + n - 1, ' ', OMCID_LIB_ROWS_TEXT_MAX);
		g_big[n - 1 + OMCID_LIB_ROWS_TEXT_MAX] = '}';
		g_big[n + OMCID_LIB_ROWS_TEXT_MAX] = 0;
	}
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		const struct omcid_library *l;
		const struct omcid_persona *d;
		char why[192] = "";
		u32 nh;
		syn_end();   /* (no copy left: the attach reads the document again) */
		g_pl_path = SYN_DIR "mib_rows/synth_rows.json";
		g_pl_text = R[i].text;
		g_pl_ret = R[i].ret;
		l = syn();
		d = omcid_library_attach(syn_dev(l, "synth_rows"), why, sizeof why);
		nh = omcid_library_rows_held(NULL);
		if (!R[i].said) {
			ok += d && d->inst && d->inst->nrows == 1 && nh == 1;
			said++;
		} else {
			ok += !d && nh == 0;
			said += strstr(why, R[i].said) != NULL && strstr(why, "synth_rows") != NULL;
		}
		SAY("  persona instances refusals: %s: %s\n", R[i].what, R[i].said ? (d ? "LOADED" : why) : d ? "loads" : why);
	}
	expect(ok == ARRAY_LEN(R) && said == ARRAY_LEN(R),
	       "persona instances refusals: each broken rows document is refused by its own words, naming the model (truncated, an "
	       "unknown member, an attribute past 16, over its bound, absent, another model's, an id twice, a mode the model lacks, "
	       "a value not named, …) — the control loads");
	/* the model whose rows do not load is not in force — said, as an OEM table that does not load (omcid_profile.c R1) */
	{
		static struct omcid_profile p;
		const struct omcid_library *l;
		syn_end();
		g_pl_path = SYN_DIR "mib_rows/synth_rows.json";
		g_pl_ret = -ENOENT;
		l = syn();
		omcid_profile_of(&p, syn_dev(l, "synth_rows"), NULL, true, NULL);
		expect(!p.base && strstr(p.table_why, "synth_rows") && strstr(p.table_why, "are absent"),
		       "persona instances refusals: a model whose rows do not load is no base, and why is said");
	}
	syn_end();
}
OMCID_UTEST(t_persona_inst_refusals);

/*@ W1441 CR: a row's id_common reaches EVERY id of the row — an id with no id_values entry of its own holds the common values, an
 * id with one holds both, in attribute order — and the common bytes are shared, never copied (what omcid_present.c reads) */
static void t_persona_inst_common(void)
{
	const struct omcid_inst_row *r;
	const struct omcid_persona *d;
	char why[192] = "";
	syn_end();
	g_pl_path = SYN_DIR "mib_rows/synth_rows.json";
	g_pl_text = R_HEAD "\"instances\":{\"rows\":[{\"class\":7,\"evidence\":\"model\",\"ids\":[5,3,9],\"id_common\":{\"1\":"
		    "\"01\",\"3\":\"0303\"},\"id_values\":{\"3\":{\"2\":\"02\"}}}],\"ids_alone\":[7]}}";
	d = omcid_library_attach(syn_dev(syn(), "synth_rows"), why, sizeof why);
	r = d && d->inst && d->inst->nrows == 1 ? &d->inst->rows[0] : NULL;
	if (!r)
		SAY("  persona instances common: %s\n", why);
	expect(r && r->nicv == 2 && r->nidv == 3 && r->idv[0].id == 5 && r->idv[1].id == 3 && r->idv[2].id == 9 &&
	       r->idv[0].nvals == 2 && r->idv[2].nvals == 2 && r->idv[1].nvals == 3 &&
	       r->idv[0].vals[0].attr == 1 && r->idv[0].vals[1].attr == 3 && r->idv[0].vals[1].len == 2 &&
	       r->idv[0].vals[1].bytes[1] == 3 &&
	       r->idv[1].vals[0].attr == 1 && r->idv[1].vals[1].attr == 2 && r->idv[1].vals[1].bytes[0] == 2 &&
	       r->idv[1].vals[2].attr == 3 &&
	       r->idv[0].vals[0].bytes == r->icv[0].bytes && r->idv[2].vals[1].bytes == r->icv[1].bytes &&
	       r->idv[1].vals[2].bytes == r->icv[1].bytes,
	       "persona instances common: id_common reaches every id of the row (5 and 9 have no entry of their own: 1 and 3; "
	       "3 has its own 2 beside them, attribute order), the ids order, the common bytes shared");
	syn_end();
}
OMCID_UTEST(t_persona_inst_common);

/* =================================================================================================== in force alone */
static void t_persona_inst_alone(void)
{
	static struct omcid_profile p;
	const struct omcid_library *l;
	const struct omcid_persona *e, *d, *t;
	u32 b0 = 1, b1 = 0, b2 = 1, n0, n1, n2, r1;
	syn_end();
	g_reads = 0;
	l = syn();
	n0 = omcid_library_rows_held(&b0);
	expect(l && l->loaded && g_reads == 0 && n0 == 0 && b0 == 0,
	       "persona instances alone: a library load reads no model's rows (six models state rows, none is in force)");
	e = syn_dev(l, "synth_rows");
	d = omcid_library_attach(e, NULL, 0);
	n1 = omcid_library_rows_held(&b1);
	r1 = g_reads;
	expect(d && d != e && d->inst && !e->inst && r1 == 1 && n1 == 1 && b1 > 0 && b1 == d->inst->bytes,
	       "persona instances alone: the model in force reads its own rows once, into its attached copy — the library's "
	       "entry holds none");
	expect(omcid_library_attach(e, NULL, 0) == d && g_reads == 1 && omcid_library_attach(d, NULL, 0) == d,
	       "persona instances alone: attached again — the same copy, nothing read again");
	SAY("  persona instances alone: synth_rows' rows hold %u bytes in force; %u before\n", (unsigned)b1, (unsigned)b0);
	/* the persona changes: the configuration's base is synth_text now (a text, no rows) — the sweep frees synth_rows' copy and
	 * its rows (no holder, no live configuration names it) */
	t = syn_dev(l, "synth_text");
	omcid_profile_of(&p, t, NULL, true, NULL);
	{
		const struct omcid_library *const live[] = { l, omcid_test_library() };
		const struct omcid_persona *const bases[] = { p.base };
		omcid_library_keep(live, ARRAY_LEN(live), bases, ARRAY_LEN(bases));
	}
	n2 = omcid_library_rows_held(&b2);
	expect(p.base == t && !t->inst && n2 == 0 && b2 == 0 && poisoned(d) == ASAN_ON,
	       "persona instances alone: the persona changed to a model without rows — the sweep frees the rows (nothing held)");
	SAY("  persona instances alone: after the change %u document(s), %u bytes held\n", (unsigned)n2, (unsigned)b2);
	syn_end();
}
OMCID_UTEST(t_persona_inst_alone);

/*@ the rows the loader holds for the persona the tests' library was loaded with (OMCID_TEST_PERSONA; omcid_test.c) — the memory
 * measure's line, under qemu with OMCID_TEST_LIBRARY naming another library (W1334 part M1b: the largest decode) */
static void t_persona_inst_mem(void)
{
	u32 b = 0, n = omcid_library_rows_held(&b), docs = 0, tb = 0, c = omcid_library_tables_held(&docs, &tb);
	const char *pn = getenv("OMCID_TEST_PERSONA");
	SAY("  persona instances mem: %s: rows %u document(s) %u bytes; %u cop%s, %u table document(s) %u bytes\n",
	    pn && *pn ? pn : "(none)", (unsigned)n, (unsigned)b, (unsigned)c, c == 1 ? "y" : "ies", (unsigned)docs, (unsigned)tb);
	expect(b == 0 || n >= 1, "persona instances mem: the rows held are a document's");
}
OMCID_UTEST(t_persona_inst_mem);

/*@ ============================================================== THE CLASS'S INITIAL IMAGE, carried (W1334 §5.8 part M4a)
 * The table document's `defaults` reach the unit for EVERY class entry — a restatement's, a derived class's, a class of its
 * own, a MIB-alone record's, a zero one — each at an attribute the entry lists, at that attribute's size; part M4b lays them
 * (t_persona_image, below). Part M4c: a compiled entry states its all-zero defaults as ONE mask, `zero_defaults`, expanded into the same
 * image (the two forms loaded side by side: equal images); a restatement's default never at an attribute omcid's class holds
 * as a table. Every check is named "persona defaults …" (test/cli_mutants.py DF). */

static const struct me_attr *def_attr(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}

/* the bytes of attribute n in lc's default image as hex ("" = no default there) */
static const char *def_hex(const struct omcid_lib_class *lc, u8 n)
{
	static char h[2 * 255 + 1];
	const struct me_attr *a = def_attr(lc->def_on, n);   /* (part M4e: where the loader laid it) */
	h[0] = 0;
	if (!a || !lc->def || !(lc->def_mask & (0x8000u >> (n - 1))))
		return h;
	for (u8 i = 0; i < a->size; i++)
		snprintf(h + 2 * i, 3, "%02x", lc->def[a->offset + i]);
	return h;
}

/* the k-th entry of class cls an attached copy took from its OEM table (lib), NULL = none */
static const struct omcid_lib_class *def_entry(const struct omcid_persona *d, u16 cls, u32 k)
{
	for (u32 i = 0; d && i < d->nclasses; i++)
		if (d->classes[i].cls.class_id == cls && d->classes[i].lib && !k--)
			return &d->classes[i];
	return NULL;
}

/* (a) THE SHIPPED LIBRARY, field by field: every table document a device names, attached, against the compiled document
 * itself (beside the tests' library: <dir>/oem_tables/<sha256>.json) — each class entry's def_mask the attributes its
 * `defaults` and its `zero_defaults` mask name, each default's bytes at the loader's layout offset equal to the document's hex
 * (a mask bit: zero bytes at the attribute's width), its width the attribute's; and where the probe of an instance nobody
 * created reads the class by omcid's stand-in (omcid_accept.c acc_layout), the stand-in holds each defaulted attribute at the
 * same offset and size (the probe reads what the loader wrote) */
/*@ (kcig: the CIG table's six restated defaults one table document carries, read back — one bit each, 309.12 / .13 / .14 and
 * 171.2 / .3 / .4; per document, W1334 part T25: a second table restating them is a second document carrying them, never a
 * tally of six) */
struct def_tally { u32 ndef, nzero, bad, probe_bad, probe_n, reg_n, kcig; };

static void def_one(struct def_tally *t, const char *oem, s64 c, const struct omcid_lib_class *lc, const struct me_class *lay,
		    const struct omcid_model_class *mc, s64 an, const char *h)
{
	const struct me_attr *a = an >= 1 && an <= 16 ? def_attr(lay, (u8)an) : NULL;
	t->ndef++;
	if (!a || strlen(h) != 2u * a->size || !str_eq(def_hex(lc, (u8)an), h)) {
		SAY("  persona defaults: %s class %lld attribute %lld: document %s, loaded %s\n", oem, (long long)c, (long long)an, h,
		    def_hex(lc, (u8)an));
		t->bad++;
	}
	if (mc && mc->fallback && (!lc->cls.attrs || lc->added)) {   /* (a restatement, a derived class) */
		const struct me_attr *pa = def_attr(mc->fallback, (u8)an);
		if (pa && a && (pa->offset != a->offset || pa->size != a->size)) {
			SAY("  persona defaults: %s class %lld attribute %lld: the probe's layout %u+%u, the loader's %u+%u\n", oem,
			    (long long)c, (long long)an, (unsigned)pa->offset, (unsigned)pa->size, (unsigned)a->offset, (unsigned)a->size);
			t->probe_bad++;
		}
		t->probe_n += pa != NULL;
	}
	if (!lc->cls.attrs || lc->added) {   /* (the class an instance is made with: omcid's registered one) */
		const struct me_attr *ra = def_attr(omcid_class_resolve((u16)c), (u8)an);
		if (!ra || !a || ra->offset != a->offset || ra->size != a->size) {
			SAY("  persona defaults: %s class %lld attribute %lld: the registered class's layout differs from the loader's\n",
			    oem, (long long)c, (long long)an);
			t->probe_bad++;
		}
		t->reg_n++;
	}
	if (((c == 309 && ((an == 12 && str_eq(h, "0000007d")) || (an == 13 && str_eq(h, "00000064")) ||
			   (an == 14 && str_eq(h, "0000000a")))) ||
	     (c == 171 && ((an == 2 && str_eq(h, "0020")) || ((an == 3 || an == 4) && str_eq(h, "8100"))))) &&
	    str_eq(def_hex(lc, (u8)an), h))
		t->kcig |= 1u << (u32)(c == 309 ? an - 12 : an + 1);
}

static void def_shipped(void)
{
	const struct omcid_library *lib = omcid_test_library();
	const char *lf = omcid_test_lib_file(), *sl = strrchr(lf, '/');
	char *buf = malloc(OMCID_LIB_TABLE_TEXT_MAX + 1u);
	u32 docs = 0, ents = 0, ncig = 0;
	struct def_tally t = { 0 };
	char seen[OMCID_LIB_TABLES_MAX][48];
	u32 nseen = 0;
	for (u32 i = 0; buf && lib && i < lib->ndev; i++) {
		const struct omcid_persona *e = &lib->p[i], *d;
		char path[512], why[192] = "";
		struct jv doc, cl, x, dv, y;
		struct jit it, jt;
		long n;
		bool done = false;
		u16 cnt_c[512];
		u32 cnt_n[512], ncnt = 0;
		if (!e->oem_id)
			continue;
		for (u32 j = 0; j < nseen; j++)
			done = done || str_eq(seen[j], e->oem_id);
		if (done || nseen >= OMCID_LIB_TABLES_MAX)
			continue;
		strlcpy(seen[nseen++], e->oem_id, sizeof seen[0]);
		d = omcid_library_attach(e, why, sizeof why);
		n = snprintf(path, sizeof path, "%.*soem_tables/", sl ? (int)(sl - lf + 1) : 0, lf);
		for (u32 b = 0; b < 32u; b++)
			n += snprintf(path + n, sizeof path - (size_t)n, "%02x", e->oem_sha[b]);
		snprintf(path + n, sizeof path - (size_t)n, ".json");
		n = omcid_test_lib_read(NULL, path, buf, OMCID_LIB_TABLE_TEXT_MAX + 1u);
		if (!d || n <= 0 || !jv_strict(buf, (u32)n, 32, true, &doc) || !jv_get(doc, "classes", &cl) || !jit_start(cl, &it)) {
			SAY("  persona defaults: %s: BROKEN — %s %s\n", e->oem_id, d ? "the document" : why, path);
			t.bad++;
			continue;
		}
		docs++;
		t.kcig = 0;
		while (jit_next(&it, NULL, &x)) {
			s64 c = jv_get_s64(x, "class", -1), z = jv_get_s64(x, "zero_defaults", 0);
			u32 kth = 0;
			u16 want = 0;
			const struct omcid_lib_class *lc;
			const struct me_class *lay;
			const struct omcid_model_class *mc;
			bool have = false;
			for (u32 j = 0; j < ncnt; j++)
				if (cnt_c[j] == (u16)c) {
					kth = cnt_n[j]++;
					have = true;
				}
			if (!have && ncnt < ARRAY_LEN(cnt_c)) {
				cnt_c[ncnt] = (u16)c;
				cnt_n[ncnt++] = 1;
			}
			ents++;
			lc = def_entry(d, (u16)c, kth);
			if (!lc) {
				SAY("  persona defaults: %s class %lld entry %u: not in the attached copy\n", e->oem_id, (long long)c,
				    (unsigned)kth);
				t.bad++;
				continue;
			}
			lay = lc->def_on;
			mc = omcid_model_find((u16)c);
			if (jv_get(x, "defaults", &dv) && jit_start(dv, &jt))
				while (jit_next(&jt, NULL, &y)) {
					char h[2 * 255 + 1] = "";
					s64 an = jv_get_s64(y, "n", 0);
					(void)jv_get_str(y, "hex", h, sizeof h);
					for (char *q = h; *q; q++)
						*q = (char)(*q | 0x20);
					want |= (u16)(an >= 1 && an <= 16 ? 0x8000u >> (an - 1) : 0u);
					def_one(&t, e->oem_id, c, lc, lay, mc, an, h);
				}
			/* (part M4c: the all-zero defaults, ONE mask — each read back as zero bytes at its attribute's width) */
			for (s64 an = 1; an <= 16; an++) {
				const struct me_attr *a = def_attr(lay, (u8)an);
				char h[2 * 255 + 1] = "";
				if (!(z & (0x8000 >> (an - 1))))
					continue;
				for (u32 b = 0; a && b < a->size; b++)
					memcpy(h + 2 * b, "00", 3);
				want |= (u16)(0x8000u >> (an - 1));
				t.nzero++;
				def_one(&t, e->oem_id, c, lc, lay, mc, an, h);
			}
			if (lc->def_mask != want || (!want) != !lc->def) {
				SAY("  persona defaults: %s class %lld entry %u: def_mask %04x, the document's %04x\n", e->oem_id, (long long)c,
				    (unsigned)kth, (unsigned)lc->def_mask, (unsigned)want);
				t.bad++;
			}
		}
		ncig += t.kcig == 0x3fu;
	}
	free(buf);
	SAY("  persona defaults: shipped: %u table document(s), %u class entries, %u defaults read back (%u of them zero, in the "
	    "mask), %u read by the probe's stand-in, %u of a restated class\n", (unsigned)docs, (unsigned)ents, (unsigned)t.ndef,
	    (unsigned)t.nzero, (unsigned)t.probe_n, (unsigned)t.reg_n);
	expect(buf != NULL && docs >= 4u && ents > 300u && t.ndef > 200u && !t.bad,
	       "persona defaults shipped: every table document a shipped device names, attached: each class entry's defaults read "
	       "back field by field equal to the compiled document — the attributes it names (its hex and its zero mask), each at "
	       "the entry's size and offset");
	SAY("  persona defaults: shipped: %u table document(s) carry the CIG table's six restated defaults\n", (unsigned)ncig);
	expect(ncig >= 1u,
	       "persona defaults shipped: the CIG table's restated classes carry their OEM defaults (309.12 / .13 / .14 = 125 / "
	       "100 / 10, 171.2 / .3 / .4 = 0020 / 8100 / 8100) — all six in one table document, counted per document");
	expect(!t.probe_bad && t.probe_n > 0u && t.reg_n > 0u,
	       "persona defaults shipped: a restated class's defaults sit where its readers look — the probe of an instance nobody "
	       "created (omcid's stand-in) and an instance of the class (omcid's registered class) hold every defaulted attribute "
	       "at the loader's offset and size");
}

/* (b) THE LOADER'S RULE on planted table documents: the synthetic table (synth_rows names it) with its classes replaced */
/* (a table entry carries its `actions` word — the action a class does not take; a known-false entry carries none) */
#define DF_46 "{\"class\":46,\"name\":\"B\",\"actions\":256,\"attrs\":[{\"n\":1,\"size\":6,\"access\":\"R\"},{\"n\":2,\"size\":2,\"access\":\"R\"}," \
	"{\"n\":3,\"size\":8,\"access\":\"R\"},{\"n\":4,\"size\":4,\"access\":\"R\"},{\"n\":5,\"size\":1,\"access\":\"R\"}," \
	"{\"n\":6,\"size\":2,\"access\":\"R\"},{\"n\":7,\"size\":2,\"access\":\"R\"}]"
#define DF_OWN "{\"class\":65400,\"name\":\"O\",\"actions\":256,\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"R\"},{\"n\":4,\"size\":1,\"access\":\"R\"}," \
	"{\"n\":5,\"size\":8,\"access\":\"R\",\"table\":true},{\"n\":6,\"size\":1,\"access\":\"R\"}]"
#define DF_ALONE "{\"class\":65405,\"known\":false,\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"R\"}]"
/* (part M4c: omcid's 158 restated — its attribute 3 omcid's class holds as a TABLE, the OEM's a 32-byte string: the CIG's) */
#define DF_158 "{\"class\":158,\"name\":\"D\",\"actions\":256,\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"R\"}," \
	"{\"n\":2,\"size\":25,\"access\":\"W\"},{\"n\":3,\"size\":32,\"access\":\"R\"}]"
static char g_df[OMCID_LIB_TABLE_TEXT_MAX + 1u];

static const struct omcid_persona *df_attach(const char *classes, char *why, size_t cap)
{
	static char path[256];
	const struct omcid_library *l;
	const struct omcid_persona *e;
	char *buf = malloc(OMCID_LIB_TABLE_TEXT_MAX + 1u);
	const char *at;
	long n, k;
	syn_end();
	l = syn();
	e = syn_dev(l, "synth_rows");
	if (!buf || !e || !e->oem_id) {
		free(buf);
		return NULL;
	}
	k = snprintf(path, sizeof path, SYN_DIR "oem_tables/");
	for (u32 b = 0; b < 32u; b++)
		k += snprintf(path + k, sizeof path - (size_t)k, "%02x", e->oem_sha[b]);
	snprintf(path + k, sizeof path - (size_t)k, ".json");
	n = omcid_test_lib_read(NULL, path, buf, OMCID_LIB_TABLE_TEXT_MAX + 1u);
	at = n > 0 ? strstr(buf, "\"classes\":") : NULL;   /* (the document's last member) */
	if (!at) {
		free(buf);
		return NULL;
	}
	snprintf(g_df, sizeof g_df, "%.*s\"classes\":[%s]}", (int)(at - buf), buf, classes);
	free(buf);
	g_pl_path = path;
	g_pl_text = g_df;
	return omcid_library_attach(e, why, cap);
}

static void def_planted(void)
{
	static const struct { const char *what, *classes, *said; } R[] = {
		{ "a default of 1 byte at an attribute of 8", DF_46 ",\"defaults\":[{\"n\":3,\"hex\":\"20\"}]}", "hex of 8 byte(s)" },
		{ "a default of 2 bytes at an attribute of 1", DF_OWN ",\"defaults\":[{\"n\":4,\"hex\":\"0001\"}]}", "hex of 1 byte(s)" },
		{ "a restatement's default at an attribute of omcid's class the entry does not list",
		  DF_46 ",\"defaults\":[{\"n\":8,\"hex\":\"0000\"}]}", "which the class entry does not list" },
		{ "a default at an attribute a class of its own does not have", DF_OWN ",\"defaults\":[{\"n\":2,\"hex\":\"00\"}]}",
		  "which the class entry does not list" },
		{ "a default at a table attribute", DF_OWN ",\"defaults\":[{\"n\":5,\"hex\":\"0000000000000000\"}]}", "is a table" },
		{ "a known-false entry with defaults and no layout", "{\"class\":65405,\"known\":false,\"defaults\":[{\"n\":1,"
		  "\"hex\":\"01\"}]}", "known false with defaults and no attrs" },
		/* part M4c: the zero mask under the same rule, and its own */
		{ "a zero default at an attribute of omcid's class a restatement does not list", DF_46 ",\"zero_defaults\":256}",
		  "which the class entry does not list" },
		{ "a zero default at an attribute a class of its own does not have", DF_OWN ",\"zero_defaults\":16384}",
		  "which the class entry does not list" },
		{ "a zero default at a table attribute", DF_OWN ",\"zero_defaults\":2048}", "is a table" },
		{ "an attribute with a default and a zero default", DF_OWN ",\"defaults\":[{\"n\":4,\"hex\":\"00\"}],"
		  "\"zero_defaults\":4096}", "has a default and a zero default" },
		{ "a zero mask of no attribute", DF_OWN ",\"zero_defaults\":0}", "zero_defaults (an attribute mask) must be" },
		{ "a zero mask past 16 attributes", DF_OWN ",\"zero_defaults\":65536}", "zero_defaults (an attribute mask) must be" },
		{ "a known-false entry with a zero mask and no layout", "{\"class\":65405,\"known\":false,\"zero_defaults\":"
		  "32768}", "known false with defaults and no attrs" },
		{ "a restatement's default where omcid's class holds a TABLE (laid on its stand-in, which carries no table mask)",
		  DF_158 ",\"defaults\":[{\"n\":3,\"hex\":\"00\"}]}", "is a table" },
		{ "…and in the zero mask", DF_158 ",\"zero_defaults\":8192}", "is a table" },
	};
	const struct omcid_persona *d;
	const struct omcid_lib_class *b, *o, *a;
	char why[192] = "";
	u32 ok = 0;
	/* the control: a restatement's defaults (omcid's 46; a zero one), a class of its own's (a zero one; one AFTER its table
	 * attribute), a MIB-alone record's */
	d = df_attach(DF_46 ",\"defaults\":[{\"n\":3,\"hex\":\"2020202020202020\"},{\"n\":5,\"hex\":\"00\"}]},"
		      DF_OWN ",\"defaults\":[{\"n\":4,\"hex\":\"00\"},{\"n\":6,\"hex\":\"07\"}]},"
		      DF_ALONE ",\"defaults\":[{\"n\":1,\"hex\":\"09\"}]}", why, sizeof why);
	b = def_entry(d, 46, 0);
	o = def_entry(d, 65400, 0);
	a = def_entry(d, 65405, 0);
	if (!d)
		SAY("  persona defaults: the control did not load: %s\n", why);
	expect(d && b && !b->cls.attrs && b->def_mask == 0x2800u && str_eq(def_hex(b, 3), "2020202020202020") &&
	       str_eq(def_hex(b, 5), "00"),
	       "persona defaults planted: a restatement of omcid's class takes its defaults (at omcid's layout), a zero one kept");
	expect(o && o->cls.attrs && o->def_mask == 0x1400u && str_eq(def_hex(o, 4), "00") && str_eq(def_hex(o, 6), "07") &&
	       def_attr(&o->cls, 6) && def_attr(&o->cls, 6)->offset == 10u,
	       "persona defaults planted: a class of its own takes its defaults — a zero one kept, one after its table attribute at "
	       "its own offset (behind the row store)");
	expect(a && a->unknown && a->cls.attrs && a->def_mask == 0x8000u && str_eq(def_hex(a, 1), "09"),
	       "persona defaults planted: a MIB-alone record (known false, its layout) takes its defaults");
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		why[0] = 0;
		d = df_attach(R[i].classes, why, sizeof why);
		ok += !d && strstr(why, R[i].said) != NULL;
		SAY("  persona defaults refusals: %s: %s\n", R[i].what, d ? "LOADED" : why);
	}
	expect(ok == ARRAY_LEN(R),
	       "persona defaults refusals: a default of another width than its attribute (either way), at an attribute the class "
	       "entry does not list (a restatement's, a class of its own's), at a table attribute (the entry's, and omcid's where "
	       "a restatement is laid on its stand-in), or on a known-false entry with no layout — as hex and in the zero mask; an "
	       "attribute stated both ways; a mask of no attribute or past 16 — the table document refused by its own words");
	syn_end();
}

/* (c) part M4c: THE TWO FORMS GIVE ONE IMAGE — the synthetic table's classes stated once with every zero default as hex (the
 * form before M4c, a profile's export's) and once with them in the zero mask (the generator's), loaded side by side: each
 * entry's def_mask and its whole image (OMCID_ME_DATA_MAX bytes, what the probe copies and the keys hash) equal. The zeros
 * sit before, between and after non-zero defaults (a restatement's 1, 4 and 5 around 2, 3 and 6 — 5 right before 6's
 * 0xffff: a zero laid wider than its attribute reaches it), a class of its own's beside its table attribute, a MIB-alone
 * record's */
static void def_forms(void)
{
	static const char *const FORM[2] = {
		DF_46 ",\"defaults\":[{\"n\":1,\"hex\":\"000000000000\"},{\"n\":2,\"hex\":\"0001\"},{\"n\":3,\"hex\":"
		"\"2020202020202020\"},{\"n\":4,\"hex\":\"00000000\"},{\"n\":5,\"hex\":\"00\"},{\"n\":6,\"hex\":\"ffff\"}]},"
		DF_OWN ",\"defaults\":[{\"n\":1,\"hex\":\"00\"},{\"n\":4,\"hex\":\"00\"},{\"n\":6,\"hex\":\"07\"}]},"
		DF_ALONE ",\"defaults\":[{\"n\":1,\"hex\":\"00\"}]}",
		DF_46 ",\"defaults\":[{\"n\":2,\"hex\":\"0001\"},{\"n\":3,\"hex\":\"2020202020202020\"},{\"n\":6,\"hex\":"
		"\"ffff\"}],\"zero_defaults\":38912}," DF_OWN ",\"defaults\":[{\"n\":6,\"hex\":\"07\"}],\"zero_defaults\":36864},"
		DF_ALONE ",\"zero_defaults\":32768}",
	};
	static const u16 CLS[3] = { 46, 65400, 65405 };
	static u8 img[2][3][OMCID_ME_DATA_MAX];
	u16 mask[2][3] = { { 0 } };
	bool got[2][3] = { { false } }, same = true;
	char why[192];
	for (u32 f = 0; f < 2u; f++) {
		const struct omcid_persona *d;
		why[0] = 0;
		d = df_attach(FORM[f], why, sizeof why);
		if (!d)
			SAY("  persona defaults forms: form %u did not load: %s\n", (unsigned)f, why);
		for (u32 k = 0; d && k < 3u; k++) {
			const struct omcid_lib_class *lc = def_entry(d, CLS[k], 0);
			if (!lc || !lc->def)
				continue;
			got[f][k] = true;
			mask[f][k] = lc->def_mask;
			memcpy(img[f][k], lc->def, OMCID_ME_DATA_MAX);
		}
		syn_end();
	}
	for (u32 k = 0; k < 3u; k++) {
		bool eq = got[0][k] && got[1][k] && mask[0][k] == mask[1][k] && !memcmp(img[0][k], img[1][k], OMCID_ME_DATA_MAX);
		SAY("  persona defaults forms: class %u: def_mask %04x / %04x, image %s\n", (unsigned)CLS[k], (unsigned)mask[0][k],
		    (unsigned)mask[1][k], eq ? "equal" : "DIFFERS");
		same = same && eq;
	}
	expect(same && mask[0][0] == 0xfc00u && mask[0][1] == 0x9400u && mask[0][2] == 0x8000u,
	       "persona defaults forms: the zero defaults as hex and as ONE mask load into the SAME image — every entry's def_mask "
	       "and its whole image equal (a restatement's, a class of its own's, a MIB-alone record's)");
}

static void t_persona_defaults(void)
{
	def_shipped();
	def_planted();
	def_forms();
}
OMCID_UTEST(t_persona_defaults);

/* =================================================================================================== the kind */
struct ukv { const char *k, *v; };
static const struct ukv *g_uci;
static long u_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct ukv *q = g_uci; q && q->k; q++)
		if (str_eq(q->k, path))
			return (long)strlcpy(out, q->v, cap);
	return -1;
}
static int u_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name; (void)out; (void)cap;
	return -16;
}
static bool u_file(void *user, const char *path)
{
	(void)user; (void)path;
	return false;
}

static struct omcid_cfg g_c;
static struct omcid_opts g_o;
static char g_doc[65536];
static struct jv g_p;

/* the configuration uci resolves to over the synthetic library and its persona document (g_p) */
static bool kdoc(const struct ukv *uci)
{
	struct omcid_cfg_io io = { NULL, u_get, u_env, u_file, NULL, 0 };
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	struct omcid_rbjson j;
	strbuf sb;
	g_auto = false;
	for (const struct ukv *q = uci; q && q->k; q++)
		g_auto = g_auto || str_eq(q->k, "test.automatic");
	(void)syn();
	g_uci = uci;
	omcid_cfg_resolve(&g_c, 0, &io);
	argv[0] = (char *)"omcid";
	for (int i = 0; i < g_c.argc; i++)
		argv[i + 1] = (char *)g_c.argv[i];
	if (omcid_opts_parse(&g_o, g_c.argc + 1, argv, NULL))
		return false;
	sb_init(&sb, g_doc, sizeof g_doc);
	sb_putc(&sb, '{');
	omcid_profile_render(omcid_rbjson_init(&j, &sb, false), &g_c, &g_o);
	sb_putc(&sb, '}');
	if (getenv("OMCID_TEST_PROFILE_DUMP"))
		SAY("  IDOC %.*s\n", (int)sb.len, g_doc);
	return sb_ok(&sb) && jv_get(jv_at(g_doc, g_doc + sb.len), "persona", &g_p);
}

/* a member of the last document as text ("" = absent; "null"; a string unquoted) */
static const char *kj(const char *path)
{
	static char buf[4][420];
	static u32 at;
	char *o = buf[at++ % 4u];
	struct jv v;
	o[0] = 0;
	if (!jv_get(g_p, path, &v))
		return o;
	if (jv_is(v, '"'))
		(void)jv_str(v, o, 420);
	else
		snprintf(o, 420, "%.*s", (int)(v.n < 419u ? v.n : 419u), v.p);
	return o;
}

/* the facts[] rows of kind `instances`: their count, and each one's evidence / applied / n into out ("model:true:5 …") */
static u32 kfacts(char *out, u32 cap)
{
	struct jv f, x;
	struct jit it;
	u32 n = 0;
	strbuf sb;
	sb_init(&sb, out, cap);
	if (!jv_get(g_p, "facts", &f) || !jit_start(f, &it))
		return 0;
	while (jit_next(&it, NULL, &x)) {
		char k[32] = "", e[16] = "", a[8] = "";
		struct jv v;
		s64 cnt = -1;
		if (!jv_get(x, "kind", &v) || !jv_str(v, k, sizeof k) || !str_eq(k, "instances"))
			continue;
		if (jv_get(x, "evidence", &v))
			(void)jv_str(v, e, sizeof e);
		if (jv_get(x, "applied", &v))
			snprintf(a, sizeof a, "%.*s", (int)(v.n < 7u ? v.n : 7u), v.p);
		cnt = jv_get_s64(x, "n", -1);
		sb_printf(&sb, "%s%s:%s:%lld", n ? " " : "", e, a, (long long)cnt);
		n++;
	}
	return n;
}

static void t_persona_inst_kind(void)
{
	static const struct ukv auto_[] = { { "gpon.onu.vendor_id", "SYNT" }, { "gpon.onu.equipment_id", "SYNTH-ROWS" }, T_AUTO,
					    { NULL, NULL } };
	static const struct ukv named[] = { { "gpon.onu.persona", "synth_rows" }, { NULL, NULL } };
	static const struct ukv auto_on[] = { { "gpon.onu.vendor_id", "SYNT" }, { "gpon.onu.equipment_id", "SYNTH-ROWS" }, T_AUTO, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "+model.instances" }, { NULL, NULL } };
	static const struct ukv named_off[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" }, { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
	static const struct ukv vnd[] = { { "gpon.onu.persona", "synth_vnd" }, { NULL, NULL } };
	static const struct ukv text[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	static const struct ukv nd[] = { { "gpon.onu.persona", "synth_nd" }, { NULL, NULL } };
	static const struct ukv none[] = { { NULL, NULL } };
	char f[160];
	bool ok;
	syn_end();
	/* chosen by the identity (an automatic model): its model rows in force, its provisional rows held */
	ok = kdoc(auto_);
	expect(ok && str_eq(kj("base.by"), "identity") && str_eq(kj("name"), "synth_rows") &&
	       str_eq(kj("base.instances.source"), "oem") && str_eq(kj("base.instances.known"), "rows") &&
	       str_eq(kj("base.instances.held"), "true") && str_eq(kj("base.instances.words"), "null") &&
	       kfacts(f, sizeof f) == 2 && str_eq(f, "model:true:9 provisional:false:6") &&
	       omcid_prof_in(&g_c.prof, OMCID_PF_INSTANCES, 0, OMCID_PEV_MODEL) &&
	       !omcid_prof_in(&g_c.prof, OMCID_PF_INSTANCES, 0, OMCID_PEV_PROVISIONAL) &&
	       omcid_test_why(&g_c.prof, T_DEV_HELD(&g_c.prof), OMCID_PF_INSTANCES) == OMCID_PW_PROVISIONAL,
	       "persona instances kind: an automatic model — its model rows in force, its provisional rows HELD (base.instances "
	       "held, facts[] per evidence)");
	if (!ok || !str_eq(f, "model:true:9 provisional:false:6"))
		SAY("  persona instances kind: by the identity: facts %s, base.instances %s\n", f, kj("base.instances"));
	/* chosen by name: the pick is the consent — every row in force */
	ok = kdoc(named);
	expect(ok && str_eq(kj("base.by"), "owner") && str_eq(kj("base.instances.source"), "oem") &&
	       str_eq(kj("base.instances.known"), "rows") && str_eq(kj("base.instances.held"), "false") &&
	       kfacts(f, sizeof f) == 2 && str_eq(f, "model:true:9 provisional:true:6"),
	       "persona instances kind: the same model chosen by name — every row in force, none held");
	if (!ok || !str_eq(f, "model:true:9 provisional:true:6"))
		SAY("  persona instances kind: by name: facts %s, base.instances %s\n", f, kj("base.instances"));
	/* by the owner's switch (r683's fact grammar, the word `instances`): + on the automatic model — every row in force, none
	 * held; - on the model chosen by name — every row set aside (the owner's choice, not held), the module's instances */
	ok = kdoc(auto_on);
	expect(ok && str_eq(kj("base.by"), "identity") && str_eq(kj("base.instances.source"), "oem") &&
	       str_eq(kj("base.instances.held"), "false") && kfacts(f, sizeof f) == 2 &&
	       str_eq(f, "model:true:9 provisional:true:6") &&
	       omcid_prof_in(&g_c.prof, OMCID_PF_INSTANCES, 0, OMCID_PEV_PROVISIONAL),
	       "persona instances kind: +device.instances on the automatic model — its provisional rows in force too, none held");
	if (!ok || !str_eq(f, "model:true:9 provisional:true:6"))
		SAY("  persona instances kind: +device.instances: facts %s, base.instances %s\n", f, kj("base.instances"));
	ok = kdoc(named_off);
	expect(ok && str_eq(kj("base.by"), "owner") && str_eq(kj("base.instances.source"), "module") &&
	       str_eq(kj("base.instances.known"), "rows") && str_eq(kj("base.instances.held"), "false") &&
	       kfacts(f, sizeof f) == 2 && str_eq(f, "model:false:9 provisional:false:6") &&
	       !omcid_prof_in(&g_c.prof, OMCID_PF_INSTANCES, 0, OMCID_PEV_MODEL) &&
	       omcid_test_why(&g_c.prof, T_DEV(&g_c.prof), OMCID_PF_INSTANCES) == OMCID_PW_ASIDE &&
	       omcid_test_why(&g_c.prof, T_DEV_HELD(&g_c.prof), OMCID_PF_INSTANCES) == OMCID_PW_ASIDE,
	       "persona instances kind: -device.instances on the model chosen by name — every row set aside (not held), the "
	       "module's instances");
	if (!ok || !str_eq(f, "model:false:9 provisional:false:6"))
		SAY("  persona instances kind: -device.instances: facts %s, base.instances %s\n", f, kj("base.instances"));
	/* the model's words (values_not_decoded) reach the status with its rows */
	ok = kdoc(vnd);
	expect(ok && str_eq(kj("base.instances.known"), "rows") && strstr(kj("base.instances.words"), "the rest is not read"),
	       "persona instances kind: a model's values_not_decoded words are base.instances.words");
	/* models without rows: a text (the shape in force: the stock ONT's instances), nothing known (the module's) */
	ok = kdoc(text);
	expect(ok && str_eq(kj("base.instances.source"), "oem") && str_eq(kj("base.instances.known"), "text") &&
	       str_eq(kj("base.instances.held"), "false") && str_eq(kj("base.instances.words"), "null") && !kfacts(f, sizeof f),
	       "persona instances kind: a model with a text and no rows — the text's instances, no instances fact");
	ok = kdoc(nd);
	expect(ok && str_eq(kj("base.instances.source"), "module") && str_eq(kj("base.instances.known"), "no") &&
	       str_eq(kj("base.instances.held"), "false") && !kfacts(f, sizeof f),
	       "persona instances kind: a model that knows nothing of its instances — the module's own, no instances fact");
	ok = kdoc(none);
	expect(ok && str_eq(kj("base.instances"), "null"), "persona instances kind: no model in force — base.instances null");
	syn_end();
}
OMCID_UTEST(t_persona_inst_kind);

/* =================================================================================================== the lifetime */
/* the daemon's sequence (omcid_main.c, as omcid_test_life.c replays it): a configuration whose base is a rows model becomes the
 * running profile (it holds the base), a reload adopts one whose base is another model, the sweep runs with the live
 * configurations — the rows go with their copy, and nothing the running profile points into is freed */
static void t_persona_life_rows(void)
{
	static struct omcid_cfg a, b;
	static const struct ukv rows[] = { { "gpon.onu.persona", "synth_rows" }, { NULL, NULL } };
	static const struct ukv text[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	struct omcid_cfg_io io = { NULL, u_get, u_env, u_file, NULL, 0 };
	const struct omcid_persona *base;
	const struct omcid_inst *in;
	u32 n1, n2, n3, b1 = 0;
	bool live1, live2;
	syn_end();
	(void)syn();
	g_uci = rows;
	omcid_cfg_resolve(&a, 0, &io);
	omcid_profile_set(&a.prof);   /* (the running profile: it holds its base) */
	base = a.prof.base;
	in = base ? base->inst : NULL;
	{
		const struct omcid_library *const live[] = { a.lib, omcid_test_library() };
		const struct omcid_persona *const bases[] = { a.prof.base };
		omcid_library_keep(live, ARRAY_LEN(live), bases, ARRAY_LEN(bases));
	}
	n1 = omcid_library_rows_held(&b1);
	live1 = in && !poisoned(base) && !poisoned(in) && !poisoned(in->rows) && in->nrows == 15 && in->rows[0].cls == 65400;
	/* a reload: the owner chose synth_text — adopted, the running profile set to it; the sweep with the new configuration */
	(void)syn();
	g_uci = text;
	omcid_cfg_resolve(&b, 0, &io);
	omcid_cfg_copy(&a, &b);
	omcid_profile_set(&a.prof);
	{
		const struct omcid_library *const live[] = { a.lib, omcid_test_library() };
		const struct omcid_persona *const bases[] = { a.prof.base };
		omcid_library_keep(live, ARRAY_LEN(live), bases, ARRAY_LEN(bases));
	}
	n2 = omcid_library_rows_held(NULL);
	live2 = a.prof.base && !poisoned(a.prof.base) && !poisoned(omcid_persona_get()) && omcid_persona_get() == a.prof.base &&
		str_eq(a.prof.base->name, "synth_text");
	expect(n1 == 1 && b1 > 0 && live1 && n2 == 0 && live2 && poisoned(in) == ASAN_ON,
	       "persona life rows: a rows model in force (held by the running profile, its rows live after the sweep), then "
	       "another model adopted — the sweep frees the rows, nothing the running profile points into is freed");
	/* and back: the rows read again for the model in force */
	(void)syn();
	g_uci = rows;
	omcid_cfg_resolve(&b, 0, &io);
	omcid_cfg_copy(&a, &b);
	omcid_profile_set(&a.prof);
	n3 = omcid_library_rows_held(NULL);
	expect(n3 == 1 && a.prof.base && a.prof.base->inst && a.prof.base->inst->nrows == 15,
	       "persona life rows: the model chosen again — its rows read again for the persona in force");
	omcid_profile_set(NULL);
	memset(&a, 0, sizeof a);
	memset(&b, 0, sizeof b);
	syn_end();
	expect(omcid_library_rows_held(NULL) == 0, "persona life rows: the tests' library alone again — no rows held");
}
OMCID_UTEST(t_persona_life_rows);

/*@ ======================================================================================= THE BUILD (W1334 §5.8 part M2)
 * The MIB of a model with rows (§5.3 THE MECHANISM "The build"): THE MODEL GIVES every class it states — its own text whole,
 * its generated lines in force (an engine-owned row skipped, its ids kept) — and THE TEMPLATE OF THE SHAPE IN FORCE (here the
 * module's VEIP template, the unit test's fixture) the engine-owned classes and the classes no statement in force decodes;
 * THE MODEL'S OWN CLASS registered ONCE (§5.3 "A ROW OF A CLASS OMCID HOLDS UNDER THE SAME NUMBER WITH ANOTHER LAYOUT"): an
 * ordinary class where a table of the mode in force holds it (253: the OEM's layout replaces omcid's 30-byte stand-in), for
 * the MIB alone where none does (65404 everywhere, 65403 in mode a), the module's class while the rows are held or do not
 * state it (247); THE CLOSURE per class and instance; the reload plan's key over the rows in force. The known answers are the
 * SOURCE rows' (src/presets/test/lib_rows/models/synth_rows.json), written here by hand. Every check is named "persona
 * instances build: …" (test/cli_mutants.py IN) */
static const struct ukv B_NAMED[] = { { "gpon.onu.persona", "synth_rows" }, { NULL, NULL } };
/*@ (W1440 S1: the identity builds run on the automatic synth_rows — T_AUTO; the named ones on the by-name-only one) */
static const struct ukv B_AUTO[] = { { "gpon.onu.vendor_id", "SYNT" }, { "gpon.onu.equipment_id", "SYNTH-ROWS" }, T_AUTO, { NULL, NULL } };
static const struct ukv B_AUTO_ON[] = { { "gpon.onu.vendor_id", "SYNT" }, { "gpon.onu.equipment_id", "SYNTH-ROWS" }, T_AUTO, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "+model.instances" }, { NULL, NULL } };
static const struct ukv B_OFF[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" }, { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
static const struct ukv B_FILE[] = { { "gpon.onu.persona", "synth_file_rows" }, { NULL, NULL } };
static const struct ukv B_POL[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" }, { "gpon.u_t.policy", "unknown_class=4 absent_instance=5" }, { NULL, NULL } };
#define B_TMPL "mibs/data_1v_8q.ini"   /* the module's VEIP template: synth_rows' service point is the VEIP */

/* the running profile uci resolves to over the synthetic library, SET; the daemon's MIB built on the module's template (or, own,
 * on the base's own text: its shape) as the OLT's */
static bool bld(const struct ukv *uci, bool own)
{
	const struct omcid_persona *b;
	if (!kdoc(uci))
		return false;
	omcid_profile_set(&g_c.prof);
	b = omcid_persona_get();
	if (!(own ? b && b->mib && omcid_test_cli_env_text(b->mib, b->mib_len, 160u) : omcid_test_cli_env(B_TMPL)))
		return false;
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	if (omcid_test_cli_tmpl_res()->err)
		SAY("  persona instances build: the load stopped at line %u: %s\n", (unsigned)omcid_test_cli_tmpl_res()->err_line,
		    omcid_test_cli_tmpl_res()->msg);
	return true;
}

/* the module's own MIB again (a build with no profile lets the synthetic base go: omcid_persona_mib_bind), no OLT kept */
static void bld_end(void)
{
	omcid_test_cli_env_end();
	omcid_profile_set(NULL);
	omcid_olt_reset();
	if (omcid_test_cli_env(B_TMPL))
		omcid_test_cli_env_end();
	syn_end();
}

/* an OLT request on the build's MIB: its result (0xff = no answer), g_br its answer */
static struct omci_msg g_br;
static u8 g_brsp[OMCI_FRAME_MAX];
static u8 breq(u8 act, u16 cls, u16 inst, u16 mask)
{
	static u16 tci = 0x5100;
	u8 c[2];
	set_be16(c, mask);
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, act, cls, inst, c, 2, g_brsp, &g_br) == 0 &&
	       g_br.content_len ? g_br.content[0] : 0xff;
}

/* the MIB's instances (class << 16 | instance, in the MIB's order) */
static u32 bset(struct mib *m, u32 *out, u32 cap)
{
	u32 n = 0;
	for (u32 i = 0; i < m->nclass; i++)
		for (struct me *me = mib_me_next(m, m->classes[i].class_id, NULL); me; me = mib_me_next(m, me->class_id, me))
			if (n < cap)
				out[n++] = (u32)me->class_id << 16 | me->instance;
	return n;
}
static bool bhas(const u32 *a, u32 n, u16 cls, u16 inst)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] == ((u32)cls << 16 | inst))
			return true;
	return false;
}
/* got = ref + the n instances of add (and nothing else) */
static bool bplus(const u32 *ref, u32 nref, const u32 *got, u32 ngot, const u32 *add, u32 n)
{
	for (u32 i = 0; i < nref; i++)
		if (!bhas(got, ngot, (u16)(ref[i] >> 16), (u16)ref[i]))
			return false;
	for (u32 i = 0; i < n; i++)
		if (!bhas(got, ngot, (u16)(add[i] >> 16), (u16)add[i]) || bhas(ref, nref, (u16)(add[i] >> 16), (u16)add[i]))
			return false;
	return ngot == nref + n;
}
/* a digest of the engine-owned instances (omcid_engine_owned): their ids and bytes */
static void beng(struct mib *m, u8 out[32])
{
	struct sha256 h;
	sha256_init(&h);
	for (u32 i = 0; i < m->nclass; i++) {
		u16 c = m->classes[i].class_id;
		if (!omcid_engine_owned(c))
			continue;
		for (struct me *me = mib_me_next(m, c, NULL); me; me = mib_me_next(m, c, me)) {
			u8 k[4] = { (u8)(c >> 8), (u8)c, (u8)(me->instance >> 8), (u8)me->instance };
			sha256_update(&h, k, 4);
			sha256_update(&h, me->data, me->cls ? me->cls->data_size : 0u);
		}
	}
	sha256_final(&h, out);
}
/* the MIB upload's record of (cls, inst), NULL = not uploaded */
static const struct mib_copy_entry *bup(struct mib *m, u16 cls, u16 inst)
{
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return e;
	}
	return NULL;
}
static bool bdata(struct mib *m, u16 cls, u16 inst, const char *hex)
{
	struct me *x = mib_me_find(m, cls, inst);
	u32 n = (u32)strlen(hex) / 2u;
	for (u32 i = 0; x && i < n; i++) {
		unsigned v;
		if (sscanf(hex + 2u * i, "%2x", &v) != 1 || x->data[i] != (u8)v)
			return false;
	}
	return x != NULL;
}

static void t_persona_inst_build(void)
{
	static u32 ref[1024], got[1024];
	static const u32 MODEL_B[] = { 65400u << 16 | 1, 65400u << 16 | 2, 65400u << 16 | 3, 65401u << 16 | 1, 253u << 16 | 1,
				       65403u << 16 | 1, 65404u << 16 | 2, 65405u << 16 | 1, 65406u << 16 | 0x0101 };
	char ka[OMCID_PROFILE_KEY_HEX + 1];
	u32 nref, ngot;
	u8 eref[32], egot[32];
	struct mib *m;
	const struct me_class *k;
	const struct omcid_lib_class *lc;
	const struct mib_copy_entry *e;
	syn_end();
	/* THE REFERENCE: the module's MIB — no profile, its VEIP template */
	omcid_profile_set(NULL);
	if (!omcid_test_cli_env(B_TMPL)) {
		expect(0, "persona instances build: the module's MIB builds");
		return;
	}
	m = omcid_test_cli_mib();
	nref = bset(m, ref, ARRAY_LEN(ref));
	beng(m, eref);
	omcid_test_cli_env_end();

	/* (1) BY NAME (every row in force), no OLT kept: mode b */
	if (!bld(B_NAMED, false)) {
		expect(0, "persona instances build: synth_rows by name builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	ngot = bset(m, got, ARRAY_LEN(got));
	beng(m, egot);
	expect(bplus(ref, nref, got, ngot, MODEL_B, ARRAY_LEN(MODEL_B)) && !memcmp(eref, egot, sizeof eref) &&
	       mib_me_find(m, 256, 0) && mib_me_find(m, 7, 0) && mib_me_find(m, 7, 1) && mib_me_find(m, 2, 0) &&
	       mib_me_find(m, 257, 0),
	       "persona instances build: by name in mode b — the module's MIB plus exactly the rows' nine instances of the mode "
	       "(65400 #1-#3, 65401 #1, 253 #1, 65403 #1, 65404 #2, 65405 #1, and 65406 #0x0101: part M3a's companion beside the "
	       "module's VEIP); 256 and 7 the model's lines in place of the module's; the engine-owned classes the module's, byte for "
	       "byte (the 262 row makes nothing); the open classes the module's");
	if (!bplus(ref, nref, got, ngot, MODEL_B, ARRAY_LEN(MODEL_B)) || memcmp(eref, egot, sizeof eref))
		SAY("  persona instances build: by name %u instance(s), the module's %u; the engine-owned bytes %s\n", (unsigned)ngot,
		    (unsigned)nref, memcmp(eref, egot, sizeof eref) ? "DIFFER" : "equal");
	expect(bdata(m, 65400, 1, "0a") && bdata(m, 65400, 2, "0a41422300") && bdata(m, 65403, 1, "07") &&
	       bdata(m, 65404, 2, "0abc") && bdata(m, 253, 1, "010203") && mib_me_find(m, 65400, 3) &&
	       (mib_me_find(m, 65400, 3)->flags & OMCI_ME_F_NO_UPLOAD) && !(mib_me_find(m, 65400, 2)->flags & OMCI_ME_F_NO_UPLOAD),
	       "persona instances build: the rows' bytes — values under values_by_id (65400 #2: 0a, AB#), the OEM's layout of 253 "
	       "(0102 03), and 65400 #3 never uploaded (not_uploaded in mode b)");
	k = mib_class_lookup(m, 253);
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(k && k->nattr == 3 && k->attrs[0].size == 2 && k->attrs[2].size == 4 && lc && !lc->unknown &&
	       !omcid_persona_mib_alone(253) && (k = mib_class_lookup(m, 247)) && k->nattr == 1 && k->attrs[0].size == 30 &&
	       !omcid_persona_lib_of(k),
	       "persona instances build: the model's own class registered — 253 in the OEM's layout in place of omcid's 30-byte "
	       "stand-in (the rows state it, a table of the mode holds it: an ordinary class); 247, which the rows do not state, "
	       "stays omcid's");
	expect(omcid_persona_mib_alone(65404) && !omcid_persona_mib_alone(65403) && !omcid_persona_mib_alone(65400) &&
	       (e = bup(m, 65404, 2)) && e->attr_mask == 0x8000 && e->values[0] == 0x0a && e->values[1] == 0xbc &&
	       breq(OMCI_ACT_GET, 65404, 2, 0x8000) == OMCI_MR_UNKNOWN_ME && breq(OMCI_ACT_SET, 65404, 2, 0x8000) == OMCI_MR_UNKNOWN_ME,
	       "persona instances build: 65404 (no mode's table holds it) registered FOR THE MIB ALONE — stored and uploaded "
	       "(0abc), a Get and a Set of it answered as a class the stock ONT does not know (4)");
	/* 65405 has two records of different layouts — the first in index order in no mode's table (1 byte),
	 * the other in mode b's (2 + 2): mode b registers ITS record (reg_pick passes over the MIB-alone entry), mode a the first */ /*@ D15 (the review of M2) */
	k = mib_class_lookup(m, 65405);
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(k && k->nattr == 2 && k->attrs[0].size == 2 && k->attrs[1].size == 2 && lc && !lc->unknown &&
	       !omcid_persona_mib_alone(65405) && mib_me_find(m, 65405, 1) && bup(m, 65405, 1),
	       "persona instances build: a class of two records (65405) in mode b — mode b's record registered (2 + 2 bytes), not the "
	       "class's first record that the MIB-alone entry of mode a carries; its row's instance made and uploaded");
	e = bup(m, 253, 1);
	expect(e && e->attr_mask == 0xe000 && e->nvalues == 7 && !memcmp(e->values, "\x01\x02\x03\0\0\0\0", 7) &&
	       breq(OMCI_ACT_GET, 253, 1, 0xc000) == OMCI_MR_OK && get_be16(g_br.content + 1) == 0xc000 &&
	       g_br.content[3] == 1 && g_br.content[4] == 2 && g_br.content[5] == 3 && bup(m, 65400, 1) && !bup(m, 65400, 3) &&
	       bup(m, 65401, 1),
	       "persona instances build: the OEM's layout of 253 in the upload (mask e000, 0102 03 then the 4-byte tag) and in a Get "
	       "(attributes 1-2: 0102 03); 65400 #3 out of the upload, #1 and 65401 #1 in it");
	{
		bool c1 = omcid_persona_instances_closed(m, 65400, 9), c2 = omcid_persona_instances_closed(m, 65400, 1),
		     c3 = omcid_persona_instances_closed(m, 262, 32769), c4 = omcid_persona_instances_closed(m, 262, 0x9000),
		     c5 = omcid_persona_instances_closed(m, 48, 1), c6 = omcid_persona_instances_closed(m, 53, 1),
		     c7 = omcid_persona_instances_closed(m, 2, 5), c8, c9, c10, c11;
		(void)mib_me_create(m, 45, 0x0201, NULL);
		(void)mib_me_create(m, 45, 0, NULL);
		c8 = omcid_persona_instances_closed(m, 305, 0x0201);
		c9 = omcid_persona_instances_closed(m, 305, 0x0301);
		c10 = omcid_persona_instances_closed(m, 46, 0);
		c11 = omcid_persona_instances_closed(m, 46, 0x0201);
		expect(c1 && !c2 && !c3 && c4 && !c5 && c6 && !c7 && !c8 && c9 && c10 && !c11,
		       "persona instances build: THE CLOSURE per class and instance — 65400 #9 closed, #1 given; an engine-owned row's id "
		       "(262 #32769) kept, another closed; 48 (not_decoded) open; 53 (not_created) closed; 2 (no statement, a class "
		       "not decoded beside it) open; 305 under parent: given beside an existing 45, closed beside none; 46 #0 closed "
		       "(except_ids 0), #0x0201 given");
		if (!(c1 && !c2 && !c3 && c4 && !c5 && c6 && !c7 && !c8 && c9 && c10 && !c11))
			SAY("  persona instances build: closure %d %d %d %d %d %d %d %d %d %d %d\n", c1, c2, c3, c4, c5, c6, c7, c8, c9,
			    c10, c11);
	}
	omcid_test_cli_env_end();

	/* (2) MODE a: an OLT kept (identified, not ALCL) and the MIB built again */
	m = omcid_test_cli_mib();
	if (omcid_test_cli_env(B_TMPL)) {
		m = omcid_test_cli_mib();
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);   /* (the provider's OLT alone identifies) */
		omcid_test_olt_row(m, "HWTC", NULL);
		omcid_olt_set(m);
		(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		u8 g = breq(OMCI_ACT_GET, 65403, 1, 0x8000);
		bool ok = omcid_mode_of(omcid_persona_get()) == 0 && omcid_persona_mib_alone(65403) && mib_me_find(m, 65403, 1) &&
			  bup(m, 65403, 1) && g == OMCI_MR_UNKNOWN_ME && !mib_me_find(m, 65400, 3) && !mib_me_find(m, 65401, 1) &&
			  mib_me_find(m, 65400, 1) && omcid_persona_instances_closed(m, 65401, 1) &&
			  !omcid_persona_instances_closed(m, 65400, 2) && omcid_persona_mib_alone(65405) &&
			  (k = mib_class_lookup(m, 65405)) && k->nattr == 1 && k->attrs[0].size == 1 && mib_me_find(m, 65405, 1);
		if (!ok) {
			k = mib_class_lookup(m, 65405);
			SAY("  persona instances build: mode a: mode %d, 65403 alone %d made %d uploaded %d Get %u; 65400 #3 %d, 65401 "
			    "#1 %d; 65405 alone %d, %d attribute(s) of %d byte(s), made %d\n", omcid_mode_of(omcid_persona_get()),
			    omcid_persona_mib_alone(65403), !!mib_me_find(m, 65403, 1), !!bup(m, 65403, 1), g, !!mib_me_find(m, 65400, 3),
			    !!mib_me_find(m, 65401, 1), omcid_persona_mib_alone(65405), k ? k->nattr : -1, k && k->nattr ? k->attrs[0].size : -1,
			    !!mib_me_find(m, 65405, 1));
		}
		expect(ok,
		       "persona instances build: mode a — 65403 (mode b's tables alone hold it) registered for the MIB alone: made, "
		       "uploaded, a Get answered 4; the rows of mode b (65400 #3, 65401 #1) not made and their class closed there; "
		       "65405 for the MIB alone in its first record's layout (1 byte)");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: mode a builds");
	}
	omcid_olt_reset();

	/* (3) AUTOMATIC (the identity chose it): its provisional rows held — 253's among them */
	if (bld(B_AUTO, false)) {
		static const u32 MODEL_A[] = { 65400u << 16 | 1, 65400u << 16 | 2, 65400u << 16 | 3, 65401u << 16 | 1,
					       65403u << 16 | 1, 65404u << 16 | 2, 65405u << 16 | 1 };
		m = omcid_test_cli_mib();
		ngot = bset(m, got, ARRAY_LEN(got));
		strlcpy(ka, g_c.prof.rereg_key, sizeof ka);
		k = mib_class_lookup(m, 253);
		expect(bplus(ref, nref, got, ngot, MODEL_A, ARRAY_LEN(MODEL_A)) && k && k->nattr == 1 && k->attrs[0].size == 30 &&
		       !omcid_persona_lib_of(k) && !mib_me_find(m, 253, 1) && !omcid_persona_instances_closed(m, 253, 1) &&
		       !omcid_persona_instances_closed(m, 305, 0x0301) && !omcid_persona_instances_closed(m, 53, 1),
		       "persona instances build: automatic — the provisional rows HELD: no 253 #1 and 253 omcid's class again (the "
		       "module's while the rows are held), 253 / 305 open, 53 open (nothing whole); the model rows made");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: synth_rows by the identity builds");
		ka[0] = 0;
	}
	/* (4) + its switch: the held rows in force — the reload plan's key moves with them */
	if (bld(B_AUTO_ON, false)) {
		m = omcid_test_cli_mib();
		k = mib_class_lookup(m, 253);
		expect(k && k->attrs[0].size == 2 && bdata(m, 253, 1, "010203") && ka[0] && !str_eq(ka, g_c.prof.rereg_key),
		       "persona instances build: +device.instances on the automatic model — 253 the OEM's class again, its row made, "
		       "and the reload plan's key differs from the held state's (the rows in force are in it)");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: +device.instances builds");
	}
	/* (5) by name, every row set aside: the module's MIB, instance for instance */
	if (bld(B_OFF, false)) {
		m = omcid_test_cli_mib();
		ngot = bset(m, got, ARRAY_LEN(got));
		k = mib_class_lookup(m, 253);
		expect(bplus(ref, nref, got, ngot, NULL, 0) && k && k->attrs[0].size == 30 && !mib_class_lookup(m, 65404),
		       "persona instances build: -device.instances — the module's MIB instance for instance, 253 omcid's, 65404 "
		       "registered nowhere");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: -device.instances builds");
	}
	/* (6) THE POLICY THAT READS THEM (the owner's +unknown_class_4 +absent_instance_5 over synth_rows by name): the MIB-alone class
	 * still uploaded though its class is denied; the closure decides 5 per instance — a decoded class's id no row gives (65400
	 * #9, 262 #0x8011) 5, an engine-owned row's id the module lacks (262 #0x8010) the default policy's, an open class (65402: no
	 * statement, a class not decoded beside it) the default policy's */
	if (bld(B_POL, false)) {
		u8 s1, s2, s3, s4;
		m = omcid_test_cli_mib();
		s1 = breq(OMCI_ACT_GET, 65400, 9, 0x8000);
		s2 = breq(OMCI_ACT_GET, 262, 0x8011, 0x8000);
		s3 = breq(OMCI_ACT_GET, 262, 0x8010, 0x8000);
		s4 = breq(OMCI_ACT_GET, 65402, 1, 0x8000);
		expect(omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) == OMCID_UC_4 && bup(m, 65404, 2) &&
		       breq(OMCI_ACT_GET, 65404, 2, 0x8000) == OMCI_MR_UNKNOWN_ME && s1 == OMCI_MR_UNKNOWN_ME_INST &&
		       s2 == OMCI_MR_UNKNOWN_ME_INST && s3 == OMCI_MR_OK && s4 == OMCI_MR_OK,
		       "persona instances build: under unknown_class 4 / absent_instance 5 — the MIB-alone 65404 still uploaded (a Get "
		       "4); a Get of 65400 #9 and 262 #0x8011 -> 5 (closed), of 262 #0x8010 (the engine-owned row's id the module "
		       "lacks) and 65402 #1 (an open class) the default policy's: 0");
		if (s1 != 5 || s2 != 5 || s3 || s4)
			SAY("  persona instances build: policy: Get 65400 #9 %u, 262 #0x8011 %u, 262 #0x8010 %u, 65402 #1 %u\n", s1, s2,
			    s3, s4);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: the policy case builds");
	}
	/* (7) a text beside rows: the text whole (the shape), its rows' lines beside it, nothing of the module's template */
	if (bld(B_FILE, true)) {
		m = omcid_test_cli_mib();
		ngot = bset(m, got, ARRAY_LEN(got));
		expect(ngot == 8 && mib_me_find(m, 256, 0) && mib_me_find(m, 257, 0) && mib_me_find(m, 7, 0) && mib_me_find(m, 7, 1) &&
		       mib_me_find(m, 11, 0x0101) && bdata(m, 2, 0, "01") && mib_me_find(m, 83, 0x0101) && mib_me_find(m, 264, 0x0101),
		       "persona instances build: a text beside rows — the text's five instances (ME 7 #0 / #1 since part M1c (2): the "
		       "instances the module's own code needs), the row's ONU data (2 #0) and its companion UNI-G (264 #0x0101, `parent` "
		       "of 11 / 329: part M3a) beside the text's PPTP, nothing of the module's template (the module's own LCT ME 83 beside "
		       "the PPTP, as after any template)");
		if (ngot != 8)
			SAY("  persona instances build: synth_file_rows %u instance(s)\n", (unsigned)ngot);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances build: synth_file_rows builds on its text");
	}
	bld_end();
}
OMCID_UTEST(t_persona_inst_build);

/*@ A ROW OF A CLASS THE MODEL ITSELF DEFINES (W1334 §5.8 part M11, W1420 ruling L2): synth_hand states its own class entry of
 * 65410 (a1 1 byte R, a2 2 RW, a3 4 R; a3's default 00000005) — no table document, omcid lacks the class — and a list row (#1, #2)
 * and a parent row beside ONU-G (#0) of it. THE LOADER REGISTERS THE MODEL'S OWN ENTRY for the rows' instances, by the one
 * function a text's line meets (omcid_persona_class: the model gives the class — omcid has no layout of it — and the entry lays
 * it out): an ordinary class (not the MIB alone), its three instances made in that layout with the rows' bytes over the entry's
 * default, uploaded, a Get answered from them. The control: the rows set aside (-model.instances) — W1435 §1.1 (part M32 (1)): A
 * CLASS ENTRY GIVES A CLASS, A ROW AN INSTANCE — the entry still registers the class, and no instance is made. The known answers are the SOURCE's (src/presets/test/lib_rows/models/synth_hand.json), written
 * here by hand. Every check "persona instances hand: …" (test/cli_mutants.py IN) */
static const struct ukv B_HAND[] = { { "gpon.onu.persona", "synth_hand" }, { NULL, NULL } };
static const struct ukv B_HAND_OFF[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_hand" },
					 { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };

static void t_persona_inst_hand(void)
{
	struct mib *m;
	const struct me_class *k;
	const struct omcid_lib_class *lc;
	u8 g;
	syn_end();
	if (!bld(B_HAND, false)) {
		expect(0, "persona instances hand: synth_hand by name builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	k = mib_class_lookup(m, 65410);
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(k && k == omcid_persona_class(65410) && lc && &lc->cls == k && !lc->unknown && !omcid_persona_mib_alone(65410) &&
	       k->nattr == 3 && k->data_size == 7 && k->attrs[0].size == 1 && k->attrs[1].size == 2 && k->attrs[1].offset == 1 &&
	       k->attrs[2].size == 4 && k->attrs[2].offset == 3 && !omci_me_class_find(65410),
	       "persona instances hand: the model's own class entry of 65410 is the class registered for its rows' instances "
	       "(omcid_persona_class, the function a text's line meets) — an ordinary class, laid out 1 + 2 + 4 bytes as the entry "
	       "says; omcid has no class of that number");
	expect(bdata(m, 65410, 1, "07000000000005") && bdata(m, 65410, 2, "07abcd00000005") && bdata(m, 65410, 0, "00123400000005") &&
	       bup(m, 65410, 0) && bup(m, 65410, 1) && bup(m, 65410, 2) && !mib_me_find(m, 65410, 3),
	       "persona instances hand: the list row's #1 and #2 (values_by_id over values) and the parent row's #0 beside ONU-G made "
	       "in that layout — the rows' bytes over the entry's default (a3 = 00000005) — and uploaded");
	g = breq(OMCI_ACT_GET, 65410, 2, 0xe000);
	expect(g == OMCI_MR_OK && get_be16(g_br.content + 1) == 0xe000 && !memcmp(g_br.content + 3, "\x07\xab\xcd\x00\x00\x00\x05", 7),
	       "persona instances hand: a Get of 65410 #2 attributes 1-3 answers the stored bytes (07 abcd 00000005)");
	if (!k || g != OMCI_MR_OK)
		SAY("  persona instances hand: class %s, %u attribute(s), %u byte(s); Get %u\n", k ? "registered" : "NOT registered",
		    k ? (unsigned)k->nattr : 0u, k ? (unsigned)k->data_size : 0u, g);
	bld_end();
	/*@ the control: the rows set aside — A CLASS ENTRY GIVES A CLASS, A ROW AN INSTANCE (W1435 §1.1, part M32 (1)): omcid lacks
	 * 65410, so its entry (in force: only the instances are set aside) registers it; no row gives an instance */
	if (!bld(B_HAND_OFF, false)) {
		expect(0, "persona instances hand: synth_hand with its rows set aside builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	k = mib_class_lookup(m, 65410);
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(k && k == omcid_persona_class(65410) && lc && &lc->cls == k && !mib_me_find(m, 65410, 0) &&
	       !mib_me_find(m, 65410, 1) && !mib_me_find(m, 65410, 2),
	       "persona instances hand: the control — its rows set aside: the class entry still registers the class omcid lacks; "
	       "no instance");
	bld_end();
}
OMCID_UTEST(t_persona_inst_hand);

/*@ THE UPLOAD PLAN (W1440 §2.8-2.9, part S2) — what an OLT reads, so it gets its test. synth_hand (by name, its rows in force)
 * states a plan (src/presets/test/lib_rows/models/synth_hand.json `upload`): 65410 #2 attribute 2 alone · 2 #0 · 257 #0 split
 * 0xf800 / 0x0780 with an upload-only attribute 4 = 02 (the row and the Get: 01) · 65410 #9 (no such instance: skipped) · 65499 #0
 * raw 0a00 (no class of that number: its bytes as stated) · 65410 #1 attributes 1-3. The snapshot must be those records in that
 * order, then every other ME today's walk uploads, classes ascending, by today's packing — the SAME set of instances as today's
 * walk (mib_copy_plan with an empty plan IS today's walk); the extended upload's first record the plan's first. The control: the
 * rows set aside (-model.instances), the plan is not in force — today's class order, no raw record */
static const struct mib_copy_entry *pent(struct mib *m, u32 i, u16 cls, u16 inst, u16 mask, u8 nvalues)
{
	const struct mib_copy_entry *e = mib_copy_at(m, i);
	return e && e->class_id == cls && e->instance == inst && e->attr_mask == mask && e->nvalues == nvalues ? e : NULL;
}

static void t_persona_upload_plan(void)
{
	static u32 today[1024], ours[1024];
	static const struct omcid_upload_plan none;
	const struct mib_copy_entry *e[6];
	struct mib *m;
	u32 nt = 0, no = 0, k;
	bool order = true, unnamed = true, same;
	u8 ext[2048];
	syn_end();
	if (!bld(B_HAND, false)) {
		expect(0, "persona upload plan: synth_hand by name builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	expect(mib_copy_plan(NULL, m, &none) == 0, "persona upload plan: an empty plan walks");
	for (u32 i = 0; i < m->copy_num && nt < 1024u; i++) {
		const struct mib_copy_entry *x = mib_copy_at(m, i);
		if (!nt || today[nt - 1] != ((u32)x->class_id << 16 | x->instance))
			today[nt++] = (u32)x->class_id << 16 | x->instance;
	}
	expect(mib_copy_ex(omcid_test_cli_ctx(), m) == 0 && !m->copy_failed, "persona upload plan: the snapshot under the plan is made");
	e[0] = pent(m, 0, 65410, 2, 0x4000, 2);
	e[1] = pent(m, 1, 2, 0, 0x8000, 1);
	e[2] = pent(m, 2, 257, 0, 0xf800, 25);
	e[3] = pent(m, 3, 257, 0, 0x0780, 6);
	e[4] = pent(m, 4, 65499, 0, 0xc000, 2);
	e[5] = pent(m, 5, 65410, 1, 0xe000, 7);
	expect(e[0] && !memcmp(e[0]->values, "\xab\xcd", 2) && e[1] && e[2] && e[3] && e[4] && !memcmp(e[4]->values, "\x0a\x00", 2) &&
	       e[5] && !memcmp(e[5]->values, "\x07\x00\x00\x00\x00\x00\x05", 7),
	       "persona upload plan: the plan's records first, in its order — 65410 #2 attribute 2 alone (abcd), 2 #0, 257 #0 split "
	       "0xf800 (25 bytes) / 0x0780 (6), 65499 #0 raw (0a00), 65410 #1 attributes 1-3 (07 0000 00000005); 65410 #9 skipped");
	expect(e[2] && e[2]->values[23] == 0x02 && bdata(m, 257, 0, "") && mib_me_find(m, 257, 0)->data[23] == 0x01,
	       "persona upload plan: 257 #0's attribute 4 is uploaded as the plan's 02 while the instance (the Get's answer) holds 01");
	for (k = 6; k < m->copy_num; k++) {
		const struct mib_copy_entry *x = mib_copy_at(m, k), *y = k > 6 ? mib_copy_at(m, k - 1) : NULL;
		if (y && (x->class_id < y->class_id || (x->class_id == y->class_id && x->instance < y->instance)))
			order = false;
		if ((x->class_id == 65410 && (x->instance == 1 || x->instance == 2 || x->instance == 9)) ||
		    (x->class_id == 2 && x->instance == 0) || (x->class_id == 257 && x->instance == 0) || x->class_id == 65499)
			unnamed = false;
	}
	for (u32 i = 0; i < m->copy_num && no < 1024u; i++) {
		const struct mib_copy_entry *x = mib_copy_at(m, i);
		if (x->class_id != 65499 && !bhas(ours, no, x->class_id, x->instance))
			ours[no++] = (u32)x->class_id << 16 | x->instance;
	}
	same = no == nt && !bhas(today, nt, 65410, 9);
	for (u32 i = 0; same && i < nt; i++)
		same = bhas(ours, no, (u16)(today[i] >> 16), (u16)today[i]);
	expect(m->copy_num > 6 && order && unnamed && same && bhas(ours, no, 256, 0) && bhas(ours, no, 65410, 0),
	       "persona upload plan: then every other uploaded ME, classes ascending, none the plan names — the same instances as "
	       "today's walk (256 #0 and the companion 65410 #0 among them), the raw record the one addition");
	k = mib_upload_next_ext(m, 0, ext, sizeof ext);
	expect(k > 10u && get_be16(ext) == 2 && get_be16(ext + 2) == 65410 && get_be16(ext + 4) == 2 && get_be16(ext + 6) == 0x4000 && ext[8] == 0xab &&
	       get_be16(ext + 12) == 2 && m->copy_num_ext >= 1,
	       "persona upload plan: the extended upload's first record is the plan's first (len=2, 65410 #2, 0x4000, abcd), then 2 #0");
	if (!(e[0] && e[5] && order && unnamed && same))
		SAY("  persona upload plan: %u entries, first %u #%u, order %d, unnamed %d, same set %d (%u / %u)\n",
		    (unsigned)m->copy_num, m->copy_num ? (unsigned)mib_copy_at(m, 0)->class_id : 0u,
		    m->copy_num ? (unsigned)mib_copy_at(m, 0)->instance : 0u, order, unnamed, same, (unsigned)no, (unsigned)nt);
	bld_end();
	/* the control: the rows set aside — the plan is a statement of the instances kind, set aside with them */
	if (!bld(B_HAND_OFF, false)) {
		expect(0, "persona upload plan: synth_hand with its rows set aside builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	order = mib_copy_ex(omcid_test_cli_ctx(), m) == 0 && m->copy_num > 1;
	for (k = 1; order && k < m->copy_num; k++)
		order = mib_copy_at(m, k)->class_id >= mib_copy_at(m, k - 1)->class_id && mib_copy_at(m, k)->class_id != 65499;
	expect(order, "persona upload plan: the control — its rows set aside, the plan is not in force: today's walk, classes "
	       "ascending, no raw record");
	bld_end();
}
OMCID_UTEST(t_persona_upload_plan);

/*@ THE LCT UNI IS THE ENGINE'S (§5.3 THE ENGINE-OWNED CLASSES, W1334 part M8): synth_rows states ME 83 at the module's own id
 * (#0x0101, beside the VEIP template's hidden PPTP and its VEIP) and at slot 5's (#0x0501), which the module lacks. The row is
 * SKIPPED — its line is written, never made: the class's init needs the module's PPTP of the same id and creates the LCT UNI in
 * the driver (omcid_me_lct.c lct_init_ex), so #0x0501 would fail it and stop the build — and its ids KEPT: a request naming
 * #0x0501 is the default policy's, never the absent-instance answer. The module's own 83 is made by its own code
 * (omcid_mib.c mib_lct_create) exactly as without a model — where the management port is set (the unit test's lct_port 1) and
 * nowhere where it is not (0xFF). Every check "persona instances lct: …" (test/cli_mutants.py IN) */
static bool lct_rebuild(u8 port)
{
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	ctx->run.lct_port = port;
	return mib_reset_ex(ctx, omcid_test_cli_mib(), true) == 0;
}
static u32 lct_count(struct mib *m)
{
	u32 n = 0;
	for (struct me *me = mib_me_next(m, 83, NULL); me; me = mib_me_next(m, 83, me))
		n++;
	return n;
}
/* a Set of attribute 1 (the administrative state) of 83 #inst to v: its result (0xff = no answer) */
static u8 lct_set(u16 inst, u8 v)
{
	static u16 tci = 0x5300;
	u8 c[3] = { 0x80, 0x00, v };
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, OMCI_ACT_SET, 83, inst, c, 3, g_brsp, &g_br) == 0 &&
	       g_br.content_len ? g_br.content[0] : 0xff;
}
/* the module's own 83 #0x0101 is the reference's: present, alone of its class, bytes, flags and upload as the reference's (on the
 * VEIP template the module does not upload it: rup false) */
static bool g_lct_rup;
static bool lct_as_ref(struct mib *m, const u8 *ref, u32 rflags)
{
	const struct me *x = mib_me_find(m, 83, 0x0101);
	return x && !memcmp(x->data, ref, OMCID_ME_DATA_MAX) && x->flags == rflags && lct_count(m) == 1 &&
	       !bup(m, 83, 0x0101) == !g_lct_rup;
}

static void t_persona_inst_lct(void)
{
	static u8 ref[OMCID_ME_DATA_MAX];
	u32 rflags = 0;
	bool ref_ok = false, ref_off = false;
	struct mib *m;
	syn_end();
	/* THE REFERENCE: the module's MIB (no profile, its VEIP template) with the management port set, then without it */
	omcid_profile_set(NULL);
	if (omcid_test_cli_env(B_TMPL)) {
		const struct me *x;
		m = omcid_test_cli_mib();
		x = mib_me_find(m, 83, 0x0101);
		if (x) {
			memcpy(ref, x->data, sizeof ref);
			rflags = x->flags;
			g_lct_rup = bup(m, 83, 0x0101) != NULL;
			ref_ok = lct_as_ref(m, ref, rflags) && !g_lct_rup;
		}
		if (!ref_ok)
			SAY("  persona instances lct: the reference: 83 #0x0101 %s, %u of the class, flags 0x%x, uploaded %d\n",
			    x ? "made" : "absent", (unsigned)lct_count(m), x ? (unsigned)x->flags : 0u, !!bup(m, 83, 0x0101));
		ref_off = lct_rebuild(0xFF) && lct_count(m) == 0;
		omcid_test_cli_env_end();
	}
	expect(ref_ok && ref_off, "persona instances lct: the module's MIB (no model) — its own LCT ME 83 #0x0101 made beside the "
	       "template's hidden PPTP and VEIP (and not uploaded: the module's own rule there) where the management port is set; none "
	       "where it is not");
	/* (1) BY NAME, every row in force: the 83 row makes nothing, its ids are kept, the module's own is the reference's */
	if (bld(B_NAMED, false)) {
		u8 g1, g2, g3, s1, s2;
		bool same, closed;
		m = omcid_test_cli_mib();
		same = lct_as_ref(m, ref, rflags) && !mib_me_find(m, 83, 0x0501) && bup(m, 83, 0x0501) &&
		       omcid_present_find(83, 0x0501) && !omcid_test_cli_tmpl_res()->err;
		closed = !omcid_persona_instances_closed(m, 83, 0x0501) && omcid_persona_instances_closed(m, 83, 0x0601) &&
			 omcid_persona_inst_states(83) && !omcid_persona_inst_line(83, true) && omcid_persona_inst_line(83, false);
		expect(same && closed,
		       "persona instances lct: by name — the row of 83 skipped (its line never made: no engine #0x0501, the load not "
		       "stopped; #0x0501 a SHOWN entry, uploaded — its row does not withhold it, W1441 BR) and its ids kept (#0x0501 not "
		       "closed, #0x0601 closed: the class is stated); the module's own 83 #0x0101 the reference's — bytes, flags, "
		       "upload —, the only one");
		g1 = breq(OMCI_ACT_GET, 83, 0x0501, 0x8000);
		g2 = breq(OMCI_ACT_GET, 83, 0x0101, 0x8000);
		g3 = breq(OMCI_ACT_GET, 83, 0x0601, 0x8000);
		s1 = lct_set(0x0501, 1);
		s2 = lct_set(0x0601, 1);
		expect(g1 == OMCI_MR_OK && g2 == OMCI_MR_OK && g3 == OMCI_MR_OK && s1 == OMCI_MR_OK && s2 == OMCI_MR_OK &&
		       !mib_me_find(m, 83, 0x0501) && lct_count(m) == 1,
		       "persona instances lct: under the default policy — a Get and a Set of 83 #0x0501 (a stated id the module lacks) "
		       "answered 0 by the default policy, nothing made; a Get of the module's own #0x0101 answered 0; #0x0601 (an id no "
		       "row gives) the default policy's too (no absent_instance 5)");
		if (!same || !closed || g1 || g2 || g3 || s1 || s2)
			SAY("  persona instances lct: by name: same %d closed %d; Get #0x0501 %u #0x0101 %u #0x0601 %u; Set #0x0501 %u "
			    "#0x0601 %u; 83 instances %u\n", same, closed, g1, g2, g3, s1, s2, (unsigned)lct_count(m));
		/* the same model without the management port: no 83 at all — the row makes none, the module's own is not made */
		expect(lct_rebuild(0xFF) && lct_count(m) == 0,
		       "persona instances lct: by name without the management port — no ME 83 at all (the row makes none; the module "
		       "makes its own only where the port is set)");
		expect(lct_rebuild(1) && lct_as_ref(m, ref, rflags) && !mib_me_find(m, 83, 0x0501),
		       "persona instances lct: by name, the port set again — the module's own 83 #0x0101 the reference's again");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances lct: synth_rows by name builds");
	}
	/* (2) absent_instance 5 (the owner's policy over synth_rows by name): the closure decides per id */
	if (bld(B_POL, false)) {
		u8 g1, g2, g3, s2;
		m = omcid_test_cli_mib();
		g1 = breq(OMCI_ACT_GET, 83, 0x0501, 0x8000);
		g2 = breq(OMCI_ACT_GET, 83, 0x0101, 0x8000);
		g3 = breq(OMCI_ACT_GET, 83, 0x0601, 0x8000);
		s2 = lct_set(0x0601, 1);
		expect(g1 == OMCI_MR_OK && g2 == OMCI_MR_OK && g3 == OMCI_MR_UNKNOWN_ME_INST && s2 == OMCI_MR_UNKNOWN_ME_INST &&
		       lct_as_ref(m, ref, rflags),
		       "persona instances lct: under absent_instance 5 — 83 #0x0501 (the row's kept id) the default policy's: 0; the "
		       "module's own #0x0101: 0; #0x0601 (no row gives it, the class stated) 5 to a Get and a Set");
		if (g1 || g2 || g3 != 5 || s2 != 5)
			SAY("  persona instances lct: absent_instance 5: Get #0x0501 %u #0x0101 %u #0x0601 %u; Set #0x0601 %u\n", g1, g2, g3,
			    s2);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances lct: the policy case builds");
	}
	bld_end();
}
OMCID_UTEST(t_persona_inst_lct);

/*@ THE MODULE'S OWN CODE MAKES THE CLASS (§5.3 THE BINDING; the STOP "a replaces class of which the module's own code makes or
 * drives an instance"): synth_rows' rows state 46 (a parent row), a companion the module's bridge makes. Its table document
 * PLANTED twice — 46 with an attribute omcid's class lacks (a derived class), then 46 of another layout (`replaces`) — and
 * either way the module keeps ITS class (never registered from the model), and the build's validator refuses the second */
#define SYN_TAB SYN_DIR "oem_tables/687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f.json"
static char g_tab[16384];

static bool plant_tab(const char *from, const char *to)
{
	static char orig[sizeof g_tab];
	long n = omcid_test_lib_read(NULL, SYN_TAB, orig, sizeof orig);
	const char *at = n > 0 ? strstr(orig, from) : NULL;
	if (!at || (size_t)n - strlen(from) + strlen(to) >= sizeof g_tab)
		return false;
	snprintf(g_tab, sizeof g_tab, "%.*s%s%s", (int)(at - orig), orig, to, at + strlen(from));
	g_pl_path = SYN_TAB;
	g_pl_text = g_tab;
	return true;
}

static void t_persona_inst_companion(void)
{
	/* (46's last attribute and the list's end — its `defaults` follow the list since part M4a) */
	static const char *const D46 = "{\"n\":8,\"size\":2,\"access\":\"R\"}]";
	char why[256] = "";
	bool ok;
	const struct me_class *k;
	syn_end();
	ok = plant_tab(D46, "{\"n\":8,\"size\":2,\"access\":\"R\"},{\"n\":9,\"name\":\"Extra\",\"size\":1,"
			    "\"access\":\"R\"}]") && bld(B_NAMED, false);
	k = ok ? mib_class_lookup(omcid_test_cli_mib(), 46) : NULL;
	expect(ok && k && k == omci_me_class_find(46) && !omcid_persona_lib_of(k) && omcid_persona_inst_states(46),
	       "persona instances companion: 46 stated by a row in force and laid out by its table with an attribute omcid's class "
	       "lacks (a derived class) — the module's companion class stays the module's");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* (the table's actions word stays: a class of its own carries it as every entry a table document generates) */
	ok = plant_tab("{\"class\":46,\"name\":\"SynthBridgeData\",\"actions\":256,\"attrs\"", "{\"class\":46,\"name\":"
		       "\"SynthBridgeData\",\"actions\":256,\"replaces\":true,\"attrs\"") && strstr(g_tab, D46);
	if (ok) {
		char *d = strstr(g_tab, D46);
		memcpy(d, "{\"n\":8,\"size\":8,\"access\":\"R\"}]", strlen(D46));   /* (2 -> 8: one byte each) */
	}
	ok = ok && bld(B_NAMED, false);
	k = ok ? mib_class_lookup(omcid_test_cli_mib(), 46) : NULL;
	expect(ok && k && k == omci_me_class_find(46) && !omcid_library_check_tables(omcid_library_current(), why, sizeof why) &&
	       strstr(why, "class 46"),
	       "persona instances companion: 46 of ANOTHER layout (replaces) — the module keeps its class, and the build's validator "
	       "refuses the model, naming the class");
	if (!ok || !strstr(why, "class 46"))
		SAY("  persona instances companion: the validator said: %s\n", why[0] ? why : "(nothing)");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
}
OMCID_UTEST(t_persona_inst_companion);

/* THE TWO RULES TOGETHER (the merge of line C into the planning head): for a class the model REPLACES (part M2: the model's own
 * class registered in the OEM's layout in place of omcid's stand-in), an OLT Create is parsed by the ONE accessor's set-by-create
 * (part C1 / C1b: omcid_attr_shown, dp_sbc_layout) — the OEM's access words, never omcid's stand-in — and the instance is
 * stored in the OEM's layout. synth_rows' 253 (2 + 1 + 4 bytes; omcid's stand-in: one 30-byte attribute) PLANTED creatable,
 * attributes 1 and 3 set by create, 2 read-only: a Create of #2 carrying 6 bytes stores them at the OEM's offsets 0 and 3,
 * attribute 2 at its default; a Get of 1-3 answers them */
static void t_persona_inst_create(void)
{
	static const char *const E253 = "{\"class\":253,\"name\":\"SynthPlaceholder\",\"actions\":256,\"replaces\":true,\"attrs\":["
					"{\"n\":1,\"name\":\"Word\",\"size\":2,\"access\":\"R\"},{\"n\":2,\"name\":\"Flag\",\"size\":1,"
					"\"access\":\"R\"},{\"n\":3,\"name\":\"Tag\",\"size\":4,\"access\":\"R\"}]}";
	static const u8 C[6] = { 0xaa, 0xbb, 0x11, 0x22, 0x33, 0x44 };
	struct omci_msg r;
	u8 rsp[OMCI_FRAME_MAX], res = 0xff, g = 0xff;
	u16 sbc = 0, exec = 0xffff;
	const struct me_class *k = NULL;
	bool ok;
	syn_end();
	ok = plant_tab(E253, "{\"class\":253,\"name\":\"SynthPlaceholder\",\"creatable\":true,\"actions\":424,\"replaces\":true,"
			     "\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,\"access\":\"RWS\"},{\"n\":2,\"name\":\"Flag\",\"size\":1,"
			     "\"access\":\"R\"},{\"n\":3,\"name\":\"Tag\",\"size\":4,\"access\":\"RWS\"}]}") && bld(B_NAMED, false);
	if (ok) {
		struct mib *m = omcid_test_cli_mib();
		k = mib_class_lookup(m, 253);
		sbc = dp_sbc_layout(k);
		if (xfer(omcid_test_cli_ctx(), m, 0x5200, OMCI_ACT_CREATE, 253, 2, C, sizeof C, rsp, &r) == 0 && r.content_len >= 3) {
			res = r.content[0];
			exec = get_be16(r.content + 1);
		}
		g = breq(OMCI_ACT_GET, 253, 2, 0xe000);
	}
	expect(ok && k && omcid_persona_lib_of(k) && k->nattr == 3 && k->data_size == 7 && k->attrs[0].size == 2 &&
	       k->attrs[1].offset == 2 && k->attrs[2].offset == 3 && sbc == 0xa000,
	       "persona instances create: the replacing class registered in the OEM's layout (2 + 1 + 4 bytes), and its Create's "
	       "layout the OEM's set-by-create words (attributes 1 and 3), not omcid's stand-in");
	expect(res == OMCI_MR_OK && exec == 0 && bdata(omcid_test_cli_mib(), 253, 2, "aabb0011223344"),
	       "persona instances create: an OLT Create of 253 #2 parsed by that layout — 1 = aabb at offset 0, 2 its default (00) "
	       "at offset 2, 3 = 11223344 at offset 3: what is stored, attribute by attribute");
	expect(g == OMCI_MR_OK && get_be16(g_br.content + 1) == 0xe000 && !memcmp(g_br.content + 3, "\xaa\xbb\x00\x11\x22\x33\x44", 7),
	       "persona instances create: a Get of 1-3 answers the stored bytes (aabb 00 11223344)");
	if (res != OMCI_MR_OK || exec || g != OMCI_MR_OK)
		SAY("  persona instances create: planted+built %d, Create %u (mask %#x), sbc %#x, Get %u\n", ok, res, exec, sbc, g);
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
}
OMCID_UTEST(t_persona_inst_create);

/*@ THE MODULE'S OWN CLASSES STAY THE MODULE'S (§5.3 "A CLASS THE MODULE'S OWN CODE MAKES OR DRIVES IS NEVER GIVEN A LAYOUT BY A
 * MODEL", W1422 P3; parts M2, M15): every class of the two tables (omcid_engine_owned, omcid_module_made) is a handler group's, so
 * omcid_module_keeps is the groups' set; a row model whose table gives a KEPT class (synth_rows states ONU-G 256) a known-false
 * entry with attributes — a mode no table of which holds it — reads them as the RESTATEMENT of the module's class (one_class): the
 * module's ONU-G registered, no layout of the entry's own, its default laid on the row's instance there (AOCK67's 65528 in its
 * cig mode), and the build's validator passes; a `replaces` of the kept class (a layout of its own) is refused, naming it */
static u8 driven_admin(void)
{
	const struct me *me = mib_me_find(omcid_test_cli_mib(), 256, 0);
	for (u8 i = 0; me && me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == 6)
			return me->data[me->cls->attrs[i].offset];
	return 0xee;
}

static void t_persona_inst_driven(void)
{
	static const char *const G256 = "{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256,";
	static const char *const D6 = "{\"n\":6,\"hex\":\"01\"}]},{\"class\":262";
	char why[256] = "";
	u32 nk = 0, nbad = 0, nkeep = 0;
	bool ok, ok2, pass, u_unk, u_own, u_def, u_reg;
	u8 adm1 = 0xee, adm2 = 0xee;
	const struct me_class *k;
	const struct omcid_lib_class *lc;
	for (u32 c = 0; c <= 0xffffu; c++) {
		if (omcid_engine_owned((u16)c) || omcid_module_made((u16)c)) {
			nk++;
			if (!omci_me_class_find((u16)c)) {
				nbad++;
				SAY("  persona instances driven: class %u is in the tables and no handler group's\n", (unsigned)c);
			}
		}
		nkeep += omcid_module_keeps((u16)c) != (omci_me_class_find((u16)c) != NULL);
	}
	expect(nk == 16 && !nbad && !nkeep, "persona instances driven: the engine-owned and module-made classes (9 + 7) are each a "
	       "handler group's, and the module keeps exactly the handler groups' classes");
	syn_end();
	/* (1) the known-false entry of the kept ONU-G, its default at attribute 6 01, then 00 */
	ok = plant_tab(G256, "{\"class\":256,\"name\":\"SynthOnuG\",\"known\":false,") && bld(B_NAMED, false);
	k = ok ? mib_class_lookup(omcid_test_cli_mib(), 256) : NULL;
	lc = ok ? omcid_persona_layout(256) : NULL;   /* (the planted entry is the one in force: the document loaded) */
	pass = ok && omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && lc && lc->unknown && !lc->cls.attrs &&
	       lc->def && k && k == omci_me_class_find(256) && !omcid_persona_mib_alone(256) && mib_me_find(omcid_test_cli_mib(), 256, 0) &&
	       !omcid_persona_known(256) && omcid_library_check_tables(omcid_library_current(), why, sizeof why);
	adm1 = ok ? driven_admin() : 0xee;
	u_unk = lc && lc->unknown;   /* (read before the library goes: bld_end frees it) */
	u_own = lc && lc->cls.attrs;
	u_def = lc && lc->def;
	u_reg = k && k == omci_me_class_find(256);
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	ok2 = plant_tab(G256, "{\"class\":256,\"name\":\"SynthOnuG\",\"known\":false,") && strstr(g_tab, D6);
	if (ok2)
		memcpy(strstr(g_tab, D6), "{\"n\":6,\"hex\":\"00\"}]},{\"class\":262", strlen(D6));   /* (01 -> 00, same length) */
	ok2 = ok2 && bld(B_NAMED, false);
	adm2 = ok2 ? driven_admin() : 0xee;
	if (ok2)
		omcid_test_cli_env_end();
	bld_end();
	expect(pass && adm1 == 0x01 && adm2 == 0x00,
	       "persona instances driven: ONU-G (kept) given a known-false entry with attributes by the model's table — the "
	       "restatement: the module's ONU-G registered, not the class for the MIB alone, the class not known there, the "
	       "entry's default laid on the row's instance (attribute 6 01, then 00), and the build's validator passes");
	if (!pass || adm1 != 0x01 || adm2 != 0x00)
		SAY("  persona instances driven: built %d / %d, in force unknown %d own layout %d def %d, registered the module's %d, "
		    "attribute 6 %02x / %02x, the validator said: %s\n", ok, ok2, u_unk, u_own, u_def, u_reg, adm1, adm2,
		    why[0] ? why : "(nothing)");
	/* (2) a layout of its own for the kept ONU-G (replaces, attribute 8 of 2 bytes): kept, and the validator refuses it */
	why[0] = 0;
	ok = plant_tab("{\"n\":8,\"size\":1,\"access\":\"R\"}],\"defaults\":[{\"n\":1,\"hex\":\"414c434c\"}",
		       "{\"n\":8,\"size\":2,\"access\":\"R\"}],\"defaults\":[{\"n\":1,\"hex\":\"414c434c\"}") &&
	     strstr(g_tab, G256);
	if (ok) {
		static char t2[sizeof g_tab];
		char *at = strstr(g_tab, G256);
		snprintf(t2, sizeof t2, "%.*s{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256,\"replaces\":true,%s",
			 (int)(at - g_tab), g_tab, at + strlen(G256));
		memcpy(g_tab, t2, strlen(t2) + 1);
	}
	ok = ok && bld(B_NAMED, false);
	k = ok ? mib_class_lookup(omcid_test_cli_mib(), 256) : NULL;
	expect(ok && k && k == omci_me_class_find(256) && !omcid_library_check_tables(omcid_library_current(), why, sizeof why) &&
	       strstr(why, "class 256") && strstr(why, "makes or drives"),
	       "persona instances driven: ONU-G (kept) given a layout of its own by the model's table (replaces) — the module keeps "
	       "its ONU-G, and the build's validator refuses the model, naming the class");
	if (!ok || !strstr(why, "makes or drives"))
		SAY("  persona instances driven: replaces planted+built %d, the validator said: %s\n", ok, why[0] ? why : "(nothing)");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
}
OMCID_UTEST(t_persona_inst_driven);

/*@ A TEXT MODEL SHARING THE TABLE DOCUMENT of a row model (lib_dist.table_templates: one document per build carries what every
 * model naming it gives, together — the review of M2, D2): synth_text planted to name synth_tables reads the union's MIB-alone
 * layout of 65404 (synth_rows' row) as its class entry, and registers NOTHING from it — a known-false entry's layout registers only
 * where the model's ROWS state the class (omcid_persona.c entry_own); a text model's registration is what it was before part M2 */
static void t_persona_inst_text_shared(void)
{
	static const char *const FROM = "\"mib\":\"synth_text.ini\",\"router_point\":11}";
	static const struct ukv text[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	static char lib[16384];
	char orig[sizeof lib];
	const struct omcid_lib_class *lc;
	const struct me_class *k;
	bool reg = false, ok;
	long n;
	syn_end();
	n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	ok = n > 0 && strstr(orig, FROM) && (size_t)n + 128u < sizeof lib;
	if (ok) {
		const char *at = strstr(orig, FROM);
		snprintf(lib, sizeof lib, "%.*s\"mib\":\"synth_text.ini\",\"router_point\":11,\"oem_tables\":{\"id\":\"synth_tables\",\"sha256\":"
			 "\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}}%s", (int)(at - orig), orig, at + strlen(FROM));
		g_pl_path = SYN_DIR "personas.json";
		g_pl_text = lib;
		ok = kdoc(text);
	}
	if (ok)
		omcid_profile_set(&g_c.prof);
	lc = ok ? omcid_persona_layout(65404) : NULL;
	for (u32 i = 0; ok && (k = omcid_persona_class_at(i)) != NULL; i++)
		reg |= k->class_id == 65404;
	expect(ok && omcid_persona_get() && omcid_persona_get()->mib && lc && lc->unknown && lc->cls.attrs &&
	       !omcid_persona_class(65404) && !omcid_persona_mib_alone(65404) && !reg,
	       "persona instances text shared: a text model naming the table document of a row model reads the union's MIB-alone "
	       "layout of 65404 and registers nothing from it (no row of its states the class)");
	if (!(ok && lc && lc->unknown && lc->cls.attrs) || reg)
		SAY("  persona instances text shared: planted %d, the entry in force %d, registered %d\n", ok, lc && lc->unknown &&
		    lc->cls.attrs, reg);
	omcid_profile_set(NULL);
	syn_end();
}
OMCID_UTEST(t_persona_inst_text_shared);

/*@ AN OEM TABLE WHOSE ATTRIBUTE LIST WAS NOT READ (W1334 part M16, the coordinator's ruling on M15 (b)): gen_oem_classes writes
 * `attrs: null` on a class omcid models as an entry WITHOUT attrs — {class, name, actions}. A TEMPLATE device (synth_text, its text
 * the shape, planted to name synth_tables) takes it: its `actions` word is one more thing an attrs-less entry of a modelled class may
 * carry (omcid_library.c one_class, only_acc), omcid's own layout stands, and the dispatcher answers by the entry's word
 * (omcid_dispatch.c action_absent: under absent_action=2 a Set of ONU-G #0 is answered 2 when the word lacks Set, carried out when
 * it holds it). Still refused: such an entry with `defaults` (a default needs a layout of the entry's), and one of a class omcid
 * does not model (65406: no layout at all) */
static char g_un_lib[16384], g_un_tab[16384];

static bool unread_plant(const char *entry_256, const char *entry_65406)
{
	static const char *const FROM = "\"mib\":\"synth_text.ini\",\"router_point\":11}";
	static char orig[16384], tab[16384];
	long n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	long t = omcid_test_lib_read(NULL, SYN_TAB, tab, sizeof tab);
	const char *at = n > 0 ? strstr(orig, FROM) : NULL;
	const char *a = t > 0 ? strstr(tab, "{\"class\":256,\"name\":\"SynthOnuG\"") : NULL;
	const char *b = a ? strstr(a, ",{\"class\":262,") : NULL;
	const char *c = t > 0 ? strstr(tab, "{\"class\":65406,\"name\":\"SynthCompanion\"") : NULL;
	const char *d = c ? strstr(c, "]}") : NULL;
	if (!at || !a || !b || !c || !d || c < b || (size_t)n + 256u >= sizeof g_un_lib || (size_t)t + 256u >= sizeof g_un_tab)
		return false;
	snprintf(g_un_lib, sizeof g_un_lib, "%.*s\"mib\":\"synth_text.ini\",\"router_point\":11,\"oem_tables\":{\"id\":\"synth_tables\","
		 "\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}}%s", (int)(at - orig), orig,
		 at + strlen(FROM));
	snprintf(g_un_tab, sizeof g_un_tab, "%.*s%s%.*s%s%s", (int)(a - tab), tab, entry_256, (int)(c - b), b,
		 entry_65406 ? entry_65406 : "", entry_65406 ? d + 2 : c);
	g_pl_path = SYN_DIR "personas.json";
	g_pl_text = g_un_lib;
	g_pl2_path = SYN_TAB;
	g_pl2_text = g_un_tab;
	return true;
}

static void unread_end(void)
{
	g_pl2_path = g_pl2_text = NULL;
	syn_end();
}

/* a Set of ONU-G #0 attribute 6 under absent_action=2, the base synth_text, on the module's template (synth_text's own text is a
 * compiler fixture the daemon never builds under pptp: M12 FOR THE ARCHITECT 2): the result (0xff: no build) */
static u8 unread_set(void)
{
	static const struct ukv pol[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_text" },
					  { "gpon.u_t.policy", "absent_action=2" }, { NULL, NULL } };
	u8 res = 0xff;
	if (bld(pol, false)) {
		res = breq(OMCI_ACT_SET, 256, 0, 0x0400);
		omcid_test_cli_env_end();
	}
	bld_end();
	return res;
}

static void t_persona_inst_unread(void)
{
	char why[256] = "";
	bool ok, tok;
	const struct omcid_lib_class *lc;
	bool lay = false, word = false, txt = false;
	u8 s_no = 0xee, s_yes = 0xee;
	static const struct ukv text[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	syn_end();
	/* (1) actions alone (256: Get only) — taken by the template device; omcid's layout; the word the dispatcher reads */
	ok = unread_plant("{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256}", NULL);
	tok = ok && omcid_library_check_tables(syn(), why, sizeof why);
	ok = ok && kdoc(text);
	if (ok)
		omcid_profile_set(&g_c.prof);
	lc = ok ? omcid_persona_layout(256) : NULL;
	txt = ok && omcid_persona_get() && omcid_persona_get()->mib && str_eq(omcid_persona_get()->name, "synth_text");
	if (lc) {
		lay = !lc->cls.attrs && !lc->unknown && !lc->def && !omcid_persona_class(256);
		word = lc->act_word && lc->actions == 256u;
	}
	omcid_profile_set(NULL);
	expect(tok && ok && txt && lay && word,
	       "persona instances unread: a template device's attrs-less entry of a modelled class with its table's actions word "
	       "alone (attrs not read) is taken — no layout of its own, omcid's class, the word in force");
	if (!(tok && ok && lay && word))
		SAY("  persona instances unread: tables %d (%s), loaded %d, the text model in force %d, omcid's layout %d, the word %d\n",
		    tok, why[0] ? why : "-", ok, txt, lay, word);
	unread_end();
	ok = unread_plant("{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256}", NULL);
	s_no = ok ? unread_set() : 0xee;
	unread_end();
	ok = unread_plant("{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":384}", NULL);
	s_yes = ok ? unread_set() : 0xee;
	unread_end();
	expect(s_no == OMCI_MR_NOT_SUPPORTED && s_yes != OMCI_MR_NOT_SUPPORTED && s_yes != 0xff,
	       "persona instances unread: its action answers the entry's — a Set of ONU-G #0 answered 2 under the word without Set "
	       "(256), carried on under the word with it (384)");
	if (s_no != OMCI_MR_NOT_SUPPORTED || s_yes == OMCI_MR_NOT_SUPPORTED || s_yes == 0xff)
		SAY("  persona instances unread: Set under 256 -> %u, under 384 -> %u\n", s_no, s_yes);
	/* (2) defaults beside it, no attrs: still refused; (3) a class omcid does not model with actions alone: still refused */
	why[0] = 0;
	ok = unread_plant("{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256,\"defaults\":[{\"n\":6,\"hex\":\"01\"}]}", NULL);
	tok = ok && !omcid_library_check_tables(syn(), why, sizeof why) && strstr(why, "class 256") &&
	      strstr(why, "a template device's class needs its attrs");
	expect(tok, "persona instances unread: an attrs-less entry of a modelled class with defaults: still refused (a template "
	       "device's class needs its attrs)");
	if (!tok)
		SAY("  persona instances unread: defaults planted %d, the validator said: %s\n", ok, why[0] ? why : "(nothing)");
	unread_end();
	why[0] = 0;
	ok = unread_plant("{\"class\":256,\"name\":\"SynthOnuG\",\"actions\":256}", "{\"class\":65406,\"name\":\"SynthCompanion\","
			  "\"actions\":256}");
	tok = ok && !omcid_library_check_tables(syn(), why, sizeof why) && strstr(why, "class 65406") &&
	      strstr(why, "no attrs, and omcid does not model the class");
	expect(tok, "persona instances unread: a class omcid does not model (65406) with actions alone: still refused (no attrs, "
	       "and omcid does not model the class)");
	if (!tok)
		SAY("  persona instances unread: 65406 planted %d, the validator said: %s\n", ok, why[0] ? why : "(nothing)");
	unread_end();
}
OMCID_UTEST(t_persona_inst_unread);

/*@ THE LOADER'S TEXT BOUNDS (W1334 §5.8 part M6 (iii), W1418 D4) — what the compiler now refuses first: the synthetic index with
 * synth_rows' device label planted one byte over the loader's bound (omcid_library.c device_of: fstr(c, e, "label", 80, …), a
 * text read into vstr's fixed buffer) — the WHOLE library does not load (no device at all, the reason naming the label); at
 * the bound, it loads. The compiler's half: src/presets/lib_dist.py --selftest ("a device label one byte over the loader's
 * bound": refused naming the member, before any unit reads it) */
static char g_tb_lib[32768];
static void t_persona_inst_text_bound(void)
{
	static const char FROM[] = "\"label\":\"Synthetic synth_rows\"";
	static char orig[32768];
	u32 ok = 0;
	long n;
	syn_end();
	n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	for (u32 k = 80; k <= 81; k++) {
		const struct omcid_library *l;
		const char *at = n > 0 ? strstr(orig, FROM) : NULL;
		char lab[96];
		if (!at || (size_t)n + 128u >= sizeof g_tb_lib)
			break;
		memset(lab, 'L', k);
		lab[k] = 0;
		snprintf(g_tb_lib, sizeof g_tb_lib, "%.*s\"label\":\"%s\"%s", (int)(at - orig), orig, lab, at + strlen(FROM));
		syn_end();
		g_pl_path = SYN_DIR "personas.json";
		g_pl_text = g_tb_lib;
		l = syn();
		if (k == 80)
			ok += l && l->loaded && l->ndev > 0 && syn_dev(l, "synth_rows") != NULL;
		else
			ok += l && !l->loaded && l->ndev == 0 && strstr(l->error, "label") != NULL;
		SAY("  persona instances text bound: a device label of %u bytes: %s%s\n", (unsigned)k, l && l->loaded ? "loaded" :
		    "the library did NOT load — ", l && !l->loaded ? l->error : "");
	}
	expect(ok == 2, "persona instances text bound: a device label one byte over the loader's bound loses the WHOLE library (no "
	       "device, the reason naming the label); at the bound it loads");
	syn_end();
}
OMCID_UTEST(t_persona_inst_text_bound);

/*@ ONE READING OF AN ESCAPED CHARACTER (W1334 §5.8 part M7 (a0)) — a label the owner types with é / ç / ñ (and an em dash, an emoji)
 * WRITTEN by the export's JSON writer (common/omng_status.c omng_json_str: each character its \u escape, the pair for the emoji —
 * what the export writes for a device label, omcid_profile.c through omng_json_str) and READ by the loader (vstr -> lib/json jv_str) holds the
 * SAME BYTES at both ends: synth_rows' device label in the synthetic index replaced by the writer's form */
static void t_persona_inst_text_escape(void)
{
	static const char FROM[] = "\"label\":\"Synthetic synth_rows\"";
	static const char LAB[] = "Ca\xc3\xa7\xc3\xa3o \xc3\xb1 caf\xc3\xa9 \xe2\x80\x94 \xf0\x9f\x98\x80";
	static char orig[32768], lib[32768], w[256];
	const struct omcid_library *l;
	const struct omcid_persona *e = NULL;
	strbuf sb;
	long n;
	syn_end();
	sb_init(&sb, w, sizeof w);
	sb_puts(&sb, "\"label\":");
	omng_json_str(&sb, LAB);
	n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	if (n > 0 && !sb.overflow && strstr(w, "\\u00e7") && strstr(w, "\\ud83d\\ude00") && strstr(orig, FROM) &&
	    (size_t)n + strlen(w) < sizeof lib) {
		const char *at = strstr(orig, FROM);
		snprintf(lib, sizeof lib, "%.*s%s%s", (int)(at - orig), orig, w, at + strlen(FROM));
		g_pl_path = SYN_DIR "personas.json";
		g_pl_text = lib;
		l = syn();
		e = l && l->loaded ? syn_dev(l, "synth_rows") : NULL;
		if (!(e && e->label && str_eq(e->label, LAB)))
			SAY("  persona instances escape: the label written as %s read back as %s\n", w, l && !l->loaded ? l->error :
			    e && e->label ? e->label : "(none)");
	}
	expect(e && e->label && str_eq(e->label, LAB),
	       "persona instances escape: a label with é / ç / ñ, an em dash and an emoji written by the export's JSON writer (each a "
	       "\\u escape) is read by the loader as the SAME bytes");
	syn_end();
}
OMCID_UTEST(t_persona_inst_text_escape);
/*@ THE TEXT RULE (W1334 §5.8 part M7 (a), W1419 P1 (ii)) — a model's texts are TEXT: well-formed UTF-8 with no control character
 * (omcid_library.c text_rule, at vstr and the two texts read beside it). Each control character planted where the loader reads
 * a text a person reads is REFUSED by name, the installed document that holds it lost as each is today: (1) the synthetic index
 * with synth_rows' device label (vstr) holding C0 (an escaped U+0001, a tab), DEL, C1 U+0085 (raw and escaped) — the WHOLE
 * library does not load, the reason naming the label —; a two-, three- and four-byte character TAKEN raw or escaped (the export
 * writer's \u00e7, part M7 (a0)), its UTF-8 bytes kept. A text that is not UTF-8 never reaches the rule: raw bytes that are not
 * UTF-8 fail the whole document first (jv_strict: "not one JSON object" — the document named), and every escape reads as its
 * character (a lone \u00c3 is Ã); (2) the index's table label (tabs_of) and a model's table reference's label (oem_link) — the
 * whole library; (3) a class name of the table document (one_class: vstr) — that document, so the device naming it does not
 * attach; (4) synth_vnd's values_not_decoded (rows_body) — that model's rows. The compiler's half: src/presets/lib_dist.py
 * --selftest ("the text rule") */
static char g_tr_lib[32768], g_tr_doc[16384];

/* orig with the first `from` at or after `after` (NULL: the start) replaced by `to` into out; false when either is absent or the
 * result does not fit */
static bool tr_plant(const char *orig, const char *after, const char *from, const char *to, char *out, size_t cap)
{
	const char *a = after ? strstr(orig, after) : orig, *at = a ? strstr(a, from) : NULL;
	if (!at || strlen(orig) - strlen(from) + strlen(to) >= cap)
		return false;
	snprintf(out, cap, "%.*s%s%s", (int)(at - orig), orig, to, at + strlen(from));
	return true;
}

static void t_persona_inst_text_rule(void)
{
	static const char FROM[] = "\"label\":\"Synthetic synth_rows\"";
	/* (said: NULL = refused naming the label; DOC = the document refused at its parse; else the bytes taken) */
	static const char DOC[] = "the library is not one JSON object";
	static const struct { const char *what, *json, *bytes; } L[] = {
		{ "a control character U+0001", "L\\u0001L", NULL }, { "a tab", "L\\tL", NULL }, { "DEL (U+007F)", "L\x7fL", NULL },
		{ "the C1 control U+0085", "L\xc2\x85L", NULL }, { "the C1 control U+009F, escaped", "L\\u009fL", NULL },
		{ "a truncated sequence (raw)", "L\xc3L", DOC }, { "an overlong form (raw)", "L\xc0\xafL", DOC },
		{ "a surrogate (raw)", "L\xed\xa0\x80L", DOC }, { "a lone surrogate escape", "L\\ud800L", DOC },
		{ "a stray continuation byte (raw)", "L\x80L", DOC },
		{ "a two-byte character", "L\xc3\xa7L", "L\xc3\xa7L" }, { "a two-byte character, escaped", "L\\u00e7L", "L\xc3\xa7L" },
		{ "a lone \\u00c3 (the character)", "L\\u00c3L", "L\xc3\x83L" }, { "U+00A0 (past C1)", "L\\u00a0L", "L\xc2\xa0L" },
		{ "a three-byte character", "L\xe2\x80\x94L", "L\xe2\x80\x94L" },
		{ "a four-byte character", "L\xf0\x9f\x98\x80L", "L\xf0\x9f\x98\x80L" },
		{ "a four-byte character, escaped", "L\\ud83d\\ude00L", "L\xf0\x9f\x98\x80L" },
	};
	static char orig[32768], rows[16384];
	const struct omcid_library *l;
	const struct omcid_persona *e;
	char to[128], why[256];
	u32 ok = 0, want = 0;
	long n;
	syn_end();
	n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	/* (1) the device label, every form */
	for (u32 i = 0; i < ARRAY_LEN(L); i++) {
		bool good;
		snprintf(to, sizeof to, "\"label\":\"%s\"", L[i].json);
		syn_end();
		if (n <= 0 || !tr_plant(orig, NULL, FROM, to, g_tr_lib, sizeof g_tr_lib))
			break;
		g_pl_path = SYN_DIR "personas.json";
		g_pl_text = g_tr_lib;
		l = syn();
		e = l && l->loaded ? syn_dev(l, "synth_rows") : NULL;
		if (L[i].bytes == DOC)
			good = l && !l->loaded && l->ndev == 0 && strstr(l->error, DOC) != NULL;
		else if (L[i].bytes)
			good = e && e->label && str_eq(e->label, L[i].bytes);
		else
			good = l && !l->loaded && l->ndev == 0 && strstr(l->error, "device synth_rows: label holds a control character") != NULL;
		want++;
		ok += good;
		if (!good)
			SAY("  persona instances text rule: the device label with %s: %s%s\n", L[i].what, l && l->loaded ? "loaded" :
			    "the library did NOT load — ", l && !l->loaded ? l->error : "");
	}
	expect(ok == ARRAY_LEN(L) && want == ARRAY_LEN(L),
	       "persona instances text rule: a device label holding a control character (C0, a tab, DEL, C1 raw and escaped) loses "
	       "the WHOLE library, the reason naming the label; raw bytes that are not UTF-8 and a lone surrogate escape fail the "
	       "document's parse; a two-, three- and four-byte character is taken raw or escaped, its UTF-8 bytes kept");
	/* (2) the index's table label (tabs_of) and a model's table reference's label (oem_link) */
	{
		/* (the index's table label has the device label's text: planted in the index's oem_tables, past the devices) */
		static const struct { const char *what, *after, *from, *to, *said; } I[] = {
			{ "the index's table label", "\"oem_tables\":[", "\"label\":\"Synthetic synth_rows\"}", "\"label\":\"T\\u0007\"}",
			  "label holds a control character" },
			{ "a model's table reference's label", NULL,
			  "\"oem_tables\":{\"id\":\"synth_tables\",\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}",
			  "\"oem_tables\":{\"id\":\"synth_tables\",\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\","
			  "\"label\":\"T\\u0085\"}", "oem_tables label holds a control character" },
		};
		for (u32 i = 0; i < ARRAY_LEN(I); i++) {
			bool good;
			syn_end();
			if (!tr_plant(orig, I[i].after, I[i].from, I[i].to, g_tr_lib, sizeof g_tr_lib))
				good = false;
			else {
				g_pl_path = SYN_DIR "personas.json";
				g_pl_text = g_tr_lib;
				l = syn();
				good = l && !l->loaded && l->ndev == 0 && strstr(l->error, I[i].said) != NULL;
				if (!good)
					SAY("  persona instances text rule: %s: %s\n", I[i].what, l && l->loaded ? "loaded" : l ? l->error : "-");
			}
			expect(good, i == 0 ? "persona instances text rule: the index's table label holding a control character loses the "
			       "WHOLE library, the reason naming the label" : "persona instances text rule: a model's table reference's label "
			       "holding the C1 control U+0085 (escaped) loses the WHOLE library, the reason naming it");
		}
	}
	/* (3) a class name of the table document: that document, so the device naming it does not attach */
	syn_end();
	why[0] = 0;
	e = NULL;
	if (plant_tab("\"name\":\"SynthBridgeData\"", "\"name\":\"Synth\\u001bData\"")) {
		l = syn();
		e = omcid_library_attach(syn_dev(l, "synth_rows"), why, sizeof why);
	}
	expect(!e && strstr(why, "holds a control character") != NULL,
	       "persona instances text rule: a class name of a table document holding a control character loses that document — "
	       "the device naming it does not attach, the reason said");
	if (e || !strstr(why, "holds a control character"))
		SAY("  persona instances text rule: the table document: %s\n", e ? "ATTACHED" : why);
	/* (4) the rows document's values_not_decoded: that model's rows */
	syn_end();
	why[0] = 0;
	e = NULL;
	n = omcid_test_lib_read(NULL, SYN_DIR "mib_rows/synth_vnd.json", g_tr_doc, sizeof g_tr_doc);
	if (n > 0 && tr_plant(g_tr_doc, NULL, "\"values_not_decoded\":\"the synthetic", "\"values_not_decoded\":\"the\xc2\x9b synthetic",
			      rows, sizeof rows)) {
		g_pl_path = SYN_DIR "mib_rows/synth_vnd.json";
		g_pl_text = rows;
		l = syn();
		e = omcid_library_attach(syn_dev(l, "synth_vnd"), why, sizeof why);
	}
	expect(!e && strstr(why, "values_not_decoded holds a control character") != NULL &&
	       strstr(why, "synth_vnd") != NULL,
	       "persona instances text rule: a rows document's values_not_decoded holding a C1 control loses that model's rows — "
	       "it does not attach, the reason naming the words and the model");
	if (e || !strstr(why, "values_not_decoded"))
		SAY("  persona instances text rule: the rows document: %s\n", e ? "ATTACHED" : why);
	syn_end();
}
OMCID_UTEST(t_persona_inst_text_rule);

/*@ ======================================================================== THE COMPANIONS A ROW MAKES (W1334 §5.8 part M3a)
 * A `parent` row makes its companion BY THE MECHANISM (§5.3 THE MECHANISM "`parent`"): beside each parent the MIB makes — at the
 * build, at an OLT's Create that made its instance — with the parent's id; none for an id of except_ids; gone with the LAST
 * parent that gives it; none for a Create the default policy's store keeps; none while the rows are held; a class the module's
 * own code makes (46) is never the mechanism's. THE KNOWN ANSWERS are the SOURCE rows' (src/presets/test/lib_rows/models/
 * synth_rows.json), written here by hand:
 *   65406  `parent` of 11, 329 and 84 (84's except_ids 0x0202), values {1: abcd}, provisional — a class of the model's own (no
 *          handler: its making drives nothing)
 *   305    `parent` of 45, not_uploaded in mode b, provisional — omcid's class (no init, no update)
 *   46     `parent` of 45 except 0 — MODULE_MADE: the module's bridge makes it, the mechanism never does
 * ONE OLT SESSION (PC[]) on the module's VEIP template (329 #0x0101), mode b, the synthetic table document PLANTED with 84 in
 * its class set (so a Create of 84 the class refuses — no ME 47 at its id — is kept by the default policy's store), run three
 * times: by name (every row in force), every row set aside (-device.instances), the rows held (the automatic device). Every
 * request is answered the same in the three and the driver is told the same (the companions issue no request); no companion
 * is said to have failed. Every check is named "persona instances companions: …" (test/cli_mutants.py IN) */
static const struct { u8 act; u16 cls, inst; } PC[] = {
	{ OMCI_ACT_CREATE, 45, 0x0001 },                                    /* 0: 305 #1 made (hidden in mode b); 46 #1 the module's */
	{ OMCI_ACT_CREATE, 47, 0x0102 }, { OMCI_ACT_CREATE, 84, 0x0102 },   /* 2: 65406 #0x0102 made beside the filter */
	{ OMCI_ACT_CREATE, 47, 0x0202 }, { OMCI_ACT_CREATE, 84, 0x0202 },   /* 4: 84's except_ids: none */
	{ OMCI_ACT_CREATE, 47, 0x0101 }, { OMCI_ACT_CREATE, 84, 0x0101 },   /* 6: given by the VEIP already: not made again */
	{ OMCI_ACT_CREATE, 84, 0x0303 },                                    /* 7: no 47 there: refused, kept by the store: none */
	{ OMCI_ACT_DELETE, 84, 0x0102 },                                    /* 8: its one parent gone: 65406 #0x0102 gone */
	{ OMCI_ACT_DELETE, 84, 0x0101 },                                    /* 9: the VEIP still gives 65406 #0x0101: kept */
	{ OMCI_ACT_DELETE, 45, 0x0001 },                                    /* 10: 305 #1 gone (46 #1 with the module's bridge) */
};
static u32 g_pc_warn, g_pc_issued, g_pc_steps;   /* companions said not made; the driver's requests: all, the session's */
static int (*g_pc_issue)(struct omci_ctx *, u32, void *, u32);
static int (*g_pc_issue_fd)(struct omci_ctx *, int, u32, void *, u32);
static int pc_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	g_pc_issued++;
	return g_pc_issue(ctx, cmd, data, size);
}
static int pc_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	g_pc_issued++;
	return g_pc_issue_fd(ctx, fd, cmd, data, size);
}
static void pc_log(void *user, int prio, const char *line)
{
	(void)user; (void)prio;
	if (strstr(line, "was not made"))
		g_pc_warn++;
}
/* step i of the session: its answer's result (0xff = none) */
static u8 pc_step(u32 i)
{
	static u16 tci = 0x5300;
	u8 c[32], r;
	u32 n = 0, before;
	memset(c, 0, sizeof c);
	if (PC[i].act == OMCI_ACT_CREATE && PC[i].cls == 45) {
		msbp_content(c, 1, 0, 0x8000, 0, 300);
		n = 17;
	} else if (PC[i].act == OMCI_ACT_CREATE && PC[i].cls == 47) {
		mbpcd_content(c, 1, 11, 0x0101, 0);   /* (bridge 1, the VEIP's port) */
		c[2] = (u8)(i + 1u);                  /* (one port number each) */
		n = 14;
	} else if (PC[i].act == OMCI_ACT_CREATE) {
		set_be16(c, 100);                     /* (84: VID 100, forward operation 0x10, one entry) */
		c[24] = 0x10;
		c[25] = 1;
		n = 26;
	}
	before = g_pc_issued;
	r = xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, PC[i].act, PC[i].cls, PC[i].inst, n ? c : NULL, n, g_brsp,
		 &g_br) == 0 && g_br.content_len ? g_br.content[0] : 0xff;
	g_pc_steps += g_pc_issued - before;   /* (the session's own: a check's upload walk reads the UNIs' driver state too) */
	return r;
}
/* the planted table document (84 in its class set), the profile uci resolves to, the build, the driver counted, the log read */
static bool pc_begin(const struct ukv *uci)
{
	struct omcid_oltreq_hooks h;
	struct omci_ctx *ctx;
	syn_end();
	if (!plant_tab("\"known_classes\":{\"v\":[46,", "\"known_classes\":{\"v\":[46,84,") || !bld(uci, false))
		return false;
	ctx = omcid_test_cli_ctx();
	g_pc_issue = ctx->dev_issue;
	g_pc_issue_fd = ctx->dev_issue_fd;
	ctx->dev_issue = pc_issue;
	ctx->dev_issue_fd = pc_issue_fd;
	g_pc_warn = g_pc_issued = g_pc_steps = 0;
	memset(&h, 0, sizeof h);
	h.log = pc_log;
	omcid_oltreq_hooks_set(&h);
	return true;
}
static void pc_end(void)
{
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	ctx->dev_issue = g_pc_issue;
	ctx->dev_issue_fd = g_pc_issue_fd;
	omcid_oltreq_hooks_set(NULL);
	omcid_test_cli_env_end();
	bld_end();
}
/* the session without its checks (set aside / held): every answer, the driver's requests counted */
static bool pc_quiet(const struct ukv *uci, u8 res[ARRAY_LEN(PC)], u32 *issued, u32 *warn, bool *none)
{
	struct mib *m;
	if (!pc_begin(uci)) {
		bld_end();
		return false;
	}
	m = omcid_test_cli_mib();
	*none = !mib_me_find(m, 65406, 0x0101);
	for (u32 i = 0; i < ARRAY_LEN(PC); i++) {
		res[i] = pc_step(i);
		*none = *none && !mib_me_find(m, 65406, 0x0102) && !mib_me_find(m, 65406, 0x0202) && !mib_me_find(m, 305, 1);
	}
	/* (the class is OPEN while its rows are held or set aside: no id of it closed, the default policy answers) */
	*none = *none && !omcid_persona_instances_closed(m, 65406, 0x0202) && !omcid_persona_instances_closed(m, 305, 1);
	*issued = g_pc_steps;
	*warn = g_pc_warn;
	pc_end();
	return true;
}

static void t_persona_inst_parent(void)
{
	u8 res[ARRAY_LEN(PC)], r2[ARRAY_LEN(PC)], r3[ARRAY_LEN(PC)];
	u32 issued, i2 = 0, i3 = 0, w2 = 0, w3 = 0;
	bool n2 = false, n3 = false, ok;
	const struct me *veip_c, *x;
	const struct mib_copy_entry *e;
	struct mib *m;
	if (!pc_begin(B_NAMED)) {
		expect(0, "persona instances companions: synth_rows by name builds (the table document planted with 84 in its class set)");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	/* THE BUILD: 65406 beside the module's VEIP (329 #0x0101), the row's value its image; nothing beside a parent that is not */
	veip_c = mib_me_find(m, 65406, 0x0101);
	e = bup(m, 65406, 0x0101);
	expect(mib_me_find(m, 329, 0x0101) && veip_c && veip_c->data[0] == 0xab && veip_c->data[1] == 0xcd && e &&
	       e->attr_mask == 0x8000 && e->values[0] == 0xab && e->values[1] == 0xcd && !mib_me_next(m, 305, NULL) &&
	       !omcid_persona_instances_closed(m, 65406, 0x0101) && omcid_persona_instances_closed(m, 65406, 0x0102),
	       "persona instances companions: the build makes 65406 #0x0101 beside the module's VEIP (329 #0x0101) — its image the "
	       "row's value (abcd), uploaded with it; no 305 (no bridge yet); the closure: #0x0101 given, #0x0102 (no parent) closed");
	/* THE OLT'S CREATE of a bridge: 305 #1 beside it, the module's own 46 #1 as before */
	res[0] = pc_step(0);
	x = mib_me_find(m, 305, 1);
	expect(res[0] == OMCI_MR_OK && x && (x->flags & OMCI_ME_F_NO_UPLOAD) && !bup(m, 305, 1) && mib_me_find(m, 46, 1) &&
	       !omcid_persona_instances_closed(m, 305, 1),
	       "persona instances companions: the OLT's Create of 45 #1 makes 305 #1 beside it — never uploaded in mode b (the row's "
	       "not_uploaded_in) — and the module makes its own 46 #1 as before; the closure gives 305 #1");
	/* ... of a VLAN filter: 65406 beside it, the row's bytes, read by the OLT */
	res[1] = pc_step(1);
	res[2] = pc_step(2);
	x = mib_me_find(m, 65406, 0x0102);
	ok = res[1] == OMCI_MR_OK && res[2] == OMCI_MR_OK && x && x->data[0] == 0xab && x->data[1] == 0xcd &&
	     breq(OMCI_ACT_GET, 65406, 0x0102, 0x8000) == OMCI_MR_OK && g_br.content[3] == 0xab && g_br.content[4] == 0xcd;
	expect(ok, "persona instances companions: the OLT's Create of 84 #0x0102 (its bridge port first) makes 65406 #0x0102 beside "
	       "it, abcd — and a Get of it answers 0 with abcd");
	if (!ok)
		SAY("  persona instances companions: 47 #0x0102 %u, 84 #0x0102 %u, 65406 #0x0102 %s\n", res[1], res[2], x ? "made" : "absent");
	/* (part M29: an OLT-created parent is never hidden, so its companion is shown — uploaded beside it) */
	x = mib_me_find(m, 65406, 0x0102);
	expect(x && !(x->flags & OMCI_ME_F_NO_UPLOAD) && bup(m, 84, 0x0102) && bup(m, 65406, 0x0102),
	       "persona instances companions: 65406 #0x0102 beside the OLT's 84 #0x0102 is shown — uploaded, as its parent is");
	/* ... at an id of except_ids: none, and the closure says the stock ONT lacks it */
	res[3] = pc_step(3);
	res[4] = pc_step(4);
	expect(res[4] == OMCI_MR_OK && mib_me_find(m, 84, 0x0202) && !mib_me_find(m, 65406, 0x0202) &&
	       omcid_persona_instances_closed(m, 65406, 0x0202),
	       "persona instances companions: 84 #0x0202 (an id of its except_ids) made and NO 65406 #0x0202; the closure: closed");
	/* ... at an id another parent gives already: the same instance, not made again (no failure said) */
	res[5] = pc_step(5);
	res[6] = pc_step(6);
	expect(res[6] == OMCI_MR_OK && mib_me_find(m, 84, 0x0101) && mib_me_find(m, 65406, 0x0101) == veip_c && !g_pc_warn,
	       "persona instances companions: 84 #0x0101 beside the VEIP's id — 65406 #0x0101 the build's own instance, not made "
	       "twice (no companion said not made)");
	/* A CREATE THE STORE KEEPS: no parent in the MIB, no companion */
	res[7] = pc_step(7);
	expect(res[7] == OMCI_MR_OK && !mib_me_find(m, 84, 0x0303) && omcid_accept_kind(84, 0x0303, NULL) == 1 &&
	       !mib_me_find(m, 65406, 0x0303),
	       "persona instances companions: 84 #0x0303 with no bridge port — refused by its class, kept by the default policy's store "
	       "(answered 0, never in the MIB) — makes NO 65406 #0x0303");
	/* THE DELETE: the companion goes with its last parent */
	res[8] = pc_step(8);
	res[9] = pc_step(9);
	expect(res[8] == OMCI_MR_OK && !mib_me_find(m, 65406, 0x0102) && omcid_persona_instances_closed(m, 65406, 0x0102) &&
	       res[9] == OMCI_MR_OK && mib_me_find(m, 65406, 0x0101) == veip_c && !omcid_persona_instances_closed(m, 65406, 0x0101),
	       "persona instances companions: the Delete of 84 #0x0102 takes 65406 #0x0102 with it (closed again); the Delete of 84 "
	       "#0x0101 leaves 65406 #0x0101, which the VEIP still gives");
	res[10] = pc_step(10);
	expect(res[10] == OMCI_MR_OK && !mib_me_find(m, 45, 1) && !mib_me_find(m, 305, 1) && !mib_me_find(m, 46, 1) &&
	       omcid_persona_instances_closed(m, 305, 1),
	       "persona instances companions: the Delete of 45 #1 takes 305 #1 with it (and the module's 46 #1 as before); closed");
	issued = g_pc_steps;   /* (the session's driver requests: the runs below compare against these) */
	/* THE MODULE'S OWN CLASS: told of a bridge the module's code made no 46 for (a direct MIB create), the mechanism makes 305 and
	 * never 46 — the module makes 46, at the OLT's Create (above) */
	(void)mib_me_create(m, 45, 0x0005, NULL);
	omcid_persona_companions_made(omcid_test_cli_ctx(), m, 45, 0x0005);
	expect(mib_me_find(m, 305, 0x0005) && !mib_me_find(m, 46, 0x0005),
	       "persona instances companions: the mechanism told of 45 #5 makes 305 #5 and never 46 #5 (MODULE_MADE: the module's)");
	/* A REBUILT MIB (the OLT's MIB reset): the companions made once again — one 65406, beside the VEIP; 45 #5 gone with its 305 —
	 * and the build's companions asked again of the built MIB make nothing more */
	{
		u32 cnt_a = 0, cnt_b = 0, warned;
		struct me *p;
		(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		for (p = mib_me_next(m, 65406, NULL); p; p = mib_me_next(m, 65406, p))
			cnt_a++;
		warned = g_pc_warn;
		omcid_persona_companions_build(omcid_test_cli_ctx(), m);
		for (p = mib_me_next(m, 65406, NULL); p; p = mib_me_next(m, 65406, p))
			cnt_b++;
		expect(cnt_a == 1 && cnt_b == 1 && g_pc_warn == warned && mib_me_find(m, 65406, 0x0101) &&
		       !mib_me_next(m, 305, NULL) && !mib_me_find(m, 45, 5),
		       "persona instances companions: a rebuilt MIB (the OLT's MIB reset) holds 65406 once, beside the VEIP; the build's "
		       "companions asked again of the built MIB make nothing more and try nothing (none said not made)");
		if (cnt_a != 1 || cnt_b != 1 || g_pc_warn != warned)
			SAY("  persona instances companions: after the MIB reset %u 65406 instance(s), after a second build pass %u (%u "
			    "said not made)\n", (unsigned)cnt_a, (unsigned)cnt_b, (unsigned)(g_pc_warn - warned));
	}
	expect(!g_pc_warn, "persona instances companions: no companion was said not made");
	pc_end();
	/* THE SAME SESSION, every row set aside and the rows held: the same answers, the same driver requests, no companion */
	expect(pc_quiet(B_OFF, r2, &i2, &w2, &n2) && pc_quiet(B_AUTO, r3, &i3, &w3, &n3) && !memcmp(res, r2, sizeof res) &&
	       !memcmp(res, r3, sizeof res) && i2 == issued && i3 == issued && n2 && n3 && !w2 && !w3,
	       "persona instances companions: the session with every row set aside and with the rows held (automatic) — every "
	       "answer the same, the driver told the same (the companions issue no request), no companion made, the classes open");
	if (memcmp(res, r2, sizeof res) || memcmp(res, r3, sizeof res) || i2 != issued || i3 != issued || !n2 || !n3)
		SAY("  persona instances companions: driver requests %u / aside %u / held %u; none aside %d held %d\n", (unsigned)issued,
		    (unsigned)i2, (unsigned)i3, n2, n3);
}
OMCID_UTEST(t_persona_inst_parent);

/*@ ================================================== A COMPANION TAKES ITS PARENT INSTANCE'S HIDDEN BIT (W1433 §2, part M29)
 * The companion a `parent` row makes is hidden where its row says so in the mode (as built) OR where NO parent of its row at
 * that id is shown — each parent INSTANCE's own bit (OMCI_ME_F_NO_UPLOAD), never its class's upload property. synth_rows by
 * name on the module's VEIP template (its `? 11 0x0101` line hidden, 329 #0x0101 and 158 #0 shown), its compiled rows document
 * PLANTED per case (sl_plant) — the known answers are the rule's, written here by hand:
 *   (a) 65406 beside 11 alone                       hidden (a template's hidden line)
 *   (b) 65406 beside 11 and 329, as shipped          shown  (two parent classes, one shown — t_persona_inst_parent's build)
 *   (c) 65406 beside 65400 (a list row)          hidden beside #3 (its row hides it in mode b), shown beside #1 / #2
 *   (d) 305 beside 65406 (its own not_uploaded dropped), 65406 beside 11 alone: hidden (a companion beside a hidden companion:
 *       the chain) — 65406 as shipped: shown
 *   (e) 65406 beside 158 alone                       shown  (158 #0 is shown; its CLASS uploads no instance)
 * (An OLT-created parent gives a shown companion: t_persona_inst_parent.) Every hidden companion stays in the MIB, given by the
 * closure, and a Get of it is answered with the row's bytes (as a hidden line is). Every check is named "persona instances
 * companions hidden: …" (test/cli_mutants.py IN) */
#define PH_R65406 "\"parents\":[{\"class\":11},{\"class\":329},{\"class\":84,\"except_ids\":[514]}]"
#define PH_R305 "\"parents\":[{\"class\":45}],\"not_uploaded\":true,\"not_uploaded_in\":[\"b\"]"
static bool sl_plant(const char *model, const char *from, const char *to, const char *from2, const char *to2);   /* (below) */
/* the planted build (from -> to, from2 -> to2 in synth_rows' compiled rows document; from NULL: as shipped) -> its MIB */
static struct mib *ph_build(const char *from, const char *to, const char *from2, const char *to2)
{
	syn_end();
	if (from && !sl_plant("synth_rows", from, to, from2, to2))
		return NULL;
	return bld(B_NAMED, false) && omcid_persona_get() ? omcid_test_cli_mib() : NULL;
}
/* (cls, inst) is in the MIB, hidden (or not), uploaded exactly when shown, given by the closure */
static bool ph_is(struct mib *m, u16 cls, u16 inst, bool hidden)
{
	const struct me *x = m ? mib_me_find(m, cls, inst) : NULL;
	bool ok = x && !!(x->flags & OMCI_ME_F_NO_UPLOAD) == hidden && !bup(m, cls, inst) == hidden &&
		  !omcid_persona_instances_closed(m, cls, inst);
	if (!ok)
		SAY("  persona instances companions hidden: %u #0x%04x %s, flags 0x%x, uploaded %d (want hidden %d)\n", (unsigned)cls,
		    (unsigned)inst, x ? "made" : "absent", x ? (unsigned)x->flags : 0u, m && bup(m, cls, inst) ? 1 : 0, hidden);
	return ok;
}
static void t_persona_inst_parent_hidden(void)
{
	struct mib *m;
	const struct me *p;
	struct omcid_attr_shown cs = { 0 };
	/* (a) beside a template's hidden line */
	m = ph_build(PH_R65406, "\"parents\":[{\"class\":11}]", NULL, NULL);
	p = m ? mib_me_find(m, 11, 0x0101) : NULL;
	expect(p && (p->flags & OMCI_ME_F_NO_UPLOAD) && ph_is(m, 65406, 0x0101, true) &&
	       breq(OMCI_ACT_GET, 65406, 0x0101, 0x8000) == OMCI_MR_OK && g_br.content[3] == 0xab && g_br.content[4] == 0xcd,
	       "persona instances companions hidden: 65406 beside the template's hidden 11 #0x0101 alone is made hidden — out of the "
	       "upload, in the MIB, given by the closure, a Get answered with the row's abcd");
	bld_end();
	/* (b) two parent classes, one shown */
	m = ph_build(NULL, NULL, NULL, NULL);
	p = m ? mib_me_find(m, 329, 0x0101) : NULL;
	expect(p && !(p->flags & OMCI_ME_F_NO_UPLOAD) && ph_is(m, 65406, 0x0101, false),
	       "persona instances companions hidden: 65406 beside the hidden 11 and the shown 329 (both #0x0101) is shown");
	bld_end();
	/* (c) beside a list row's instances: 65400 #3, which its row hides in mode b (in force: no OLT kept, the last mode), and
	 * #1 / #2, shown */
	m = ph_build(PH_R65406, "\"parents\":[{\"class\":65400}]", NULL, NULL);
	expect(m && ph_is(m, 65400, 3, true) && ph_is(m, 65406, 3, true) && ph_is(m, 65400, 1, false) &&
	       ph_is(m, 65406, 1, false) && ph_is(m, 65406, 2, false),
	       "persona instances companions hidden: 65406 beside 65400 #3, which its row hides, is made hidden; beside the shown "
	       "65400 #1 / #2, shown");
	bld_end();
	/* (d) the chain: a companion beside a hidden companion */
	m = ph_build(PH_R65406, "\"parents\":[{\"class\":11}]", PH_R305, "\"parents\":[{\"class\":65406}]");
	expect(m && ph_is(m, 65406, 0x0101, true) && ph_is(m, 305, 0x0101, true),
	       "persona instances companions hidden: 305 beside the hidden companion 65406 #0x0101 is made hidden (the chain)");
	bld_end();
	m = ph_build(PH_R305, "\"parents\":[{\"class\":65406}]", NULL, NULL);
	expect(m && ph_is(m, 65406, 0x0101, false) && ph_is(m, 305, 0x0101, false),
	       "persona instances companions hidden: 305 beside the shown companion 65406 #0x0101 is shown");
	bld_end();
	/* (e) the parent's INSTANCE, not its class: 158's class uploads no instance, 158 #0 is shown */
	m = ph_build(PH_R65406, "\"parents\":[{\"class\":158}]", NULL, NULL);
	p = m ? mib_me_find(m, 158, 0) : NULL;
	if (p)
		omcid_attr_shown(m, p->cls, 0, &cs);
	expect(p && !(p->flags & OMCI_ME_F_NO_UPLOAD) && !cs.uploaded && !bup(m, 158, 0) && ph_is(m, 65406, 0, false),
	       "persona instances companions hidden: 65406 beside 158 #0 — shown, though no upload carries 158 (its class's "
	       "property, not the instance's bit) — is shown");
	bld_end();
}
OMCID_UTEST(t_persona_inst_parent_hidden);

/*@ ================================================================================ A MODE NOT KNOWN (W1334 §5.8 part M1c)
 * W1416's ruling 1 rests on an INFERENCE from the loader's code (mib_unknown_of and rows_named_of read their members apart):
 * that THE loader takes `mib_not_known` beside a model's rows, with no text. synth_rows_nk (modes a — an identified OLT that
 * is not ALCL — and b; mode b's MIB stated not known; rows 2 #0 and 157 #1 naming no mode, 157 #2 of mode a) is built here
 * in both modes, and synth_text_cfg (a text stating configuration, builds and mode b not known) resolved. The known answers are
 * the SOURCE's (src/presets/test/lib_rows/models/synth_rows_nk.json, synth_text_cfg.json), written here by hand */
static const struct ukv B_NK[] = { { "gpon.onu.persona", "synth_rows_nk" }, { NULL, NULL } };
static const struct ukv B_TCFG[] = { { "gpon.onu.persona", "synth_text_cfg" }, { NULL, NULL } };

/* persona.mode of the running profile as the status renders it (omcid_olt_mode_render): its name and mib_known */
static bool mode_is(const char *name, bool known)
{
	static char doc[1024];
	char nm[24] = "";
	struct omcid_rbjson j;
	struct jv root, v;
	bool k = !known;
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	sb_putc(&sb, '{');
	omcid_olt_mode_render(omcid_rbjson_init(&j, &sb, false), "mode", &g_c.prof);
	sb_putc(&sb, '}');
	if (!sb_ok(&sb))
		return false;
	root = jv_at(doc, doc + sb.len);
	if (jv_get(root, "mode.name", &v))
		(void)jv_str(v, nm, sizeof nm);
	if (jv_get(root, "mode.mib_known", &v))
		(void)jv_bool(v, &k);
	if (!str_eq(nm, name) || k != known)
		SAY("  persona instances not known: persona.mode %.*s\n", (int)sb.len, doc);
	return str_eq(nm, name) && k == known;
}

static void t_persona_inst_nk(void)
{
	const struct omcid_library *l;
	const struct omcid_persona *e, *t;
	struct mib *m;
	bool ok;
	syn_end();
	omcid_olt_reset();
	l = syn();
	e = syn_dev(l, "synth_rows_nk");
	t = syn_dev(l, "synth_text_cfg");
	expect(e && e->rows_named && !e->mib && e->nmib_unknown == 1 && str_eq(e->mib_unknown[0], "b") && t && !t->rows_named &&
	       t->mib && t->nmib_unknown == 1 && str_eq(t->mib_unknown[0], "b"),
	       "persona instances not known: THE loader takes mib_not_known beside rows and no text (synth_rows_nk: its rows named, "
	       "mode b not known) and beside a text stating configuration + builds (synth_text_cfg: its text, no rows, mode b not known)");
	/* (1) BY NAME, no OLT kept: the model's last mode, b — stated not known */
	if (!bld(B_NK, false)) {
		expect(0, "persona instances not known: synth_rows_nk by name builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	ok = omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows_nk") && omcid_mode_of(omcid_persona_get()) == 1 &&
	     mib_me_find(m, 2, 0) && mib_me_find(m, 157, 1) && bup(m, 157, 1) && !mib_me_find(m, 157, 2) &&
	     omcid_persona_instances_closed(m, 157, 2) && mode_is("b", false);
	expect(ok, "persona instances not known: mode b, stated not known — the rows that name no mode are its MIB (2 #0, 157 #1 made "
	       "and uploaded), mode a's row is not (157 #2 not made, closed), persona.mode.mib_known false");
	if (!ok)
		SAY("  persona instances not known: mode b: in force %s, mode %d, 2 #0 %d, 157 #1 %d, 157 #2 %d\n",
		    omcid_persona_get() ? omcid_persona_get()->name : "-", omcid_mode_of(omcid_persona_get()), !!mib_me_find(m, 2, 0),
		    !!mib_me_find(m, 157, 1), !!mib_me_find(m, 157, 2));
	omcid_test_cli_env_end();
	/* (2) MODE a: an OLT kept (identified, not ALCL) and the MIB built again — the mode the model knows */
	if (omcid_test_cli_env(B_TMPL)) {
		m = omcid_test_cli_mib();
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		omcid_test_olt_row(m, "HWTC", NULL);
		omcid_olt_set(m);
		(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		ok = omcid_mode_of(omcid_persona_get()) == 0 && mib_me_find(m, 2, 0) && mib_me_find(m, 157, 1) &&
		     mib_me_find(m, 157, 2) && bup(m, 157, 2) && mode_is("a", true);
		expect(ok, "persona instances not known: mode a (an OLT kept, not ALCL), known — its row made and uploaded too (157 #2), "
		       "persona.mode.mib_known true");
		if (!ok)
			SAY("  persona instances not known: mode a: mode %d, 157 #2 %d (closed %d), the load %u: %s\n",
			    omcid_mode_of(omcid_persona_get()), !!mib_me_find(m, 157, 2), omcid_persona_instances_closed(m, 157, 2),
			    (unsigned)omcid_test_cli_tmpl_res()->err_line, omcid_test_cli_tmpl_res()->msg ? omcid_test_cli_tmpl_res()->msg : "-");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances not known: mode a builds");
	}
	bld_end();
	/* (3) the text stating configuration + builds: in force as a text, its mode b not known */
	ok = kdoc(B_TCFG) && str_eq(kj("name"), "synth_text_cfg") && str_eq(kj("base.instances.known"), "text") &&
	     str_eq(kj("mode.name"), "b") && str_eq(kj("mode.mib_known"), "false");
	expect(ok, "persona instances not known: synth_text_cfg in force as a TEXT (base.instances.known text) — configuration and "
	       "builds are no rows — in mode b, mib_known false");
	if (!ok)
		SAY("  persona instances not known: synth_text_cfg: name %s, instances %s, mode %s\n", kj("name"),
		    kj("base.instances"), kj("mode"));
	syn_end();
}
OMCID_UTEST(t_persona_inst_nk);

/*@ ========================================================================= THE MODULE'S OWN COMPANIONS (W1334 §5.8 part M3b)
 * A companion the MODULE'S own code makes (§5.3 THE BINDING "A companion"): made exactly as before; where a `parent` row in force
 * gives it, the model's bytes — the row's values — laid into its stored image and laid again after the module's own code
 * rewrites what it presents, never handed to a handler; where no row in force gives it and its class is decoded, the module's
 * alone: not uploaded, a request naming it answered as for an instance the stock ONT lacks; shown under an open class. THE KNOWN
 * ANSWERS are the SOURCE rows' (src/presets/test/lib_rows/models/), written here by hand:
 *   synth_rows       46 `parent` of 45 except 0, values {2: 0000, 5: 00, 7: 0002}, provisional: the module makes 46 beside the
 *                    OLT's 45 (msbp_create) and computes 2 (the 45's priority, here 8000) and 5 (the bridge's port count)
 *                    into every read of it (its getter, run by the accessor — part M6); 46 #0 (except_ids) no row gives —
 *                    its class decoded by the row: hidden; 48 not_decoded, so every class no row states is open: 79 / 48 / 49 /
 *                    50 beside a 47 shown, nothing laid
 *   synth_file_rows  48 `parent` of 47, values {2: 05}, and 303 `parent` of 302, values {3: 07}, model: the module makes 48
 *                    beside the OLT's 47 and 303 / 304 beside its 302, and their Get hooks answer 48.2 as 0 (bpdd_hook) and 303
 *                    zeroed but its attribute 2 (meps_hook); its text is the shape — every other class decoded —, so 46 beside a
 *                    45, 79 / 49 / 50 beside a 47 and 304 beside a 302 (no row gives them): hidden
 * Every check is named "persona instances module companions: …" (test/cli_mutants.py IN) */
static u16 g_mc_tci = 0x5600;
static u32 g_mc_issued;
static int (*g_mc_issue)(struct omci_ctx *, u32, void *, u32);
static int (*g_mc_issue_fd)(struct omci_ctx *, int, u32, void *, u32);
static int mc_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	g_mc_issued++;
	return g_mc_issue(ctx, cmd, data, size);
}
static int mc_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	g_mc_issued++;
	return g_mc_issue_fd(ctx, fd, cmd, data, size);
}
static bool mc_begin(const struct ukv *uci, bool own)
{
	struct omci_ctx *ctx;
	syn_end();
	if (!bld(uci, own))
		return false;
	ctx = omcid_test_cli_ctx();
	g_mc_issue = ctx->dev_issue;
	g_mc_issue_fd = ctx->dev_issue_fd;
	ctx->dev_issue = mc_issue;
	ctx->dev_issue_fd = mc_issue_fd;
	g_mc_issued = 0;
	return true;
}
static void mc_end(void)
{
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	ctx->dev_issue = g_mc_issue;
	ctx->dev_issue_fd = g_mc_issue_fd;
	omcid_test_cli_env_end();
	bld_end();
}
/* the OLT's Create of a bridge (45, priority 8000) / a bridge port (47 of bridge 1 on tp / ptr) / a MEP (302, its 21
 * set-by-create bytes zero): its result (0xff = none) */
static u8 mc_create(u16 cls, u16 inst, u8 tp, u16 ptr)
{
	u8 c[21];
	u32 n = 17;
	if (cls == 45) {
		msbp_content(c, 1, 0, 0x8000, 0, 300);
	} else if (cls == 302) {
		memset(c, 0, sizeof c);
		n = 21;
	} else {
		mbpcd_content(c, 1, tp, ptr, 0);
		c[2] = (u8)inst;   /* (one port number each) */
		n = 14;
	}
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), g_mc_tci++, OMCI_ACT_CREATE, cls, inst, c, n, g_brsp, &g_br) == 0 &&
	       g_br.content_len ? g_br.content[0] : 0xff;
}
/* attribute n's bytes in the upload (every record of the instance, its mask walked by the class's attribute sizes); NULL = absent */
static const u8 *mc_up(struct mib *m, u16 cls, u16 inst, u8 n)
{
	const struct me *me = mib_me_find(m, cls, inst);
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; me && me->cls && i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		u32 off = 0;
		if (!e || e->class_id != cls || e->instance != inst || !(e->attr_mask & omci_attr_bit(n)))
			continue;
		for (u8 a = 1; a <= 16; a++) {
			const struct me_attr *at = NULL;
			if (!(e->attr_mask & omci_attr_bit(a)))
				continue;
			for (u8 k = 0; k < me->cls->nattr; k++)
				if (me->cls->attrs[k].number == a)
					at = &me->cls->attrs[k];
			if (!at)
				return NULL;
			if (a == n)
				return e->values + off;
			off += at->size;
		}
	}
	return NULL;
}
/* a Get of (cls, inst) attribute mask: its whole answer's first 32 bytes into out, the result returned */
static u8 mc_get(u16 cls, u16 inst, u16 mask, u8 out[32])
{
	u8 r = breq(OMCI_ACT_GET, cls, inst, mask);
	memset(out, 0, 32);
	memcpy(out, g_br.content, g_br.content_len < 32 ? g_br.content_len : 32);
	return r;
}
/* the hidden companion: not uploaded, and a Get of it answered byte for byte as a Get of an instance of its class nobody made */
static bool mc_hidden_as_absent(struct mib *m, u16 cls, u16 inst, u16 absent, u16 mask)
{
	u8 a[32], b[32], ra = mc_get(cls, inst, mask, a), rb = mc_get(cls, absent, mask, b);
	bool ok = mib_me_find(m, cls, inst) && !mib_me_find(m, cls, absent) && !bup(m, cls, inst) && ra == rb && !memcmp(a, b, 32);
	if (!ok)
		SAY("  persona instances module companions: %u #0x%04x made %d uploaded %d, Get %u vs %u for #0x%04x\n", (unsigned)cls,
		    (unsigned)inst, !!mib_me_find(m, cls, inst), !!bup(m, cls, inst), ra, rb, (unsigned)absent);
	return ok;
}

/* session A on synth_rows (the module's VEIP template, mode b): on = the 46 row in force (by name), else held or set
 * aside — what the session does is the same, what it shows differs; *drv the driver's requests of the session */
static bool mc_session_a(const struct ukv *uci, bool on, u32 *drv)
{
	struct mib *m;
	const struct me *b1, *b0;
	const u8 *u2, *u5, *u7;
	u8 g[32];
	bool ok;
	if (!mc_begin(uci, false)) {
		expect(0, "persona instances module companions: synth_rows builds");
		bld_end();
		return false;
	}
	m = omcid_test_cli_mib();
	ok = mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(45, 0, 0, 0) == OMCI_MR_OK &&
	     mc_create(47, 0x0102, 11, 0x0101) == OMCI_MR_OK;
	b1 = mib_me_find(m, 46, 1);
	b0 = mib_me_find(m, 46, 0);
	*drv = g_mc_issued;
	if (on) {
		/* THE MAKING: the stored image of the module's 46 #1 holds the row's bytes (7 = 0002; 2 and 5 are 0000 / 00 either way:
		 * the module stores no value there); 46 #0 (except_ids) none */
		expect(ok && b1 && b0 && get_be16(b1->data + 23) == 0x0002 && get_be16(b0->data + 23) == 0,
		       "persona instances module companions: the OLT's Creates of 45 #1 / #0 and 47 #0x0102 carried out; the module made 46 "
		       "#1 and the model's bytes are in its stored image (attribute 7 0002), 46 #0 (except_ids) made as before, nothing laid");
		/* THE REWRITE: the module's getter computes 2 and 5 into every read of 46 — the row's bytes laid again after it */
		expect(mc_get(46, 1, 0x4a00, g) == OMCI_MR_OK && get_be16(g + 1) == 0x4a00 && get_be16(g + 3) == 0x0000 && g[5] == 0 &&
		       get_be16(g + 6) == 0x0002,
		       "persona instances module companions: a Get of 46 #1 attributes 2, 5, 7 answers the model's 0000, 00, 0002 — laid "
		       "again after the module's getter (2 = the 45's priority 8000, 5 = the port count)");
		u2 = mc_up(m, 46, 1, 2);
		u5 = mc_up(m, 46, 1, 5);
		u7 = mc_up(m, 46, 1, 7);
		expect(u2 && u5 && u7 && get_be16(u2) == 0 && !*u5 && get_be16(u7) == 0x0002,
		       "persona instances module companions: the MIB upload carries 46 #1 with the model's bytes (2 0000, 5 00, 7 0002)");
		/* THE HIDDEN COMPANION: 46 #0 — its class decoded (the row in force), no row gives the id (except_ids) */
		expect(b0 && omcid_persona_companion_hidden(m, b0) && !omcid_persona_companion_hidden(m, b1) &&
		       mc_hidden_as_absent(m, 46, 0, 0x0777, 0x4000),
		       "persona instances module companions: 46 #0, which no row in force gives, of a decoded class, is the module's alone — "
		       "not uploaded, a Get of it answered as one of 46 #0x0777, which nobody made; 46 #1 shown");
	} else {
		/* HELD / SET ASIDE: the class open — the module's own companions as before: its values, every one shown */
		expect(ok && b1 && b0 && get_be16(b1->data + 23) == 0 && mc_get(46, 1, 0x4000, g) == OMCI_MR_OK &&
		       get_be16(g + 3) == 0x8000 && bup(m, 46, 0) && mc_get(46, 0, 0x4000, g) == OMCI_MR_OK &&
		       !omcid_persona_companion_hidden(m, b0),
		       "persona instances module companions: with the 46 row held or set aside (the class open) the module's 46 as before "
		       "— attribute 7 0000, 2 the 45's priority 8000 — and 46 #0 shown (uploaded, a Get answered 0)");
	}
	/* AN OPEN CLASS (synth_rows names 48 not_decoded, so no class it does not state is decoded): 47's companions shown */
	expect(ok && bup(m, 79, 0x0102) && bup(m, 48, 0x0102) && bup(m, 49, 0x0102) && breq(OMCI_ACT_GET, 48, 0x0102, 0x4000) ==
	       OMCI_MR_OK && !omcid_persona_companion_hidden(m, mib_me_find(m, 48, 0x0102)),
	       "persona instances module companions: beside the OLT's 47 #0x0102 the module's 79 / 48 / 49 shown under open classes "
	       "(uploaded, a Get of 48 answered 0)");
	mc_end();
	return ok;
}

static void t_persona_inst_module(void)
{
	u32 d_on = 0, d_held = 0, d_off = 0;
	struct mib *m;
	const struct me *p48, *p303;
	const u8 *u;
	u8 g[32], r302, r303;
	bool ok;
	/* session A: by name (the 46 row in force), on the automatic device (held), by name with -device.instances (set aside) */
	ok = mc_session_a(B_NAMED, true, &d_on) & mc_session_a(B_AUTO, false, &d_held) & mc_session_a(B_OFF, false, &d_off);
	expect(ok && d_on == d_held && d_on == d_off && d_on > 0,
	       "persona instances module companions: the driver told the same with the row in force, held and set aside — the laid "
	       "bytes reach no handler (every Create carried out the same)");
	if (d_on != d_held || d_on != d_off)
		SAY("  persona instances module companions: driver requests %u / held %u / aside %u\n", (unsigned)d_on,
		    (unsigned)d_held, (unsigned)d_off);
	/* session B on synth_file_rows by name (its text the shape: every class it does not state by a row is decoded) */
	if (!mc_begin(B_FILE, true)) {
		expect(0, "persona instances module companions: synth_file_rows builds on its text");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	ok = mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, 1, 0x0101) == OMCI_MR_OK;
	p48 = mib_me_find(m, 48, 0x0102);
	u = mc_up(m, 48, 0x0102, 2);
	expect(ok && p48 && p48->data[24] == 0x05 && mc_get(48, 0x0102, 0x4000, g) == OMCI_MR_OK && g[3] == 0x05 && u && *u == 0x05,
	       "persona instances module companions: the module's 48 beside the OLT's 47 holds the row's 05 at attribute 2 — in its "
	       "stored image, in the upload, and in a Get, laid again after the module's Get hook (which answers 0)");
	expect(ok && mc_hidden_as_absent(m, 46, 1, 0x0777, 0x4000) && mc_hidden_as_absent(m, 79, 0x0102, 0x0777, 0x8000) &&
	       mc_hidden_as_absent(m, 49, 0x0102, 0x0777, 0x8000),
	       "persona instances module companions: under a text that is the shape, the module's 46 beside the 45 and 79 / 49 beside "
	       "the 47 (no row gives them) are the module's alone — not uploaded, a Get answered as for an instance nobody made");
	/* ... and beside the OLT's MEP: 303 holds the row's 07 at attribute 3 (its Get hook zeroes the answer), 304 hidden */
	r302 = mc_create(302, 1, 0, 0);
	p303 = mib_me_find(m, 303, 1);
	r303 = mc_get(303, 1, 0x2000, g);
	ok = r302 == OMCI_MR_OK && p303 && p303->data[7] == 0x07 && r303 == OMCI_MR_OK && g[3] == 0x07;
	if (!ok)
		SAY("  persona instances module companions: 302 #1 %u; 303 #1 %s (stored 3 = %02x), Get %u (%02x)\n", r302,
		    p303 ? "made" : "absent", p303 ? p303->data[7] : 0, r303, g[3]);
	expect(ok && mc_hidden_as_absent(m, 304, 1, 0x0777, 0x8000),
	       "persona instances module companions: the module's 303 beside the OLT's 302 holds the row's 07 at attribute 3 — stored, "
	       "and in a Get after the module's Get hook (which zeroes it); stock2's 303 uploads none of its attributes — and its 304, "
	       "which no row gives, is hidden");
	mc_end();
}
OMCID_UTEST(t_persona_inst_module);

/*@ ============================================= THE ACCESSOR AND THE MAKE SIDE, WALKED (W1334 §5.8 part M6, W1418 B3)
 * THE READ SIDE IN ONE PLACE: the model's bytes of a module-made companion are laid where every getter is run from — THE
 * ACCESSOR (omcid_mib.c omcid_me_data_read: an OLT's Get through omcid_me_getters_get, the owner's read-out, an AVC's value; and
 * the upload's me_copy) and the misc group's one get-hook site — never by a getter of its own. So (1) A GETTER PLANTED on a
 * second module-made class (48: a copy of its class with a data_read that writes 48.1[0] = ab and 48.2 = 09, and the accessor's
 * Get) is laid with no line of its own: its byte at 48.1 shows (the getter ran), the row's 05 at 48.2 (synth_file_rows' 48
 * row) in the Get, the upload and the read-out; (2) the read side lays only at an attribute the OLT cannot write: the module's
 * 79 under synth_rows_cfg2's row holds its table's default 1 = 01 from the making, and once 79.1 (writable) holds 02 — as an
 * OLT's Set stores it — the upload and the read-out show 02. THE MAKE SIDE: every class of the module-made table (walked through omcid_module_made over
 * every class number) made by the module's own code beside its parent (MM_PARENT: the test's making of each — a class the walk
 * cannot make FAILS) holds a LAID byte where a row in force gives it: its stored image differs from the same making with the
 * rows set aside. A class whose every attribute is a table holds no byte a lay can reach (a value or a default is never at a
 * table attribute: 49 / 50 / 304 in omcid's class) — said from its class, never listed; any other class with no laid byte
 * FAILS. THE READ SIDE OF THE SAME TABLE (W1334 part M7 (b), M6.md F3 / D4): every class of the module-made table keeps an OLT's
 * Get THROUGH THE ACCESSOR — its Get slot is omcid_me_getters_get (the accessor runs its data_read), the misc group's Get (its
 * one get-hook site: the Get pointer of the classes that keep a misc get hook and are NOT module-made, read from the registry,
 * never named), or omci_generic_get on a class with no getter at all (no data_read, no hook: the stored image IS the answer, laid
 * at the making). A class whose Get calls its getter itself FAILS — shown on a planted 48 whose Get does exactly that. Every
 * check is named "persona instances module companions: …" (test/cli_mutants.py IN) */
static const struct ukv B_FILE_OFF[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_file_rows" },
					 { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
static const struct ukv B_CFG2[] = { { "gpon.onu.persona", "synth_rows_cfg2" }, { NULL, NULL } };
static const struct ukv B_CFG2_OFF[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows_cfg2" },
					 { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
static const u16 MM_PARENT[][3] = { { 46, 45, 1 }, { 48, 47, 0x0102 }, { 49, 47, 0x0102 }, { 50, 47, 0x0102 }, { 79, 47, 0x0102 },
				    { 303, 302, 1 }, { 304, 302, 1 } };   /* class, its parent, the parent's id the sessions create */
#define MM_MAX 16u
struct mm_img {
	u16 cls;
	bool made, tables_only, known;
	const char *read_why;   /* (part M7 (b)) NULL = its Get goes through the accessor, else why not */
	u8 data[OMCID_ME_DATA_MAX];
};

/* (part M7 (b)) the misc group's Get: the ONE Get slot of every registered class that keeps a misc get hook (omcid_misc_read_hook
 * on a probe instance) and is not module-made; NULL when none, or two such classes disagree (the reading cannot be made) */
static me_action_fn mm_misc_get(struct mib *m)
{
	me_action_fn g = NULL;
	for (u32 c = 1; c <= 0xffffu; c++) {
		const struct me_class *cls = omcid_module_made((u16)c) ? NULL : mib_class_lookup(m, (u16)c);
		static struct me probe;
		u8 buf[OMCID_ME_DATA_MAX];
		if (!cls)
			continue;
		memset(&probe, 0, sizeof probe);
		probe.class_id = (u16)c;
		probe.cls = cls;
		memset(buf, 0, sizeof buf);
		if (!omcid_misc_read_hook(m, &probe, buf))
			continue;
		if (g && g != cls->actions[OMCI_ACT_GET])
			return NULL;
		g = cls->actions[OMCI_ACT_GET];
	}
	return g;
}

/* (part M7 (b)) THE READ-SIDE CLAUSE: NULL when class cls's OLT Get goes through the accessor, else why not */
static const char *mm_read_side(struct mib *m, const struct me_class *cls, me_action_fn misc_get)
{
	static struct me probe;
	u8 buf[OMCID_ME_DATA_MAX];
	me_action_fn g;
	bool hook;
	if (!cls)
		return "no class registered";
	g = cls->actions[OMCI_ACT_GET];
	memset(&probe, 0, sizeof probe);
	probe.class_id = cls->class_id;
	probe.cls = cls;
	memset(buf, 0, sizeof buf);
	hook = omcid_misc_read_hook(m, &probe, buf);
	if (g == omcid_me_getters_get)
		return NULL;
	if (g && g == misc_get)
		return NULL;
	if (g == omci_generic_get && !cls->data_read && !hook)
		return NULL;
	return g == omci_generic_get ? "its Get answers the stored image while a getter of its own exists (data_read or a misc hook)"
				     : "its Get is a handler of its own, outside the accessor (omcid_me_getters_get, the misc get hook)";
}
static struct mm_img g_mm[2][MM_MAX];
static u32 g_mm_n;
static me_action_fn g_mm_misc;

/* the stored image of every module-made class's instance after the OLT creates the parents (45 #1, 47 #0x0102 on tp / ptr,
 * 302 #1) under uci, into g_mm[side]; false = the session did not build or a parent's Create failed */
static bool mm_session(const struct ukv *uci, bool own, u8 tp, u32 side)
{
	struct mib *m;
	bool ok;
	u32 k = 0;
	if (!mc_begin(uci, own)) {
		bld_end();
		return false;
	}
	m = omcid_test_cli_mib();
	ok = mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, tp, 0x0101) == OMCI_MR_OK &&
	     mc_create(302, 1, 0, 0) == OMCI_MR_OK;
	g_mm_misc = mm_misc_get(m);
	for (u32 c = 1; c <= 0xffffu && k < MM_MAX; c++) {
		struct mm_img *x;
		const struct me_class *cls;
		const struct me *me = NULL;
		if (!omcid_module_made((u16)c))
			continue;
		x = &g_mm[side][k++];
		memset(x, 0, sizeof *x);
		x->cls = (u16)c;
		for (u32 i = 0; i < ARRAY_LEN(MM_PARENT); i++)
			if (MM_PARENT[i][0] == c) {
				x->known = true;
				me = mib_me_find(m, (u16)c, MM_PARENT[i][2]);
			}
		x->made = me != NULL;
		if (me)
			memcpy(x->data, me->data, sizeof x->data);
		x->tables_only = (cls = mib_class_lookup(m, (u16)c)) != NULL && cls->nattr > 0;
		x->read_why = mm_read_side(m, cls, g_mm_misc);
		for (u8 i = 0; cls && i < cls->nattr; i++)
			if (!(cls->tbl && (cls->tbl->tbl_mask & omci_attr_bit(cls->attrs[i].number))))
				x->tables_only = false;
	}
	g_mm_n = k;
	mc_end();
	return ok;
}

static u8 g_planted_seen;
/* the PLANTED getter: what a class's own getter added later would do — computes into the read copy, at 48.1[0] (a byte no row
 * states: it shows that the getter ran) and 48.2 (the row's attribute) */
static int mm_planted_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	(void)ctx;
	(void)mib;
	(void)me;
	data[0] = 0xab;
	data[24] = 0x09;
	g_planted_seen++;
	return 0;
}

/* (part M7 (b)) a Get that calls its getter ITSELF — what a class's own Get handler does (M6.md F3: gemiwtp_get, pq_get, …): the
 * planted getter run into a copy, the copy answered, no accessor */
static enum omci_result mm_planted_own_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
					   struct omci_rsp *rsp)
{
	struct me tmp = *me;
	(void)mm_planted_read(ctx, mib, me, tmp.data);
	return omci_generic_get(ctx, mib, &tmp, req, rsp);
}

static void t_persona_inst_module_accessor(void)
{
	static struct me_class planted;
	const struct me_class *orig;
	struct mib *m;
	struct me *p48, *p79;
	const u8 *u;
	u8 g[32], img[OMCID_ME_DATA_MAX];
	bool ok, made_ok = true, walk_ok = true;
	u32 nlaid = 0, ntab = 0;
	/* (1) THE PLANTED GETTER, on synth_file_rows by name: 48's class replaced (before the OLT's 47 makes it) by a copy with a
	 * getter and the accessor's Get — no line of the companions in it */
	if (!mc_begin(B_FILE, true)) {
		expect(0, "persona instances module companions: synth_file_rows builds on its text (the planted getter)");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	orig = mib_class_lookup(m, 48);
	ok = orig != NULL;
	if (ok) {
		planted = *orig;
		planted.data_read = mm_planted_read;
		planted.actions[OMCI_ACT_GET] = omcid_me_getters_get;
		ok = mib_class_repoint(m, 48, &planted);
	}
	ok = ok && mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, 1, 0x0101) == OMCI_MR_OK;
	p48 = mib_me_find(m, 48, 0x0102);
	g_planted_seen = 0;
	ok = ok && p48 && p48->cls == &planted && mc_get(48, 0x0102, 0xc000, g) == OMCI_MR_OK && get_be16(g + 1) == 0xc000 &&
	     g[3] == 0xab && g[3 + 24] == 0x05 && g_planted_seen > 0;
	expect(ok, "persona instances module companions: a getter planted on 48 (a second module-made class) — the OLT's Get through "
	       "the accessor shows the getter's own byte (48.1) and the row's 05 at 48.2 laid over its 09, with no line of its own");
	if (!ok)
		SAY("  persona instances module companions: planted 48: made %d (planted class %d), Get %02x %02x %02x, getter ran %u\n",
		    !!p48, p48 && p48->cls == &planted, g[0], g[3], g[3 + 24], (unsigned)g_planted_seen);
	u = mc_up(m, 48, 0x0102, 2);
	ok = u && *u == 0x05 && (u = mc_up(m, 48, 0x0102, 1)) && *u == 0xab;
	if (p48)
		(void)omcid_me_data_read(omcid_test_cli_ctx(), m, p48, img);
	expect(ok && p48 && img[0] == 0xab && img[24] == 0x05 && p48->data[24] == 0x05,
	       "persona instances module companions: the planted getter on 48 — the MIB upload and the owner's read-out (the accessor) "
	       "carry the getter's 48.1 and the row's 05 at 48.2; the stored image keeps the laid 05");
	/* (part M7 (b)) THE READ-SIDE CLAUSE on the same class: the planted 48 above (the accessor's Get, a data_read) is through the
	 * accessor; a 48 whose Get calls its getter itself is NOT — read as the walk reads every module-made class */
	{
		static struct me_class own;
		me_action_fn mg = mm_misc_get(m);
		const char *w1 = mm_read_side(m, mib_class_lookup(m, 48), mg), *w2 = "not planted";
		if (orig) {
			own = *orig;
			own.data_read = mm_planted_read;
			own.actions[OMCI_ACT_GET] = mm_planted_own_get;
			if (mib_class_repoint(m, 48, &own))
				w2 = mm_read_side(m, mib_class_lookup(m, 48), mg);
		}
		expect(mg && !w1 && w2 && strcmp(w2, "not planted"),
		       "persona instances module companions: THE READ-SIDE CLAUSE — a planted 48 whose Get goes through the accessor "
		       "passes it; a planted 48 whose Get calls its getter itself FAILS it");
		if (!(mg && !w1 && w2 && strcmp(w2, "not planted")))
			SAY("  persona instances module companions: read side: misc Get found %d, accessor Get: %s, own Get: %s\n", mg != NULL,
			    w1 ? w1 : "through", w2 ? w2 : "through (NOT refused)");
	}
	(void)mib_class_repoint(m, 48, orig);
	mc_end();
	/* (2) THE READ SIDE LEAVES WHAT THE OLT CAN WRITE: synth_rows_cfg2 by name, its 79 row (no values) and its table's default */
	if (!mc_begin(B_CFG2, false)) {
		expect(0, "persona instances module companions: synth_rows_cfg2 builds");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	ok = mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, 11, 0x0101) == OMCI_MR_OK;
	p79 = mib_me_find(m, 79, 0x0102);
	u = mc_up(m, 79, 0x0102, 1);
	expect(ok && p79 && p79->data[0] == 0x01 && u && *u == 0x01,
	       "persona instances module companions: the module's 79 under synth_rows_cfg2's row holds its table's default 1 = 01 "
	       "from the making — stored and uploaded");
	/* the stored byte of 79.1 (an attribute the OLT can write) changed to 02, as an OLT's Set stores it (the Set itself drives
	 * the preassign table, which this synthetic bridge port never mapped: its update fails here, so the store is made directly) */
	if (p79)
		p79->data[0] = 0x02;
	u = mc_up(m, 79, 0x0102, 1);
	if (p79)
		(void)omcid_me_data_read(omcid_test_cli_ctx(), m, p79, img);
	expect(p79 && u && *u == 0x02 && img[0] == 0x02,
	       "persona instances module companions: 79.1 (writable) stored as 02 after the making — the upload and the read-out show "
	       "02: the read side lays the model's bytes (here its default 01) only where the OLT cannot write");
	if (!(p79 && u && *u == 0x02 && img[0] == 0x02))
		SAY("  persona instances module companions: 79 stored %02x, uploaded %02x, read-out %02x\n", p79 ? p79->data[0] : 0,
		    u ? *u : 0, img[0]);
	mc_end();
	/* (3) THE MAKE SIDE, WALKED: three models in force against their rows set aside */
	{
		static const struct { const struct ukv *on, *off; bool own; u8 tp; } S[] = {
			{ B_NAMED, B_OFF, false, 11 }, { B_FILE, B_FILE_OFF, true, 1 }, { B_CFG2, B_CFG2_OFF, false, 11 } };
		static bool laid[MM_MAX];
		static struct mm_img ref[MM_MAX];
		u32 nref = 0;
		memset(laid, 0, sizeof laid);
		for (u32 s = 0; s < ARRAY_LEN(S); s++) {
			if (!mm_session(S[s].on, S[s].own, S[s].tp, 0) || !mm_session(S[s].off, S[s].own, S[s].tp, 1)) {
				made_ok = false;
				SAY("  persona instances module companions: the walk's session %u did not build or its parents were refused\n",
				    (unsigned)s);
				continue;
			}
			nref = g_mm_n;
			for (u32 k = 0; k < g_mm_n; k++) {
				ref[k] = g_mm[0][k];
				if (g_mm[0][k].made && g_mm[1][k].made && memcmp(g_mm[0][k].data, g_mm[1][k].data, OMCID_ME_DATA_MAX))
					laid[k] = true;
			}
		}
		for (u32 k = 0; k < nref; k++) {
			bool fine = ref[k].known && ref[k].made && (laid[k] || ref[k].tables_only);
			nlaid += laid[k];
			ntab += !laid[k] && ref[k].tables_only;
			if (!fine) {
				walk_ok = false;
				SAY("  persona instances module companions: module-made %u: %s\n", (unsigned)ref[k].cls,
				    !ref[k].known ? "the walk knows no making of it (MM_PARENT)" :
				    !ref[k].made ? "not made beside its parent" : "no laid byte, and an attribute a lay can reach");
			}
		}
		expect(made_ok && walk_ok && nref >= 7 && nlaid + ntab == nref,
		       "persona instances module companions: THE MAKE SIDE — every class of the module-made table, made by the module's own "
		       "code, holds a laid byte where a row in force gives it (its stored image differs with the rows set aside), or has no "
		       "attribute a lay can reach (every attribute a table)");
		SAY("  persona instances module companions: the walk: %u module-made classes, %u with a laid byte, %u every attribute a "
		    "table\n", (unsigned)nref, (unsigned)nlaid, (unsigned)ntab);
		/* (part M7 (b)) THE READ SIDE of the same walk: every module-made class's Get through the accessor */
		{
			u32 nread = 0;
			for (u32 k = 0; k < nref; k++) {
				nread += !ref[k].read_why;
				if (ref[k].read_why)
					SAY("  persona instances module companions: module-made %u: %s\n", (unsigned)ref[k].cls, ref[k].read_why);
			}
			expect(g_mm_misc && nref >= 7 && nread == nref,
			       "persona instances module companions: THE READ SIDE — every class of the module-made table answers an OLT's Get "
			       "through the accessor (omcid_me_getters_get, the misc group's get hook, or no getter at all)");
			SAY("  persona instances module companions: the read side: %u of %u module-made classes through the accessor (the misc "
			    "group's Get %s)\n", (unsigned)nread, (unsigned)nref, g_mm_misc ? "read from the registry" : "NOT FOUND");
		}
	}
}
OMCID_UTEST(t_persona_inst_module_accessor);

/*@ ================================= A CLASS DECODED IN ITS IDS ALONE (W1334 §5.8 part M9; §5.3 THE SHAPE `values`, W1420 L1b)
 * synth_vnd states values_not_decoded, and its compiled rows list 2, 6, 46, 130, 157, 256, 257 and 305 in their IDS ALONE (the
 * compiler's one predicate: src/presets/lib_dist.py ids_alone). THE MODEL GIVES THEIR IDS, THE MODULE THEIR BYTES — the known
 * answers are the SOURCE rows' (src/presets/test/lib_rows/models/synth_vnd.json), written here by hand, against THE REFERENCE
 * (the module's own MIB on the same VEIP template, no model):
 *   the template's line   of such a class laid iff a row in force gives its id: 2 #0, 256 #0, 257 #0, 6 #0x0180 present with the
 *                         reference's bytes; 6 #0x0101 (no row gives it) absent — and READ AFTER the owner's transform: with
 *                         the slot 2 the template's 6 #0x0101 is 6 #0x0102, an id the row gives: laid (and its move logged)
 *   an id the module lacks  130 #4354, 157 #1, 6 #0x0102 (no slot): kept — a Get answered by the default policy (0), under
 *                         absent_instance 5 too; an id no row gives (130 #9) 5 there
 *   made beside them      131 #0 (stated whole: the row's bytes), 7 #0 / #1 — the model's lines
 *   the companions        the OLT's 45 #1: 305 beside it never made (its row is ids alone; a Get of 305 #1 the default
 *                         policy's); the module's own 46 #1 made as the module makes it, NONE of the row's bytes laid (7 stays
 *                         0000 — a row in force lays 0002 under synth_rows, t_persona_inst_module)
 * And, PLANTED (the compiled rows with ids_alone naming a class the model otherwise makes — the loader takes the member as
 * written): synth_rows_cfg2 with 256 → its generated 256 line skipped (the template's 256 #0 laid, the load not stopped), no
 * image laid on 256 (its table defaults 6); synth_rows with 253 → omcid's class kept (the OEM's `replaces` layout not
 * registered), its line skipped, its id kept (the default policy). Every check "persona instances ids alone: …" (cli_mutants IN) */
static const struct ukv B_VND[] = { { "gpon.onu.persona", "synth_vnd" }, { NULL, NULL } };
static const struct ukv B_VND_POL[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_vnd" },
					{ "gpon.u_t.policy", "absent_instance=5" }, { NULL, NULL } };
static char g_ia_tmpl[OMCID_LIB_TMPL_MAX];
static long g_ia_tlen;
static struct omcid_mib_xform g_ia_xf;
static struct omcid_mibfile_res g_ia_res;
/* the template load with the owner's transform (the slot): what omcid_main.c hands the loader (the unit test's env has none) */
static int ia_load(struct omci_ctx *ctx, struct mib *mib)
{
	return omcid_mibfile_load_x(ctx, mib, g_ia_tmpl, (u32)g_ia_tlen, &g_ia_res, &g_ia_xf);
}
static u8 g_ia_refdata[5][OMCID_ME_DATA_MAX];
static const u16 IA_REF[][2] = { { 2, 0 }, { 256, 0 }, { 257, 0 }, { 6, 0x0180 }, { 6, 0x0101 } };
static bool g_ia_refok[ARRAY_LEN(IA_REF)];
/* the instance (cls, inst) holds THE REFERENCE's bytes (the module's MIB with no model) */
static bool ia_is_ref(struct mib *m, u32 k)
{
	const struct me *a = mib_me_find(m, IA_REF[k][0], IA_REF[k][1]);
	return g_ia_refok[k] && a && a->cls && !memcmp(a->data, g_ia_refdata[k], a->cls->data_size);
}
/* a rows document of the synthetic library with `"ids_alone":[cls],` planted before its member `before` -> g_big; false = none */
static bool ia_plant(const char *model, u16 cls, const char *before)
{
	static char path[128];
	char *at;
	long n;
	snprintf(path, sizeof path, SYN_DIR "mib_rows/%s.json", model);
	n = omcid_test_lib_read(NULL, path, g_big, sizeof g_big - 64u);
	if (n <= 0 || !(at = strstr(g_big, before)))
		return false;
	{
		char ins[40];
		size_t k = (size_t)snprintf(ins, sizeof ins, "\"ids_alone\":[%u],", (unsigned)cls);
		memmove(at + k, at, strlen(at) + 1);
		memcpy(at, ins, k);
	}
	g_pl_path = path;
	g_pl_text = g_big;
	return true;
}

/* the same, `from` replaced by `to` in the document (once) */
static bool ia_plant_sub(const char *model, const char *from, const char *to)
{
	static char path[128];
	char *at;
	long n;
	snprintf(path, sizeof path, SYN_DIR "mib_rows/%s.json", model);
	n = omcid_test_lib_read(NULL, path, g_big, sizeof g_big - 256u);
	if (n <= 0 || !(at = strstr(g_big, from)) || strlen(to) > strlen(from) + 200u)
		return false;
	memmove(at + strlen(to), at + strlen(from), strlen(at + strlen(from)) + 1);
	memcpy(at, to, strlen(to));
	g_pl_path = path;
	g_pl_text = g_big;
	return true;
}

static void t_persona_inst_ids(void)
{
	struct mib *m;
	bool ok;
	syn_end();
	memset(g_ia_refok, 0, sizeof g_ia_refok);
	/* THE REFERENCE: the module's own MIB on the VEIP template, no model */
	omcid_profile_set(NULL);
	if (omcid_test_cli_env(B_TMPL)) {
		for (u32 k = 0; k < ARRAY_LEN(IA_REF); k++) {
			const struct me *x = mib_me_find(omcid_test_cli_mib(), IA_REF[k][0], IA_REF[k][1]);
			if (x && x->cls) {
				memcpy(g_ia_refdata[k], x->data, x->cls->data_size);
				g_ia_refok[k] = true;
			}
		}
		omcid_test_cli_env_end();
	}
	ok = true;
	for (u32 k = 0; k < ARRAY_LEN(IA_REF); k++)
		ok = ok && g_ia_refok[k];
	expect(ok, "persona instances ids alone: the reference (the module's MIB, no model) holds 2 #0, 256 #0, 257 #0, 6 #0x0180 and "
	       "6 #0x0101");
	/* (1) BY NAME: the template's lines by id, the model's own lines, the kept ids */
	if (bld(B_VND, false)) {
		u8 g1, g2, g3, g4;
		bool gives, lines, made, kept;
		m = omcid_test_cli_mib();
		gives = omcid_persona_module_gives(257) && omcid_persona_module_gives(6) && omcid_persona_module_gives(46) &&
			omcid_persona_module_gives(305) && omcid_persona_module_gives(262) && omcid_persona_module_gives(131) &&
			!omcid_persona_module_gives(7) && !omcid_persona_class(257) && !omcid_persona_class(130);
		lines = ia_is_ref(m, 0) && ia_is_ref(m, 1) && ia_is_ref(m, 2) && ia_is_ref(m, 3) && !mib_me_find(m, 6, 0x0101) &&
			!omcid_test_cli_tmpl_res()->err;
		/*@ (W1443 SV (E) replaces W1420 L1b: 131 states 1 / 2 by value — values never make a class the model's, so its #0 is the
		 * module's own, the row's bytes SHOWN over it, never laid) */
		made = mib_me_find(m, 131, 0) && !bdata(m, 131, 0, "53594e5453796e746865746963206f6c742067") && mib_me_find(m, 7, 0) &&
		       mib_me_find(m, 7, 1);
		kept = !mib_me_find(m, 130, 4354) && !mib_me_find(m, 157, 1) && !mib_me_find(m, 6, 0x0102) &&
		       !omcid_persona_instances_closed(m, 130, 4354) && !omcid_persona_instances_closed(m, 6, 0x0102) &&
		       omcid_persona_instances_closed(m, 130, 9) && omcid_persona_instances_closed(m, 6, 0x0101);
		expect(gives, "persona instances ids alone: the module gives 2, 6, 46, 131, 257, 305 (ids alone — W1443 SV: 131's values "
		       "shown) and 262 (engine-owned), not 7 (made from its lines); omcid's class kept for 257 and 130");
		expect(lines, "persona instances ids alone: by name — the template's 2 #0, 256 #0, 257 #0 and 6 #0x0180 laid with the "
		       "reference's bytes (the module's), 6 #0x0101 (no row gives it) absent, the load not stopped");
		expect(made, "persona instances ids alone: by name — 131 #0 the module's own (its row's values shown, never laid: W1443 "
		       "SV), 7 #0 / #1 made");
		expect(kept, "persona instances ids alone: by name — the ids the module lacks (130 #4354, 157 #1, 6 #0x0102) kept: not "
		       "made, the closure open; an id no row gives (130 #9, 6 #0x0101) closed");
		if (!gives || !lines || !made || !kept)
			SAY("  persona instances ids alone: gives %d lines %d (2 %d 256 %d 257 %d 6/180 %d; 6/101 %s) made %d kept %d; load "
			    "stopped at %u: %s\n", gives, lines, ia_is_ref(m, 0), ia_is_ref(m, 1), ia_is_ref(m, 2), ia_is_ref(m, 3),
			    mib_me_find(m, 6, 0x0101) ? "made" : "absent", made, kept,
			    (unsigned)omcid_test_cli_tmpl_res()->err_line, omcid_test_cli_tmpl_res()->msg);
		g1 = breq(OMCI_ACT_GET, 130, 4354, 0x8000);
		g2 = breq(OMCI_ACT_GET, 157, 1, 0x8000);
		g3 = breq(OMCI_ACT_GET, 6, 0x0102, 0x8000);
		g4 = breq(OMCI_ACT_GET, 2, 0, 0x8000);
		expect(g1 == OMCI_MR_OK && g2 == OMCI_MR_OK && g3 == OMCI_MR_OK && g4 == OMCI_MR_OK && !mib_me_find(m, 130, 4354),
		       "persona instances ids alone: under the default policy — a Get of 130 #4354, 157 #1, 6 #0x0102 (stated ids the "
		       "module lacks) answered 0, nothing made; the module's own 2 #0 answered 0");
		if (g1 || g2 || g3 || g4)
			SAY("  persona instances ids alone: Get 130 #4354 %u 157 #1 %u 6 #0x0102 %u 2 #0 %u\n", g1, g2, g3, g4);
		/* THE COMPANIONS: the OLT's bridge 45 #1 — the module makes its 46 #1 as it does, no row byte laid; 305 none */
		{
			u8 r45 = mc_create(45, 1, 0, 0), g5;
			const struct me *b46 = mib_me_find(m, 46, 1);
			g5 = breq(OMCI_ACT_GET, 305, 1, 0x8000);
			expect(r45 == OMCI_MR_OK && b46 && get_be16(b46->data + 23) == 0 && !mib_me_find(m, 305, 1) && g5 == OMCI_MR_OK &&
			       !omcid_persona_instances_closed(m, 305, 1) && !omcid_persona_companion_hidden(m, b46),
			       "persona instances ids alone: the OLT's 45 #1 — the module's own 46 #1 made with none of the row's bytes (7 "
			       "0000), shown; 305 beside it never made (its row ids alone), its id kept (a Get 0)");
			if (!(r45 == OMCI_MR_OK && b46 && get_be16(b46->data + 23) == 0 && !mib_me_find(m, 305, 1) && g5 == OMCI_MR_OK))
				SAY("  persona instances ids alone: 45 %u, 46 #1 %s (7 = %04x), 305 #1 %s, Get 305 %u\n", r45,
				    b46 ? "made" : "absent", b46 ? get_be16(b46->data + 23) : 0, mib_me_find(m, 305, 1) ? "made" : "absent",
				    g5);
		}
		/* THE IMAGE: none laid on a class the module gives */
		{
			u8 img[OMCID_ME_DATA_MAX];
			memset(img, 0xab, sizeof img);
			expect(!omcid_persona_image_lay(mib_class_lookup(m, 257), 257, 0, 0, img),
			       "persona instances ids alone: no image laid on a class in its ids alone (257)");
		}
		/* THE OWNER'S TRANSFORM (its slot 2): the template's 6 #0x0101 is read as 6 #0x0102 — an id the row gives: laid */
		g_ia_tlen = omcid_test_lib_read(NULL, "src/omcid/test/fixtures/" B_TMPL, g_ia_tmpl, sizeof g_ia_tmpl);
		memset(&g_ia_xf, 0, sizeof g_ia_xf);
		g_ia_xf.active = true;
		g_ia_xf.slot = 2;
		if (g_ia_tlen > 0) {
			struct omci_ctx *ctx = omcid_test_cli_ctx();
			int (*was)(struct omci_ctx *, struct mib *) = ctx->run.tmpl_load;
			bool moved = false;
			ctx->run.tmpl_load = ia_load;
			ok = mib_reset_ex(ctx, m, true) == 0 && !g_ia_res.err;
			for (u32 e = 0; e < g_ia_xf.nedit; e++)
				moved = moved || (g_ia_xf.edit[e].cls == 6 && g_ia_xf.edit[e].from == 0x0101 && g_ia_xf.edit[e].to == 0x0102);
			expect(ok && mib_me_find(m, 6, 0x0102) && mib_me_find(m, 6, 0x0180) && !mib_me_find(m, 6, 0x0101) && moved &&
			       !omcid_persona_instances_closed(m, 6, 0x0102),
			       "persona instances ids alone: with the owner's slot 2 the template's 6 #0x0101 is read as #0x0102 — a row's id: "
			       "laid (its move in the edit log), 6 #0x0180 laid, no 6 #0x0101");
			if (!(ok && mib_me_find(m, 6, 0x0102) && moved))
				SAY("  persona instances ids alone: slot 2: rebuilt %d, 6 #0x0102 %s, #0x0180 %s, moved %d (%u edits)\n", ok,
				    mib_me_find(m, 6, 0x0102) ? "made" : "absent", mib_me_find(m, 6, 0x0180) ? "made" : "absent", moved,
				    (unsigned)g_ia_xf.nedit);
			/* ... the slot 3: the template's 6 #0x0101 is read as #0x0103, which no row gives — not laid, and no move of it in
			 * the edit log (a line not laid leaves no edit) */
			g_ia_xf.slot = 3;
			ok = mib_reset_ex(ctx, m, true) == 0 && !g_ia_res.err;
			moved = false;
			for (u32 e = 0; e < g_ia_xf.nedit; e++)
				moved = moved || (g_ia_xf.edit[e].cls == 6 && g_ia_xf.edit[e].from == 0x0101);
			expect(ok && !mib_me_find(m, 6, 0x0103) && !mib_me_find(m, 6, 0x0101) && mib_me_find(m, 6, 0x0180) && !moved &&
			       g_ia_xf.nedit > 0,
			       "persona instances ids alone: with the slot 3 the template's 6 #0x0101 is read as #0x0103, no row's id — not "
			       "laid, and its move NOT in the edit log (the other moves are)");
			if (!(ok && !mib_me_find(m, 6, 0x0103) && !moved))
				SAY("  persona instances ids alone: slot 3: rebuilt %d, 6 #0x0103 %s, its move logged %d (%u edits)\n", ok,
				    mib_me_find(m, 6, 0x0103) ? "made" : "absent", moved, (unsigned)g_ia_xf.nedit);
			ctx->run.tmpl_load = was;
		} else {
			expect(0, "persona instances ids alone: the VEIP template fixture is readable");
		}
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances ids alone: synth_vnd by name builds");
	}
	bld_end();
	/* (2) absent_instance 5: a stated id the module lacks stays the default policy's, an id no row gives is 5 */
	if (bld(B_VND_POL, false)) {
		u8 g1, g2, g3;
		g1 = breq(OMCI_ACT_GET, 130, 4354, 0x8000);
		g2 = breq(OMCI_ACT_GET, 130, 9, 0x8000);
		g3 = breq(OMCI_ACT_GET, 6, 0x0101, 0x8000);
		expect(g1 == OMCI_MR_OK && g2 == OMCI_MR_UNKNOWN_ME_INST && g3 == OMCI_MR_UNKNOWN_ME_INST,
		       "persona instances ids alone: under absent_instance 5 — 130 #4354 (a row's id) the default policy's: 0; 130 #9 and "
		       "6 #0x0101 (no row gives them, the class stated) 5");
		if (g1 || g2 != 5 || g3 != 5)
			SAY("  persona instances ids alone: absent_instance 5: Get 130 #4354 %u #9 %u 6 #0x0101 %u\n", g1, g2, g3);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances ids alone: the policy case builds");
	}
	bld_end();
	/* (3) PLANTED: cfg2's compiled rows with ids_alone [256] — its generated 256 line skipped, the template's laid, no image */
	if (ia_plant("synth_rows_cfg2", 256, "\"values_not_decoded\"") && bld(B_CFG2, false)) {
		u8 img[OMCID_ME_DATA_MAX];
		m = omcid_test_cli_mib();
		memset(img, 0, sizeof img);
		ok = omcid_persona_module_gives(256) && ia_is_ref(m, 1) && !omcid_test_cli_tmpl_res()->err &&
		     !omcid_persona_image_lay(mib_class_lookup(m, 256), 256, 0, 0, img);
		expect(ok, "persona instances ids alone: PLANTED in cfg2's rows (256) — its generated 256 line skipped, the template's 256 "
		       "#0 laid with the reference's bytes, the load not stopped; no image laid on 256 (its table defaults 6)");
		if (!ok)
			SAY("  persona instances ids alone: planted 256: gives %d ref %d err %d (line %u: %s)\n",
			    omcid_persona_module_gives(256), ia_is_ref(m, 1), omcid_test_cli_tmpl_res()->err,
			    (unsigned)omcid_test_cli_tmpl_res()->err_line, omcid_test_cli_tmpl_res()->msg);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances ids alone: cfg2 planted with ids_alone builds");
	}
	bld_end();
	/*@ ... and its control: a class cfg2 makes from its line (65400 #7) IS laid an image (its table's defaults). (W1443 SV (E)
	 * replaces W1420 L1b's control "cfg2 as committed lays its table's defaults on 256": 256 states its attributes by value, and
	 * values never make a class the model's — 256 is in its ids alone as committed now) */
	if (bld(B_CFG2, false)) {
		u8 img[OMCID_ME_DATA_MAX];
		memset(img, 0, sizeof img);
		expect(omcid_persona_module_gives(256) && !omcid_persona_module_gives(65400) &&
		       omcid_persona_image_lay(mib_class_lookup(omcid_test_cli_mib(), 65400), 65400, 7, 0, img),
		       "persona instances ids alone: the control — cfg2 as committed lays its table's defaults on its line's 65400 #7 (256 "
		       "in its ids alone: W1443 SV)");
		omcid_test_cli_env_end();
	}
	bld_end();
	/* (3a) PLANTED: synth_vnd's 46 row carrying a value (7 = 0002, named) — which the compiler never writes for a class in its
	 * ids alone: the module's own 46 beside the OLT's 45 takes none of it (7 stays 0000) */
	if (ia_plant_sub("synth_vnd", "{\"class\":46,\"evidence\":\"provisional\",\"parents\":[{\"class\":45}]}",
			 "{\"class\":46,\"evidence\":\"provisional\",\"parents\":[{\"class\":45}],\"values\":{\"7\":\"0002\"},"
			 "\"named\":[7]}") && bld(B_VND, false)) {
		const struct me *b46;
		u8 r45 = mc_create(45, 1, 0, 0);
		b46 = mib_me_find(omcid_test_cli_mib(), 46, 1);
		expect(r45 == OMCI_MR_OK && b46 && get_be16(b46->data + 23) == 0 && omcid_persona_module_gives(46),
		       "persona instances ids alone: PLANTED a value on synth_vnd's 46 row — the module's own 46 #1 takes none of it "
		       "(7 0000): a module-made companion takes no bytes of a row in its ids alone");
		if (!(r45 == OMCI_MR_OK && b46 && get_be16(b46->data + 23) == 0))
			SAY("  persona instances ids alone: planted 46: 45 %u, 46 #1 %s, 7 = %04x\n", r45, b46 ? "made" : "absent",
			    b46 ? get_be16(b46->data + 23) : 0);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances ids alone: synth_vnd planted with a 46 value builds");
	}
	bld_end();
	/* (3b) PLANTED: cfg2's compiled rows with ids_alone [79] — the module's own 79 beside the OLT's 47 takes none of its row's
	 * bytes (its table's default 1 = 01 not laid): its stored image the one it has with the rows set aside */
	{
		static u8 off79[OMCID_ME_DATA_MAX], on79[OMCID_ME_DATA_MAX];
		const struct me *x;
		bool a = false, b = false;
		if (bld(B_CFG2_OFF, false)) {
			if (mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, 11, 0x0101) == OMCI_MR_OK &&
			    (x = mib_me_find(omcid_test_cli_mib(), 79, 0x0102)) != NULL) {
				memcpy(off79, x->data, sizeof off79);
				a = true;
			}
			omcid_test_cli_env_end();
		}
		bld_end();
		if (ia_plant_sub("synth_rows_cfg2", "\"ids_alone\":[256,257]", "\"ids_alone\":[79,256,257]") && bld(B_CFG2, false)) {
			if (mc_create(45, 1, 0, 0) == OMCI_MR_OK && mc_create(47, 0x0102, 11, 0x0101) == OMCI_MR_OK &&
			    (x = mib_me_find(omcid_test_cli_mib(), 79, 0x0102)) != NULL) {
				memcpy(on79, x->data, sizeof on79);
				b = omcid_persona_module_gives(79);
			}
			omcid_test_cli_env_end();
		}
		bld_end();
		expect(a && b && !memcmp(off79, on79, sizeof on79) && on79[0] != 0x01,
		       "persona instances ids alone: PLANTED in cfg2's rows (79) — the module's own 79 beside the OLT's 47 holds none of "
		       "its row's bytes (the table's default 1 = 01 not laid): its image the one with the rows set aside");
		if (!(a && b && !memcmp(off79, on79, sizeof on79)))
			SAY("  persona instances ids alone: planted 79: aside %d planted %d, 79.1 %02x / %02x\n", a, b, off79[0], on79[0]);
	}
	/* (4) PLANTED: synth_rows' rows with ids_alone [253] — omcid's class kept (the OEM's layout never registered), its line
	 * skipped, its id kept */
	if (ia_plant("synth_rows", 253, "\"not_created\"") && bld(B_NAMED, false)) {
		const struct me_class *k;
		u8 g1;
		m = omcid_test_cli_mib();
		k = mib_class_lookup(m, 253);
		g1 = breq(OMCI_ACT_GET, 253, 1, 0x8000);
		ok = omcid_persona_module_gives(253) && !omcid_persona_class(253) && k && !omcid_persona_lib_of(k) &&
		     !mib_me_find(m, 253, 1) && !omcid_persona_instances_closed(m, 253, 1) && g1 == OMCI_MR_OK &&
		     !omcid_test_cli_tmpl_res()->err;
		expect(ok, "persona instances ids alone: PLANTED in synth_rows' rows (253) — omcid's class kept (the OEM's `replaces` "
		       "layout not registered), its line skipped (253 #1 not made), its id kept (a Get the default policy's 0)");
		if (!ok)
			SAY("  persona instances ids alone: planted 253: gives %d class %p model's %d made %d closed %d Get %u err %d\n",
			    omcid_persona_module_gives(253), (const void *)omcid_persona_class(253), k && omcid_persona_lib_of(k) != NULL,
			    !!mib_me_find(m, 253, 1), omcid_persona_instances_closed(m, 253, 1), g1, omcid_test_cli_tmpl_res()->err);
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona instances ids alone: synth_rows planted with ids_alone builds");
	}
	bld_end();
}
OMCID_UTEST(t_persona_inst_ids);

/*@ ======================================================================== THE MODEL'S SLOT (W1334 §5.8 part M14 (i), (ii), (iv))
 * §5.3 THE ENGINE-OWNED CLASSES "THE UNI'S ID IS THE SHAPE'S": under a base with rows, what it gives for the slot is the slot of its
 * ROW IN FORCE of the UNI class the module runs (329 under the VEIP port type, 11 under the PPTP) — R6's own test, in the mode in
 * force — the row's first id whose port is 01; the owner's pon_slot wins, and under his named template the base's does not apply.
 * The slot moves THE MODULE'S OWN instances (the template's lines), never a line of the model's generated text. The known answers
 * are the SOURCE's (src/presets/test/lib_rows/models/synth_slot.json: 329 #0x0201 provisional, 6 #0x0180 / #0x0102 in their ids
 * alone; synth_rows_nk.json: modes a, b — no OLT kept: b in force), written here by hand. Every check is named "persona instances
 * slot: …" (test/cli_mutants.py IN) */
static const struct omcid_mib_xform *g_sl_xf;
static int sl_load(struct omci_ctx *ctx, struct mib *mib)
{
	return omcid_mibfile_load_x(ctx, mib, g_ia_tmpl, (u32)g_ia_tlen, &g_ia_res, (struct omcid_mib_xform *)g_sl_xf);
}
/* synth_slot's (or model's) compiled rows document with from -> to and (non-NULL) from2 -> to2, each once -> planted */
static bool sl_plant(const char *model, const char *from, const char *to, const char *from2, const char *to2)
{
	static char path[128];
	const char *f[2] = { from, from2 }, *t[2] = { to, to2 };
	long n;
	snprintf(path, sizeof path, SYN_DIR "mib_rows/%s.json", model);
	n = omcid_test_lib_read(NULL, path, g_big, sizeof g_big - 512u);
	if (n <= 0)
		return false;
	for (u32 k = 0; k < 2u && f[k]; k++) {
		char *at = strstr(g_big, f[k]);
		if (!at || strstr(at + 1, f[k]))
			return false;
		memmove(at + strlen(t[k]), at + strlen(f[k]), strlen(at + strlen(f[k])) + 1);
		memcpy(at, t[k], strlen(t[k]));
	}
	g_pl_path = path;
	g_pl_text = g_big;
	return true;
}
/* the configuration resolved: the slot in force, whether it is the row's, the shape row's model half (NULL = none) */
static bool sl_is(const struct ukv *uci, int slot, bool row, const char *under)
{
	const struct omcid_prof_shape *r;
	bool ok = kdoc(uci);
	r = &g_c.prof.shape[OMCID_SH_PON_SLOT];
	ok = ok && g_c.xf.slot == slot && g_c.slot_row == row &&
	     (under ? r->under && str_eq(r->under, under) && r->under_from == OMCID_BY_MODEL : r->under == NULL);
	if (!ok)
		SAY("  persona instances slot: slot %d (want %d), row %d (want %d), under %s from %u (want %s)\n", g_c.xf.slot, slot,
		    g_c.slot_row, row, r->under ? r->under : "none", (unsigned)r->under_from, under ? under : "none");
	syn_end();   /* (the library swept: a planted document is read afresh by the next case) */
	return ok;
}

static void t_persona_inst_slot(void)
{
	static const struct ukv NAMED[] = { { "gpon.onu.persona", "synth_slot" }, { NULL, NULL } };
	static const struct ukv AUTO[] = { { "gpon.onu.vendor_id", "SYNS" }, { "gpon.onu.equipment_id", "SYNTH-SLOT" }, T_AUTO, { NULL, NULL } };
	static const struct ukv ASIDE[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_slot" },
					    { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
	static const struct ukv OWN7[] = { { "gpon.onu.persona", "synth_slot" }, { "gpon.onu.pon_slot", "7" }, { NULL, NULL } };
	static const struct ukv OWNBAD[] = { { "gpon.onu.persona", "synth_slot" }, { "gpon.onu.pon_slot", "x" }, { NULL, NULL } };
	static const struct ukv TEXT[] = { { "gpon.onu.persona", "synth_slot" }, { "gpon.onu.mib_file", "data_1v_8q.ini" }, { NULL, NULL } };
	static const struct ukv PPTP[] = { { "gpon.onu.persona", "synth_slot" }, { "gpon.onu.uni_type", "pptp" }, { NULL, NULL } };
	static const struct ukv SLOT1[] = { { "gpon.onu.persona", "synth_slot1" }, { NULL, NULL } };
	static const struct ukv NK[] = { { "gpon.onu.persona", "synth_rows_nk" }, { NULL, NULL } };
	static const char R329[] = "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[513]}";
	static const char NK2[] = "{\"class\":2,\"evidence\":\"model\",\"ids\":[0]}";
	char why[160];
	syn_end();
	/* (ii) THE ROW IN FORCE GIVES THE SLOT */
	expect(sl_is(NAMED, 2, true, "2"), "persona instances slot: by name, its rows in force — the VEIP row 329 #0x0201 gives slot 2 "
	       "(the shape row's model half, the slot in force the row's)");
	expect(sl_is(AUTO, -1, false, NULL), "persona instances slot: chosen by the identity, its provisional rows held — no slot (the "
	       "module's own, as before the part)");
	expect(sl_is(ASIDE, -1, false, NULL), "persona instances slot: its rows set aside (-model.instances) — no slot");
	expect(sl_is(OWN7, 7, false, "2"), "persona instances slot: the owner's slot 7 wins over the row's 2 (the row's still the model "
	       "half)");
	expect(sl_is(OWNBAD, 2, true, "2"), "persona instances slot: the owner's slot refused (not a number) — the row's 2 in force");
	expect(sl_is(TEXT, -1, false, NULL), "persona instances slot: under the owner's named template the base's slot does not apply");
	expect(sl_is(PPTP, -1, false, NULL), "persona instances slot: the owner's PPTP — the model states no row of 11: no slot");
	expect(sl_plant("synth_slot", R329, "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[513]},{\"class\":11,\"evidence\":"
			"\"provisional\",\"ids\":[770,769]}", NULL, NULL) && sl_is(PPTP, 3, true, "3"),
	       "persona instances slot: the owner's PPTP over a row of 11 (#0x0302, #0x0301) — the row of the port type in force gives "
	       "slot 3 (its id of port 01, not its first)");
	expect(sl_plant("synth_slot", R329, "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[513]},{\"class\":11,\"evidence\":"
			"\"provisional\",\"ids\":[770,769]}", NULL, NULL) && sl_is(TEXT, -1, false, NULL),
	       "persona instances slot: the owner's named template over rows of 329 and 11 — the base's slot does not apply");
	expect(sl_plant("synth_slot", R329, "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[514]}", NULL, NULL) &&
	       sl_is(NAMED, -1, false, NULL), "persona instances slot: a VEIP row with no id of port 01 (#0x0202) — no slot");
	/*@ (part M25, W1430 §3 (a): the row's slot is in force at 1 too — the VEIP and its pair already stand at 0x0101, so nothing
	 * of the VEIP template moves; the PPTP build below shows what slot 1 moves) */
	expect(sl_plant("synth_slot", R329, "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[257]}", NULL, NULL) &&
	       sl_is(NAMED, 1, true, "1"), "persona instances slot: a VEIP row at slot 1 (#0x0101) — slot 1 in force, the row's");
	expect(sl_plant("synth_rows_nk", NK2, "{\"class\":2,\"evidence\":\"model\",\"ids\":[0]},{\"class\":329,\"evidence\":\"model\","
			"\"ids\":[769],\"modes\":[\"a\"]}", NULL, NULL) && sl_is(NK, -1, false, NULL),
	       "persona instances slot: a VEIP row of mode a while b is in force (no OLT kept) — no slot");
	expect(sl_plant("synth_rows_nk", NK2, "{\"class\":2,\"evidence\":\"model\",\"ids\":[0]},{\"class\":329,\"evidence\":\"model\","
			"\"ids\":[769],\"modes\":[\"b\"]}", NULL, NULL) && sl_is(NK, 3, true, "3"),
	       "persona instances slot: the same row of mode b, in force — slot 3");
	omcid_olt_reset();
	/* (iv) THE EXPORT writes the owner's slot alone */
	{
		strbuf sb;
		bool a, b;
		(void)kdoc(NAMED);
		sb_init(&sb, g_big, sizeof g_big);
		a = omcid_profile_export(&g_c, &sb, why, sizeof why) == 0 && sb_ok(&sb) && !strstr(g_big, "\"pon_slot\"");
		(void)kdoc(OWN7);
		sb_init(&sb, g_big, sizeof g_big);
		b = omcid_profile_export(&g_c, &sb, why, sizeof why) == 0 && sb_ok(&sb) && strstr(g_big, "\"pon_slot\":7");
		expect(a && b, "persona instances slot: the export writes no slot the row gives, and the owner's 7 where he set it");
		if (!(a && b))
			SAY("  persona instances slot: export by name %d, with the owner's 7 %d (%s)\n", a, b, why);
		syn_end();
	}
	/* (i) THE TRANSFORM MOVES THE MODULE'S OWN INSTANCES: by name, a generated line of the UNI-G at #0x0101 planted beside the
	 * rows (264 is a class the transform moves by slot and port) */
	g_ia_tlen = omcid_test_lib_read(NULL, "src/omcid/test/fixtures/" B_TMPL, g_ia_tmpl, sizeof g_ia_tmpl);
	if (g_ia_tlen > 0 && sl_plant("synth_slot", "\"provisional\":\"7 0\\n", "\"provisional\":\"264 257\\n7 0\\n", R329,
				      "{\"class\":329,\"evidence\":\"provisional\",\"ids\":[513]},{\"class\":264,\"evidence\":"
				      "\"provisional\",\"ids\":[257]}") && bld(NAMED, false)) {
		struct omci_ctx *ctx = omcid_test_cli_ctx();
		struct mib *m = omcid_test_cli_mib();
		int (*was)(struct omci_ctx *, struct mib *) = ctx->run.tmpl_load;
		const struct me *q;
		bool ok, moved = false, row_edit = false;
		u32 rp = 0;
		g_sl_xf = &g_c.xf;
		ctx->run.tmpl_load = sl_load;
		ok = g_c.xf.slot == 2 && mib_reset_ex(ctx, m, true) == 0 && !g_ia_res.err;
		for (u32 e = 0; e < g_c.xf.nedit; e++) {
			const struct omcid_xf_edit *x = &g_c.xf.edit[e];
			moved = moved || (x->kind == OMCID_XF_EDIT_MOVE && x->cls == 329 && x->from == 0x0101 && x->to == 0x0201);
			row_edit = row_edit || (x->cls == 264 && x->kind != OMCID_XF_EDIT_IDENT);
		}
		q = mib_me_find(m, 277, 0x0080);
		if (q)
			rp = get_be32(q->data + 9);   /* (attribute 6, the related port: after 1 + 2 + 2 + 2 + 2 bytes of its layout) */
		expect(ok && mib_me_find(m, 329, 0x0201) && !mib_me_find(m, 329, 0x0101) && mib_me_find(m, 6, 0x0102) &&
		       !mib_me_find(m, 6, 0x0101) && mib_me_find(m, 264, 0x0101) && !mib_me_find(m, 264, 0x0201) && moved && !row_edit &&
		       rp >> 16 == 0x0201u,
		       "persona instances slot: by name the module's VEIP and circuit pack stand at slot 2 (329 #0x0201, 6 #0x0102: the "
		       "row's id) and its downstream queue's related port 0x0201…; the generated line 264 #0x0101 is laid where the row "
		       "says, unmoved, and the edit log holds no edit of it");
		if (!(ok && mib_me_find(m, 264, 0x0101) && moved && !row_edit && rp >> 16 == 0x0201u))
			SAY("  persona instances slot: built %d (err %d: %s), 329 #0x0201 %d, 6 #0x0102 %d, 264 #0x0101 %d / #0x0201 %d, "
			    "the VEIP's move logged %d, an edit of 264 %d, 277 #0x0080 related port %08x\n", ok, g_ia_res.err, g_ia_res.msg,
			    mib_me_find(m, 329, 0x0201) != NULL, mib_me_find(m, 6, 0x0102) != NULL, mib_me_find(m, 264, 0x0101) != NULL,
			    mib_me_find(m, 264, 0x0201) != NULL, moved, row_edit, (unsigned)rp);
		ctx->run.tmpl_load = was;
		g_sl_xf = NULL;
		g_pl_path = g_pl_text = NULL;
		bld_end();
	} else {
		expect(0, "persona instances slot: the VEIP template fixture is readable, the plant made and synth_slot by name builds");
		g_pl_path = g_pl_text = NULL;
		syn_end();
	}
	/* (part M25) THE ROW AT SLOT 1 UNDER THE PPTP: synth_slot1 (src/presets/test/lib_rows/models/synth_slot1.json: the stock ONT's
	 * UNI in slot 1, 11 #0x0101; its cardholder and circuit pack in their ids alone, 5 #0x0101, 6 #0x0180 / #0x0101) by name on the
	 * module's PPTP template (the UNI's pair at 0xff01, the ANI's at 0x0180): slot 1 is in force, so the template's pair stands at
	 * G.988's 0x0101 — the ids the rows give — with the module's bytes, and is uploaded; the UNI stays at 0x0101 (no move of it) */
	g_ia_tlen = omcid_test_lib_read(NULL, "src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", g_ia_tmpl,
					sizeof g_ia_tmpl);
	if (g_ia_tlen > 0 && bld(SLOT1, false)) {
		struct omci_ctx *ctx = omcid_test_cli_ctx();
		struct mib *m = omcid_test_cli_mib();
		int (*was)(struct omci_ctx *, struct mib *) = ctx->run.tmpl_load;
		const struct me *c5, *c6;
		bool ok, mv5 = false, mv6 = false, mv11 = false;
		g_sl_xf = &g_c.xf;
		ctx->run.tmpl_load = sl_load;
		ok = g_c.xf.slot == 1 && g_c.slot_row && mib_reset_ex(ctx, m, true) == 0 && !g_ia_res.err;
		for (u32 e = 0; e < g_c.xf.nedit; e++) {
			const struct omcid_xf_edit *x = &g_c.xf.edit[e];
			if (x->kind != OMCID_XF_EDIT_MOVE)
				continue;
			mv5 = mv5 || (x->cls == 5 && x->from == 0xff01 && x->to == 0x0101);
			mv6 = mv6 || (x->cls == 6 && x->from == 0xff01 && x->to == 0x0101);
			mv11 = mv11 || x->cls == 11;
		}
		c5 = mib_me_find(m, 5, 0x0101);
		c6 = mib_me_find(m, 6, 0x0101);
		ok = ok && c5 && c6 && c5->data[0] == 47 && c6->data[0] == 47 && c6->data[1] == 1 && bup(m, 5, 0x0101) && bup(m, 6, 0x0101) &&
		     !mib_me_find(m, 5, 0xff01) && !mib_me_find(m, 6, 0xff01) && mib_me_find(m, 6, 0x0180) && mib_me_find(m, 11, 0x0101) &&
		     mv5 && mv6 && !mv11;
		expect(ok, "persona instances slot: a PPTP UNI row at slot 1 (11 #0x0101) by name — the module's cardholder and circuit "
		       "pack stand at 0x0101 (5 / 6 #0x0101, the ids their rows give in their ids alone: the module's bytes, type 47 with "
		       "one port, uploaded), none left at 0xff01, the UNI unmoved");
		if (!ok)
			SAY("  persona instances slot: slot %d (row %d), built err %d (%s), 5 #0x0101 %d uploaded %d, 6 #0x0101 %d uploaded "
			    "%d type %u ports %u, 5 / 6 #0xff01 %d / %d, 6 #0x0180 %d, 11 #0x0101 %d, moves 5 %d 6 %d 11 %d\n", g_c.xf.slot,
			    g_c.slot_row, g_ia_res.err, g_ia_res.msg, c5 != NULL, bup(m, 5, 0x0101) != NULL, c6 != NULL,
			    bup(m, 6, 0x0101) != NULL, c6 ? c6->data[0] : 0u, c6 ? c6->data[1] : 0u, mib_me_find(m, 5, 0xff01) != NULL,
			    mib_me_find(m, 6, 0xff01) != NULL, mib_me_find(m, 6, 0x0180) != NULL, mib_me_find(m, 11, 0x0101) != NULL, mv5,
			    mv6, mv11);
		ctx->run.tmpl_load = was;
		g_sl_xf = NULL;
		bld_end();
	} else {
		expect(0, "persona instances slot: the PPTP template fixture is readable and synth_slot1 by name builds");
		syn_end();
	}
}
OMCID_UTEST(t_persona_inst_slot);

/*@ ======================================================================= THE CLASS'S INITIAL IMAGE (W1334 §5.8 part M4b)
 * ONE mechanism (omcid_persona.c omcid_persona_image_lay) lays the class entry's `defaults` — at its TWO MOMENTS: before the
 * class's init, (a) on an OLT's Create once the dispatcher has made the instance, before its handler parses the content, (b) on a
 * row's instance, into the image the loader parsed from its line, at the attributes the row does not name; after the module's own
 * code, (c) on a module-made companion, under the row's values, at the making and after each rewrite. Never at a cell
 * coordinate, never on an engine-owned class; IN FORCE WITH THE CLASS ENTRY (part M4e: rows set aside or not decoded, the
 * same image; (b) and (c) act for a row in force), read where the loader laid it (def_on), the default policy's probe and
 * store from the same image. THE KNOWN
 * ANSWERS: the SHIPPED CIG table (cig_3FE49717AOCK38, read through the loader — its identity-cell defaults, the six of the
 * driver declaration) and the SYNTHETIC library's source (src/presets/test/lib_rows: synth_tables' 46 {2: 0000, 3 / 4 spaces},
 * 256 {1: ALCL at the cell 256.1, 2: spaces at the cell 256.2, 6: 01}, 65400 {1: ee, 3: 0102, 4: 00, 6: 5a — behind the table
 * attribute 5}, 171 {2: 0020, 3: 88a8, 4: 8100 — 3 a value the hardware's rule for an unset TPID, 0 -> 8100, cannot give, so the
 * parser's word proves the image reached the update}, 300 {2 / 7 / 8: 01, nothing set by create}; synth_rows' rows), by hand. Every check
 * is named "persona image: …" (test/cli_mutants.py IM) */
#include "omcid_vlan.h"   /* OMCID_IOC_GPE_PARSER_CFG_SET: the input TPID an ME 171 hands the parser */
#define IM "persona image: "
static u16 g_im_tci = 0x5800;
static u32 g_im_tpid, g_im_parser;   /* the last parser configuration's TPID 3 (ME 171's input TPID); how many were written */
static int (*g_im_issue)(struct omci_ctx *, u32, void *, u32);
static int im_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = g_im_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_GPE_PARSER_CFG_SET && data && size >= 4u * (u32)sizeof(u32)) {
		g_im_tpid = ((const u32 *)data)[3];
		g_im_parser++;
	}
	return rc;
}
/* the profile uci resolves to over the synthetic library (planted as set), the daemon's MIB built on the module's VEIP template */
static bool im_begin(const struct ukv *uci)
{
	struct omci_ctx *ctx;
	if (!bld(uci, false))
		return false;
	ctx = omcid_test_cli_ctx();
	g_im_issue = ctx->dev_issue;
	ctx->dev_issue = im_issue;
	g_im_tpid = 0xffffffffu;
	g_im_parser = 0;
	return true;
}
static void im_end(void)
{
	omcid_test_cli_ctx()->dev_issue = g_im_issue;
	omcid_test_cli_env_end();
	bld_end();
}
/* attribute n of me: its bytes (*sz its size); NULL = the class has none */
static const u8 *im_at(const struct me *me, u8 n, u8 *sz)
{
	for (u8 i = 0; me && me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n) {
			*sz = me->cls->attrs[i].size;
			return me->data + me->cls->attrs[i].offset;
		}
	return NULL;
}
/* attribute n of me holds hex */
static bool im_is(const struct me *me, u8 n, const char *hex)
{
	u8 sz = 0;
	const u8 *b = im_at(me, n, &sz);
	if (!b || strlen(hex) != 2u * sz)
		return false;
	for (u8 i = 0; i < sz; i++) {
		unsigned v;
		if (sscanf(hex + 2u * i, "%2x", &v) != 1 || b[i] != (u8)v)
			return false;
	}
	return true;
}
static bool im_all(const u8 *b, u32 n, u8 v)
{
	for (u32 i = 0; i < n; i++)
		if (b[i] != v)
			return false;
	return true;
}
/* an OLT request with its content: the result (0xff = none) */
static u8 im_req(u8 act, u16 cls, u16 inst, const u8 *c, u32 n)
{
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), g_im_tci++, act, cls, inst, n ? c : NULL, n, g_brsp, &g_br) == 0 &&
	       g_br.content_len ? g_br.content[0] : 0xff;
}
/* the attributes of class k the image may lay for instance inst: the entry's defaults, but a cell coordinate and a table */
static u16 im_layable(const struct me_class *k, u16 cls, u16 inst, u16 def_mask)
{
	u16 m = 0;
	for (u8 i = 0; k && i < k->nattr; i++) {
		u16 bit = omci_attr_bit(k->attrs[i].number);
		if ((def_mask & bit) && !profile_field_cell(cls, inst, k->attrs[i].number) && !(k->tbl && (k->tbl->tbl_mask & bit)))
			m |= bit;
	}
	return m;
}

/* (1) THE SHIPPED CIG TABLE, through the mechanism's one function: the identity-cell defaults never laid (256.1 / 256.2 / 257.1:
 * the CIG front end states spaces there), the circuit pack's and the cardholder's (no cells) laid; the six of the driver
 * declaration; a stated zero laid like any default; never an engine-owned class */
static void im_shipped(void)
{
	static const struct { u16 cls, inst; u8 n; const char *hex; } SIX[] = {
		{ 171, 1, 2, "0020" }, { 171, 1, 3, "8100" }, { 171, 1, 4, "8100" }, { 266, 1, 6, "01" }, { 281, 1, 6, "01" },
		{ 309, 1, 14, "0000000a" },
	};
	static const struct { u16 cls, inst; } ONT[] = { { 256, 0 }, { 257, 0 }, { 5, 0x0101 }, { 6, 0x0101 } };
	u8 img[OMCID_ME_DATA_MAX];
	bool cells = true, cells_stated = true, ont = true, six = true, zero, eng;
	u16 laid;
	char t[200];
	syn_end();
	omcid_test_persona_set(omcid_persona_find("g010g_r"));
	for (u32 i = 0; i < ARRAY_LEN(ONT); i++) {
		const struct me_class *k = omcid_class_resolve(ONT[i].cls);
		const struct omcid_lib_class *lc = omcid_persona_layout(ONT[i].cls);
		u16 want = lc ? im_layable(k, ONT[i].cls, ONT[i].inst, lc->def_mask) : 0;
		memset(img, 0xff, sizeof img);
		laid = omcid_persona_image_lay(k, ONT[i].cls, ONT[i].inst, 0, img);
		ont &= k && lc && lc->def && laid == want && want != 0;
		for (u8 a = 0; k && a < k->nattr; a++) {
			u8 n = k->attrs[a].number;
			if (!profile_field_cell(ONT[i].cls, ONT[i].inst, n))
				continue;
			cells &= !(laid & omci_attr_bit(n)) && im_all(img + k->attrs[a].offset, k->attrs[a].size, 0xff);
		}
		if (!(lc && laid == want))
			SAY("  " IM "the CIG table, %u #0x%04x: laid 0x%04x, expected 0x%04x\n", ONT[i].cls, ONT[i].inst, laid, want);
	}
	{
		const struct omcid_lib_class *g = omcid_persona_layout(256), *g2 = omcid_persona_layout(257);
		cells_stated = g && g2 && (g->def_mask & 0xc000u) == 0xc000u && (g2->def_mask & 0x8000u);
	}
	expect(cells_stated && cells && ont,
	       IM "the CIG table — its ONU-G / ONU2-G entries state defaults AT IDENTITY CELLS (spaces at 256.1, 256.2, 257.1); the "
	       "image lays every default of 256 #0, 257 #0, a cardholder's and a circuit pack's (5.4 / 5.5 / 6.4 spaces: no cell) but "
	       "never one at a cell coordinate (the cell loop's value stands: those bytes untouched)");
	for (u32 i = 0; i < ARRAY_LEN(SIX); i++) {
		const struct me_class *k = omcid_class_resolve(SIX[i].cls);
		struct me tmp;
		memset(&tmp, 0, sizeof tmp);
		tmp.cls = k;
		laid = omcid_persona_image_lay(k, SIX[i].cls, SIX[i].inst, 0, tmp.data);
		six &= (laid & omci_attr_bit(SIX[i].n)) && im_is(&tmp, SIX[i].n, SIX[i].hex);
		if (!im_is(&tmp, SIX[i].n, SIX[i].hex))
			SAY("  " IM "the CIG table: %u.%u not %s\n", SIX[i].cls, SIX[i].n, SIX[i].hex);
	}
	expect(six, IM "the CIG table's six defaults of the driver declaration on an instance the OLT creates: 171.2 / .3 / .4 = "
	       "0020 / 8100 / 8100, 266.6 = 01, 281.6 = 01, 309.14 = 0000000a");
	/* A STATED ZERO is a default like any other: CIG's 268 states every default zero (the mask) — laid over 0xff */
	{
		const struct me_class *k = omcid_class_resolve(268);
		const struct omcid_lib_class *lc = omcid_persona_layout(268);
		struct me tmp;
		memset(&tmp, 0, sizeof tmp);
		tmp.cls = k;
		memset(tmp.data, 0xff, sizeof tmp.data);
		laid = omcid_persona_image_lay(k, 268, 1, 0, tmp.data);
		zero = lc && lc->def_mask && laid == im_layable(k, 268, 1, lc->def_mask) && im_is(&tmp, 3, "00") &&
		       im_is(&tmp, 9, "0000");
	}
	memset(img, 0xab, sizeof img);
	eng = omcid_persona_layout(262) && omcid_persona_layout(262)->def &&
	      !omcid_persona_image_lay(omcid_class_resolve(262), 262, 0x8000, 0, img) && im_all(img, sizeof img, 0xab);
	snprintf(t, sizeof t, IM "a stated zero laid like any default (CIG's 268: every default zero, over 0xff); an engine-owned class "
		 "(262, whose entry states defaults) never laid");
	expect(zero && eng, t);
	omcid_test_persona_set(NULL);
}

/*@ (1b) A TABLE WHOSE MODEL'S MIB IS NOT DECODED (part M4e; W1334 part T21: the SYNTHETIC synth_nd_tab — its `mib` not_decoded
 * beside its own table document synth_tables_nd — not a shipped model that has the property today: a landing that decodes that
 * model's mib must not move this test): through the one function, into omcid's class where omcid has one (266: an OLT's
 * Create makes it, and the image is its init data) else the entry's own layout (153: omcid has no class of it; a model that states
 * no rows gives its own classes whatever its template — W1334 part O6b, t_persona_inst_textless builds it by name and creates
 * one; here no profile is running, so the entry is read through the one function alone). The table's four non-zero defaults
 * at attributes a Create does not carry (the known answers, the synthetic document's own: 153.3 = the 25-byte text, 153.4 / .5
 * = 07 / 2d, 266.6 = 01) laid; a zero one laid like any default (266.1); never on an engine-owned class (its 277, whose entry
 * states defaults). (The function keeps its name: its caller is t_persona_image's) */
static void im_sercomm(void)
{
	static const struct { u16 cls; u8 n; const char *hex; } FOUR[] = {
		{ 153, 3, "53796e746865746963446973706c61794e616d650000000000" }, { 153, 4, "07" }, { 153, 5, "2d" }, { 266, 6, "01" },
	};
	bool four = true, zero, eng, nd;
	u8 img[OMCID_ME_DATA_MAX];
	const struct omcid_persona *d;
	syn_end();
	omcid_test_persona_set(syn_dev(syn(), "synth_nd_tab"));
	d = omcid_persona_get();
	/* THE PROPERTY, checked (not assumed): no template, no rows, a table document; 153 a class omcid has none of */
	nd = d && d->name && str_eq(d->name, "synth_nd_tab") && !d->mib && !d->inst && !d->rows_named && d->oem_id &&
	     !omcid_class_resolve(153) && omcid_class_resolve(266);
	for (u32 i = 0; i < ARRAY_LEN(FOUR); i++) {
		const struct omcid_lib_class *lc = omcid_persona_layout(FOUR[i].cls);
		const struct me_class *k = omcid_class_resolve(FOUR[i].cls);
		struct me tmp;
		u16 laid;
		if (!k && lc && lc->cls.attrs)
			k = &lc->cls;
		memset(&tmp, 0, sizeof tmp);
		tmp.cls = k;
		laid = omcid_persona_image_lay(k, FOUR[i].cls, 1, 0, tmp.data);
		four &= k && (laid & omci_attr_bit(FOUR[i].n)) && im_is(&tmp, FOUR[i].n, FOUR[i].hex);
		if (!(k && im_is(&tmp, FOUR[i].n, FOUR[i].hex)))
			SAY("  " IM "the not-decoded table: %u.%u not %s (class %s, laid 0x%04x)\n", FOUR[i].cls, FOUR[i].n, FOUR[i].hex,
			    k ? "found" : "none", (unsigned)laid);
	}
	{
		const struct me_class *k = omcid_class_resolve(266);
		struct me tmp;
		memset(&tmp, 0, sizeof tmp);
		tmp.cls = k;
		memset(tmp.data, 0xff, sizeof tmp.data);
		zero = (omcid_persona_image_lay(k, 266, 1, 0, tmp.data) & 0x8000u) && im_is(&tmp, 1, "0000");
	}
	memset(img, 0xab, sizeof img);
	eng = omcid_persona_layout(277) && omcid_persona_layout(277)->def &&
	      !omcid_persona_image_lay(omcid_class_resolve(277), 277, 0x8000, 0, img) && im_all(img, sizeof img, 0xab);
	if (!(nd && zero && eng))
		SAY("  " IM "the not-decoded table: the property %d, the zero %d, the engine-owned class %d\n", nd, zero, eng);
	expect(nd && four && zero && eng,
	       IM "a table whose model's mib is not decoded (synth_nd_tab): its four non-zero defaults at attributes a Create does not "
	       "carry laid by the one function (153.3 / .4 / .5 into the entry's own layout, 266.6 into omcid's class), a zero one "
	       "too (266.1), never on an engine-owned class (277)");
	omcid_test_persona_set(NULL);
	syn_end();
}

/* (2) synth_rows BY NAME: (b) the rows' instances at the build, (c) the module's 46, (a) the OLT's Creates of 171 and 300 */
static void im_named(void)
{
	static const u8 C171[3] = { 0x0a, 0x01, 0x01 };   /* association type 10 (a VEIP), pointer 0x0101: the template's VEIP */
	static const u8 S171[4] = { 0x20, 0x00, 0x91, 0x00 };   /* Set attribute 3 = 9100 (the image's is 88a8) */
	struct mib *m;
	const struct me *x, *y, *z, *g;
	u8 sz, c45[17], rc;
	u32 tpid, nparser;
	bool ok;
	syn_end();
	if (!im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds by name");
		im_end();
		return;
	}
	m = omcid_test_cli_mib();
	/* (b) THE ROWS' INSTANCES (built from their lines) */
	x = mib_me_find(m, 65400, 1);
	y = mib_me_find(m, 65400, 2);
	z = mib_me_find(m, 65400, 3);
	expect(x && y && z && im_is(x, 1, "0a") && im_is(y, 1, "0a") && im_is(z, 1, "ee"),
	       IM "a row's instance: not at an attribute the row names — 65400 #1 / #2 keep the row's 0a at 1 (the table's default ee), "
	       "#3 (a row naming none) takes ee");
	expect(x && y && im_is(x, 3, "0000") && im_is(y, 3, "0102") && z && im_is(z, 3, "0102"),
	       IM "a row's instance: a STATED ZERO stands — 65400 #1's values_by_id names 3 = 0000, the table's 0102 not laid; #2 (its "
	       "id names 2) and #3 take 0102");
	expect(x && y && z && im_is(x, 6, "5a") && im_is(y, 6, "5a") && im_is(z, 6, "5a"),
	       IM "a row's instance: the default behind a table attribute (65400.6 = 5a, after the 8-byte row store 5) laid by "
	       "attribute — a line's positional tokens cannot reach it");
	g = mib_me_find(m, 256, 0);
	expect(g && im_is(g, 6, "01") && im_is(g, 8, "01") && im_at(g, 1, &sz) && memcmp(im_at(g, 1, &sz), "ALCL", 4) &&
	       im_at(g, 2, &sz) && !im_all(im_at(g, 2, &sz), 14, 0x20),
	       IM "a row's instance: 256 #0 (the row names 8) takes the table's 01 at 6, never ALCL at the cell 256.1 nor spaces at "
	       "the cell 256.2 — the cell loop's value stands");
	/* (c) THE MODULE'S 46 beside the OLT's 45 — the class's 3 / 4 under the row's values, stored and after the getter */
	msbp_content(c45, 1, 0, 0x8000, 0, 300);
	rc = im_req(OMCI_ACT_CREATE, 45, 1, c45, sizeof c45);
	x = mib_me_find(m, 46, 1);
	ok = rc == OMCI_MR_OK && x && im_is(x, 3, "2020202020202020") && im_is(x, 4, "20202020") && im_is(x, 7, "0002");
	expect(ok && breq(OMCI_ACT_GET, 46, 1, 0x7200) == OMCI_MR_OK && g_br.content_len >= 19 &&
	       get_be16(g_br.content + 3) == 0 && im_all(g_br.content + 5, 12, 0x20) && get_be16(g_br.content + 17) == 0x0002 &&
	       mc_up(m, 46, 1, 3) && im_all(mc_up(m, 46, 1, 3), 8, 0x20),
	       IM "a module-made companion: the module's 46 #1 holds the table's 3 / 4 (spaces) under the row's values (7 0002) — in "
	       "its stored image, in a Get after the module's getter (2 the row's 0000) and in the upload");
	/* (a) AN OLT's CREATE of a class omcid models and drives (171): the image before the parse — the content's 1 / 7 by the
	 * Create's layout over it, the validation, the update (the parser's input TPID), the answer; a later Set over the image */
	g_im_parser = 0;
	rc = im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
	tpid = g_im_tpid;
	nparser = g_im_parser;
	x = mib_me_find(m, 171, 0x0101);
	expect(rc == OMCI_MR_OK && x && im_is(x, 1, "0a") && im_is(x, 7, "0101") && im_is(x, 2, "0020") && im_is(x, 3, "88a8") &&
	       im_is(x, 4, "8100"),
	       IM "an OLT's Create (171): the table's 2 / 3 / 4 (0020, 88a8, 8100) where the Create's layout carries nothing, the "
	       "content's 1 / 7 as sent");
	expect(rc == OMCI_MR_OK && nparser > 0 && tpid == 0x88a8,
	       IM "an OLT's Create (171): THE ORDER — the class's update sees the image with the content over it (the parser is "
	       "handed the image's input TPID 88a8 at the Create, a value the unset-TPID rule cannot give)");
	if (tpid != 0x88a8)
		SAY("  " IM "171's Create: result %u, %u parser write(s), TPID %#x\n", rc, (unsigned)nparser, (unsigned)tpid);
	ok = breq(OMCI_ACT_GET, 171, 0x0101, 0x7000) == OMCI_MR_OK && g_br.content_len >= 9 && get_be16(g_br.content + 3) == 0x0020 &&
	     get_be16(g_br.content + 5) == 0x88a8 && get_be16(g_br.content + 7) == 0x8100;
	rc = im_req(OMCI_ACT_SET, 171, 0x0101, S171, sizeof S171);
	expect(ok && rc == OMCI_MR_OK && x && im_is(x, 3, "9100") && g_im_tpid == 0x9100 && im_is(x, 4, "8100"),
	       IM "an OLT's Create (171): a Get answers the image (0020, 88a8, 8100); gone under a later Set — the OLT's 9100 at 3 "
	       "stored and handed to the parser, 4 the image's");
	/* THE ORDER (300, a stand-in whose validator refuses 0 at 2, 7, 8 — nothing set by create in the table): taken */
	rc = im_req(OMCI_ACT_CREATE, 300, 1, NULL, 0);
	x = mib_me_find(m, 300, 1);
	expect(rc == OMCI_MR_OK && x && im_is(x, 2, "01") && im_is(x, 7, "01") && im_is(x, 8, "01"),
	       IM "THE ORDER — a Create whose class refuses a zero at attributes its layout does not carry (300: 2, 7, 8) is TAKEN "
	       "where the entry's default there is a value the class takes (01): the class's validation judges the image");
	if (rc != OMCI_MR_OK || !x)
		SAY("  " IM "300's Create: result %u, made %d\n", rc, !!x);
	im_end();
}

/*@ (3) THE IMAGE BY THE CLASS ENTRY (W1418 B5, part M4e): in force with the entry the Create's layout is read from — whether the
 * model's rows are in force, SET ASIDE (-device.instances) or its `mib` NOT DECODED (synth_nd_tab: a table document of its own
 * build, the Sercomm form; its 171 {2: 0020, 3: 88a8, 4: 8100}, its 300 {2 / 7 / 8: 01}). For each: the probe of 171 #0x0101 before its
 * Create (nobody created it: the default policy answers the entry's image), the OLT's Create (the image laid before the content:
 * the parser handed 88a8), a Get after it — the probe and the Get EQUAL at the attributes the Create did not carry (2 / 3 / 4);
 * 300's Create (its class refuses 0 at 2 / 7 / 8, nothing set by create) TAKEN on the entry's 01s. And the rows HELD (the
 * automatic device, 46's provisional row): the module's 46 companion takes no image — moments (b) and (c) keep the row's own
 * test — while the OLT's Create of 171 has it */
static const struct ukv B_ND[] = { { "gpon.onu.persona", "synth_nd_tab" }, { NULL, NULL } };

static void im_entry_one(const struct ukv *uci, const char *what)
{
	static const u8 C171[3] = { 0x0a, 0x01, 0x01 };
	static const u8 IMG[6] = { 0x00, 0x20, 0x88, 0xa8, 0x81, 0x00 };   /* 171's 2 / 3 / 4 in the entry: 0020, 88a8, 8100 */
	char t[320];
	u8 pre[6], post[6], r0, r1, r2, r3;
	bool probe, got;
	struct mib *m;
	const struct me *x, *y;
	syn_end();
	if (!im_begin(uci)) {
		snprintf(t, sizeof t, IM "%s: synth_rows builds", what);
		expect(0, t);
		im_end();
		return;
	}
	m = omcid_test_cli_mib();
	r0 = breq(OMCI_ACT_GET, 171, 0x0101, 0x7000);
	probe = r0 == OMCI_MR_OK && g_br.content_len >= 9 && get_be16(g_br.content + 1) == 0x7000 && !mib_me_find(m, 171, 0x0101);
	if (probe)
		memcpy(pre, g_br.content + 3, sizeof pre);
	r1 = im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
	x = mib_me_find(m, 171, 0x0101);
	r2 = breq(OMCI_ACT_GET, 171, 0x0101, 0x7000);
	got = r2 == OMCI_MR_OK && g_br.content_len >= 9 && get_be16(g_br.content + 1) == 0x7000;
	if (got)
		memcpy(post, g_br.content + 3, sizeof post);
	snprintf(t, sizeof t, IM "%s: the probe of 171 #0x0101 before its Create and a Get after it EQUAL at the attributes the Create "
		 "did not carry (2 / 3 / 4: the entry's 0020, 88a8, 8100); the Create taken on the image, the content's 1 / 7 over it, "
		 "the parser handed the input TPID 88a8", what);
	expect(probe && got && !memcmp(pre, post, sizeof pre) && !memcmp(post, IMG, sizeof IMG) && r1 == OMCI_MR_OK && x &&
	       im_is(x, 1, "0a") && im_is(x, 7, "0101") && g_im_tpid == 0x88a8, t);
	if (!(probe && got && !memcmp(pre, post, sizeof pre)))
		SAY("  " IM "%s: probe %u (%d), Create %u made %d, Get %u (%d), TPID %#x\n", what, r0, probe, r1, !!x, r2, got,
		    (unsigned)g_im_tpid);
	r3 = im_req(OMCI_ACT_CREATE, 300, 1, NULL, 0);
	y = mib_me_find(m, 300, 1);
	snprintf(t, sizeof t, IM "%s: 300's Create (its class refuses 0 at 2 / 7 / 8, nothing set by create) TAKEN on the entry's "
		 "01s", what);
	expect(r3 == OMCI_MR_OK && y && im_is(y, 2, "01") && im_is(y, 7, "01") && im_is(y, 8, "01"), t);
	im_end();
}

static void im_entry(void)
{
	const struct me *x;
	struct mib *m;
	u8 c45[17], r1;
	im_entry_one(B_OFF, "-device.instances (the model's rows set aside)");
	im_entry_one(B_ND, "a model whose mib is not decoded (synth_nd_tab)");
	/* HELD: the automatic device — 46's provisional row held: the module's 46 companion takes no image (moment (c), its row's
	 * own test); the OLT's Create of 171 has it */
	syn_end();
	if (im_begin(B_AUTO)) {
		static const u8 C171[3] = { 0x0a, 0x01, 0x01 };
		const struct me *e;
		m = omcid_test_cli_mib();
		msbp_content(c45, 1, 0, 0x8000, 0, 300);
		r1 = im_req(OMCI_ACT_CREATE, 45, 1, c45, sizeof c45);
		x = mib_me_find(m, 46, 1);
		(void)im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
		e = mib_me_find(m, 171, 0x0101);
		expect(r1 == OMCI_MR_OK && x && im_is(x, 3, "0000000000000000") && im_is(x, 4, "00000000") && e && im_is(e, 3, "88a8") &&
		       im_is(e, 4, "8100"),
		       IM "the automatic device (46's provisional row held): the module's 46 #1 holds no default (moment (c) keeps its "
		       "row's test); the OLT's Create of 171 lays the entry's image");
		im_end();
	} else {
		expect(0, IM "synth_rows builds automatic");
		im_end();
	}
}

static bool plant_tab2(const char *f1, const char *t1, const char *f2, const char *t2);

/* (3b) THE DEFAULT POLICY'S STORE (part M4e): a Create the class REFUSES and the policy keeps starts from the same image as the
 * probe of an instance nobody created — one function, omcid_accept.c acc_image. synth_tables' 300 PLANTED: attribute 1 set by
 * create (the Create's content carries it), no default at 2 (its class refuses the zero there), 7 / 8 = 01: the Create of 300 #1
 * (content 1 = 0005) refused and kept; a Get of it reads the image under its content — 0005, 00, 01, 01 —, as the probe of 300 #9
 * answers 0000, 00, 01, 01 */
static void im_store(void)
{
	static const u8 C300[2] = { 0x00, 0x05 };
	u8 pre[5], post[5], rp, rc, rg;
	bool probe, got, kept;
	struct mib *m;
	syn_end();
	if (!plant_tab2("\"n\":1,\"size\":2,\"access\":\"RW\"}",
			"\"n\":1,\"size\":2,\"access\":\"RWS\"}",
			"\"defaults\":[{\"n\":2,\"hex\":\"01\"},{\"n\":7,\"hex\":\"01\"},{\"n\":8,\"hex\":\"01\"}]",
			"\"defaults\":[{\"n\":7,\"hex\":\"01\"},{\"n\":8,\"hex\":\"01\"}]") || !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with 300 planted (1 set by create, no default at 2)");
		im_end();
		return;
	}
	m = omcid_test_cli_mib();
	rp = breq(OMCI_ACT_GET, 300, 9, 0xc300);
	probe = rp == OMCI_MR_OK && g_br.content_len >= 8 && get_be16(g_br.content + 1) == 0xc300;
	if (probe)
		memcpy(pre, g_br.content + 3, sizeof pre);
	rc = im_req(OMCI_ACT_CREATE, 300, 1, C300, sizeof C300);
	kept = rc == OMCI_MR_OK && !mib_me_find(m, 300, 1) && omcid_accept_kind(300, 1, NULL) == 1;
	rg = breq(OMCI_ACT_GET, 300, 1, 0xc300);
	got = rg == OMCI_MR_OK && g_br.content_len >= 8 && get_be16(g_br.content + 1) == 0xc300;
	if (got)
		memcpy(post, g_br.content + 3, sizeof post);
	expect(probe && kept && got && !memcmp(post, "\x00\x05\x00\x01\x01", 5) && !memcmp(pre, "\x00\x00\x00\x01\x01", 5) &&
	       !memcmp(pre + 2, post + 2, 3),
	       IM "the default policy's store: 300's Create refused on the zero at 2 and kept — a Get of it reads the IMAGE under its "
	       "content (1 = 0005 the content's; 7 / 8 = 01 the entry's), as the probe of 300 #9, nobody's, answers 7 / 8 = 01");
	if (!(probe && kept && got))
		SAY("  " IM "store: probe %u (%d), Create %u kept %d (kind %d), Get %u (%d)\n", rp, probe, rc, kept,
		    omcid_accept_kind(300, 1, NULL), rg, got);
	im_end();
}

/* (3c) THE ENTRY KEEPS ITS LAYOUT (part M4e): one layout per entry, stored by the loader with the image (def_on) and read by every
 * reader. synth_tables PLANTED with a class of its own over omcid's 65282 (`replaces`: attribute 1 two bytes where omcid's stand-in
 * holds one, 2 one byte, 3 24 bytes; defaults 2 = 07, 3 = aa x 24) — laid at ITS offsets (1 @0, 2 @2, 3 @3), where omcid's
 * stand-in holds 2 @1 and 3 @2: the probe of 65282 #3, nobody's, answers 2 = 07 and 3 = aa x 24 — by attribute, from where the
 * loader laid them. A restatement (171) keeps omcid's stand-in */
#define IM_AA24 "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
static void im_layout(void)
{
	static const char *const K0 = "\"known_classes\":{\"v\":[46,79,83,171,247,253,256,262,300,65400,";
	static const char *const K1 = "\"known_classes\":{\"v\":[46,79,83,171,247,253,256,262,300,65282,65400,";
	static const char *const A0 = "{\"class\":65400,\"name\":\"SynthOwn\"";
	static const char *const A1 = "{\"class\":65282,\"name\":\"SynthEmop\",\"actions\":256,\"replaces\":true,\"attrs\":["
		"{\"n\":1,\"name\":\"Mode\",\"size\":2,\"access\":\"R\"},{\"n\":2,\"name\":\"Count\",\"size\":1,\"access\":\"R\"},"
		"{\"n\":3,\"name\":\"Table\",\"size\":24,\"access\":\"R\"}],\"defaults\":[{\"n\":2,\"hex\":\"07\"},{\"n\":3,\"hex\":\""
		IM_AA24 "\"}]},{\"class\":65400,\"name\":\"SynthOwn\"";
	const struct omcid_lib_class *lc, *l171;
	const struct omcid_model_class *mc171;
	bool kept, ans;
	u8 rc;
	syn_end();
	if (!plant_tab2(K0, K1, A0, A1) || !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with 65282 planted (a class of its own over omcid's stand-in)");
		im_end();
		return;
	}
	lc = omcid_persona_layout(65282);
	l171 = omcid_persona_layout(171);
	mc171 = omcid_model_find(171);
	/* (the entry in force is the attached copy's — the merged array: its def_on is the table document's entry's class, the same
	 * attributes as its own) */
	kept = lc && lc->cls.attrs && lc->def_on && lc->def_on->attrs == lc->cls.attrs && lc->def_on->nattr == lc->cls.nattr &&
	       l171 && !l171->cls.attrs && mc171 && l171->def_on == mc171->fallback;
	expect(kept, IM "the entry keeps the layout its defaults were laid on: a class of its own (65282 planted) its own, a "
	       "restatement (171) omcid's stand-in");
	rc = breq(OMCI_ACT_GET, 65282, 3, 0x6000);
	ans = rc == OMCI_MR_OK && g_br.content_len >= 28 && get_be16(g_br.content + 1) == 0x6000 && g_br.content[3] == 0x07 &&
	      im_all(g_br.content + 4, 24, 0xaa);
	expect(ans, IM "the probe of 65282 #3 (nobody's) answers the entry's defaults by attribute, read where the loader laid them: "
	       "2 = 07, 3 = aa x 24 (omcid's stand-in holds them one byte earlier)");
	if (!ans)
		SAY("  " IM "layout: Get %u, len %u, mask %04x, 2 = %02x, 3[0] = %02x\n", rc, (unsigned)g_br.content_len,
		    g_br.content_len >= 3 ? (unsigned)get_be16(g_br.content + 1) : 0u, g_br.content_len >= 4 ? g_br.content[3] : 0u,
		    g_br.content_len >= 5 ? g_br.content[4] : 0u);
	im_end();
}

/* (4) A DEFAULT AT AN ATTRIBUTE THE CREATE CARRIES (planted 171.1 = 05): the content's byte stands */
static void im_carried(void)
{
	static const u8 C171[3] = { 0x0a, 0x01, 0x01 };
	const struct me *x;
	u8 rc;
	syn_end();
	if (!plant_tab(",\"defaults\":[{\"n\":2,\"hex\":\"0020\"}", ",\"defaults\":[{\"n\":1,\"hex\":\"05\"},{\"n\":2,\"hex\":\"0020\"}") ||
	    !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with 171.1 = 05 planted");
		im_end();
		return;
	}
	rc = im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
	x = mib_me_find(omcid_test_cli_mib(), 171, 0x0101);
	expect(rc == OMCI_MR_OK && x && im_is(x, 1, "0a") && im_is(x, 2, "0020"),
	       IM "an OLT's Create (171, the entry stating 1 = 05): not at an attribute the Create carries — the content's 0a stands, "
	       "the image's 0020 at 2");
	im_end();
}

/* (5) A STATED ZERO over the module's own non-zero value (moment (c)): synth_rows' 46 row PLANTED without 2 — the table's 46.2
 * = 0000 laid after the module's getter computed the 45's priority 8000 */
#define SYN_ROWS SYN_DIR "mib_rows/synth_rows.json"
static char g_rows[8192];
/* synth_rows' compiled rows document planted with from -> to, and (from2 not NULL) from2 -> to2 after it */
static bool plant_rows(const char *from, const char *to, const char *from2, const char *to2)
{
	static char orig[sizeof g_rows];
	long n = omcid_test_lib_read(NULL, SYN_ROWS, orig, sizeof orig);
	for (u32 k = 0; k < 2u && n > 0; k++) {
		const char *f = k ? from2 : from, *t = k ? to2 : to, *at;
		if (!f)
			break;
		at = strstr(orig, f);
		if (!at || strlen(orig) - strlen(f) + strlen(t) >= sizeof g_rows)
			return false;
		snprintf(g_rows, sizeof g_rows, "%.*s%s%s", (int)(at - orig), orig, t, at + strlen(f));
		strlcpy(orig, g_rows, sizeof orig);
	}
	if (n <= 0)
		return false;
	g_pl2_path = SYN_ROWS;
	g_pl2_text = g_rows;
	return true;
}
static void im_zero(void)
{
	u8 c45[17], rc;
	syn_end();
	if (!plant_rows("\"values\":{\"2\":\"0000\",\"5\":\"00\",\"7\":\"0002\"},\"named\":[2,5,7]",
			"\"values\":{\"5\":\"00\",\"7\":\"0002\"},\"named\":[5,7]", NULL, NULL) || !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with its 46 row planted without 2");
		im_end();
		return;
	}
	msbp_content(c45, 1, 0, 0x8000, 0, 300);
	rc = im_req(OMCI_ACT_CREATE, 45, 1, c45, sizeof c45);
	expect(rc == OMCI_MR_OK && breq(OMCI_ACT_GET, 46, 1, 0x4000) == OMCI_MR_OK && g_br.content_len >= 5 &&
	       get_be16(g_br.content + 3) == 0x0000,
	       IM "a STATED ZERO over a non-zero init value: the module's 46 #1 (its getter computes 2 = the 45's priority 8000) "
	       "answers the table's 0000 at 2, which the planted row no longer names");
	im_end();
}

/* (6) THE MASK FORM AND THE HEX FORM, one image: 46's zero at 2 as compiled (zero_defaults) and planted as hex */
static void im_forms(void)
{
	u8 a[OMCID_ME_DATA_MAX], b[OMCID_ME_DATA_MAX];
	u16 la = 0, lb = 0;
	const struct me_class *k;
	bool ok = false;
	syn_end();
	if (im_begin(B_NAMED)) {
		k = mib_class_lookup(omcid_test_cli_mib(), 46);
		memset(a, 0xff, sizeof a);
		la = omcid_persona_image_lay(k, 46, 1, 0, a);
		im_end();
		if (plant_tab(",\"defaults\":[{\"n\":3,\"hex\":\"2020202020202020\"},{\"n\":4,\"hex\":\"20202020\"}],\"zero_defaults\":16384",
			      ",\"defaults\":[{\"n\":2,\"hex\":\"0000\"},{\"n\":3,\"hex\":\"2020202020202020\"},{\"n\":4,\"hex\":\"20202020\"}]") &&
		    im_begin(B_NAMED)) {
			k = mib_class_lookup(omcid_test_cli_mib(), 46);
			memset(b, 0xff, sizeof b);
			lb = omcid_persona_image_lay(k, 46, 1, 0, b);
			ok = true;
		}
	}
	expect(ok && la == 0x7000 && la == lb && !memcmp(a, b, sizeof a) && a[6] == 0 && a[7] == 0,
	       IM "46's zero default stated in the mask (as compiled) and as hex (planted): the same attributes laid (2, 3, 4), the "
	       "same image byte for byte");
	if (la != lb || la != 0x7000)
		SAY("  " IM "forms: laid 0x%04x / 0x%04x\n", la, lb);
	im_end();
}

/* (7) THE ORDER on a row's instance: synth_rows PLANTED with a row 257 #0 (its line names nothing) and the table with an ONU2-G
 * entry stating 4 / 5 / 8 = 01 — the module's ONU2-G refuses 0 there (lim_onu2_g: 1 alone): the image laid into the line's
 * image before the instance is made, the line builds (and the class's update sees it) */
static void im_row_order(void)
{
	static const char *const E257 = "{\"class\":257,\"name\":\"SynthOnu2G\",\"actions\":256,\"attrs\":["
		"{\"n\":1,\"size\":20,\"access\":\"R\"},{\"n\":2,\"size\":1,\"access\":\"R\"},{\"n\":3,\"size\":2,\"access\":\"R\"},"
		"{\"n\":4,\"size\":1,\"access\":\"R\"},{\"n\":5,\"size\":1,\"access\":\"RW\"},{\"n\":6,\"size\":2,\"access\":\"R\"},"
		"{\"n\":7,\"size\":1,\"access\":\"R\"},{\"n\":8,\"size\":1,\"access\":\"R\"},{\"n\":9,\"size\":2,\"access\":\"R\"},"
		"{\"n\":10,\"size\":4,\"access\":\"R\"},{\"n\":11,\"size\":2,\"access\":\"R\"},{\"n\":12,\"size\":1,\"access\":\"RW\"},"
		"{\"n\":13,\"size\":2,\"access\":\"R\"},{\"n\":14,\"size\":2,\"access\":\"RW\"}],"
		"\"defaults\":[{\"n\":4,\"hex\":\"01\"},{\"n\":5,\"hex\":\"01\"},{\"n\":8,\"hex\":\"01\"}]},{\"class\":262,";
	const struct me *x;
	u16 exec = 0;
	u8 zero[OMCID_ME_DATA_MAX];
	bool built;
	syn_end();
	if (!plant_rows("\"model\":\"[common]\\n", "\"model\":\"[common]\\n257 0\\n",
			"{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]}]",
			"{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]},{\"class\":257,\"evidence\":\"model\",\"ids\":[0]}]") ||
	    !plant_tab("{\"class\":262,", E257)) {
		expect(0, IM "the planted 257 row and entry");
		syn_end();
		return;
	}
	if (!im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with the planted 257 row");
		im_end();
		return;
	}
	built = omcid_test_cli_tmpl_res()->err == 0;
	x = mib_me_find(omcid_test_cli_mib(), 257, 0);
	if (!built || !x || !im_is(x, 4, "01"))
		SAY("  " IM "257 row: built %d (%s), 257 #0 %s, stated %d, 4 / 5 / 8 = %02x %02x %02x\n", built,
		    omcid_test_cli_tmpl_res()->msg, x ? "made" : "absent", omcid_persona_inst_states(257), x ? x->data[23] : 0xff,
		    x ? x->data[24] : 0xff, x ? x->data[28] : 0xff);
	memset(zero, 0, sizeof zero);
	if (x)
		(void)omcid_me_validate(omcid_test_cli_ctx(), omcid_test_cli_mib(), x, zero, &exec);
	expect(built && x && omcid_persona_inst_states(257) && im_is(x, 4, "01") && im_is(x, 5, "01") && im_is(x, 8, "01") &&
	       (exec & 0x1900u) == 0x1900u,
	       IM "THE ORDER on a row's instance — the row 257 #0 (its line names nothing; the module's ONU2-G refuses 0 at 4 / 5 / 8) "
	       "builds: the table's 01 laid into the line's image before the instance is made and its class's init judged it");
	im_end();
}

/* (8) A CREATE HANDLER THAT PARSES INTO A BUFFER OF ITS OWN (ME 65528, omcid_me_loopdet.c ld_create: the content, the validation
 * and the init on a local image) — it starts from the instance's image: the table PLANTED with a 65528 restatement whose Create
 * carries attribute 1 alone (2-5 RW) and states 2 / 3 = 0001, 4 = 0005 — the module's class refuses 0 at 2 (ld_validate: 1 or 2):
 * the Create is taken and the defaults the content does not carry are stored */
static void im_loopdet(void)
{
	static const char *const LAST = "\"name\":\"SynthCompanion\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,"
		"\"access\":\"R\"}]}]}";
	static const char *const E65528 = "\"name\":\"SynthCompanion\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,"
		"\"access\":\"R\"}]},{\"class\":65528,\"actions\":424,\"attrs\":[{\"n\":1,\"size\":4,\"access\":\"RS\"},"
		"{\"n\":2,\"size\":2,\"access\":\"RW\"},{\"n\":3,\"size\":2,\"access\":\"RW\"},{\"n\":4,\"size\":2,\"access\":\"RW\"},"
		"{\"n\":5,\"size\":2,\"access\":\"RW\"},{\"n\":6,\"size\":7,\"access\":\"RW\",\"table\":true}],"
		"\"defaults\":[{\"n\":2,\"hex\":\"0001\"},{\"n\":3,\"hex\":\"0001\"},{\"n\":4,\"hex\":\"0005\"}]}]}";
	static const u8 C65528[4] = { 0x00, 0x00, 0x00, 0x07 };   /* attribute 1 (operator id): all the planted layout carries */
	const struct me *x;
	u8 rc;
	syn_end();
	if (!plant_tab(LAST, E65528) || !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with a 65528 restatement planted");
		im_end();
		return;
	}
	rc = im_req(OMCI_ACT_CREATE, 65528, 0, C65528, sizeof C65528);
	x = mib_me_find(omcid_test_cli_mib(), 65528, 0);
	expect(dp_sbc_layout(omci_me_class_find(65528)) == 0x8000 && rc == OMCI_MR_OK && x &&
	       im_is(x, 1, "00000007") && im_is(x, 2, "0001") && im_is(x, 3, "0001") && im_is(x, 4, "0005") && im_is(x, 5, "0000"),
	       IM "an OLT's Create through a handler that parses into a buffer of its own (65528): the content over the INSTANCE'S image "
	       "— taken (the module's class refuses 0 at 2), 1 the content's, 2 / 3 / 4 the table's 0001 / 0001 / 0005, 5 zero");
	if (rc != OMCI_MR_OK || !x)
		SAY("  " IM "65528's Create: result %u, made %d, layout 0x%04x\n", rc, !!x,
		    (unsigned)dp_sbc_layout(omci_me_class_find(65528)));
	im_end();
}

/* (9) WHERE THE OWNER'S LAYERS MEET THE IMAGE (part O2's cell loop): a cell the owner's custom profile states, at an attribute the
 * class table also defaults — the table PLANTED with 256.4 = 00 and an ME 7 entry stating 1-4 — on synth_rows' row instances 256 #0
 * and 7 #0 / #1 (both rows of the model: moment (b)): the image lays no cell (256.4; all four attributes of ME 7 #0 / #1 are
 * cells): the owner's 256.4 = 1 stands on the built MIB and on the MIB the OLT's MIB reset rebuilds; ME 7 #0 / #1 hold byte for
 * byte what the same build holds with no entry for 7 (the cell loop's start values); an ME 7 instance that is no cell coordinate
 * (#2) takes the whole image. (No cell class takes an OLT's Create: ONU-G, ONU2-G and ME 7 have no Create action) */
static bool plant_tab2(const char *f1, const char *t1, const char *f2, const char *t2)
{
	static char orig[sizeof g_tab];
	long n = omcid_test_lib_read(NULL, SYN_TAB, orig, sizeof orig);
	for (u32 k = 0; k < 2u && n > 0; k++) {
		const char *f = k ? f2 : f1, *t = k ? t2 : t1, *at = strstr(orig, f);
		if (!at || strlen(orig) - strlen(f) + strlen(t) >= sizeof g_tab)
			return false;
		snprintf(g_tab, sizeof g_tab, "%.*s%s%s", (int)(at - orig), orig, t, at + strlen(f));
		strlcpy(orig, g_tab, sizeof orig);
	}
	g_pl_path = SYN_TAB;
	g_pl_text = g_tab;
	return n > 0;
}
/* the profile uci resolves to, with ITS identity the one the classes' inits read (omcid_ident_get: the daemon's own; the cell loop's
 * TM option reaches ONU-G's attribute 4 there), then the build */
static bool im_begin_own(const struct ukv *uci)
{
	if (!kdoc(uci))
		return false;
	omcid_ident_set(&g_c.id);
	return im_begin(uci);
}
static void im_end_own(void)
{
	omcid_ident_set(NULL);
	im_end();
}
static void im_owner(void)
{
	static const struct ukv PROF[] = { { "gpon.onu.persona", "u_m4b" }, { "gpon.u_m4b", "profile" },
					   { "gpon.u_m4b.base", "synth_rows" }, { "gpon.u_m4b.cell", "256.4=1" }, { NULL, NULL } };
	static const char *const D256 = "{\"n\":2,\"hex\":\"2020202020202020202020202020\"},{\"n\":6,\"hex\":\"01\"}]}";
	static const char *const D256_4 = "{\"n\":2,\"hex\":\"2020202020202020202020202020\"},{\"n\":4,\"hex\":\"00\"},{\"n\":6,\"hex\":\"01\"}]}";
	static const char *const AT7 = "\"classes\":[{\"class\":46,";
	static const char *const E7 = "\"classes\":[{\"class\":7,\"actions\":256,\"attrs\":[{\"n\":1,\"size\":14,\"access\":\"R\"},"
		"{\"n\":2,\"size\":1,\"access\":\"R\"},{\"n\":3,\"size\":1,\"access\":\"R\"},{\"n\":4,\"size\":1,\"access\":\"R\"}],"
		"\"defaults\":[{\"n\":1,\"hex\":\"5441424c4556455253494f4e3030\"},"
		"{\"n\":2,\"hex\":\"01\"},{\"n\":3,\"hex\":\"01\"},{\"n\":4,\"hex\":\"01\"}]},{\"class\":46,";
	u8 ctl[2][OMCID_ME_DATA_MAX], img[OMCID_ME_DATA_MAX];
	const struct omcid_lib_class *lc;
	const struct me_class *k7;
	struct mib *m;
	const struct me *g, *s[2];
	u16 laid[3];
	bool control = false, built, same, rebuilt;
	/* the control: the same owner's profile, the table as compiled (no entry for 7, no default at 256.4) */
	syn_end();
	if (im_begin_own(PROF)) {
		m = omcid_test_cli_mib();
		s[0] = mib_me_find(m, 7, 0);
		s[1] = mib_me_find(m, 7, 1);
		control = s[0] && s[1] && (g = mib_me_find(m, 256, 0)) && im_is(g, 4, "01");
		for (u32 i = 0; control && i < 2u; i++)
			memcpy(ctl[i], s[i]->data, sizeof ctl[i]);
		if (!control)
			SAY("  " IM "owner control: persona %s, profile %d, 7 #0 %d #1 %d, 256 #0 %d\n", omcid_persona_get() ? "set" : "none",
			    g_c.prof.profile ? 1 : 0, !!s[0], !!s[1], !!mib_me_find(m, 256, 0));
	} else {
		SAY("  " IM "owner control: the profile does not build\n");
	}
	im_end_own();
	syn_end();
	if (!control || !plant_tab2(D256, D256_4, AT7, E7) || !im_begin_own(PROF)) {
		expect(0, IM "the owner's custom profile on synth_rows builds (the control, then the table planted with 256.4 and an ME 7 "
		       "entry)");
		im_end_own();
		return;
	}
	m = omcid_test_cli_mib();
	lc = omcid_persona_layout(7);
	k7 = mib_class_lookup(m, 7);
	for (u16 i = 0; i < 3u; i++) {
		memset(img, 0xff, sizeof img);
		laid[i] = omcid_persona_image_lay(k7, 7, i, 0, img);
	}
	g = mib_me_find(m, 256, 0);
	s[0] = mib_me_find(m, 7, 0);
	s[1] = mib_me_find(m, 7, 1);
	built = lc && (lc->def_mask & 0xf000u) == 0xf000u && omcid_persona_layout(256) &&
		(omcid_persona_layout(256)->def_mask & 0x1000u) && omcid_persona_inst_states(7) && g && im_is(g, 4, "01") &&
		g_c.prof.profile;
	same = s[0] && s[1] && !memcmp(s[0]->data, ctl[0], sizeof ctl[0]) && !memcmp(s[1]->data, ctl[1], sizeof ctl[1]);
	(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	g = mib_me_find(m, 256, 0);
	s[0] = mib_me_find(m, 7, 0);
	s[1] = mib_me_find(m, 7, 1);
	rebuilt = g && im_is(g, 4, "01") && s[0] && s[1] && !memcmp(s[0]->data, ctl[0], sizeof ctl[0]) &&
		  !memcmp(s[1]->data, ctl[1], sizeof ctl[1]);
	if (!(built && same && rebuilt && !laid[0] && !laid[1] && laid[2] == 0xf000u))
		SAY("  " IM "owner: built %d same %d rebuilt %d; laid #0 0x%04x #1 0x%04x #2 0x%04x; 7's defaults 0x%04x, 256's 0x%04x, "
		    "table: %s\n", built, same, rebuilt, (unsigned)laid[0], (unsigned)laid[1], (unsigned)laid[2],
		    lc ? (unsigned)lc->def_mask : 0xffffu,
		    omcid_persona_layout(256) ? (unsigned)omcid_persona_layout(256)->def_mask : 0xffffu, g_c.prof.table_why);
	expect(built && rebuilt && g_c.prof.profile,
	       IM "the owner's custom profile states 256.4 = 1 where the table defaults 00: the owner's value stands on synth_rows' row "
	       "256 #0 — on the built MIB and on the MIB the OLT's MIB reset rebuilds");
	expect(same && !laid[0] && !laid[1] && laid[2] == 0xf000u,
	       IM "ME 7 under the owner's profile with the table stating 1-4: #0 / #1 (every attribute a cell) take nothing of the image — "
	       "byte for byte the build without the entry, before and after the rebuild —; #2 (no cell coordinate) takes all four");
	im_end_own();
}

/*@ (10) A PER-UNIT ATTRIBUTE (W1334 part M10, W1420 L1d: `unit`) — per unit says the value is the unit's own, not that the
 * instance starts from zero. MOMENT (b), a row's instance: synth_rows' 65400 row PLANTED naming 6 (behind the table attribute 5:
 * no line token reaches it, so the line's image holds 0 there) — as a STATED value (`named` alone: the image keeps the line's 00)
 * and as PER UNIT (`unit`: the table's 5a laid, on #1 and #2); the mechanism's own companion (65406 beside the module's VEIP),
 * its row naming 1 per unit with no value and the table PLANTED with 65406.1 = 1234: the companion holds 1234; named alone, 0000.
 * MOMENT (c), a module-made companion: synth_rows' 46 row PLANTED with 3 per unit — the module's 46 #1 keeps 3 as its code made
 * it (never the table's spaces), and still takes 4 (spaces: not named) */
static void im_unit(void)
{
	static const char *const R65400 = "\"named\":[1,4],\"unit\":[4],\"named_by_id\"";
	static const char *const LAST = "\"name\":\"SynthCompanion\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,"
		"\"access\":\"R\"}]}]}";
	static const char *const D65406 = "\"name\":\"SynthCompanion\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,"
		"\"access\":\"R\"}],\"defaults\":[{\"n\":1,\"hex\":\"1234\"}]}]}";
	static const char *const R65406 = "\"values\":{\"1\":\"abcd\"},\"named\":[1]}";
	const struct me *x, *y;
	u8 c45[17], rc;
	bool kept = false, laid = false, ckept = false, claid = false, built[4] = { false, false, false, false };
	/* (b) a list row: 6 stated (kept) / 6 per unit (laid) */
	for (u32 k = 0; k < 2u; k++) {
		syn_end();
		if (!plant_rows(R65400, k ? "\"named\":[1,4,6],\"unit\":[4,6],\"named_by_id\"" :
				"\"named\":[1,4,6],\"unit\":[4],\"named_by_id\"", NULL, NULL) || !im_begin(B_NAMED)) {
			im_end();
			continue;
		}
		built[k] = true;
		x = mib_me_find(omcid_test_cli_mib(), 65400, 1);
		y = mib_me_find(omcid_test_cli_mib(), 65400, 2);
		if (k)
			laid = x && y && im_is(x, 6, "5a") && im_is(y, 6, "5a") && im_is(x, 1, "0a");
		else
			kept = x && y && im_is(x, 6, "00") && im_is(y, 6, "00");
		im_end();
	}
	expect(built[0] && built[1] && kept && laid,
	       IM "a PER-UNIT attribute of a row's instance (moment (b)): 65400 #1 / #2 naming 6 per unit take the table's 5a there (the "
	       "row's own 0a at 1 stands); naming 6 as a stated value, they keep the line's 00");
	/* (b) the mechanism's own companion: 1 per unit (laid) / named alone (kept) */
	for (u32 k = 0; k < 2u; k++) {
		syn_end();
		if (!plant_rows(R65406, k ? "\"named\":[1],\"unit\":[1]}" : "\"named\":[1]}", NULL, NULL) ||
		    !plant_tab(LAST, D65406) || !im_begin(B_NAMED)) {
			im_end();
			continue;
		}
		built[2 + k] = true;
		x = mib_me_find(omcid_test_cli_mib(), 65406, 0x0101);
		if (k)
			claid = x && im_is(x, 1, "1234");
		else
			ckept = x && im_is(x, 1, "0000");
		im_end();
	}
	expect(built[2] && built[3] && claid && ckept,
	       IM "a PER-UNIT attribute of the mechanism's companion (moment (b)): 65406 #0x0101 beside the module's VEIP, its row naming "
	       "1 per unit, takes the table's 1234; naming 1 with no value, it keeps 0000");
	/* (c) the module's 46: 3 per unit kept as the module made it, 4 (not named) the table's spaces */
	syn_end();
	if (!plant_rows("\"values\":{\"2\":\"0000\",\"5\":\"00\",\"7\":\"0002\"},\"named\":[2,5,7]",
			"\"values\":{\"2\":\"0000\",\"5\":\"00\",\"7\":\"0002\"},\"named\":[2,3,5,7],\"unit\":[3]", NULL, NULL) ||
	    !im_begin(B_NAMED)) {
		expect(0, IM "synth_rows builds with its 46 row planted with 3 per unit");
		im_end();
		return;
	}
	msbp_content(c45, 1, 0, 0x8000, 0, 300);
	rc = im_req(OMCI_ACT_CREATE, 45, 1, c45, sizeof c45);
	x = mib_me_find(omcid_test_cli_mib(), 46, 1);
	expect(rc == OMCI_MR_OK && x && !im_is(x, 3, "2020202020202020") && im_is(x, 4, "20202020") && im_is(x, 7, "0002") &&
	       breq(OMCI_ACT_GET, 46, 1, 0x3000) == OMCI_MR_OK && g_br.content_len >= 15 && !im_all(g_br.content + 3, 8, 0x20) &&
	       im_all(g_br.content + 11, 4, 0x20),
	       IM "a PER-UNIT attribute of a module-made companion (moment (c)): the module's 46 #1, its row naming 3 per unit, keeps 3 "
	       "as the module's code made it — stored and in a Get — and takes the table's spaces at 4");
	im_end();
}

static void t_persona_image(void)
{
	im_shipped();
	im_sercomm();
	im_named();
	im_entry();
	im_store();
	im_layout();
	im_carried();
	im_zero();
	im_forms();
	im_row_order();
	im_loopdet();
	im_owner();
	im_unit();
	syn_end();
}
OMCID_UTEST(t_persona_image);

/*@ A MODEL THAT STATES NO ROWS GIVES ITS OWN CLASSES WHATEVER ITS TEMPLATE (W1334 part O6b; omcid_persona.c model_gives and
 * omcid_persona_class_at): a class entry a model states is the model's statement whatever its instances come from. The SYNTHETIC
 * synth_nd_tab by name — no text (its mib not decoded), no rows, a table document of its own build — on the module's VEIP
 * template: its 153 (a class omcid has none of: the entry's own layout, five attributes) IS the class registered, the one
 * function a line meets returns it, an OLT's Create makes the instance in that layout with the entry's defaults laid at the
 * attributes the Create does not carry (153.4 / .5 = 07 / 2d, the synthetic document's own) and a Get answers them. Before the
 * rule a model registered its classes only when it held a text or rows: an EXPORTED model names the module's template and holds
 * neither, so its imported copy registered none of the entries the resolver holds in force (the G-010G-R's copy: the OLT read
 * zeros at ME 7 #0 attribute 5, the derived class's appended product code). Every check "persona instances textless: …"
 * (test/cli_mutants.py IN: persona_textless_*) */
static const struct ukv B_TEXTLESS[] = { { "gpon.onu.persona", "synth_nd_tab" }, { NULL, NULL } };

static void t_persona_inst_textless(void)
{
	static const u8 C153[4] = { 0x00, 0x01, 0x00, 0x02 };   /* 153's two set-by-create attributes, 1 and 2 */
	const struct omcid_persona *d;
	const struct omcid_lib_class *lc;
	const struct me_class *k;
	const struct me *x;
	struct mib *m;
	bool prop;
	u8 rc, g;
	syn_end();
	if (!im_begin(B_TEXTLESS)) {
		expect(0, "persona instances textless: synth_nd_tab by name builds");
		im_end();
		return;
	}
	m = omcid_test_cli_mib();
	d = omcid_persona_get();
	/* THE PROPERTY, checked (not assumed): no text, no rows, a table document of its own; 153 a class omcid has none of */
	prop = d && d->name && str_eq(d->name, "synth_nd_tab") && !d->mib && !d->inst && !d->rows_named && d->oem_id &&
	       !omci_me_class_find(153) && !omcid_class_resolve(153);
	k = mib_class_lookup(m, 153);
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(prop && k && k == omcid_persona_class(153) && lc && &lc->cls == k && !lc->unknown && !omcid_persona_mib_alone(153) &&
	       k->nattr == 5,
	       "persona instances textless: a model with no text and no rows (synth_nd_tab, the module's template) registers its own "
	       "class entry of 153 — the class the one function returns, an ordinary class of five attributes as the entry lays it out");
	rc = im_req(OMCI_ACT_CREATE, 153, 1, C153, sizeof C153);
	x = mib_me_find(m, 153, 1);
	g = breq(OMCI_ACT_GET, 153, 1, 0x1800);
	expect(rc == OMCI_MR_OK && x && x->cls == k && im_is(x, 1, "0001") && im_is(x, 2, "0002") && im_is(x, 4, "07") &&
	       im_is(x, 5, "2d") && g == OMCI_MR_OK && g_br.content_len >= 5 && get_be16(g_br.content + 1) == 0x1800 &&
	       g_br.content[3] == 0x07 && g_br.content[4] == 0x2d,
	       "persona instances textless: an OLT's Create of 153 #1 makes it in the entry's layout (the content's 0001 / 0002 at 1 / 2, "
	       "the entry's 07 / 2d at 4 / 5) and a Get of attributes 4-5 answers 07 2d");
	if (!(prop && k && rc == OMCI_MR_OK && x))
		SAY("  persona instances textless: the property %d, class %s, Create %u, made %d, Get %u\n", prop,
		    k ? "registered" : "NOT registered", rc, !!x, g);
	im_end();
}
OMCID_UTEST(t_persona_inst_textless);

/*@ ---- W1334 §5.8 part M4f — A RESTATEMENT NAMES ITS LAYOUT (W1418 B4). A class the module has in two layouts (ME 336: the first,
 * 8 attributes / 24 bytes, and its OMCC 0xA4 / 0xB4 one, 12 / 34) restated by a model's class table is laid on the layout the
 * compiled entry NAMES (`layout`, absent = the first) and, while the entry is in force, the module registers THAT layout —
 * the class, its model row, its validate limits —, whatever OMCC version an owner types: the document loads and the class
 * presents the model's form under 0xA0 and under 0xA4, in the daemon's two orders (the start: the library read at the module's
 * default, the owner's version applied at the build — omcid_main.c main; a reload that reads the library again while the
 * owner's 0xA4 is in force — resolve_new). synth_tables PLANTED with each form (the compiled entry as gen_oem_classes writes
 * it); synth_rows with its rows set aside (the module's VEIP template gives 336 #0); the known answers by hand from the two
 * layouts (src/omcid/me_desc: omcid751_me.json 336, omcid819_later.json "a4"). Every check is named "persona layout: …"
 * (test/cli_mutants.py LY) */
#define LY "persona layout: "
#define LY_K0 "\"known_classes\":{\"v\":[46,79,83,171,247,253,256,262,300,65400,"
#define LY_K1 "\"known_classes\":{\"v\":[46,79,83,171,247,253,256,262,300,336,65400,"
#define LY_A0 "{\"class\":65400,\"name\":\"SynthOwn\""
#define LY_HEAD "{\"class\":336,\"name\":\"SynthDynPwr\",\"actions\":384,"
#define LY_A1_8 "{\"n\":1,\"size\":1,\"access\":\"R\"},{\"n\":2,\"size\":1,\"access\":\"RW\"},{\"n\":3,\"size\":2,\"access\":\"R\"}," \
	"{\"n\":4,\"size\":2,\"access\":\"R\"},{\"n\":5,\"size\":4,\"access\":\"RW\"},{\"n\":6,\"size\":4,\"access\":\"RW\"}"
#define LY_FIRST LY_HEAD "\"attrs\":[" LY_A1_8 ",{\"n\":7,\"size\":2,\"access\":\"RW\"},{\"n\":8,\"size\":8,\"access\":\"RW\"}]},"
#define LY_L2_12 LY_A1_8 ",{\"n\":7,\"size\":4,\"access\":\"RW\"},{\"n\":8,\"size\":2,\"access\":\"RW\"}," \
	"{\"n\":9,\"size\":8,\"access\":\"RW\"},{\"n\":10,\"size\":1,\"access\":\"R\"},{\"n\":11,\"size\":1,\"access\":\"RW\"}," \
	"{\"n\":12,\"size\":4,\"access\":\"RW\"}"
#define LY_SECOND LY_HEAD "\"layout\":2,\"attrs\":[" LY_L2_12 "]},"
#define LY_DERIVED LY_HEAD "\"layout\":2,\"attrs\":[" LY_L2_12 ",{\"n\":13,\"name\":\"Extra\",\"size\":1,\"access\":\"RW\"}]},"
#define LY_REPL2 LY_HEAD "\"replaces\":true,\"attrs\":[" LY_L2_12 "]},"
#define LY_ONE "{\"class\":336,\"name\":\"SynthDynPwr\",\"actions\":384,\"layout\":1,\"attrs\":[" LY_A1_8 "]},"
static const struct ukv LY_A0CFG[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
				       { "gpon.u_t.fact", "-model.instances" }, { NULL, NULL } };
static const struct ukv LY_A4CFG[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
				       { "gpon.u_t.fact", "-model.instances" }, { "gpon.onu.omcc_version", "164" }, { NULL, NULL } };
static int (*g_ly_issue)(struct omci_ctx *, u32, void *, u32);
static s64 g_ly_mode;   /* the mode the last PSM request handed the driver (-1: none) */
static int ly_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (cmd == OMCID_IOC_PSM_CFG_SET && data && size >= 4u)
		g_ly_mode = (s64)get_be32((const u8 *)data);
	return g_ly_issue(ctx, cmd, data, size);
}
/* the planted entry (NULL: none) read with load_v the OMCC version in force, the MIB built at the owner's version (uci) */
static bool ly_begin(const char *entry, u8 load_v, const struct ukv *uci)
{
	static char e[2048];
	syn_end();
	omcid_omcc_version_set(load_v);
	snprintf(e, sizeof e, "%s" LY_A0, entry ? entry : "");
	if ((entry && !plant_tab2(LY_K0, LY_K1, LY_A0, e)) || !kdoc(uci))
		return false;
	omcid_profile_set(&g_c.prof);
	if (!omcid_test_cli_env_omcc(B_TMPL, g_o.omcc))
		return false;
	g_ly_issue = omcid_test_cli_ctx()->dev_issue;
	omcid_test_cli_ctx()->dev_issue = ly_issue;
	return true;
}
static void ly_end(void)
{
	omcid_test_cli_ctx()->dev_issue = g_ly_issue;
	omcid_test_cli_env_end();
	bld_end();
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
}
/* what the module presents of 336 under the build: the layout the entry in force is laid on (0: none), the class / model row /
 * validate records registered, a Get of attributes 1-8 and of 9-12 */
struct ly_seen { bool loaded; u8 on; u8 cls, row, vd; u8 g18, g912; u16 m18, m912; };
static struct ly_seen ly_seen(void)
{
	struct ly_seen s;
	const struct omcid_lib_class *lc = omcid_persona_layout(336);
	const struct me_class *k = mib_class_lookup(omcid_test_cli_mib(), 336);
	const struct omcid_vd_class *vd = omcid_vd_class(336);
	memset(&s, 0, sizeof s);
	s.loaded = omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && !g_c.prof.table_why[0];
	s.on = lc ? omcid_layout_of(336, lc->def_on) : 0;
	s.cls = k == omcid_class_layout(336, 1) ? 1 : k == omcid_class_layout(336, 2) ? 2 : 0;
	s.row = omcid_model_find(336) == omcid_model_layout(336, 1) ? 1 : omcid_model_find(336) == omcid_model_layout(336, 2) ? 2 : 0;
	s.vd = vd ? vd->nattr : 0;
	s.g18 = breq(OMCI_ACT_GET, 336, 0, 0xff00);
	s.m18 = g_br.content_len >= 3 ? get_be16(g_br.content + 1) : 0;
	s.g912 = breq(OMCI_ACT_GET, 336, 0, 0x00f0);
	s.m912 = g_br.content_len >= 3 ? get_be16(g_br.content + 1) : 0;
	return s;
}
static void ly_say(const char *tag, const struct ly_seen *s)
{
	SAY("  " LY "%s: loaded %d (table \"%s\"), entry on layout %u, class %u row %u validate %u attrs; Get 1-8 %u (mask %04x), "
	    "Get 9-12 %u (mask %04x); version in force 0x%02x\n", tag, s->loaded, g_c.prof.table_why, (unsigned)s->on,
	    (unsigned)s->cls, (unsigned)s->row, (unsigned)s->vd, (unsigned)s->g18, (unsigned)s->m18, (unsigned)s->g912,
	    (unsigned)s->m912, (unsigned)omcid_omcc_version());
}
/* the model's form on layout n: loaded, the entry laid on n, n's class / row / limits registered; attributes 1-8 answered, 9-12
 * answered on the second and refused (9: the class has none) on the first */
static bool ly_form(const struct ly_seen *s, u8 n)
{
	return s->loaded && s->on == n && s->cls == n && s->row == n && s->vd == (n == 1 ? 8 : 12) && s->g18 == OMCI_MR_OK &&
	       s->m18 == 0xff00 && (n == 1 ? s->g912 == OMCI_MR_ATTR_FAILED : s->g912 == OMCI_MR_OK && s->m912 == 0x00f0);
}
static void t_persona_layout(void)
{
	static const struct { const char *tag, *entry; u8 load; const struct ukv *uci; u8 n; bool set; } RUNS[] = {
		{ "the first layout's form, read and built at 0xA0", LY_FIRST, 0xA0, LY_A0CFG, 1, false },
		{ "the first layout's form, the start (read at the default, the owner's 0xA4 at the build)", LY_FIRST, 0xA0, LY_A4CFG, 1,
		  false },
		{ "the first layout's form, a reload reading the library while the owner's 0xA4 is in force", LY_FIRST, 0xA4, LY_A4CFG, 1,
		  false },
		{ "the second layout's form (`layout` 2), read and built at 0xA0", LY_SECOND, 0xA0, LY_A0CFG, 2, false },
		{ "the second layout's form (`layout` 2), read and built at 0xA4", LY_SECOND, 0xA4, LY_A4CFG, 2, true },
		{ "a derived class on the second layout (12 + an appended 13), at 0xA0", LY_DERIVED, 0xA0, LY_A0CFG, 2, false },
	};
	struct ly_seen s;
	char t[240];
	for (u32 i = 0; i < ARRAY_LEN(RUNS); i++) {
		bool ok = ly_begin(RUNS[i].entry, RUNS[i].load, RUNS[i].uci);
		s = ok ? ly_seen() : (struct ly_seen){ 0 };
		snprintf(t, sizeof t, LY "%s: the document loads and the module presents that form — layout %u: its class, model row "
			 "and limits, attributes %s", RUNS[i].tag, (unsigned)RUNS[i].n, RUNS[i].n == 1 ? "1-8 alone" : "1-12");
		expect(ok && ly_form(&s, RUNS[i].n), t);
		if (!ok || !ly_form(&s, RUNS[i].n))
			ly_say(RUNS[i].tag, &s);
		if (ok && RUNS[i].set) {
			/* a model presenting the later layout stays awake under the default gpon.onu.power_saving never — the OLT's
			 * mode stored, the driver handed 0: the one rule of both layouts (omcid_test_equip.c t_eq_dyn_pwr_option has
			 * the rest) */ /*@ TASKS #736, #884 */
			static const u8 C[3] = { 0x40, 0x00, 0x01 };
			const struct me *d = mib_me_find(omcid_test_cli_mib(), 336, 0);
			u8 rc;
			g_ly_mode = -1;
			rc = im_req(OMCI_ACT_SET, 336, 0, C, sizeof C);
			expect(rc == OMCI_MR_OK && d && d->data[1] == 1 && g_ly_mode == 0,
			       LY "the second layout's form at 0xA4: an OLT's mode 1 stored, the driver handed mode 0 (power saving "
			       "never, the default)");
		}
		ly_end();
	}
	/* the control: no entry — the OMCC version decides, as before part M4f */
	for (u32 v = 0; v < 2; v++) {
		bool ok = ly_begin(NULL, v ? 0xA4 : 0xA0, v ? LY_A4CFG : LY_A0CFG);
		s = ok ? ly_seen() : (struct ly_seen){ 0 };
		snprintf(t, sizeof t, LY "control, no entry of 336 at 0x%s: the OMCC version's layout (%u)", v ? "A4" : "A0", v + 1u);
		expect(ok && s.on == 0 && s.cls == v + 1u && s.row == v + 1u && omcid_layout_stated(336) == 0, t);
		ly_end();
	}
	/* the refusals: `replaces` beside a layout omcid has (the second); a `layout` of a class with one; the first named */
	{
		static const struct { const char *entry, *want, *why; } BAD[] = {
			{ LY_REPL2, "replaces a class whose layout agrees with omcid's second",
			  "a `replaces` entry that agrees with omcid's SECOND layout (12 attributes of its sizes): refused — restated, naming it" },
			{ LY_ONE, "layout names one of omcid's layouts of the class past the first",
			  "`layout` 1 (the first is the absence of the member: one spelling): refused" },
		};
		for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
			(void)ly_begin(BAD[i].entry, 0xA0, LY_A0CFG);
			snprintf(t, sizeof t, LY "%s", BAD[i].why);
			expect(strstr(g_c.prof.table_why, BAD[i].want) != NULL, t);
			if (!strstr(g_c.prof.table_why, BAD[i].want))
				SAY("  " LY "refusal %u: table \"%s\"\n", (unsigned)i, g_c.prof.table_why);
			ly_end();
		}
	}
	{
		bool ok;
		syn_end();
		ok = plant_tab(",\"defaults\":[{\"n\":2,\"hex\":\"0020\"}", ",\"layout\":2,\"defaults\":[{\"n\":2,\"hex\":\"0020\"}") &&
		     kdoc(LY_A0CFG);
		expect(ok && strstr(g_c.prof.table_why, "layout names one of omcid's layouts of the class past the first (it has 1)"),
		       LY "a `layout` on a class omcid has in one layout (171): refused");
		syn_end();
	}
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
	syn_end();
}
OMCID_UTEST(t_persona_layout);

/* ======================================================================================= the loader's reasons, whole */
/* A REASON IS NEVER CUT. A document beside the library that does not load is said with its label and its path
 * ("the <label> tables (<path>) are larger than the loader reads", "the rows of <label> (<path>) …"); each buffer holding one
 * is sized from the bounds of its parts (omcid_library.h OMCID_LIB_WHY_MAX, asserted per form at compile time). Here every
 * part at its bound: a label of OMCID_LIB_LABEL_MAX bytes, the library's path of OMCID_LIB_PATH_MAX (the tests' directory
 * walked with./ to it), the longest word — and each reason read back WHOLE where the owner reads it (the attach's why, the
 * base's table_why, the build's validator). The control: a path one byte over the bound refuses the library, said. */ /*@ W1334 part M17 */
#define WW SYN_DIR "personas.json"
static char g_ww_dir[OMCID_LIB_PATH_MAX + 1u], g_ww_lib[16384], g_ww_path[OMCID_LIB_PATH_MAX + 2u];
static char g_ww_doc[OMCID_LIB_DOC_PATH_MAX + 1u];

/* the synthetic library at a path of `len` bytes (SYN_DIR walked with ./), its table's label (or_dev: the device synth_rows'
 * label) replaced by `lab`; g_ww_dir = its directory. false = not planted */
static bool ww_plant(u32 len, const char *lab, bool or_dev)
{
	static const char *const TAB = "\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\","
				       "\"label\":\"Synthetic synth_rows\"";
	static const char *const DEV = "\"name\":\"synth_rows\",\"label\":\"Synthetic synth_rows\"";
	static char orig[16384];
	const char *from = or_dev ? DEV : TAB, *at;
	size_t n = (size_t)omcid_test_lib_read(NULL, WW, orig, sizeof orig), d;
	if ((long)n <= 0 || !(at = strstr(orig, from)) || len >= sizeof g_ww_path || len < sizeof WW)
		return false;
	snprintf(g_ww_dir, sizeof g_ww_dir, "%s", SYN_DIR);
	for (d = strlen(g_ww_dir); d + 2u + sizeof "personas.json" - 1u <= len; d += 2u)
		strcat(g_ww_dir, "./");
	if (d + sizeof "personas.json" - 1u < len)
		strcat(g_ww_dir, "/");   /* (one byte short: a second slash) */
	snprintf(g_ww_path, sizeof g_ww_path, "%spersonas.json", g_ww_dir);
	if (strlen(g_ww_path) != len)
		return false;
	if (or_dev)
		snprintf(g_ww_lib, sizeof g_ww_lib, "%.*s\"name\":\"synth_rows\",\"label\":\"%s\"%s", (int)(at - orig), orig, lab,
			 at + strlen(from));
	else
		snprintf(g_ww_lib, sizeof g_ww_lib, "%.*s\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\","
			 "\"label\":\"%s\"%s", (int)(at - orig), orig, lab, at + strlen(from));
	g_pl2_path = g_ww_path;
	g_pl2_text = g_ww_lib;
	return true;
}

static void t_persona_inst_why_whole(void)
{
	static struct omcid_profile p;
	char lab[OMCID_LIB_LABEL_MAX + 1u], want[OMCID_LIB_WHY_MAX], why[OMCID_LIB_WHY_MAX], chk[OMCID_LIB_CHECK_WHY_MAX];
	char wchk[OMCID_LIB_CHECK_WHY_MAX];
	const struct omcid_library *l;
	const struct omcid_persona *d;
	bool ok;
	for (u32 i = 0; i < OMCID_LIB_LABEL_MAX; i++)
		lab[i] = (char)(i % 10u == 9u ? ' ' : 'a' + (int)(i % 26u));
	lab[OMCID_LIB_LABEL_MAX] = 0;
	/* (1) the table document: its label at the bound, the library's path at the bound, the longest word */
	syn_end();
	ok = ww_plant(OMCID_LIB_PATH_MAX, lab, false);
	snprintf(g_ww_doc, sizeof g_ww_doc, "%soem_tables/687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f.json",
		 g_ww_dir);
	g_pl_path = g_ww_doc;
	g_pl_ret = -EFBIG;
	snprintf(want, sizeof want, "the %s tables (%s) are larger than the loader reads", lab, g_ww_doc);
	l = ok ? omcid_library_refresh(g_ww_path, SYN_TMPL, NULL, s_read, NULL, NULL) : NULL;
	why[0] = 0;
	d = l && l->loaded ? omcid_library_attach(syn_dev(l, "synth_rows"), why, sizeof why) : NULL;
	expect(ok && l && l->loaded && !d && str_eq(why, want),
	       "persona instances reasons whole: a table document that does not load, its label at the loader's bound and the "
	       "library's path at its bound — the reason read back whole");
	if (!str_eq(why, want))
		SAY("  persona instances reasons whole: planted %d, loaded %d, why \"%s\" (want %u bytes)\n", ok, l && l->loaded, why,
		    (unsigned)strlen(want));
	memset(&p, 0, sizeof p);
	if (l && l->loaded)
		omcid_profile_of(&p, syn_dev(l, "synth_rows"), NULL, true, NULL);
	expect(!p.base && str_eq(p.table_why, want), "persona instances reasons whole: ... and as the base's table_why (the status "
	       "documents, the start's line)");
	snprintf(wchk, sizeof wchk, "device synth_rows: %s", want);
	chk[0] = 0;
	expect(l && l->loaded && !omcid_library_check_tables(l, chk, sizeof chk) && str_eq(chk, wchk),
	       "persona instances reasons whole: ... and as the build's validator says it (`omcid --check-profile`, mibdump `tables`)");
	if (!str_eq(chk, wchk))
		SAY("  persona instances reasons whole: check \"%s\"\n", chk);
	/* (2) the rows document: the device's label at the bound */
	syn_end();
	ok = ww_plant(OMCID_LIB_PATH_MAX, lab, true);
	snprintf(g_ww_doc, sizeof g_ww_doc, "%smib_rows/synth_rows.json", g_ww_dir);
	g_pl_path = g_ww_doc;
	g_pl_ret = -EFBIG;
	snprintf(want, sizeof want, "the rows of %s (%s) are larger than the loader reads", lab, g_ww_doc);
	l = ok ? omcid_library_refresh(g_ww_path, SYN_TMPL, NULL, s_read, NULL, NULL) : NULL;
	why[0] = 0;
	d = l && l->loaded ? omcid_library_attach(syn_dev(l, "synth_rows"), why, sizeof why) : NULL;
	expect(ok && l && l->loaded && !d && str_eq(why, want),
	       "persona instances reasons whole: a rows document that does not load, its device's label at the bound — whole");
	if (!str_eq(why, want))
		SAY("  persona instances reasons whole: rows why \"%s\"\n", why);
	/* (3) the control: the library's path one byte over the bound is refused whole — said, never cut */
	syn_end();
	ok = ww_plant(OMCID_LIB_PATH_MAX + 1u, "Synthetic synth_rows", false);
	l = ok ? omcid_library_refresh(g_ww_path, SYN_TMPL, NULL, s_read, NULL, NULL) : NULL;
	snprintf(want, sizeof want, "a path of the library is longer than %u bytes", (unsigned)OMCID_LIB_PATH_MAX);
	expect(ok && l && !l->loaded && str_eq(l->error, want), "persona instances reasons whole: control — a library path one "
	       "byte over the loader's bound loads nothing, and says so");
	if (!(l && str_eq(l->error, want)))
		SAY("  persona instances reasons whole: long path: loaded %d, error \"%s\"\n", l && l->loaded, l ? l->error : "-");
	syn_end();
}
OMCID_UTEST(t_persona_inst_why_whole);

/* ===================================================================== a derived class is the module's: it is driven */
/* THE STORE-ONLY RULE (omcid_persona.c omcid_persona_sink). A model's class entry that restates a class omcid
 * drives and APPENDS an attribute its class lacks loads as a DERIVED class — omcid's class, its handlers, the extra attribute
 * stored and shown, never driven. It is no store-only class: an ext-VLAN ME associated with it is realised as under no model.
 * Here the IP host config data 134, the association of the module's own management port (omcid_place.c place_mgmt: its ME 171
 * of association 3 on 134 #0), planted in synth_tables with G.988's 16th attribute appended and stated by a row of synth_rows:
 * the class registered in force is the derived one (omcid's handlers), it is no sink, and a row written to an ext-VLAN on it is
 * held by the VLAN group. Before part M18 every class the persona registered was a sink — the row was stored nowhere, and under
 * a model whose tables laid 134 out so (the Skyworth decodes) the management port was never in force. The control: the same
 * entry `replaces` 134 under a TEXT model (synth_text naming synth_tables): a class of its own, not the module's — store-only */ /*@ W1334 part M18 */
#define DV "persona instances store-only: "
#define DV_134 "{\"class\":134,\"name\":\"SynthIpHost\",\"actions\":384,%s\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"RW\"}," \
	"{\"n\":2,\"size\":6,\"access\":\"R\"},{\"n\":3,\"size\":25,\"access\":\"RW\"},{\"n\":4,\"size\":4,\"access\":\"RW\"}," \
	"{\"n\":5,\"size\":4,\"access\":\"RW\"},{\"n\":6,\"size\":4,\"access\":\"RW\"},{\"n\":7,\"size\":4,\"access\":\"RW\"}," \
	"{\"n\":8,\"size\":4,\"access\":\"RW\"},{\"n\":9,\"size\":4,\"access\":\"R\"},{\"n\":10,\"size\":4,\"access\":\"R\"}," \
	"{\"n\":11,\"size\":4,\"access\":\"R\"},{\"n\":12,\"size\":4,\"access\":\"R\"},{\"n\":13,\"size\":4,\"access\":\"R\"}," \
	"{\"n\":14,\"size\":25,\"access\":\"R\"},{\"n\":15,\"size\":25,\"access\":\"R\"}%s]},"
#define DV_ROWS SYN_DIR "mib_rows/synth_rows.json"
static char g_dv_tab[512 * 4], g_dv_rows[16384];

/* synth_tables with the 134 entry (`replaces` when own) and 134 among its known classes; synth_rows' rows (rows: with a row and a
 * line of 134 #0) */
static bool dv_plant(bool own, bool rows)
{
	static const char *const R7 = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]}", *const L7 = "7 0\\n7 1\\n";
	static char orig[16384];
	char k1[160];
	long n;
	const char *a, *b;
	if (own)   /* (a class of its own: another layout than omcid's — one agreeing with it is refused, "restate it instead") */
		snprintf(g_dv_tab, sizeof g_dv_tab, "{\"class\":134,\"name\":\"SynthIpHost\",\"actions\":384,\"replaces\":true,"
			 "\"attrs\":[{\"n\":1,\"size\":1,\"access\":\"RW\"},{\"n\":2,\"size\":2,\"access\":\"R\"}]},{\"class\":171,");
	else
		snprintf(g_dv_tab, sizeof g_dv_tab, DV_134 "{\"class\":171,", "",
			 ",{\"n\":16,\"name\":\"RelayAgent\",\"size\":2,\"access\":\"RW\"}");
	snprintf(k1, sizeof k1, "\"known_classes\":{\"v\":[46,79,83,134,171,");
	if (!plant_tab2("\"known_classes\":{\"v\":[46,79,83,171,", k1, "{\"class\":171,", g_dv_tab))
		return false;
	if (!rows)
		return true;
	n = omcid_test_lib_read(NULL, DV_ROWS, orig, sizeof orig);
	a = n > 0 ? strstr(orig, L7) : NULL;
	b = n > 0 ? strstr(orig, R7) : NULL;
	if (!a || !b || a > b || (size_t)n + 128u >= sizeof g_dv_rows)
		return false;
	snprintf(g_dv_rows, sizeof g_dv_rows, "%.*s%s134 0\\n%.*s%s,{\"class\":134,\"evidence\":\"model\",\"ids\":[0]}%s", (int)(a - orig),
		 orig, L7, (int)(b - (a + strlen(L7))), a + strlen(L7), R7, b + strlen(R7));
	g_pl2_path = DV_ROWS;
	g_pl2_text = g_dv_rows;
	return true;
}

/* an ext-VLAN of association 3 on 134 #0, made as the module makes its own (omcid_core_create, LOCAL and hidden), and the
 * management port's row (VLAN 4015 added upstream) written to it as the overlay writes one: is the row held by the VLAN group */
static bool dv_row_held(void)
{
	struct mib *m = omcid_test_cli_mib();
	const struct me_class *c = m ? mib_class_lookup(m, 171) : NULL;
	static u8 img[OMCID_ME_DATA_MAX];
	struct omcid_vid_map vm;
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	const u16 inst = 0xF0EE;
	memset(img, 0, sizeof img);
	for (u8 i = 0; c && i < c->nattr; i++)
		if (c->attrs[i].number == 1)
			img[c->attrs[i].offset] = 3;   /* (association type 3: IP host config data; attribute 7, its pointer: 0) */
	memset(&vm, 0, sizeof vm);
	vm.to_vid = 4015;
	return c && mib_me_find(m, 134, 0) && omcid_place_row_untag(&vm, row) &&
	       omcid_core_create(omcid_test_cli_ctx(), m, 171, inst, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_HIDDEN, img) == 0 &&
	       omcid_core_attr_set(omcid_test_cli_ctx(), m, 171, inst, 6, row, 16, false, NULL, NULL) == 0 &&
	       omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

/* what an OLT's Set of 134 #0 that the module answered 0 is recorded as (omcid_asked.c: kept = a store-only class's) */
static u8 dv_asked(void)
{
	struct omcid_asked_obs o;
	u8 w;
	memset(&o, 0, sizeof o);
	o.cls = 134;
	o.action = OMCI_ACT_SET;
	o.result = OMCI_MR_OK;
	o.own = 0xff;
	return omcid_asked_classify(&o, &w);
}

static void t_persona_inst_derived_driven(void)
{
	static const struct ukv TEXT[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	const struct me_class *k = NULL;
	const struct omcid_lib_class *lc = NULL;
	bool ok, held = false;
	u8 ask;
	/* the derived class under the row model */
	syn_end();
	ok = dv_plant(false, true) && bld(B_NAMED, false) && omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") &&
	     !g_c.prof.table_why[0];
	if (ok) {
		k = omcid_persona_class(134);
		lc = k ? omcid_persona_lib_of(k) : NULL;
		held = dv_row_held();
	}
	ask = ok ? dv_asked() : 0xff;
	expect(ok && k && lc && lc->added == 0x0001 && omci_me_class_find(134) && k->update == omci_me_class_find(134)->update &&
	       mib_class_lookup(omcid_test_cli_mib(), 134) == k,
	       DV "a row model's table appending attribute 16 to 134 registers a DERIVED class, with omcid's handlers");
	expect(ok && !omcid_persona_sink(134), DV "the derived class is no store-only class (the module drives it)");
	expect(ok && held, DV "an ext-VLAN on the derived 134 #0 (the management port's association) holds the row written to it");
	expect(ask == OMCID_ASK_CARRIED_OUT, DV "an OLT's Set of the derived class taken is recorded carried out, not kept");
	if (!(ok && held))
		SAY("  " DV "planted %d, table \"%s\", class %d added %04x, sink %d, row held %d\n", ok, g_c.prof.table_why, k != NULL,
		    lc ? (unsigned)lc->added : 0u, ok && omcid_persona_sink(134), held);
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* the control: a class of its own (`replaces`) under a text model stays store-only */
	ok = dv_plant(true, false);
	if (ok) {
		static char lib[16384];
		static const char *const FROM = "\"mib\":\"synth_text.ini\",\"router_point\":11}";
		static char orig[16384];
		long n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
		const char *at = n > 0 ? strstr(orig, FROM) : NULL;
		ok = at && (size_t)n + 256u < sizeof lib;
		if (ok) {
			snprintf(lib, sizeof lib, "%.*s\"mib\":\"synth_text.ini\",\"router_point\":11,\"oem_tables\":{\"id\":\"synth_tables\","
				 "\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}}%s", (int)(at - orig), orig,
				 at + strlen(FROM));
			g_pl2_path = SYN_DIR "personas.json";
			g_pl2_text = lib;
			ok = kdoc(TEXT);
		}
	}
	if (ok)
		omcid_profile_set(&g_c.prof);
	k = ok ? omcid_persona_class(134) : NULL;
	lc = k ? omcid_persona_lib_of(k) : NULL;
	expect(ok && omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_text") && k && lc && !lc->added &&
	       omcid_persona_sink(134) && dv_asked() == OMCID_ASK_KEPT,
	       DV "control: 134 `replaces` under a text model (a class of its own) is store-only — an OLT's Set of it recorded kept");
	if (!(k && omcid_persona_sink(134)))
		SAY("  " DV "control: planted %d, persona %s (table \"%s\"), class %d, sink %d\n", ok, omcid_persona_get() ?
		    omcid_persona_get()->name : "-", g_c.prof.table_why, k != NULL, ok && omcid_persona_sink(134));
	omcid_profile_set(NULL);
	syn_end();
}
OMCID_UTEST(t_persona_inst_derived_driven);

/* A LIST THAT IS NOT WHOLE STATES NO ABSENCE. A table document whose lists are what a handler walk
 * saw (`attrs_whole` false — the household ONT's decode) compiles a restatement that carries `not_read` [n…]: the attributes of
 * omcid's class its list does not name (gen_oem_classes.entry). The loader leaves them out of `absent` (omcid_library.c
 * one_class): the module's own attribute stands. synth_tables' 171 planted in that form — its list 1-4, 7, 8, `not_read` [5, 6]
 * — under synth_rows by name with `unsupported` success planted (the household ONT's word): the OLT's Create of 171 #0x0101,
 * then its Set of attribute 6 (a rule row) is CARRIED OUT — answered 0 by the class, the row held by the VLAN group, the
 * ledger's row carried_out —, its Set of 5 is read back by a Get (omcid's own), and the MIB upload carries 5. Before the part
 * the loader stated 5 / 6 absent: the Set was answered 9, rewritten 0 with nothing done (as_oem) — the household ONT's VLAN
 * rows answered and never programmed (mutant persona_not_read_absent). Then the loader's refusals of the member: beside a
 * class of its own (`replaces`; a known-false record for the MIB alone; a bare known-false entry), naming an attribute the
 * list holds, naming one omcid's class lacks */ /*@ W1334 part M20 (W1427 V1) */
#define NR "persona instances not read: "
#define NR_FROM "{\"n\":5,\"size\":1,\"access\":\"RW\"}," \
	"{\"n\":6,\"size\":16,\"access\":\"RW\",\"table\":true},"
#define NR_TAIL "{\"n\":8,\"size\":24,\"access\":\"RW\"}],"
static char g_nr_lib[sizeof g_doc];

/* synth_rows with `unsupported` success (personas.json planted at its own path) */
static bool nr_success(void)
{
	static const char *const FROM = "{\"id\":\"synth_rows\",";
	static char orig[sizeof g_nr_lib];
	long n = omcid_test_lib_read(NULL, SYN_DIR "personas.json", orig, sizeof orig);
	const char *at = n > 0 ? strstr(orig, FROM) : NULL;
	if (!at || (size_t)n + 64u >= sizeof g_nr_lib)
		return false;
	snprintf(g_nr_lib, sizeof g_nr_lib, "%.*s%s\"unsupported\":\"success\",%s", (int)(at - orig), orig, FROM, at + strlen(FROM));
	g_pl2_path = SYN_DIR "personas.json";
	g_pl2_text = g_nr_lib;
	return true;
}

/* the ledger's kind of the OLT's Set of 171 (0xff: none recorded) */
static u8 nr_ledger(void)
{
	const struct omcid_asked_row *r;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == 171 && r->action == OMCI_ACT_SET)
			return r->kind;
	return 0xff;
}

/* the attributes the MIB upload carries of (cls, inst) */
static u16 nr_uploaded(struct mib *m, u16 cls, u16 inst)
{
	u16 mask = 0;
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			mask |= e->attr_mask;
	}
	return mask;
}

static void t_persona_inst_not_read(void)
{
	static const u8 C171[3] = { 0x0a, 0x01, 0x01 };   /* association type 10 (a VEIP), pointer 0x0101: the template's VEIP */
	static const u8 S5[3] = { 0x08, 0x00, 0x01 };     /* Set attribute 5 (downstream mode) = 1 */
	const struct omcid_lib_class *lc = NULL;
	struct omcid_vid_map vm;
	struct omcid_ev_rowinfo ri;
	u8 s6[18], row[16], rc = 0xff, r6 = 0xff, r5 = 0xff, rg = 0xff, kind = 0xff, got5 = 0xff;
	u16 up = 0;
	bool ok, held = false;
	char t[240];
	memset(&vm, 0, sizeof vm);
	vm.to_vid = 100;
	ok = omcid_place_row_untag(&vm, row);
	syn_end();
	ok = ok && plant_tab2(NR_FROM, "", NR_TAIL, NR_TAIL "\"not_read\":[5,6],") && nr_success() && bld(B_NAMED, false) &&
	     omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && !g_c.prof.table_why[0] &&
	     omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS;
	if (ok) {
		lc = omcid_persona_class_fact(171);
		omcid_asked_reset();
		rc = im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
		set_be16(s6, 0x0400);
		memcpy(s6 + 2, row, sizeof row);
		r6 = im_req(OMCI_ACT_SET, 171, 0x0101, s6, sizeof s6);
		kind = nr_ledger();
		held = omcid_ev_row_find(0x0101, row, &ri) && !memcmp(ri.data, row, sizeof row);
		r5 = im_req(OMCI_ACT_SET, 171, 0x0101, S5, sizeof S5);
		rg = breq(OMCI_ACT_GET, 171, 0x0101, 0x0800);
		if (rg == OMCI_MR_OK && g_br.content_len >= 4 && get_be16(g_br.content + 1) == 0x0800)
			got5 = g_br.content[3];
		up = nr_uploaded(omcid_test_cli_mib(), 171, 0x0101);
	}
	expect(ok && lc && lc->present == 0xf300 && !(lc->absent & 0x0c00) && rc == OMCI_MR_OK,
	       NR "171 restated with the list 1-4, 7, 8 and not_read [5, 6] under synth_rows by name, unsupported success: in force, "
	       "5 and 6 neither present nor absent; the OLT's Create of 171 #0x0101 taken");
	expect(r6 == OMCI_MR_OK && held && kind == OMCID_ASK_CARRIED_OUT,
	       NR "the OLT's Set of attribute 6 (a not-read writable table of a driven class) is CARRIED OUT: answered 0, the row held "
	       "by the VLAN group, recorded carried_out (before the part: answered done, nothing done, as_oem)");
	expect(r5 == OMCI_MR_OK && got5 == 1 && (up & 0x0800),
	       NR "attribute 5 not read: its Set stored and a Get answers omcid's own value (1); the MIB upload carries it");
	if (!(ok && r6 == OMCI_MR_OK && held && kind == OMCID_ASK_CARRIED_OUT && got5 == 1 && (up & 0x0800)))
		SAY("  " NR "planted %d (table \"%s\"), present %04x absent %04x, Create %u, Set 6 %u held %d ledger %u, Set 5 %u, Get "
		    "%u (%u), upload %04x\n", ok, g_c.prof.table_why, lc ? (unsigned)lc->present : 0u, lc ? (unsigned)lc->absent : 0u,
		    rc, r6, held, kind, r5, rg, got5, (unsigned)up);
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* THE LOADER'S REFUSALS of the member (the document refused: the model's table not in force, its reason named) */
	{
		static const struct { const char *from, *to, *want, *why; } BAD[] = {
			{ "\"replaces\":true,", "\"replaces\":true,\"not_read\":[1],", "class 253: not_read leaves omcid's attributes",
			  "beside a class of its own (253 `replaces` omcid's): refused" },
			{ "{\"class\":65401,\"known\":false,\"mode\":\"a\",", "{\"class\":65401,\"known\":false,\"mode\":\"a\",\"not_read\":[1],",
			  "class 65401: not_read leaves omcid's attributes", "beside a known-false record laid out for the MIB alone "
			  "(65401): refused" },
			{ "{\"class\":65401,\"known\":false,\"mode\":\"a\",\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,\"access\":\"R\"}]}",
			  "{\"class\":65401,\"known\":false,\"mode\":\"a\",\"not_read\":[1]}", "class 65401: not_read leaves omcid's attributes",
			  "beside a bare known-false entry (no attrs): refused" },
			{ NR_TAIL, NR_TAIL "\"not_read\":[3],", "class 171 attribute 3: both listed and not_read",
			  "naming an attribute the list holds (171's 3): refused" },
			{ NR_TAIL, NR_TAIL "\"not_read\":[9],", "class 171: not_read names attributes of omcid's class",
			  "naming an attribute omcid's class lacks (171's 9): refused" },
		};
		for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
			syn_end();
			ok = plant_tab(BAD[i].from, BAD[i].to) && kdoc(B_NAMED);
			snprintf(t, sizeof t, NR "the loader: not_read %s", BAD[i].why);
			expect(ok && strstr(g_c.prof.table_why, BAD[i].want) != NULL, t);
			if (!(ok && strstr(g_c.prof.table_why, BAD[i].want)))
				SAY("  " NR "refusal %u: planted %d, table \"%s\"\n", (unsigned)i, ok, g_c.prof.table_why);
		}
		syn_end();
	}
}
OMCID_UTEST(t_persona_inst_not_read);

/*@ W1334 part M20's fix (its second reader's case, committed): A NOT-WHOLE LIST ON ANOTHER DRIVEN CLASS, A TABLE ATTRIBUTE, A
 * MODE-DEPENDENT DOCUMENT — planted in the compiled form (a document states attrs_whole once, so no one compiled document holds a
 * whole list in one mode and a not-whole one in another; the compiler's own half: gen_oem_classes.py --selftest, the not-whole
 * test library: omcid_test_request.c). synth_tables planted with TWO entries of 309 (Multicast operations profile, driven by the multicast group): in mode
 * "a" (an OLT kept, not ALCL) a restatement listing 1-6, 10-16 with `not_read` [7, 8, 9] (the household walk's shape: the ACL
 * tables not read); in every other mode (b: no OLT kept) the same list WITHOUT `not_read` (a whole list: 7-9 absent). Under
 * unsupported success, the OLT's Set of a DACL row (attribute 7, a writable TABLE):
 *   mode b — answered 0, recorded as_oem, nothing held (the class lacks 7: the record's rule);
 *   mode a — CARRIED OUT: answered 0, recorded carried_out, the row held by the multicast group, a Get answers its size and a
 *            Get-next returns the row as set. */
#define SR "persona instances not read (309, two modes): "
#define SR_ATTRS "\"attrs\":[{\"n\":1,\"name\":\"V\",\"size\":1,\"access\":\"RWS\"},{\"n\":2,\"name\":\"F\",\"size\":1,\"access\":\"RWS\"}," \
	"{\"n\":3,\"name\":\"L\",\"size\":1,\"access\":\"RWS\"},{\"n\":4,\"name\":\"T\",\"size\":2,\"access\":\"RWS\"}," \
	"{\"n\":5,\"name\":\"C\",\"size\":1,\"access\":\"RWS\"},{\"n\":6,\"name\":\"R\",\"size\":4,\"access\":\"RWS\"}," \
	"{\"n\":10,\"name\":\"Rb\",\"size\":1,\"access\":\"RWS\"},{\"n\":11,\"name\":\"Q\",\"size\":4,\"access\":\"RWS\"}," \
	"{\"n\":12,\"name\":\"Qi\",\"size\":4,\"access\":\"RWS\"},{\"n\":13,\"name\":\"Qm\",\"size\":4,\"access\":\"RWS\"}," \
	"{\"n\":14,\"name\":\"Lm\",\"size\":4,\"access\":\"RW\"},{\"n\":15,\"name\":\"U\",\"size\":1,\"access\":\"RW\"}," \
	"{\"n\":16,\"name\":\"D\",\"size\":3,\"access\":\"RWS\"}]"
#define SR_ENTRIES "{\"class\":309,\"name\":\"SynthMop\",\"mode\":\"a\",\"actions\":424," SR_ATTRS ",\"not_read\":[7,8,9]}," \
	"{\"class\":309,\"name\":\"SynthMop\",\"actions\":424," SR_ATTRS "},{\"class\":65400,"

static u8 sr_ledger(void)
{
	const struct omcid_asked_row *r;
	u8 k = 0xff;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == 309 && r->action == OMCI_ACT_SET)
			k = r->kind;
	return k;
}

/* one phase on the build's MIB: Create 309 #1, Set one DACL row -> its result, the ledger's kind, the rows held, and (asked)
 * the Get's table size and the Get-next's first row */
static void sr_phase(u8 *rc, u8 *rs, u8 *kind, u32 *nd, u8 *rg, u32 *tsz, u8 *rn, u8 *got)
{
	u8 c[26], s7[26];
	const struct omci_mop_inst *in;
	memset(c, 0, sizeof c);
	c[0] = 2;                        /* IGMP v2 */
	set_be16(c + 3, 0x0064);
	c[10] = 2;
	set_be32(c + 11, 0x0a000001u);
	set_be32(c + 15, 125);
	set_be32(c + 19, 100);
	(void)omci_api_ani_exception_meter_create(omcid_test_cli_ctx());
	omcid_asked_reset();
	*rc = im_req(OMCI_ACT_CREATE, 309, 1, c, sizeof c);
	set_be16(s7, 0x0200);            /* attribute 7: the dynamic ACL table */
	memset(s7 + 2, 0, 24);
	s7[2] = 0x40; s7[3] = 0x05;      /* write, key 5 */
	set_be16(s7 + 4, 0x0101); set_be16(s7 + 6, 99);
	set_be32(s7 + 12, 0xE0000001u); set_be32(s7 + 16, 0xE0000001u);
	*rs = im_req(OMCI_ACT_SET, 309, 1, s7, sizeof s7);
	*kind = sr_ledger();
	in = omci_mcast_mop(1);
	*nd = in ? in->nd : 0xffffffffu;
	*rg = breq(OMCI_ACT_GET, 309, 1, 0x0200);
	*tsz = (*rg == OMCI_MR_OK && g_br.content_len >= 7) ? get_be32(g_br.content + 3) : 0xffffffffu;
	{
		u8 q[4];
		set_be16(q, 0x0200);
		set_be16(q + 2, 0);
		*rn = im_req(OMCI_ACT_GET_NEXT, 309, 1, q, sizeof q);
		memset(got, 0, 24);
		if (*rn == OMCI_MR_OK && g_br.content_len >= 3u + 24u)
			memcpy(got, g_br.content + 3, 24);
	}
}

static void t_persona_inst_not_read_309(void)
{
	const struct omcid_lib_class *lb = NULL, *la = NULL;
	u8 rcb = 0xff, rsb = 0xff, kb = 0xff, rgb = 0xff, rnb = 0xff, gotb[24];
	u8 rca = 0xff, rsa = 0xff, ka = 0xff, rga = 0xff, rna = 0xff, gota[24];
	u32 ndb = 0, nda = 0, tszb = 0, tsza = 0;
	int modeb = -9, modea = -9;
	bool ok;
	struct mib *m;
	syn_end();
	ok = plant_tab2("300,65400", "300,309,65400", "{\"class\":65400,", SR_ENTRIES) && nr_success() && bld(B_NAMED, false) &&
	     omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && !g_c.prof.table_why[0];
	if (!ok)
		SAY("  " SR "planted %d, table \"%s\"\n", ok, g_c.prof.table_why);
	if (ok) {
		modeb = omcid_mode_of(omcid_persona_get());
		lb = omcid_persona_class_fact(309);
		sr_phase(&rcb, &rsb, &kb, &ndb, &rgb, &tszb, &rnb, gotb);
		SAY("  " SR "mode %d: present %04x absent %04x | Create %u Set7 %u ledger %u held %u | Get %u size %u | Get-next %u\n",
		    modeb, lb ? (unsigned)lb->present : 0u, lb ? (unsigned)lb->absent : 0u, rcb, rsb, kb, (unsigned)ndb, rgb,
		    (unsigned)tszb, rnb);
		omcid_test_cli_env_end();
		if (omcid_test_cli_env(B_TMPL)) {
			m = omcid_test_cli_mib();
			(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
			omcid_test_olt_row(m, "HWTC", NULL);
			omcid_olt_set(m);
			(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
			(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
			modea = omcid_mode_of(omcid_persona_get());
			la = omcid_persona_class_fact(309);
			sr_phase(&rca, &rsa, &ka, &nda, &rga, &tsza, &rna, gota);
			SAY("  " SR "mode %d: present %04x absent %04x | Create %u Set7 %u ledger %u held %u | Get %u size %u | Get-next %u "
			    "row key %u vid %u\n", modea, la ? (unsigned)la->present : 0u, la ? (unsigned)la->absent : 0u, rca, rsa, ka,
			    (unsigned)nda, rga, (unsigned)tsza, rna, (unsigned)((gota[0] & 0x3fu) << 8 | gota[1]), (unsigned)get_be16(gota + 4));
			omcid_test_cli_env_end();
		}
	}
	expect(ok && modeb == 1 && lb && (lb->absent & 0x0380) == 0x0380 && rcb == OMCI_MR_OK && rsb == OMCI_MR_OK &&
	       kb == OMCID_ASK_AS_OEM && ndb == 0,
	       SR "mode b (the whole list): 7-9 absent; the OLT's DACL Set answered 0, recorded as_oem, no row held");
	expect(modea == 0 && la && !(la->absent & 0x0380) && !(la->present & 0x0380) && rca == OMCI_MR_OK,
	       SR "mode a (not_read 7-9): neither absent nor present; the Create taken");
	expect(rsa == OMCI_MR_OK && ka == OMCID_ASK_CARRIED_OUT && nda == 1,
	       SR "mode a: the OLT's DACL Set (a not-read writable TABLE) CARRIED OUT — answered 0, carried_out, one row held");
	expect(rga == OMCI_MR_OK && tsza == 24u && rna == OMCI_MR_OK && ((gota[0] & 0x3fu) << 8 | gota[1]) == 5 &&
	       get_be16(gota + 4) == 99,
	       SR "mode a: a Get answers the table's size (24) and a Get-next returns the row as set");
	bld_end();
}
OMCID_UTEST(t_persona_inst_not_read_309);

/* THE EXPORT CARRIES `not_read`. An owner's row over a class of
 * an OEM table sends the class's entry INLINE (omcid_profile.c x_classes: the import resolves the table's own entry, never one an
 * owner's row changed) — a restatement whose attrs are the fact's present attributes; the attributes of omcid's class the fact
 * leaves neither present nor absent (the entry's not_read: part M20) travel as its `not_read` (x_class), so the importing unit's
 * loader does not state them absent again. M20's planted 171 (its list 1-4, 7, 8, not_read [5, 6]) under synth_rows with
 * `unsupported` success, by a custom profile whose one row makes 171's 4 read-only: in force (A) 5 and 6 neither present nor
 * absent; the export's inline 171 carries not_read [5, 6]; the export installed as a local profile and chosen by name (B): the
 * same keys, 5 and 6 neither present nor absent, the owner's row kept, the OLT's Create of 171 taken, its Set of 6 CARRIED OUT
 * (answered 0, the row held by the VLAN group, recorded carried_out), its Set of 5 read back by a Get and uploaded. Before the
 * part B stated 5 and 6 absent: the Set of 6 answered done (unsupported success) and nothing held (mutant
 * persona_export_not_read) */ /*@ W1334 part O6c (W1428; found by part M20 and its second reader) */
#define NX "persona instances not read export: "
static const struct ukv NX_A[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
				   { "gpon.u_t.attr", "171.4=r" }, { NULL, NULL } };
struct nx_seen { bool ok; u16 present, absent, wr_off, up; u8 rc, r6, kind, r5, rg, got5; bool held; };

/* the fact in force of 171 and M20's requests of the OLT on the built MIB */
static void nx_olt(struct nx_seen *s)
{
	static const u8 C171[3] = { 0x0a, 0x01, 0x01 };   /* association type 10 (a VEIP), pointer 0x0101: the template's VEIP */
	static const u8 S5[3] = { 0x08, 0x00, 0x01 };     /* Set attribute 5 (downstream mode) = 1 */
	const struct omcid_lib_class *lc = omcid_persona_class_fact(171);
	struct omcid_vid_map vm;
	struct omcid_ev_rowinfo ri;
	u8 s6[18], row[16];
	memset(s, 0xff, sizeof *s);
	memset(&vm, 0, sizeof vm);
	vm.to_vid = 100;
	s->ok = lc && omcid_place_row_untag(&vm, row);
	s->held = false;
	if (!s->ok)
		return;
	s->present = lc->present;
	s->absent = lc->absent;
	s->wr_off = lc->wr_off;
	omcid_asked_reset();
	s->rc = im_req(OMCI_ACT_CREATE, 171, 0x0101, C171, sizeof C171);
	set_be16(s6, 0x0400);
	memcpy(s6 + 2, row, sizeof row);
	s->r6 = im_req(OMCI_ACT_SET, 171, 0x0101, s6, sizeof s6);
	s->kind = nr_ledger();
	s->held = omcid_ev_row_find(0x0101, row, &ri) && !memcmp(ri.data, row, sizeof row);
	s->r5 = im_req(OMCI_ACT_SET, 171, 0x0101, S5, sizeof S5);
	s->rg = breq(OMCI_ACT_GET, 171, 0x0101, 0x0800);
	if (s->rg == OMCI_MR_OK && g_br.content_len >= 4 && get_be16(g_br.content + 1) == 0x0800)
		s->got5 = g_br.content[3];
	s->up = nr_uploaded(omcid_test_cli_mib(), 171, 0x0101);
}

/* the export's entries of class cls: their number, *nr the not_read of the last as a mask (0: none), *attrs it has attrs */
static u32 nx_entry(const char *exp, u16 cls, u16 *nr, bool *attrs)
{
	struct jv doc, cl, e, a, x;
	struct jit it, ai;
	u32 n = 0;
	*nr = 0;
	*attrs = false;
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "model.classes", &cl) || !jit_start(cl, &it))
		return 0;
	while (jit_next(&it, NULL, &e)) {
		if (jv_get_s64(e, "class", -1) != cls)
			continue;
		n++;
		*nr = 0;
		*attrs = jv_get(e, "attrs", &a);
		if (jv_get(e, "not_read", &a) && jit_start(a, &ai))
			while (jit_next(&ai, NULL, &x)) {
				s64 k;
				if (jv_s64(x, &k) && k >= 1 && k <= 16)
					*nr |= omci_attr_bit((u8)k);
			}
	}
	return n;
}

/* the export as the installer lays it: ONE local profile file {"format": 4, "device": …, "model": …}, g_nx_name its name */
static bool nx_install(const char *exp)
{
	struct jv doc, dev, mod, nm;
	char name[sizeof g_nx_name];
	strbuf sb;
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "device", &dev) || !jv_get(dev, "name", &nm) ||
	    !jv_str(nm, name, sizeof name) || !jv_get(doc, "model", &mod))
		return false;
	sb_init(&sb, g_nx_json, sizeof g_nx_json);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": ");
	sb_putn(&sb, mod.p, mod.n);
	sb_putc(&sb, '}');
	strlcpy(g_nx_name, name, sizeof g_nx_name);
	return sb_ok(&sb);
}

static void t_persona_inst_not_read_export(void)
{
	static char exp[262144];
	static struct ukv nb[2];
	static char key[OMCID_PROFILE_KEY_HEX + 1], mkey[OMCID_PROFILE_KEY_HEX + 1], name[sizeof g_nx_name];
	struct nx_seen a, b;
	char why[200] = "";
	strbuf sb;
	u16 nr = 0;
	u32 ne = 0;
	bool ok, attrs = false, local = false, keys = false;
	memset(&a, 0, sizeof a);
	memset(&b, 0, sizeof b);
	syn_end();
	/* A: the planted table under the owner's custom profile, built; the export */
	ok = plant_tab2(NR_FROM, "", NR_TAIL, NR_TAIL "\"not_read\":[5,6],") && nr_success() && bld(NX_A, false) &&
	     !g_c.prof.table_why[0] && omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS;
	if (ok) {
		nx_olt(&a);
		strlcpy(key, g_c.prof.key, sizeof key);
		strlcpy(mkey, g_c.prof.model_key, sizeof mkey);
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&g_c, &sb, why, sizeof why) == 0 && sb_ok(&sb);
		ne = ok ? nx_entry(exp, 171, &nr, &attrs) : 0;
		omcid_test_cli_env_end();
	}
	bld_end();
	expect(ok && a.ok && (a.wr_off & 0x1000) && a.present == 0xf300 && !(a.absent & 0x0c00) && a.r6 == OMCI_MR_OK && a.held &&
	       a.kind == OMCID_ASK_CARRIED_OUT,
	       NX "A: the owner's row over 171 (4 read-only) in force on the planted not-read entry — 5 and 6 neither present nor "
	       "absent, the OLT's Set of 6 carried out");
	expect(ne == 1 && attrs && nr == 0x0c00,
	       NX "the export writes 171 inline as a restatement (attrs) carrying not_read [5, 6]");
	/* B: the export installed as a local profile, chosen by name, the same table planted */
	ok = ok && nx_install(exp) && plant_tab2(NR_FROM, "", NR_TAIL, NR_TAIL "\"not_read\":[5,6],") && nr_success();
	if (ok) {
		strlcpy(name, g_nx_name, sizeof name);
		nb[0] = (struct ukv){ "gpon.onu.persona", name };
		nb[1] = (struct ukv){ NULL, NULL };
		ok = bld(nb, false) && !g_c.prof.table_why[0];
	}
	if (ok) {
		local = g_c.prof.base && g_c.prof.base->local && str_eq(g_c.prof.base->name, name);
		keys = str_eq(g_c.prof.key, key) && str_eq(g_c.prof.model_key, mkey);
		nx_olt(&b);
		omcid_test_cli_env_end();
	}
	if (!(ok && local))
		SAY("  " NX "B: built %d, base %s, table \"%s\", library \"%s\"\n", ok, g_c.prof.base ? g_c.prof.base->name : "(none)",
		    g_c.prof.table_why, omcid_library_current() ? omcid_library_current()->error : "-");
	bld_end();
	expect(ok && local && keys,
	       NX "B: the export installed as a local profile and chosen by name is in force, its profile and model keys A's");
	expect(b.ok && (b.wr_off & 0x1000) && b.present == 0xf300 && !(b.absent & 0x0c00) && b.rc == OMCI_MR_OK,
	       NX "B: 5 and 6 neither present nor absent (the owner's row kept: 4 read-only); the OLT's Create of 171 taken");
	expect(b.r6 == OMCI_MR_OK && b.held && b.kind == OMCID_ASK_CARRIED_OUT,
	       NX "B: the OLT's Set of attribute 6 (a not-read writable table) CARRIED OUT after the round trip — answered 0, the "
	       "row held, recorded carried_out (without the member: answered done, nothing held)");
	expect(b.r5 == OMCI_MR_OK && b.got5 == 1 && (b.up & 0x0800),
	       NX "B: attribute 5 not read: its Set stored, a Get answers it (1), the MIB upload carries it");
	if (!(b.ok && b.held && b.kind == OMCID_ASK_CARRIED_OUT && !(b.absent & 0x0c00) && keys))
		SAY("  " NX "A present %04x absent %04x wr_off %04x Set6 %u held %d ledger %u | export: %u entries, attrs %d, not_read %04x "
		    "| B present %04x absent %04x wr_off %04x Create %u Set6 %u held %d ledger %u Set5 %u Get %u (%u) upload %04x, keys "
		    "%s (%s / %s)\n", a.present, a.absent, a.wr_off, a.r6, a.held, a.kind, (unsigned)ne, attrs, nr, b.present,
		    b.absent, b.wr_off, b.rc, b.r6, b.held, b.kind, b.r5, b.rg, b.got5, b.up, keys ? "equal" : "DIFFER", key, mkey);
}
OMCID_UTEST(t_persona_inst_not_read_export);


/* ===================================================================== the OLT's identity under a model's class table */
/*@ W1334 part M22: DOES THE ENGINE LEARN THE OLT WHEN THE MODEL IN FORCE DOES NOT TAKE THE OLT'S WRITE THAT CARRIES IT? The OLT
 * names itself in its Set of OLT-G (ME 131 #0: attribute 1 its vendor id, 3 its version). What the module derives from it is its
 * OWN work, never the stock ONT's (part M18's rule: a model's entry says what the OLT is SHOWN of a class): the OLT type kept for
 * the next start (omcid_me_equip.c olt_g_update -> olt_type_store), the OLT's maker the VLAN and multicast handlers branch on
 * (omci_olt_vendor_is: the ext-VLAN rule order of omcid_me_vlan.c, the multicast VLAN mode of omcid_me_mcast.c), the kept OLT, the
 * mode it decides and the re-registration a change of mode queues (omcid_olt.c omcid_olt_set), omcid.json `olt` and the
 * olt.identity event (omcid_ubusapi.c omcid_api_frame_done -> omcid_olt_facts_note: the Connection assistant's and omci_ngd's
 * source). One Set of OLT-G naming vendor HWTC and a version, through the daemon's core, under five profiles: no model · a text
 * model whose table restates 131 writable (omcid's access) · a rows model giving 131 #0 in its ids alone, 131 restated writable ·
 * the same rows model with attributes 1-3 NOT writable and 4 not read (the household ONT's decode: its Set handler writes none of
 * 1-3) · a text model with 1-3 not writable. Every model states `unsupported` success (the household ONT's word); synth_tables
 * states modes (a: an OLT identified that is not ALCL; b: the rest), so under a model the kept record and the re-registration run.
 * MEASURED BY M22: the engine learned the OLT under the first three — the ids alone change nothing — and under the last two
 * learned NOTHING: the class entry's access word refuses the write (omcid_me_base.c omcid_set_perm via omcid_attr_shown's
 * wr_off), the answer rule answers it 0, olt_g_update never runs and every reader read the module's blank row — omcid.json `olt`
 * then said known with vendor four spaces. W1334 part M23 (the coordinator's ruling, option A): the engine reads the OLT's
 * identity from the OLT's own request where the class in force does not take the write (omcid_olt.h THE OLT'S IDENTITY) — so
 * under every kind the engine learns the OLT, and what the OLT is answered and reads back (the Set's answer, its Get of attribute
 * 1, the 131 upload record: the module's four spaces where the stock ONT's write is not taken) stays the model's. Before the good
 * Set, a Set the engine's OWN class refuses (vendor ALCL with an attribute OLT-G lacks: stock2's 9) teaches nothing under any
 * kind, whatever it was answered (the models answer it 0) */
#define OG "persona instances olt-g: "
#define OG_RW "{\"class\":131,\"name\":\"SynthOltG\",\"actions\":384,\"attrs\":[{\"n\":1,\"name\":\"Vendor\",\"size\":4,\"access\":\"RW\"}," \
	"{\"n\":2,\"name\":\"Equip\",\"size\":20,\"access\":\"RW\"},{\"n\":3,\"name\":\"Version\",\"size\":14,\"access\":\"RW\"}," \
	"{\"n\":4,\"name\":\"Tod\",\"size\":14,\"access\":\"RW\"}]},{\"class\":171,"
#define OG_RO "{\"class\":131,\"name\":\"SynthOltG\",\"actions\":384,\"attrs\":[{\"n\":1,\"name\":\"Vendor\",\"size\":4,\"access\":\"R\"}," \
	"{\"n\":2,\"name\":\"Equip\",\"size\":20,\"access\":\"R\"},{\"n\":3,\"name\":\"Version\",\"size\":14,\"access\":\"R\"}]," \
	"\"not_read\":[4]},{\"class\":171,"
enum { OG_NONE = 0, OG_TEXT, OG_ROWS, OG_ROWS_RO, OG_TEXT_RO, OG__N };
static const char *const OG_KIND[OG__N] = { "no model", "text model, 131 writable", "rows model, 131 in its ids alone, writable",
					    "rows model, 131 in its ids alone, 1-3 not writable",
					    "text model, 131 1-3 not writable" };
static bool og_ro(int kind) { return kind == OG_ROWS_RO || kind == OG_TEXT_RO; }
static bool og_text(int kind) { return kind == OG_TEXT || kind == OG_TEXT_RO; }
static char g_og_idx[65536], g_og_rows[16384];
static char g_og_ot[8];
static u32 g_og_otn, g_og_rereg;
static u16 g_og_tci = 0x6100;
static int og_ot_get(void *u, char *b, u32 cap) { (void)u; (void)b; (void)cap; return OMCID_ENV_ABSENT; }
static int og_ot_set(void *u, const char *v) { (void)u; strlcpy(g_og_ot, v, sizeof g_og_ot); g_og_otn++; return 0; }
static void og_rereg(void *u, const char *line) { (void)u; (void)line; g_og_rereg++; }
static u8 g_og_rsp[OMCI_FRAME_MAX];
static u32 g_og_rsp_len;
static int og_tx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	g_og_rsp_len = len < sizeof g_og_rsp ? len : (u32)sizeof g_og_rsp;
	memcpy(g_og_rsp, frame, g_og_rsp_len);
	return 0;
}

/* a document of the synthetic library with its first `from` replaced by `to`, into out */
static bool og_edit(const char *path, const char *from, const char *to, char *out, u32 cap)
{
	static char orig[65536];
	long n = omcid_test_lib_read(NULL, path, orig, sizeof orig);
	const char *at = n > 0 ? strstr(orig, from) : NULL;
	if (!at || (size_t)n - strlen(from) + strlen(to) >= cap)
		return false;
	snprintf(out, cap, "%.*s%s%s", (int)(at - orig), orig, to, at + strlen(from));
	return true;
}

/* the kind's library planted: synth_tables with the 131 entry (a known class), the index with the model's `unsupported` success
 * (and the text model's table document), synth_rows' rows with 131 #0 given in its ids alone */
static bool og_plant(int kind)
{
	static char mid[16384];
	const char *at;
	if (!plant_tab2("\"known_classes\":{\"v\":[46,79,83,171,", "\"known_classes\":{\"v\":[46,79,83,131,171,", "{\"class\":171,",
			og_ro(kind) ? OG_RO : OG_RW))
		return false;
	g_pl2_path = SYN_DIR "personas.json";
	g_pl2_text = g_og_idx;
	if (og_text(kind))
		return og_edit(SYN_DIR "personas.json", "\"mib\":\"synth_text.ini\",\"router_point\":11}",
			       "\"mib\":\"synth_text.ini\",\"router_point\":11,\"unsupported\":\"success\",\"oem_tables\":{\"id\":"
			       "\"synth_tables\",\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}}",
			       g_og_idx, sizeof g_og_idx);
	if (!og_edit(SYN_DIR "personas.json", "{\"id\":\"synth_rows\",", "{\"id\":\"synth_rows\",\"unsupported\":\"success\",", g_og_idx,
		     sizeof g_og_idx) ||
	    !og_edit(DV_ROWS, "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]}",
		     "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":131,\"evidence\":\"model\",\"ids\":[0]}", mid, sizeof mid) ||
	    !(at = strstr(mid, "\"not_decoded\":[48]")))
		return false;
	snprintf(g_og_rows, sizeof g_og_rows, "%.*s\"not_decoded\":[48],\"ids_alone\":[131]%s", (int)(at - mid), mid,
		 at + strlen("\"not_decoded\":[48]"));
	g_pl3_path = DV_ROWS;
	g_pl3_text = g_og_rows;
	return true;
}

/* what the engine knows of the OLT after the one Set, and what the OLT reads */
struct og_read {
	bool built;                   /* the kind's profile and MIB built */
	bool in_force;                /* the 131 entry is the class fact in force */
	bool ro;                      /* ... with attributes 1 and 3 not writable */
	bool alone;                   /* 131 is given in its ids alone (omcid's class registered) */
	u8 answer, kind;              /* the Set's result as the OLT reads it; the ledger's kind (omcid_asked.h) */
	char ot[8];                   /* the OLT type stored ("" = none) */
	bool vendor;                  /* omci_olt_vendor_is(HWTC): the VLAN / multicast handlers' OLT */
	bool moded;                   /* a persona states modes (else no kept record is read or written) */
	bool kept;                    /* the kept OLT is HWTC */
	u32 rereg;                    /* re-registrations queued */
	bool facts_known, facts_hwtc, facts_blank;   /* omcid.json olt.known; its vendor_id HWTC / four spaces */
	u8 get;                       /* the OLT's Get of attribute 1 after the Set: its result … */
	u8 got[4];                    /* … and the vendor id the OLT reads */
	char rsp[100];                /* the Set's answer frame as the OLT reads it (hex, baseline: bytes 0-39) */
	bool up;                      /* 131 #0 is in the MIB upload … */
	u16 up_mask;                  /* … with this attribute mask … */
	u8 up_vendor[4];              /* … and this vendor id (its first value) */
	u8 bad_answer;                /* the Set the engine's own class refuses (ALCL + attribute 5): its result as the OLT reads it */
	bool bad_learned;             /* … any reader took ALCL from it (OLT type, handlers' OLT, kept OLT, omcid.json olt) */
	u32 bad_otn;                  /* … OLT type stores it made */
};

static void og_run(int kind, struct og_read *o)
{
	static const struct ukv TEXT[] = { { "gpon.onu.persona", "synth_text" }, { NULL, NULL } };
	struct omcid_equip_hooks eh;
	struct omcid_olt_hooks oh;
	u8 c[20], f[OMCI_BASELINE_LEN];
	memset(o, 0, sizeof *o);
	o->answer = o->kind = o->get = 0xff;
	syn_end();
	omcid_olt_reset();
	memset(&eh, 0, sizeof eh);
	eh.olt_type_get = og_ot_get;
	eh.olt_type_set = og_ot_set;
	memset(&oh, 0, sizeof oh);
	oh.reregister = og_rereg;
	g_og_ot[0] = 0;
	g_og_otn = g_og_rereg = 0;
	if (kind == OG_NONE) {
		omcid_profile_set(NULL);
		o->built = omcid_test_cli_env(B_TMPL) && !omcid_persona_get();
		if (o->built)
			(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	} else {
		o->built = og_plant(kind) && bld(og_text(kind) ? TEXT : B_NAMED, false) && omcid_persona_get() &&
			   str_eq(omcid_persona_get()->name, og_text(kind) ? "synth_text" : "synth_rows") && !g_c.prof.table_why[0] &&
			   omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS;
		if (!o->built)
			SAY("  " OG "%s: not built (table \"%s\")\n", OG_KIND[kind], g_c.prof.table_why);
	}
	if (o->built) {
		const struct omcid_lib_class *lc = omcid_persona_class_fact(131);
		const struct omcid_asked_row *ar;
		struct omcid_rbjson j;
		strbuf sb;
		char doc[512];
		o->in_force = lc != NULL;
		o->ro = lc && (lc->wr_off & 0xa000u) == 0xa000u;
		o->alone = omcid_persona_module_gives(131);
		o->moded = omcid_olt_walk(omcid_profile_get()) != NULL;
		omcid_equip_hooks_set(&eh);
		omcid_olt_hooks_set(&oh);
		omcid_olt_build(omcid_test_cli_mib());   /* (the build's record: none held) */
		omcid_asked_reset();
		/* (M23) a Set the engine's own class refuses: vendor ALCL with attribute 5, which OLT-G lacks (stock2's 9) */
		memset(c, 0, sizeof c);
		set_be16(c, 0x8800);
		memcpy(c + 2, "ALCL", 4);
		g_og_rsp_len = 0;
		if (mk_req(f, g_og_tci++, OMCI_ACT_SET, 131, 0, c, sizeof c) == OMCI_BASELINE_LEN)
			(void)omcid_core_handle(omcid_test_cli_ctx(), omcid_test_cli_mib(), f, sizeof f, og_tx, NULL);
		o->bad_answer = g_og_rsp_len > 8u ? g_og_rsp[8] : 0xff;
		o->bad_otn = g_og_otn;
		o->bad_learned = g_og_otn != 0 || omci_olt_vendor_is(omcid_test_cli_ctx(), "ALCL") || omcid_olt_kept()->known ||
				 omcid_olt_facts_known() || g_og_rereg != 0;
		memset(c, 0, sizeof c);
		set_be16(c, 0xa000);                    /* attributes 1 and 3 */
		memcpy(c + 2, "HWTC", 4);
		memset(c + 6, 'V', 14);
		g_og_rsp_len = 0;
		if (mk_req(f, g_og_tci++, OMCI_ACT_SET, 131, 0, c, sizeof c) == OMCI_BASELINE_LEN)
			(void)omcid_core_handle(omcid_test_cli_ctx(), omcid_test_cli_mib(), f, sizeof f, og_tx, NULL);
		for (u32 i = 2; i < g_og_rsp_len && i < 40u && 2u * (i - 2u) + 2u < sizeof o->rsp; i++)
			snprintf(o->rsp + 2u * (i - 2u), 3, "%02x", g_og_rsp[i]);   /* (from the message type: the TCI moves per run) */
		for (u32 i = 0; (ar = omcid_asked_row_at(i)) != NULL; i++)
			if (ar->cls == 131 && ar->action == OMCI_ACT_SET) {
				o->answer = ar->result;
				o->kind = ar->kind;
			}
		strlcpy(o->ot, g_og_ot, sizeof o->ot);
		o->vendor = omci_olt_vendor_is(omcid_test_cli_ctx(), "HWTC");
		o->kept = omcid_olt_kept()->known && !memcmp(omcid_olt_kept()->vendor, "HWTC", 4);
		o->rereg = g_og_rereg;
		o->facts_known = omcid_olt_facts_known();
		sb_init(&sb, doc, sizeof doc);
		sb_putc(&sb, '{');
		omcid_olt_facts_render(omcid_rbjson_init(&j, &sb, false));
		sb_putc(&sb, '}');
		o->facts_hwtc = sb_ok(&sb) && strstr(doc, "\"vendor_id\":\"48575443\"") != NULL;
		o->facts_blank = sb_ok(&sb) && strstr(doc, "\"vendor_id\":\"20202020\"") != NULL;
		o->get = breq(OMCI_ACT_GET, 131, 0, 0x8000);
		if (o->get == OMCI_MR_OK && g_br.content_len >= 7)
			memcpy(o->got, g_br.content + 3, 4);
		{
			const struct mib_copy_entry *e = bup(omcid_test_cli_mib(), 131, 0);
			o->up = e != NULL;
			if (e) {
				o->up_mask = e->attr_mask;
				if ((e->attr_mask & 0x8000u) && e->nvalues >= 4u)
					memcpy(o->up_vendor, e->values, 4);
			}
		}
		SAY("  " OG "%-52s fact %d ro %d alone %d | refused Set: answer %u learned %d | answer %u ledger %u | olt_type \"%s\" (%u) "
		    "| vendor_is %d | moded %d kept %d rereg %u | omcid.json olt known %d HWTC %d blank %d | Get %u \"%.4s\" | upload %d "
		    "%04x \"%.4s\" | answer frame %s\n", OG_KIND[kind], o->in_force, o->ro, o->alone, o->bad_answer, o->bad_learned,
		    o->answer, o->kind, o->ot, g_og_otn, o->vendor, o->moded, o->kept, o->rereg, o->facts_known, o->facts_hwtc,
		    o->facts_blank, o->get, o->got, o->up, o->up_mask, o->up_vendor, o->rsp);
		omcid_equip_hooks_set(NULL);
		omcid_olt_hooks_set(NULL);
	}
	if (kind == OG_NONE) {
		omcid_test_cli_env_end();
		omcid_olt_reset();
		syn_end();
	} else {
		bld_end();
	}
}

static void t_persona_olt_g_learned(void)
{
	struct og_read o[OG__N];
	char t[240];
	for (int k = 0; k < OG__N; k++)
		og_run(k, &o[k]);
	for (int k = 0; k < OG__N; k++) {
		const struct og_read *r = &o[k];
		bool model = k != OG_NONE;
		snprintf(t, sizeof t, OG "%s: built as named (the 131 entry %s%s)", OG_KIND[k],
			 !model ? "absent" : og_ro(k) ? "in force, 1 and 3 not writable" : "in force, writable",
			 k == OG_ROWS || k == OG_ROWS_RO ? ", 131 in its ids alone: omcid's class registered" : "");
		expect(r->built && r->in_force == model && r->ro == og_ro(k) && r->alone == (k == OG_ROWS || k == OG_ROWS_RO), t);
		snprintf(t, sizeof t, OG "%s: a Set the engine's own class refuses (ALCL + an attribute OLT-G lacks) answered %s and "
			 "teaches nothing — no OLT type, no handlers' OLT, no kept OLT, no re-registration, omcid.json olt not known",
			 OG_KIND[k], model ? "0 (the model's word)" : "9 (stock2's)");
		expect(r->bad_answer == (model ? OMCI_MR_OK : OMCI_MR_ATTR_FAILED) && !r->bad_learned && r->bad_otn == 0, t);
		snprintf(t, sizeof t, OG "%s: the OLT's Set answered 0, the answer frame %s", OG_KIND[k],
			 "result 0, every other content byte 0");
		expect(r->answer == OMCI_MR_OK && strlen(r->rsp) >= 2u * 38u && strspn(r->rsp + 2u * 6u, "0") >= 2u * 32u, t);
		snprintf(t, sizeof t, OG "%s: the engine learns the OLT — the OLT type stored (0: not ALCL), the handlers' OLT is HWTC, "
			 "omcid.json olt names HWTC (never the module's four spaces)", OG_KIND[k]);
		expect(str_eq(r->ot, "0") && r->vendor && r->facts_known && r->facts_hwtc && !r->facts_blank, t);
		snprintf(t, sizeof t, OG "%s: %s", OG_KIND[k], model ? "the kept OLT is HWTC and the change of mode re-registers once" :
			 "no persona states modes: no kept record, no re-registration");
		expect(model ? r->moded && r->kept && r->rereg == 1 : !r->moded && !r->kept && r->rereg == 0, t);
		if (!og_ro(k)) {
			snprintf(t, sizeof t, OG "%s: the write taken (carried out); the OLT's Get and the MIB upload read back the vendor it "
				 "wrote", OG_KIND[k]);
			expect(r->kind == OMCID_ASK_CARRIED_OUT && r->get == OMCI_MR_OK && !memcmp(r->got, "HWTC", 4) && r->up &&
			       !memcmp(r->up_vendor, "HWTC", 4), t);
			continue;
		}
		snprintf(t, sizeof t, OG "%s: the write not taken (answered as the stock ONT, not carried out); the OLT's Get and the MIB "
			 "upload read the module's own four spaces — the model's, whatever the engine learned", OG_KIND[k]);
		expect(r->kind != OMCID_ASK_CARRIED_OUT && r->get == OMCI_MR_OK && !memcmp(r->got, "    ", 4) && r->up &&
		       !memcmp(r->up_vendor, "    ", 4), t);
	}
}
OMCID_UTEST(t_persona_olt_g_learned);

/* ===================================================================== a class the module keeps, outside the model's class set */
/* THE ANSWER WORD DECIDES THE ANSWER, NEVER THE MODULE'S OWN WORK (omcid_dispatch.c unknown0_carries). A model's
 * `unknown_class` word answers every request on a class outside the stock ONT's class set before any handler: 4 (CIG's MecMgr: the
 * OLT is told it failed) or 0 (the household ONT's dispatcher, beside `unsupported` success: "done", with nothing). Here two
 * classes the module KEEPS (omcid_module_keeps) that synth_tables' class set lacks: the priority queue 277 (the module's own
 * instances, made from the template: 0x0080 — the household ONT's case: its 56 queue Sets) and the 802.1p mapper 130 (the OLT
 * creates it). Under synth_rows by name with the word unstated (the module's own answers: the control), 4, and 0 beside success:
 * a Set of 277's weight to an instance the module holds (0x0080) and to one it lacks (0x0007), a Set of a read-only 277 attribute
 * the class refuses (0x0080), a Create of 130 #0x7001 (lacked), a Delete of 130 #0x7002 (made first by the command line: held) and
 * of 130 #0x7003 (lacked), and a Get of 277 #0x0080 (no write). Each: the answer and its bytes, the MIB data sync's step, whether it
 * is carried out, the ledger's kind.
 * 4 every request answered 4, refused, nothing carried out (as before the part)
 * 0 every request answered 0, every other byte 0, each write one step of the data sync; a WRITE is CARRIED OUT where the
 * module holds the instance (the Set taken, the Delete gone: ledger carried_out); a write the class refuses, an instance it
 * lacks, a Create and every request that is no write (the Get) answered by the word with nothing done (as_oem). Before the
 * part: nothing carried out at all — the household queue's Sets lost (mutant persona_cu_carried_off) */ /*@ W1334 part M22 */
#define KO "persona instances kept outside: "
enum { KO_W_DEFAULT = 0, KO_W_DEFAULT_S, KO_W_4, KO_W_0, KO_W__N };
static const char *const KO_WORD[KO_W__N] = { "unstated", "unstated + success", "4", "0 + success" };
enum { KO_SET_HAS = 0, KO_SET_RO, KO_SET_LACKS, KO_CRE_LACKS, KO_DEL_HAS, KO_DEL_LACKS, KO_GET_HAS, KO__N };
static const char *const KO_REQ[KO__N] = { "Set 277 held", "Set 277 held, read-only attribute", "Set 277 lacked",
					   "Create 130 lacked", "Delete 130 held", "Delete 130 lacked",
					   "Get 277 held (no write)" };
struct ko_req { u8 answer, kind, sync; bool done, zero; };
struct ko_read { bool built, made; struct ko_req q[KO__N]; };

static u8 ko_kind(u16 cls, u8 act)
{
	const struct omcid_asked_row *r;
	u8 k = 0xff;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == cls && r->action == act)
			k = r->kind;
	return k;
}

static void ko_one(struct ko_req *q, u8 act, u16 cls, u16 inst, const u8 *c, u32 n, u8 off, u8 want)
{
	struct mib *m = omcid_test_cli_mib();
	struct me *me;
	u8 s0 = mib_data_sync_get(m);
	bool had = mib_me_find(m, cls, inst) != NULL;
	omcid_asked_reset();
	q->answer = im_req(act, cls, inst, c, n);
	q->zero = q->answer != 0xff && im_all(g_br.content, g_br.content_len, 0);
	q->sync = (u8)(mib_data_sync_get(m) - s0);
	q->kind = ko_kind(cls, act);
	me = mib_me_find(m, cls, inst);
	q->done = act == OMCI_ACT_SET ? me && me->data[off] == want : act == OMCI_ACT_CREATE ? me != NULL :
		  act == OMCI_ACT_DELETE && had && me == NULL;
}

static void ko_run(int w, struct ko_read *o)
{
	static char idx[65536];
	static const char *const POL[KO_W__N] = { "", "\"unsupported\":\"success\",", "\"policy\":{\"unknown_class\":\"4\"},",
						  "\"unsupported\":\"success\",\"policy\":{\"unknown_class\":\"0\"}," };
	u8 sw[3] = { 0x01, 0x00, 5 };   /* Set attribute 8 (weight) = 5 */
	u8 sr[3] = { 0x80, 0x00, 9 };   /* Set attribute 1 (queue configuration option, read-only) = 9 */
	u8 c[21];
	u16 itp[8] = { 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff };
	char to[160];
	memset(o, 0, sizeof *o);
	syn_end();
	snprintf(to, sizeof to, "{\"id\":\"synth_rows\",%s", POL[w]);
	if (!og_edit(SYN_DIR "personas.json", "{\"id\":\"synth_rows\",", to, idx, sizeof idx))
		return;
	g_pl2_path = SYN_DIR "personas.json";
	g_pl2_text = idx;
	o->built = bld(B_NAMED, false) && omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") &&
		   !g_c.prof.table_why[0] && (omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS) == (w == KO_W_DEFAULT_S || w == KO_W_0) &&
		   mib_me_find(omcid_test_cli_mib(), 277, 0x0080) && !mib_me_find(omcid_test_cli_mib(), 277, 0x0007) &&
		   (w < KO_W_4 || (!omcid_persona_known(277) && !omcid_persona_known(130)));
	if (!o->built) {
		SAY("  " KO "word %s: not built (table \"%s\")\n", KO_WORD[w], g_c.prof.table_why);
		bld_end();
		return;
	}
	ko_one(&o->q[KO_SET_HAS], OMCI_ACT_SET, 277, 0x0080, sw, sizeof sw, 15, 5);
	ko_one(&o->q[KO_SET_RO], OMCI_ACT_SET, 277, 0x0080, sr, sizeof sr, 0, 9);
	ko_one(&o->q[KO_SET_LACKS], OMCI_ACT_SET, 277, 0x0007, sw, sizeof sw, 15, 5);
	d1pm_content(c, 0xffff, itp, 1, 0, 0);
	ko_one(&o->q[KO_CRE_LACKS], OMCI_ACT_CREATE, 130, 0x7001, c, sizeof c, 0, 0);
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_CLI);   /* (the module makes 130 #0x7002 itself: no word read) */
	(void)im_req(OMCI_ACT_CREATE, 130, 0x7002, c, sizeof c);
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	o->made = mib_me_find(omcid_test_cli_mib(), 130, 0x7002) != NULL;
	ko_one(&o->q[KO_DEL_HAS], OMCI_ACT_DELETE, 130, 0x7002, NULL, 0, 0, 0);
	ko_one(&o->q[KO_DEL_LACKS], OMCI_ACT_DELETE, 130, 0x7003, NULL, 0, 0, 0);
	{
		u8 g8[2] = { 0x01, 0x00 };   /* Get attribute 8 */
		ko_one(&o->q[KO_GET_HAS], OMCI_ACT_GET, 277, 0x0080, g8, sizeof g8, 0, 0xff);
	}
	for (int i = 0; i < KO__N; i++)
		SAY("  " KO "word %-19s %-34s answer %u zero %d sync +%u kind %u done %d\n", KO_WORD[w], KO_REQ[i], o->q[i].answer,
		    o->q[i].zero, o->q[i].sync, o->q[i].kind, o->q[i].done);
	bld_end();
}

static void t_persona_kept_outside_set(void)
{
	struct ko_read o[KO_W__N];
	char t[240];
	for (int w = 0; w < KO_W__N; w++)
		ko_run(w, &o[w]);
	expect(o[0].built && o[1].built && o[2].built && o[3].built && o[0].made && o[1].made && o[2].made && o[3].made,
	       KO "synth_rows built by name under each word, 277 #0x0080 held and #0x0007 lacked, 277 and 130 outside its class set "
	       "under a word; 130 #0x7002 made by the command line");
	/* the control: the module's own answers (a held instance carried out; the lacked ones: 5, or the default policy's 0 kept) */
	for (int w = KO_W_DEFAULT; w <= KO_W_DEFAULT_S; w++) {
		snprintf(t, sizeof t, KO "word %s: the held Set, the Create and the held Delete carried out", KO_WORD[w]);
		expect(o[w].q[KO_SET_HAS].done && o[w].q[KO_SET_HAS].kind == OMCID_ASK_CARRIED_OUT && o[w].q[KO_CRE_LACKS].done &&
		       o[w].q[KO_DEL_HAS].done && o[w].q[KO_DEL_HAS].kind == OMCID_ASK_CARRIED_OUT, t);
	}
	for (int i = 0; i < KO__N; i++) {
		const struct ko_req *q4 = &o[KO_W_4].q[i], *q0 = &o[KO_W_0].q[i];
		bool carried = i == KO_SET_HAS || i == KO_DEL_HAS;
		snprintf(t, sizeof t, KO "word 4, %s: answered 4, refused, nothing carried out", KO_REQ[i]);
		expect(q4->answer == OMCI_MR_UNKNOWN_ME && q4->kind == OMCID_ASK_REFUSED && (i == KO_GET_HAS || !q4->done), t);
		snprintf(t, sizeof t, KO "word 0, %s: answered 0, every other byte 0, the data sync %s", KO_REQ[i],
			 i == KO_GET_HAS ? "unmoved" : "one step");
		expect(q0->answer == OMCI_MR_OK && q0->zero && q0->sync == (i == KO_GET_HAS ? 0 : 1), t);
		snprintf(t, sizeof t, KO "word 0, %s: %s", KO_REQ[i], carried ? "CARRIED OUT (the module holds the instance; ledger "
			 "carried_out)" : "nothing done (ledger as_oem)");
		expect(carried ? q0->done && q0->kind == OMCID_ASK_CARRIED_OUT : !q0->done && q0->kind == OMCID_ASK_AS_OEM, t);
	}
}
OMCID_UTEST(t_persona_kept_outside_set);

/*@ ---- W1431 §1 (part M27): A ROWS DOCUMENT SAYS WHETHER IT IS THE MODEL'S WHOLE STATEMENT. synth_file_rows — its own MIB text
 * BESIDE its rows (the compiled document's instances.beside_text) — PLANTED with a table document (synth_tables: 65400, a class
 * omcid lacks, and a layout of its own, `replaces`, of 48 — a class the module keeps, made by its own code, one of the rows'
 * classes) and its rows document with a not_created class (308, as the module's own model states it), under the OWNER'S TEMPLATE (gpon.onu.mib_file: the module's VEIP template, not the model's text), its rows in force
 * (by name) and set aside (-model.instances): A = the shipped model; B = A's export installed as a local profile and chosen by
 * name — the copy holds the rows and NOT the text (the export writes the text only where it is the shape). By the rule (W1431
 * §1.1-1.3: a text that is not the shape states nothing of the instances; a model whose rows are not its whole statement gives
 * its every class whatever its template), B is A: the instances built, the closure of every (class, instance) A's MIB holds and of
 * an absent id of each of its classes and of the not_created 308, the classes registered (omcid_persona_class_at, with their layouts) and the profile and
 * model keys. NOT VACUOUS: A holds the template's ONU-G (256 #0, a class the rows do not state) and registers 65400 and 48's own
 * one-attribute layout; with its rows in force a 264 companion beside a VEIP (a row's instance); B is the local profile, holds no
 * text and its rows say beside_text. Before W1431 B read its rows as the model's whole MIB: the template's every other class
 * closed and gone, 65400 and 48 not registered (the household model's copy: no ONU-G, no ONU data, no software image). Every
 * check "persona instances beside: …" (test/cli_mutants.py IN) */
#define BS "persona instances beside: "
#define BS_IDX_FROM "\"mib\":\"synth_file.ini\",\"mib_rows\":true,\"router_point\":11}"
#define BS_IDX_TO "\"mib\":\"synth_file.ini\",\"mib_rows\":true,\"router_point\":11,\"oem_tables\":{\"id\":\"synth_tables\"," \
	"\"sha256\":\"687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f\"}}"
#define BS_K0 "\"known_classes\":{\"v\":[46,79,"
#define BS_K1 "\"known_classes\":{\"v\":[46,48,79,"
#define BS_E0 "{\"class\":79,\"name\":\"SynthBridgeFilterPre\""
#define BS_E1 "{\"class\":48,\"name\":\"SynthKept48\",\"replaces\":true,\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"K\"," \
	"\"size\":1,\"access\":\"R\"}]}," BS_E0
/* (the device's evidence model, as the module's own model's: a provisional device's statements sit in the provisional slot,
 * where the shape step leaves its router point on off its text — omcid_profile.c prof_shape turns off the model slot's alone) */
#define BS_DEV_FROM "\"name\":\"synth_file_rows\",\"label\":\"Synthetic synth_file_rows\",\"evidence\":\"provisional\""
#define BS_DEV_TO "\"name\":\"synth_file_rows\",\"label\":\"Synthetic synth_file_rows\",\"evidence\":\"model\""
static char g_bs_idx[65536], g_bs_rows[16384];
static bool bs_plant(void)
{
	static char one[65536];
	char *at;
	if (!og_edit(SYN_DIR "mib_rows/synth_file_rows.json", ",\"beside_text\":true}", ",\"not_created\":[308],\"beside_text\":true}",
		     g_bs_rows, sizeof g_bs_rows))
		return false;
	g_pl3_path = SYN_DIR "mib_rows/synth_file_rows.json";
	g_pl3_text = g_bs_rows;
	if (!plant_tab2(BS_K0, BS_K1, BS_E0, BS_E1) || !og_edit(SYN_DIR "personas.json", BS_IDX_FROM, BS_IDX_TO, one, sizeof one) ||
	    !(at = strstr(one, BS_DEV_FROM)) || strlen(one) + sizeof BS_DEV_TO >= sizeof g_bs_idx)
		return false;
	snprintf(g_bs_idx, sizeof g_bs_idx, "%.*s%s%s", (int)(at - one), one, BS_DEV_TO, at + strlen(BS_DEV_FROM));
	g_pl2_path = SYN_DIR "personas.json";
	g_pl2_text = g_bs_idx;
	return true;
}
/* what a side builds and registers, value-free: its MIB (class, instance, flags — registration order), the closure over A's
 * probe list, the classes registered with their layouts */
#define BS_PROBE_MAX 512u
struct bs_seen {
	bool ok, local, beside, text, tables;
	char mes[8192], reg[4096], closed[BS_PROBE_MAX + 1];
	char key[OMCID_PROFILE_KEY_HEX + 1], mkey[OMCID_PROFILE_KEY_HEX + 1];
	bool onu_g, own65400, own48, companion;
};
static u16 g_bs_pc[BS_PROBE_MAX], g_bs_pi[BS_PROBE_MAX];
static u32 g_bs_np;
static void bs_take(struct bs_seen *s, bool probe_from_here)
{
	struct mib *m = omcid_test_cli_mib();
	const struct omcid_persona *d = omcid_persona_get();
	const struct me_class *k;
	strbuf sb;
	char tw[OMCID_LIB_CHECK_WHY_MAX] = "";
	s->ok = d != NULL;
	s->tables = omcid_library_check_tables(omcid_library_current(), tw, sizeof tw);   /* (the build's validator) */
	s->local = d && d->local;
	s->beside = d && d->inst && d->inst->beside_text;
	s->text = d && d->mib;
	strlcpy(s->key, g_c.prof.key, sizeof s->key);
	strlcpy(s->mkey, g_c.prof.model_key, sizeof s->mkey);
	if (probe_from_here)
		g_bs_np = 0;
	sb_init(&sb, s->mes, sizeof s->mes);
	for (u32 c = 0; c < m->nclass; c++) {
		u16 cls = m->classes[c].class_id;
		bool any = false;
		for (const struct me *x = mib_me_next(m, cls, NULL); x; x = mib_me_next(m, cls, x)) {
			sb_printf(&sb, "%u#%u/%x;", (unsigned)cls, (unsigned)x->instance, (unsigned)x->flags);
			any = true;
			if (probe_from_here && g_bs_np < BS_PROBE_MAX) {
				g_bs_pc[g_bs_np] = cls;
				g_bs_pi[g_bs_np++] = x->instance;
			}
			if (cls == 256 && x->instance == 0)
				s->onu_g = true;
			if (cls == 264 && mib_me_find(m, 329, x->instance))
				s->companion = true;
		}
		if (any && probe_from_here && g_bs_np < BS_PROBE_MAX) {   /* (an id the class does not hold) */
			g_bs_pc[g_bs_np] = cls;
			g_bs_pi[g_bs_np++] = 0xfffe;
		}
	}
	if (probe_from_here && g_bs_np + 2u <= BS_PROBE_MAX) {   /* (the not_created class: no instance, a request naming one) */
		g_bs_pc[g_bs_np] = 308;
		g_bs_pi[g_bs_np++] = 0;
		g_bs_pc[g_bs_np] = 308;
		g_bs_pi[g_bs_np++] = 1;
	}
	s->ok = s->ok && sb_ok(&sb);
	for (u32 i = 0; i < g_bs_np; i++)
		s->closed[i] = omcid_persona_instances_closed(m, g_bs_pc[i], g_bs_pi[i]) ? '1' : '0';
	s->closed[g_bs_np] = 0;
	sb_init(&sb, s->reg, sizeof s->reg);
	for (u32 i = 0; (k = omcid_persona_class_at(i)) != NULL; i++) {
		sb_printf(&sb, "%u/%u:", (unsigned)k->class_id, (unsigned)k->nattr);
		for (u8 a = 0; a < k->nattr; a++)
			sb_printf(&sb, "%u.%u.%u.%u,", k->attrs[a].number, k->attrs[a].size, k->attrs[a].readable, k->attrs[a].writable);
		sb_putc(&sb, ';');
		if (k->class_id == 65400)
			s->own65400 = true;
		if (k->class_id == 48 && k->nattr == 1)
			s->own48 = true;
	}
	s->ok = s->ok && sb_ok(&sb);
}

/* one state: A built on uci and exported, the export installed, B built by its name; false = a step failed (said) */
static bool bs_state(const struct ukv *uci, const char *tag, struct bs_seen *a, struct bs_seen *b)
{
	static char exp[262144];
	static struct ukv nb[2];
	static char name[sizeof g_nx_name];
	char why[200] = "";
	strbuf sb;
	bool ok;
	memset(a, 0, sizeof *a);
	memset(b, 0, sizeof *b);
	syn_end();
	ok = bs_plant() && bld(uci, false) && !g_c.prof.table_why[0];
	if (ok) {
		bs_take(a, true);
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&g_c, &sb, why, sizeof why) == 0 && sb_ok(&sb);
		omcid_test_cli_env_end();
	}
	if (!ok)
		SAY("  " BS "%s: A built / exported: no (table \"%s\", export \"%s\")\n", tag, g_c.prof.table_why, why);
	bld_end();
	ok = ok && nx_install(exp) && bs_plant();
	if (ok) {
		strlcpy(name, g_nx_name, sizeof name);
		nb[0] = (struct ukv){ "gpon.onu.persona", name };
		nb[1] = (struct ukv){ NULL, NULL };
		ok = bld(nb, false) && !g_c.prof.table_why[0] && g_c.prof.base && str_eq(g_c.prof.base->name, name);
	}
	if (ok) {
		bs_take(b, false);
		omcid_test_cli_env_end();
	} else {
		const struct omcid_library *l = omcid_library_current();
		SAY("  " BS "%s: B built: no (base %s, table \"%s\", library \"%s\", local \"%s\")\n", tag,
		    g_c.prof.base ? g_c.prof.base->name : "(none)", g_c.prof.table_why, l ? l->error : "-",
		    l && l->nlocal ? l->local[0].error : "-");
	}
	bld_end();
	return ok;
}

static void bs_say(const char *tag, const struct bs_seen *a, const struct bs_seen *b)
{
	SAY("  " BS "%s: validator A %d B %d | A text %d beside %d local %d onu-g %d 65400 %d 48 %d companion %d key %s/%s | B text %d beside %d local %d onu-g %d "
	    "65400 %d 48 %d companion %d key %s/%s | MIB %s, closure %s (%u probes), registration %s\n", tag, a->tables, b->tables,
	    a->text, a->beside,
	    a->local, a->onu_g, a->own65400, a->own48, a->companion, a->key, a->mkey, b->text, b->beside, b->local, b->onu_g,
	    b->own65400, b->own48, b->companion, b->key, b->mkey, str_eq(a->mes, b->mes) ? "equal" : "DIFFERS",
	    str_eq(a->closed, b->closed) ? "equal" : "DIFFERS", (unsigned)g_bs_np, str_eq(a->reg, b->reg) ? "equal" : "DIFFERS");
	if (!str_eq(a->reg, b->reg))
		SAY("    A reg %s\n    B reg %s\n", a->reg, b->reg);
}

static void t_persona_inst_beside(void)
{
	static const struct ukv IN[] = { { "gpon.onu.persona", "synth_file_rows" }, { "gpon.onu.mib_file", "data_1v_8q.ini" },
					 { NULL, NULL } };
	static const struct ukv ASIDE[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_file_rows" },
					    { "gpon.u_t.fact", "-model.instances" }, { "gpon.onu.mib_file", "data_1v_8q.ini" }, { NULL, NULL } };
	static struct bs_seen a, b;
	const struct ukv *const U[2] = { IN, ASIDE };
	static const char *const TAG[2] = { "rows in force", "rows set aside" };
	for (u32 k = 0; k < 2u; k++) {
		bool ok = bs_state(U[k], TAG[k], &a, &b);
		bool prop = ok && a.ok && a.text && a.beside && !a.local && a.onu_g && a.own65400 && a.own48 && (k ? !a.companion : a.companion) &&
			    b.ok && b.local && b.beside && !b.text && g_bs_np > 0;
		char w[160];
		snprintf(w, sizeof w, BS "%s: the property (A the shipped model with its text, the template's ONU-G, 65400 and 48's own layout "
			 "registered%s; B the installed copy without the text, its rows beside_text)", TAG[k], k ? "" : ", a 264 companion");
		expect(prop, w);
		snprintf(w, sizeof w, BS "%s: B builds A's MIB (every class, instance and flag)", TAG[k]);
		expect(prop && str_eq(a.mes, b.mes), w);
		snprintf(w, sizeof w, BS "%s: B closes what A closes (every instance A holds, an absent id of each class, the not_created "
			 "308)", TAG[k]);
		expect(prop && str_eq(a.closed, b.closed), w);
		snprintf(w, sizeof w, BS "%s: B registers A's classes in A's layouts (65400 and the kept 48's own among them)", TAG[k]);
		expect(prop && str_eq(a.reg, b.reg), w);
		snprintf(w, sizeof w, BS "%s: the copy's profile and model keys are A's", TAG[k]);
		expect(prop && str_eq(a.key, b.key) && str_eq(a.mkey, b.mkey), w);
		snprintf(w, sizeof w, BS "%s: the build's validator takes both libraries (the copy's rows are not its whole statement: its "
			 "own 48 is no clash)", TAG[k]);
		expect(prop && a.tables && b.tables, w);
		if (!(prop && str_eq(a.mes, b.mes) && str_eq(a.closed, b.closed) && str_eq(a.reg, b.reg) && str_eq(a.key, b.key) &&
		      a.tables && b.tables))
			bs_say(TAG[k], &a, &b);
	}
}
OMCID_UTEST(t_persona_inst_beside);

/* ... and THE TWO CONTRADICTIONS, refused by name (omcid_library.c): a SHIPPED model whose index states its text and whose rows do
 * not say beside_text (synth_file_rows' document planted without it) — and the reverse, rows saying it under a model with no text
 * (synth_rows' document planted with it): the model does not load, the reason names the member; a PROFILE DOCUMENT carrying its
 * text (mib_text: an export of synth_file_rows by name, its text the shape) beside rows that do not say it (the member taken out of
 * its mib_rows_text) does not load as a local profile, by name — the same export unedited loads (the control). Every check
 * "persona instances beside refused: …" (test/cli_mutants.py IN) */
#define BR "persona instances beside refused: "
#define BR_FILE_ROWS SYN_DIR "mib_rows/synth_file_rows.json"
#define BR_ROWS SYN_DIR "mib_rows/synth_rows.json"
static void t_persona_inst_beside_refused(void)
{
	static const struct ukv FILE_BY_NAME[] = { { "gpon.onu.persona", "synth_file_rows" }, { NULL, NULL } };
	static const struct ukv ROWS_BY_NAME[] = { { "gpon.onu.persona", "synth_rows" }, { NULL, NULL } };
	static char rows_doc[16384], exp[262144], nb_name[sizeof g_nx_name];
	static struct ukv nb[2];
	char why[200] = "";
	strbuf sb;
	bool ok, ctl = false, refused = false;
	/* (1) shipped: a text, rows without the member */
	syn_end();
	ok = og_edit(BR_FILE_ROWS, ",\"beside_text\":true}", "}", rows_doc, sizeof rows_doc);
	g_pl3_path = BR_FILE_ROWS;
	g_pl3_text = rows_doc;
	ok = ok && kdoc(FILE_BY_NAME);
	expect(ok && !g_c.prof.base && strstr(g_c.prof.table_why, "the rows do not say they stand beside it (beside_text)"),
	       BR "a shipped model stating its MIB text whose rows do not say beside_text does not load, the reason naming it");
	if (!(ok && !g_c.prof.base))
		SAY("  " BR "(1) planted %d, base %s, why \"%s\"\n", ok, g_c.prof.base ? g_c.prof.base->name : "(none)", g_c.prof.table_why);
	/* (2) shipped: no text, rows with the member */
	syn_end();
	ok = og_edit(BR_ROWS, "\"not_decoded\":[48]}}", "\"not_decoded\":[48],\"beside_text\":true}}", rows_doc, sizeof rows_doc);
	g_pl3_path = BR_ROWS;
	g_pl3_text = rows_doc;
	ok = ok && kdoc(ROWS_BY_NAME);
	expect(ok && !g_c.prof.base && strstr(g_c.prof.table_why, "beside a MIB text the model does not state"),
	       BR "a shipped model with no MIB text whose rows say beside_text does not load, the reason naming it");
	if (!(ok && !g_c.prof.base))
		SAY("  " BR "(2) planted %d, base %s, why \"%s\"\n", ok, g_c.prof.base ? g_c.prof.base->name : "(none)", g_c.prof.table_why);
	/* (3) a profile document: synth_file_rows by name exported (its text the shape: mib_text beside the rows) */
	syn_end();
	ok = bld(FILE_BY_NAME, false) && g_c.prof.base && str_eq(g_c.prof.base->name, "synth_file_rows");
	if (ok) {
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&g_c, &sb, why, sizeof why) == 0 && sb_ok(&sb) && strstr(exp, "\"mib_text\"") &&
		     strstr(exp, ",\\\"beside_text\\\":true}");
		omcid_test_cli_env_end();
	}
	bld_end();
	if (ok && nx_install(exp)) {   /* the control: the export as written */
		strlcpy(nb_name, g_nx_name, sizeof nb_name);
		nb[0] = (struct ukv){ "gpon.onu.persona", nb_name };
		nb[1] = (struct ukv){ NULL, NULL };
		ctl = kdoc(nb) && g_c.prof.base && str_eq(g_c.prof.base->name, nb_name) && g_c.prof.base->mib && g_c.prof.base->inst &&
		      g_c.prof.base->inst->beside_text;
	}
	syn_end();
	if (ok && nx_install(exp)) {   /* the member taken out of its rows document */
		char *at = strstr(g_nx_json, ",\\\"beside_text\\\":true}");
		const struct omcid_library *l;
		if (at)
			memmove(at, at + strlen(",\\\"beside_text\\\":true"), strlen(at + strlen(",\\\"beside_text\\\":true")) + 1);
		l = at ? syn() : NULL;
		for (u32 i = 0; l && i < l->nlocal; i++)
			refused = refused || (!l->local[i].loaded && strstr(l->local[i].error, "whole list of instances (beside_text)"));
		if (!refused)
			SAY("  " BR "(3) edited %d, locals %u: %s\n", !!at, l ? (unsigned)l->nlocal : 0u,
			    l && l->nlocal ? l->local[0].error : "-");
	}
	syn_end();
	expect(ctl, BR "control: synth_file_rows' export (its text and its rows, beside_text) installed loads and is in force");
	expect(ok && refused, BR "a profile document carrying its text beside rows that do not say beside_text does not load, by name");
}
OMCID_UTEST(t_persona_inst_beside_refused);

/* ============================== A CLASS IS STATED BY ONE OF THE MODEL'S TEXT AND ITS ROWS — HELD AT THE LOAD
 * The compile's rule (lib_dist.py rows_compile: a class stated by a model's MIB text AND by its rows is refused), held by the
 * loader where the two meet (omcid_library.c text_rows_one): synth_file_rows (its text beside its rows of 264, 48 and 303) whose
 * TEXT gains a line of class 48 — (1) as the installed library's text (persona/synth_file.ini planted): its attach refuses it, so
 * by name the model is not in force, the reason naming the class, the instance and the two statements, and the build's validator
 * (omcid_library_check_tables: `omcid --check-profile`) refuses the library by the same reason; (2) as an exported profile's
 * mib_text: the loader refuses the document (omcid_library_check_profile: the import's and --check-profile's question) and the
 * installed copy does not load, by name. Controls: the text and the export as they are load and are in force. Until part M34 the
 * compile alone held the rule: the loader took both, and the daemon's MIB build stopped at the second statement (-10) — the start
 * fell back to the shipped defaults (omcid_main.c start_fallback). Every check "persona text rows: …" (test/cli_mutants.py TR) */ /*@ W1334 part M34 */
#define TR "persona text rows: "
#define TR_LINE "48 0x0f02 0 0x05\\n"   /* (as the export carries it: a JSON string's escape) */
#define TR_WHY "class 48, instance 3842, is stated by the model's text and by its rows"
static void t_persona_text_rows_refused(void)
{
	static const struct ukv BY_NAME[] = { { "gpon.onu.persona", "synth_file_rows" }, { NULL, NULL } };
	static char txt[16384], exp[262144], ed[262144], nb_name[sizeof g_nx_name];
	static struct ukv nb[2];
	char why[OMCID_LIB_CHECK_WHY_MAX] = "", w2[200] = "";
	struct omcid_lib_local res;
	const struct omcid_library *l;
	const char *at;
	strbuf sb;
	long n;
	bool ok, ctl, ctl_x = false, refused = false;
	/* (1) the installed library's text */
	syn_end();
	ctl = kdoc(BY_NAME) && g_c.prof.base && str_eq(g_c.prof.base->name, "synth_file_rows") &&
	      omcid_library_check_tables(syn(), why, sizeof why);
	expect(ctl, TR "control: synth_file_rows by name is in force; the build's validator takes its library");
	syn_end();
	n = omcid_test_lib_read(NULL, SYN_TMPL "synth_file.ini", txt, sizeof txt - sizeof TR_LINE);
	ok = n > 0 && strlcat(txt, "48 0x0f02 0 0x05\n", sizeof txt) < sizeof txt;
	g_pl_path = SYN_TMPL "synth_file.ini";
	g_pl_text = txt;
	ok = ok && kdoc(BY_NAME);
	expect(ok && !g_c.prof.base && strstr(g_c.prof.table_why, TR_WHY),
	       TR "the installed text states a class the model's rows state: by name the model is not in force, the reason naming "
	       "the class, the instance and the two statements");
	expect(ok && !omcid_library_check_tables(syn(), why, sizeof why) && strstr(why, "synth_file_rows") && strstr(why, TR_WHY),
	       TR "the build's validator (omcid --check-profile) refuses the library by the same reason");
	if (!ok || g_c.prof.base || !strstr(g_c.prof.table_why, TR_WHY))
		SAY("  " TR "(1) planted %d, base %s, why \"%s\" / \"%s\"\n", ok, g_c.prof.base ? g_c.prof.base->name : "(none)",
		    g_c.prof.table_why, why);
	/* (2) the exported profile: synth_file_rows by name on its own text (its shape) exported — its text and its rows inline */
	syn_end();
	ok = bld(BY_NAME, true) && g_c.prof.base && str_eq(g_c.prof.base->name, "synth_file_rows");
	if (ok) {
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&g_c, &sb, w2, sizeof w2) == 0 && sb_ok(&sb) && strstr(exp, "\"mib_text\":\"");
		omcid_test_cli_env_end();
	}
	bld_end();
	at = ok ? strstr(exp, "\"mib_text\":\"") : NULL;
	if (at) {   /* the text's first line: a line of class 48 (the class reads the same wherever its line stands) */
		at += strlen("\"mib_text\":\"");
		snprintf(ed, sizeof ed, "%.*s%s%s", (int)(at - exp), exp, TR_LINE, at);
	}
	ok = ok && at;
	/* the profile document the import installs (format 4: the device and its model — what the import asks the loader of) */
	l = syn();
	memset(&res, 0, sizeof res);
	ctl = ok && nx_install(exp) && omcid_library_check_profile(l, NULL, g_nx_json, (u32)strlen(g_nx_json), &res);
	if (!ctl)
		SAY("  " TR "(2) the export as written: %s\n", res.error);
	memset(&res, 0, sizeof res);
	expect(ctl && nx_install(ed) && !omcid_library_check_profile(l, NULL, g_nx_json, (u32)strlen(g_nx_json), &res) &&
	       !res.loaded && strstr(res.error, TR_WHY),
	       TR "an export whose text states a class its rows state is refused by the loader (the import, --check-profile), by name; "
	       "the export as written is taken (the control)");
	if (!ctl || !strstr(res.error, TR_WHY))
		SAY("  " TR "(2) exported %d (%s), control %d, the edited export: %s\n", ok, w2, ctl, res.error);
	g_nx_name[0] = 0;
	syn_end();
	if (ok && nx_install(exp)) {   /* the control: the export as written, installed */
		strlcpy(nb_name, g_nx_name, sizeof nb_name);
		nb[0] = (struct ukv){ "gpon.onu.persona", nb_name };
		nb[1] = (struct ukv){ NULL, NULL };
		ctl_x = kdoc(nb) && g_c.prof.base && str_eq(g_c.prof.base->name, nb_name);
	}
	syn_end();
	if (ok && nx_install(ed)) {   /* … and the edited one */
		l = syn();
		for (u32 i = 0; l && i < l->nlocal; i++)
			refused = refused || (!l->local[i].loaded && strstr(l->local[i].error, TR_WHY));
		if (!refused)
			SAY("  " TR "(2) installed: locals %u: %s\n", l ? (unsigned)l->nlocal : 0u, l && l->nlocal ? l->local[0].error : "-");
	}
	syn_end();
	expect(ctl_x && refused, TR "installed, the edited export does not load (its reason named); the export as written loads and "
	       "is in force");
}
OMCID_UTEST(t_persona_text_rows_refused);

/* BESIDE A TEXT, A ROW OF THE UNI 11 / VEIP 329 IS SHOWN — synth_file_rows' rows
 * document (its text holds 11 0x0101) planted with a UNI row at 0x0101 (its values per id, no line: what lib_dist compiles beside a
 * text) loads, the row in force; the control: the same document with a row of class 2 (its text holds 2 #0) is refused by the
 * text-and-rows rule, naming the class (omcid_library.c text_rows_one) */ /*@ W1443 part ND3 (the coordinator's ruling) */
static void t_persona_text_rows_uni_shown(void)
{
	static char doc[16384], ed[16384];
	const struct omcid_persona *d;
	char why[192] = "";
	const char *at;
	long n;
	bool uni = false, ctl = false;
	syn_end();
	n = omcid_test_lib_read(NULL, SYN_DIR "mib_rows/synth_file_rows.json", doc, sizeof doc);
	at = n > 0 ? strstr(doc, "\"rows\":[") : NULL;
	if (at) {
		at += strlen("\"rows\":[");
		snprintf(ed, sizeof ed, "%.*s%s%s", (int)(at - doc), doc,
			 "{\"class\":11,\"evidence\":\"model\",\"ids\":[257],\"id_common\":{\"1\":\"2f\",\"8\":\"0600\"}},", at);
		g_pl_path = SYN_DIR "mib_rows/synth_file_rows.json";
		g_pl_text = ed;
		d = omcid_library_attach(syn_dev(syn(), "synth_file_rows"), why, sizeof why);
		for (u32 r = 0; d && d->inst && r < d->inst->nrows; r++)
			uni = uni || d->inst->rows[r].cls == 11;
		if (!uni)
			SAY("  persona text rows uni: %s\n", why);
		syn_end();
		snprintf(ed, sizeof ed, "%.*s%s%s", (int)(at - doc), doc,
			 "{\"class\":2,\"evidence\":\"model\",\"ids\":[0]},", at);
		g_pl_path = SYN_DIR "mib_rows/synth_file_rows.json";
		g_pl_text = ed;
		why[0] = 0;
		d = omcid_library_attach(syn_dev(syn(), "synth_file_rows"), why, sizeof why);
		ctl = !d && strstr(why, "class 2, instance 0, is stated by the model's text and by its rows");
		if (!ctl)
			SAY("  persona text rows uni (control): %s\n", d ? "LOADED" : why);
	}
	syn_end();
	expect(at && uni && ctl, TR "a UNI row beside a text that holds the UNI loads, its row in force (shown, the text runs); a row of "
	       "a class the text holds that is neither QoS nor the UNI (2 #0) stays refused, the class named");
}
OMCID_UTEST(t_persona_text_rows_uni_shown);

/*@ ======================================== A CLASS ENTRY GIVES A CLASS; A ROW GIVES AN INSTANCE (W1435 §1.1-1.4, part M32 (1))
 * synth_rows (its rows its whole statement) with its table document PLANTED: three classes omcid has NO layout of and no row states
 * — 65420, created by the OLT (a1 1 byte RWS, a2 2 RW, a3 4 R, a3's default 00000009), 65421, a PM class of its own (1 the interval
 * end time, 2 the threshold data id, 3 a counter), 65423, made by the ONU — and 65402 as shipped (made by the ONU, no row). Each is
 * REGISTERED from its class entry wherever the model's class entries are in force — the rows in force (by name), the provisional
 * rows held (by identity) and every row set aside — with no instance; the OLT's Create of 65420 is stored in the entry's layout
 * over its default, read back by a Get, changed by a Set, carried by the next upload, gone at its Delete; the PM class answers its
 * Create and its Get current data. UNCHANGED beside it: `replaces` (253: the model's layout while its row is in force, omcid's
 * while it is held or set aside), the class for the MIB alone (65404: registered for the MIB alone by name, nowhere with its rows
 * set aside), and a capability (441: a handler group's class — one layout, never the model's). The known answers are the planted
 * entries', written here by hand. Every check "persona instances entry: …" (test/cli_mutants.py IN) */
#define CE_LAST "{\"class\":65406,\"name\":\"SynthCompanion\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"Word\",\"size\":2,\"access\":\"R\"}]}"
#define CE_ADD \
	",{\"class\":65420,\"name\":\"PlantOltOwn\",\"actions\":424,\"attrs\":[{\"n\":1,\"name\":\"A1\",\"size\":1,\"access\":\"RWS\"}," \
	"{\"n\":2,\"name\":\"A2\",\"size\":2,\"access\":\"RW\"},{\"n\":3,\"name\":\"A3\",\"size\":4,\"access\":\"R\"}],\"creatable\":true," \
	"\"defaults\":[{\"n\":3,\"hex\":\"00000009\"}]}" \
	",{\"class\":65421,\"name\":\"PlantPm\",\"actions\":134218152,\"attrs\":[{\"n\":1,\"name\":\"End\",\"size\":1,\"access\":\"R\"}," \
	"{\"n\":2,\"name\":\"Thr\",\"size\":2,\"access\":\"RWS\"},{\"n\":3,\"name\":\"Cnt\",\"size\":4,\"access\":\"R\"}],\"creatable\":true," \
	"\"pm\":true}" \
	",{\"class\":65423,\"name\":\"PlantOnuOwn\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"B1\",\"size\":2,\"access\":\"R\"}]," \
	"\"defaults\":[{\"n\":1,\"hex\":\"0042\"}]}"
#define CE_KNOWN_FROM "65405,65406]}"
#define CE_KNOWN_TO "65405,65406,65420,65421,65423]}"
static char g_ce_tab[sizeof g_tab];

/* synth_rows' table document with the planted classes (the second planted document: a rows document may be planted beside it),
 * and `extra` (more planted entries, "" = none) after them */
static bool ce_tab_x(const char *extra);
static bool ce_tab(void) { return ce_tab_x(""); }
static bool ce_tab_x(const char *extra)
{
	static char orig[sizeof g_tab];
	long n = omcid_test_lib_read(NULL, SYN_TAB, orig, sizeof orig);
	char *at = n > 0 ? strstr(orig, CE_LAST) : NULL, *kn = n > 0 ? strstr(orig, CE_KNOWN_FROM) : NULL;
	if (!at || !kn || kn > at || (size_t)n + strlen(CE_ADD) + strlen(extra) + 64u >= sizeof g_ce_tab)
		return false;
	at += strlen(CE_LAST);
	snprintf(g_ce_tab, sizeof g_ce_tab, "%.*s%s%.*s%s%s%s", (int)(kn - orig), orig, CE_KNOWN_TO,
		 (int)(at - (kn + strlen(CE_KNOWN_FROM))), kn + strlen(CE_KNOWN_FROM), CE_ADD, extra, at);
	g_pl2_path = SYN_TAB;
	g_pl2_text = g_ce_tab;
	return true;
}
/* an OLT request with content on the build's MIB: its result (0xff = no answer), g_br its answer */
static u8 ce_req(u8 act, u16 cls, u16 inst, const u8 *c, u32 n)
{
	static u16 tci = 0x5900;
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, act, cls, inst, c, n, g_brsp, &g_br) == 0 &&
	       g_br.content_len ? g_br.content[0] : 0xff;
}
/* class cls is registered from the model's own entry (its layout is the entry's), with no instance */
static bool ce_given(struct mib *m, u16 cls)
{
	const struct me_class *k = mib_class_lookup(m, cls);
	const struct omcid_lib_class *lc = k ? omcid_persona_lib_of(k) : NULL;
	bool ok = k && omcid_class_nlayouts(cls) == 0u && lc && &lc->cls == k && !lc->unknown && k == omcid_persona_class(cls) &&
		  !mib_me_next(m, cls, NULL);
	if (!ok)
		SAY("  persona instances entry: class %u %s, from the model %d, instance %d\n", (unsigned)cls,
		    k ? "registered" : "NOT registered", lc && &lc->cls == k, k && mib_me_next(m, cls, NULL) ? 1 : 0);
	return ok;
}
static const struct ukv B_CE_REFUSE[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
					  { "gpon.u_t.policy", "unsupported=refuse" }, { NULL, NULL } };
static const struct ukv B_CE_SUCCESS[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
					   { "gpon.u_t.policy", "unsupported=success" }, { NULL, NULL } };

/* the OLT's life of an instance of 65420 under the build in force: Create #5 (a1 = 07) -> 0, its image the entry's layout over
 * its default (07 0000 00000009), a Get of 1-3 those bytes, a Set of a2 -> 0 and read back, the upload carrying it, a Delete -> 0
 * and the instance gone; and the PM class's Create #1 (its threshold id 0) and Get current data of attribute 3 -> 0 */
static bool ce_life(const char *how)
{
	static const u8 c1[1] = { 0x07 }, s2[4] = { 0x40, 0x00, 0xab, 0xcd }, pm[2] = { 0x00, 0x00 }, g3[2] = { 0x20, 0x00 };
	struct mib *m = omcid_test_cli_mib();
	u8 cr = ce_req(OMCI_ACT_CREATE, 65420, 5, c1, 1), g, s, d, pc, pg;
	bool img = bdata(m, 65420, 5, "07000000000009"), up, gone;
	g = breq(OMCI_ACT_GET, 65420, 5, 0xe000);
	img = img && g == OMCI_MR_OK && get_be16(g_br.content + 1) == 0xe000 &&
	      !memcmp(g_br.content + 3, "\x07\x00\x00\x00\x00\x00\x09", 7);
	s = ce_req(OMCI_ACT_SET, 65420, 5, s2, sizeof s2);
	img = img && s == OMCI_MR_OK && bdata(m, 65420, 5, "07abcd00000009");
	up = bup(m, 65420, 5) != NULL;
	d = ce_req(OMCI_ACT_DELETE, 65420, 5, NULL, 0);
	gone = d == OMCI_MR_OK && !mib_me_find(m, 65420, 5);
	pc = ce_req(OMCI_ACT_CREATE, 65421, 1, pm, sizeof pm);
	pg = pc == OMCI_MR_OK ? ce_req(OMCI_ACT_GET_CURRENT, 65421, 1, g3, sizeof g3) : 0xff;
	if (cr || !img || !up || !gone || pc || pg)
		SAY("  persona instances entry: %s: Create %u Get %u Set %u image %d upload %d Delete %u gone %d; PM Create %u Get current "
		    "data %u\n", how, cr, g, s, img, up, d, gone, pc, pg);
	return !cr && img && up && gone && !pc && !pg;
}

static void t_persona_class_entry(void)
{
	struct mib *m;
	const struct me_class *k;
	bool ok;
	/* (a capability is a handler group's class — one layout of the module's — so the clause never takes it) */
	expect(omcid_class_nlayouts(441) == 1u && omcid_class_is_capability(441) && omcid_class_nlayouts(65420) == 0u &&
	       omcid_class_nlayouts(65402) == 0u,
	       "persona instances entry: the capability 441 reads one layout of the module's (its group's class); 65420 and 65402 "
	       "none");
	/* (1) by name: the rows in force */
	syn_end();
	ok = ce_tab() && bld(B_NAMED, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	k = m ? mib_class_lookup(m, 253) : NULL;
	expect(m && ce_given(m, 65420) && ce_given(m, 65421) && ce_given(m, 65423) && ce_given(m, 65402) && k &&
	       omcid_persona_lib_of(k) && k->attrs[0].size == 2 && omcid_persona_mib_alone(65404) &&
	       (!mib_class_lookup(m, 441) || mib_class_lookup(m, 441) == omci_me_class_find(441)),
	       "persona instances entry: by name — 65420, 65421, 65423 and 65402 (no row states any) registered from their class "
	       "entries with no instance; 253 the model's (its row in force: replaces), 65404 for the MIB alone, 441 never the model's");
	expect(m && ce_life("by name"),
	       "persona instances entry: by name — the OLT's Create of 65420 stored in the entry's layout over its default, read back, "
	       "set, uploaded, deleted; the PM class's Create and Get current data answered 0");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* (2) by identity: the provisional rows HELD */
	ok = ce_tab() && bld(B_AUTO, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	k = m ? mib_class_lookup(m, 253) : NULL;
	expect(m && ce_given(m, 65420) && ce_given(m, 65421) && ce_given(m, 65423) && ce_given(m, 65402) && k &&
	       !omcid_persona_lib_of(k) && k->attrs[0].size == 30 && ce_life("rows held"),
	       "persona instances entry: by identity, the provisional rows held — the four classes still registered from their "
	       "entries (no instance), the Create of 65420 carried as by name; 253 omcid's (its row held)");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* (3) every row set aside */
	ok = ce_tab() && bld(B_OFF, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	k = m ? mib_class_lookup(m, 253) : NULL;
	expect(m && ce_given(m, 65420) && ce_given(m, 65421) && ce_given(m, 65423) && ce_given(m, 65402) && k &&
	       !omcid_persona_lib_of(k) && k->attrs[0].size == 30 && !mib_class_lookup(m, 65404) && ce_life("rows set aside"),
	       "persona instances entry: every row set aside — the four classes still registered from their entries (no instance), the "
	       "Create of 65420 carried as by name; 253 omcid's, 65404 registered nowhere");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
	/* (4) under `success` (the answer rule that answered such a Create 0 and kept nothing): the Create is stored, read back */
	ok = ce_tab() && bld(B_CE_SUCCESS, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	expect(m && omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS && ce_given(m, 65420) && ce_life("success"),
	       "persona instances entry: under `success` — 65420 registered, its Create stored in the entry's layout and read back "
	       "(not 0 with nothing kept)");
	if (ok)
		omcid_test_cli_env_end();
	bld_end();
}
OMCID_UTEST(t_persona_class_entry);

/*@ ============================ A MODEL'S ANSWER RULE NEVER REFUSES AN INSTANCE ITS OWN ROWS STATE (W1435 §2.3-2.5, part M32 (2))
 * synth_rows over the planted table document of t_persona_class_entry plus 65422 (made by the ONU, a1 1 byte R, default 05: a
 * class omcid lacks) — its compiled rows PLANTED with a row of 65422 #0 in its IDS ALONE (no line: the module holds no instance)
 * — under the owner's `unsupported=refuse` and `unsupported=success` (the model's own answer rule). An id a row in force gives that
 * the module does NOT hold is the default policy's: 65422 #0 (a class in its ids alone omcid lacks) and 83 #0x0501 (an id of a
 * kept class the module's build does not make) — a Get answered from the class's initial image with the mask asked, a Set kept
 * and read back. Another id is the model's rule: 65422 #1 and 262 #0x8011 — 5 under refuse, 0 with nothing under success. A HELD
 * instance's refused request stays the model's rule: the module's 83 #0x0101 (a row's id) refuses an administrative state 5 — 3
 * under refuse (nothing held), 0 under success. MEASURED FIRST (W1435 §2, "MEASURED FIRST BY THE PART"): a Get of 65422 #0 naming attribute 2, which the class LACKS,
 * answers as a HELD instance of a class of the model's answers an attribute its class lacks (65420 #7, created by the OLT, asked
 * attribute 5): the class's undefined-attribute rule under refuse, the success rule's cut under success — never 0 with mask 0
 * where the held one is refused. Every check "persona instances unheld: …" (test/cli_mutants.py IN) */
#define UH_ADD ",{\"class\":65422,\"name\":\"PlantOnuAlone\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"C1\",\"size\":1," \
	"\"access\":\"R\"}],\"defaults\":[{\"n\":1,\"hex\":\"05\"}]}"
#define UH_ROWS_FROM "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]}],\"not_created\":[53],\"not_decoded\":[48]}"
#define UH_ROWS_TO "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]},{\"class\":65422,\"evidence\":\"model\",\"ids\":[0]}]," \
	"\"not_created\":[53],\"not_decoded\":[48],\"ids_alone\":[65422]}"
/* a Get's answer by its shape: result, attribute mask, and (baseline) the optional / execution masks */
struct uh_get { u8 res; u16 am, opt, ex; u8 v0; };
static struct uh_get uh_get(u16 cls, u16 inst, u16 mask)
{
	struct uh_get g = { 0xff, 0, 0, 0, 0 };
	g.res = breq(OMCI_ACT_GET, cls, inst, mask);
	if (g_br.content_len >= 32) {
		g.am = get_be16(g_br.content + 1);
		g.v0 = g_br.content[3];
		g.opt = get_be16(g_br.content + 28);
		g.ex = get_be16(g_br.content + 30);
	}
	return g;
}
/* the same answer RULE for two Gets of one attribute each the class lacks (asked a, b): the result, and each mask naming the
 * attribute asked exactly where the other's does */
static bool uh_same(struct uh_get a, u16 ma, struct uh_get b, u16 mb)
{
	return a.res == b.res && (a.am == ma) == (b.am == mb) && !(a.am & ~ma) && !(b.am & ~mb) && (a.opt == ma) == (b.opt == mb) &&
	       !(a.opt & ~ma) && !(b.opt & ~mb) && (a.ex == ma) == (b.ex == mb) && !(a.ex & ~ma) && !(b.ex & ~mb);
}

static void uh_case(const struct ukv *uci, bool success)
{
	static const u8 c1[1] = { 0x07 }, s83[3] = { 0x80, 0x00, 0x00 }, s1[3] = { 0x80, 0x00, 0x05 }, s262[3] = { 0x40, 0x00, 0x01 };
	const char *w = success ? "success" : "refuse";
	struct mib *m;
	struct uh_get g0, g1, g8, gx, gu, gh;
	u8 s83r, s1r, s22, other;
	bool ok, rb;
	syn_end();
	ok = sl_plant("synth_rows", UH_ROWS_FROM, UH_ROWS_TO, NULL, NULL) && ce_tab_x(UH_ADD) && bld(uci, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	if (!m || omcid_persona_unsupported() != (success ? OMCID_UNSUP_SUCCESS : OMCID_UNSUP_REFUSE) ||
	    !omcid_persona_module_gives(65422) || !mib_class_lookup(m, 65422) || mib_me_find(m, 65422, 0)) {
		expect(0, "persona instances unheld: the planted build (65422 in its ids alone, registered, no instance)");
		bld_end();
		return;
	}
	g0 = uh_get(65422, 0, 0x8000);
	g1 = uh_get(65422, 1, 0x8000);
	g8 = uh_get(83, 0x0501, 0x8000);
	gx = uh_get(262, 0x8011, 0x8000);
	/* (MEASURED FIRST, read before any write is kept: an attribute the class lacks, of the unheld 65422 #0 and a held 65420 #7) */
	(void)ce_req(OMCI_ACT_CREATE, 65420, 7, c1, 1);
	gh = uh_get(65420, 7, 0x0800);
	gu = uh_get(65422, 0, 0x4000);
	s83r = ce_req(OMCI_ACT_SET, 83, 0x0501, s83, sizeof s83);
	rb = g8.v0 == 0x01 && uh_get(83, 0x0501, 0x8000).res == OMCI_MR_OK && g_br.content[3] == 0x00 && !mib_me_find(m, 83, 0x0501);
	s1r = mib_me_find(m, 83, 0x0101) ? ce_req(OMCI_ACT_SET, 83, 0x0101, s1, sizeof s1) : 0xff;
	other = success ? (u8)OMCI_MR_OK : (u8)OMCI_MR_UNKNOWN_ME_INST;
	expect(g0.res == OMCI_MR_OK && g0.am == 0x8000 && g0.v0 == 0x05 && g8.res == OMCI_MR_OK && g8.am == 0x8000 &&
	       s83r == OMCI_MR_OK && rb,
	       success ? "persona instances unheld: success — a Get of 65422 #0 (its ids alone, omcid lacks the class) and of 83 #0x0501 "
			 "(a kept class's id the build does not make) answered by the default policy: 0 with the mask asked, 65422's "
			 "default 05; a Set of 83 #0x0501 (its default 01 -> 00) kept and read back, nothing made"
		       : "persona instances unheld: refuse — a Get of 65422 #0 (its ids alone, omcid lacks the class) and of 83 #0x0501 "
			 "(a kept class's id the build does not make) answered by the default policy: 0 with the mask asked, 65422's "
			 "default 05; a Set of 83 #0x0501 (its default 01 -> 00) kept and read back, nothing made");
	expect(g1.res == other && gx.res == other && (!success || (g1.am == 0 && gx.am == 0)),
	       success ? "persona instances unheld: success — another id (65422 #1, 262 #0x8011) the model's rule: 0 with nothing"
		       : "persona instances unheld: refuse — another id (65422 #1, 262 #0x8011) the model's rule: 5");
	expect(s1r == (success ? (u8)OMCI_MR_OK : (u8)OMCI_MR_PARAM_ERR),
	       success ? "persona instances unheld: success — a HELD instance's refused Set (the module's 83 #0x0101, a row's id: its "
			 "administrative state 5, which its class refuses) the model's rule: 0"
		       : "persona instances unheld: refuse — a HELD instance's refused Set (the module's 83 #0x0101, a row's id: its "
			 "administrative state 5, which its class refuses) the model's rule: the class's 3, nothing held");
	s22 = ce_req(OMCI_ACT_SET, 262, 0x8010, s262, sizeof s262);
	expect(s22 == (success ? (u8)OMCI_MR_OK : (u8)OMCI_MR_ATTR_FAILED) && !omcid_accept_kind(262, 0x8010, NULL),
	       success ? "persona instances unheld: success — a Set of 262 #0x8010's read-only attribute 2 (an id of a kept class the "
			 "build does not make) refused by the class as a held instance's is, then the model's rule: 0, nothing kept"
		       : "persona instances unheld: refuse — a Set of 262 #0x8010's read-only attribute 2 (an id of a kept class the "
			 "build does not make): the class's 9, as a held instance's, nothing kept");
	if (!uh_same(gu, 0x4000, gh, 0x0800))
		SAY("  persona instances unheld: %s: MEASURED — Get 65422 #0 attr 2 (the class lacks it): result %u mask %04x opt %04x exec %04x; "
		    "held 65420 #7 attr 5: result %u mask %04x opt %04x exec %04x\n", w, gu.res, gu.am, gu.opt, gu.ex, gh.res, gh.am, gh.opt,
		    gh.ex);
	expect(mib_me_find(m, 65420, 7) && uh_same(gu, 0x4000, gh, 0x0800) && !(gh.res && !gu.res),
	       success ? "persona instances unheld: success — a Get of 65422 #0 naming an attribute its class lacks answered as a HELD "
			 "instance's (65420 #7, attribute 5): the same result and masks"
		       : "persona instances unheld: refuse — a Get of 65422 #0 naming an attribute its class lacks answered as a HELD "
			 "instance's (65420 #7, attribute 5): the class's undefined-attribute rule, never 0 with mask 0");
	if (g0.res || g8.res || s83r || !rb || g1.res != other || gx.res != other || s1r != (success ? 0u : 3u) || s22 != (success ? 0u : 9u))
		SAY("  persona instances unheld: %s: Get 65422 #0 %u (%04x %02x), #1 %u; 83 #0x0501 %u, Set %u read back %d; 262 #0x8011 %u; "
		    "Set 83 #0x0101 %u, 65422 #0 %u\n", w, g0.res, g0.am, g0.v0, g1.res, g8.res, s83r, rb, gx.res, s1r, s22);
	omcid_test_cli_env_end();
	bld_end();
}

static void t_persona_inst_unheld(void)
{
	uh_case(B_CE_REFUSE, false);
	uh_case(B_CE_SUCCESS, true);
}
OMCID_UTEST(t_persona_inst_unheld);

/*@ ============================================== A ROW'S UPLOAD STATEMENT FOLLOWS ITS ID (W1435 §3.2, part M32 (3); the ruling)
 * synth_rows by name on the module's VEIP template, its compiled rows PLANTED with four list rows of classes in their IDS ALONE (the
 * template's lines give the bytes): 263 #0x8001 `not_uploaded` in mode b (`not_uploaded_in`), 65530 #0 `not_uploaded` in every mode,
 * 131 #0 with no statement, and 329 #0x0101 (the VEIP the module runs: ENGINE-OWNED) `not_uploaded`. Mode b in force (no OLT
 * kept: the last mode) — 263 #0x8001 and 65530 #0 laid hidden (the bit, out of the upload, still in the MIB and given by the closure);
 * mode a (an identified OLT kept, not ALCL) — 263 #0x8001 shown and uploaded, 65530 #0 hidden; in both 131 #0 as the template lays it (shown) and
 * 329 #0x0101 untouched (shown: the engine's instance, uploaded by the module's class rule). The known answers are the planted rows'
 * statements, written here by hand. Every check "persona instances upload: …" (test/cli_mutants.py IN) */
#define UP_FROM "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]}],\"not_created\":[53],\"not_decoded\":[48]}"
#define UP_TO "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]},{\"class\":263,\"evidence\":\"model\",\"ids\":[32769]," \
	"\"not_uploaded\":true,\"not_uploaded_in\":[\"b\"]},{\"class\":65530,\"evidence\":\"model\",\"ids\":[0],\"not_uploaded\":true}," \
	"{\"class\":131,\"evidence\":\"model\",\"ids\":[0]},{\"class\":329,\"evidence\":\"model\",\"ids\":[257],\"not_uploaded\":true}]," \
	"\"not_created\":[53],\"not_decoded\":[48],\"ids_alone\":[131,263,329,65530]}"
/* (cls, inst) is in the MIB, hidden exactly when `hidden`, uploaded exactly when shown, given by the closure */
static bool up_is(struct mib *m, u16 cls, u16 inst, bool hidden, const char *how)
{
	const struct me *x = m ? mib_me_find(m, cls, inst) : NULL;
	bool ok = x && !!(x->flags & OMCI_ME_F_NO_UPLOAD) == hidden && !bup(m, cls, inst) == hidden &&
		  !omcid_persona_instances_closed(m, cls, inst);
	if (!ok)
		SAY("  persona instances upload: %s: %u #0x%04x %s, flags 0x%x, uploaded %d (want hidden %d)\n", how, (unsigned)cls,
		    (unsigned)inst, x ? "made" : "absent", x ? (unsigned)x->flags : 0u, m && bup(m, cls, inst) ? 1 : 0, hidden);
	return ok;
}
static void t_persona_inst_upload(void)
{
	struct mib *m;
	syn_end();
	if (!sl_plant("synth_rows", UP_FROM, UP_TO, NULL, NULL) || !bld(B_NAMED, false) || !omcid_persona_get()) {
		expect(0, "persona instances upload: the planted build (four list rows in their ids alone)");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	expect(omcid_mode_of(omcid_persona_get()) == 1 && omcid_persona_module_gives(263) && omcid_persona_module_gives(65530) &&
	       up_is(m, 263, 0x8001, true, "mode b") && up_is(m, 65530, 0, true, "mode b"),
	       "persona instances upload: mode b in force — 263 #0x8001 (its row withholds it in b) and 65530 #0 (in every mode) laid at the "
	       "rows' ids HIDDEN: out of the upload, in the MIB, given by the closure");
	expect(up_is(m, 131, 0, false, "mode b") && up_is(m, 329, 0x0101, false, "mode b"),
	       "persona instances upload: mode b — 131 #0 (its row states no upload) as the template lays it, and the engine-owned "
	       "329 #0x0101 untouched though its row says not uploaded: both shown");
	/* mode a: an OLT kept (identified, not ALCL) and the MIB built again */
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	omcid_test_olt_row(m, "HWTC", NULL);
	omcid_olt_set(m);
	(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	expect(omcid_mode_of(omcid_persona_get()) == 0 && up_is(m, 263, 0x8001, false, "mode a") && up_is(m, 65530, 0, true, "mode a") &&
	       up_is(m, 131, 0, false, "mode a") && up_is(m, 329, 0x0101, false, "mode a"),
	       "persona instances upload: mode a (an identified OLT kept) — 263 #0x8001 SHOWN and uploaded (its row withholds it in b alone), 65530 #0 "
	       "hidden, 131 #0 and 329 #0x0101 shown");
	bld_end();
}
OMCID_UTEST(t_persona_inst_upload);

/*@ ============ AN INSTANCE A MODEL'S ROWS STATE THAT THE MODULE DOES NOT HOLD ANSWERS EVERY REQUEST AS A HELD INSTANCE OF ITS
 * CLASS DOES (W1435 §2.3; part M33: D1 the store's layout and image, D2 the requests the store does not serve, D4 a table's rows,
 * N1 the ledger) — synth_rows with its compiled rows PLANTED (83 #0x0101 / #0x0501 as shipped; in their IDS ALONE 350 #0, 65426
 * #0 / #1, 65427 #0, 65429 #0, 65430 #0) and its table document PLANTED with six classes omcid has no layout of: 350 (the Huawei
 * vendor entity's shape, W942: attribute 1 RW, 7 R default 03), 65426 (a1 RW default 05, a2 R 2 bytes default 0a0b, a3 a RW table
 * of 4-byte rows, a4 RW held `unsupported`; its word Set, Get, Get next), 65427 (created by the OLT: a1 RWS, a2 RW), 65428 (created
 * by the OLT, a2 a RW table — no row states it), 65429 (a1 R only: no Set), 65430 (a1 RW, its word Get alone). Under
 * `unsupported=refuse` and `=success` (the model's own answer rule). THE HELD PARTNER: 65426 #1 made by the module (its class's
 * initial image laid, as the store's), 83 #0x0101 the build's. The known answers are the planted entries', written here by hand.
 * Every check "persona instances held: …" (test/cli_mutants.py IN) */
#define HD_ADD ",{\"class\":350,\"name\":\"PlantVendorAlone\",\"actions\":384,\"attrs\":[{\"n\":1,\"name\":\"V1\",\"size\":1," \
	"\"access\":\"RW\"},{\"n\":7,\"name\":\"V7\",\"size\":1,\"access\":\"R\"}],\"defaults\":[{\"n\":7,\"hex\":\"03\"}]}" \
	",{\"class\":65426,\"name\":\"PlantHeldAlone\",\"actions\":33554816,\"attrs\":[{\"n\":1,\"name\":\"H1\",\"size\":1,\"access\":\"RW\"}," \
	"{\"n\":2,\"name\":\"H2\",\"size\":2,\"access\":\"R\"},{\"n\":3,\"name\":\"H3\",\"size\":4,\"access\":\"RW\",\"table\":true}," \
	"{\"n\":4,\"name\":\"H4\",\"size\":1,\"access\":\"RW\"}],\"unsupported\":[4],\"defaults\":[{\"n\":1,\"hex\":\"05\"},{\"n\":2,\"hex\":\"0a0b\"}]}" \
	",{\"class\":65427,\"name\":\"PlantOltAlone\",\"actions\":424,\"attrs\":[{\"n\":1,\"name\":\"O1\",\"size\":1,\"access\":\"RWS\"}," \
	"{\"n\":2,\"name\":\"O2\",\"size\":1,\"access\":\"RW\"}],\"creatable\":true}" \
	",{\"class\":65428,\"name\":\"PlantOltTable\",\"actions\":33554856,\"attrs\":[{\"n\":1,\"name\":\"T1\",\"size\":1,\"access\":\"RWS\"}," \
	"{\"n\":2,\"name\":\"T2\",\"size\":4,\"access\":\"RW\",\"table\":true}],\"creatable\":true}" \
	",{\"class\":65429,\"name\":\"PlantReadOnly\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"R1\",\"size\":1,\"access\":\"R\"}]}" \
	",{\"class\":65430,\"name\":\"PlantWordGet\",\"actions\":256,\"attrs\":[{\"n\":1,\"name\":\"W1\",\"size\":1,\"access\":\"RW\"}]}"
#define HD_ROWS_TO "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]},{\"class\":350,\"evidence\":\"model\",\"ids\":[0]}," \
	"{\"class\":65426,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":65427,\"evidence\":\"model\",\"ids\":[0]}," \
	"{\"class\":65429,\"evidence\":\"model\",\"ids\":[0]},{\"class\":65430,\"evidence\":\"model\",\"ids\":[0]}]," \
	"\"not_created\":[53],\"not_decoded\":[48],\"ids_alone\":[350,65426,65427,65429,65430]}"
/*@ (W1440 S1: the held partner is the store's — a value-unknown row of an AUTOMATIC model is not presented (omcid_present.c D7),
 * so these cases run on the automatic synth_rows: T_AUTO) */
static const struct ukv B_HD_REFUSE[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
					  { "gpon.u_t.policy", "unsupported=refuse" }, T_AUTO, { NULL, NULL } };
static const struct ukv B_HD_SUCCESS[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
					   { "gpon.u_t.policy", "unsupported=success" }, T_AUTO, { NULL, NULL } };
static const struct ukv B_HD_POL[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
				       { "gpon.u_t.policy", "unsupported=refuse absent_action=2" }, { NULL, NULL } };
/* one answer: its content (the TCI apart) and the MIB data sync's step it made */
struct hd_ans { u8 res; u32 n; u8 c[48]; int step; };
static struct hd_ans hd_req(u8 act, u16 cls, u16 inst, const u8 *c, u32 n)
{
	struct hd_ans a;
	u8 s0 = mib_data_sync_get(omcid_test_cli_mib());
	memset(&a, 0, sizeof a);
	a.res = ce_req(act, cls, inst, c, n);
	a.n = g_br.content_len < sizeof a.c ? g_br.content_len : (u32)sizeof a.c;
	memcpy(a.c, g_br.content, a.n);
	a.step = (int)mib_data_sync_get(omcid_test_cli_mib()) - (int)s0;
	return a;
}
static bool hd_same(const struct hd_ans *a, const struct hd_ans *b, const char *what, const char *w)
{
	bool ok = a->res == b->res && a->n == b->n && !memcmp(a->c, b->c, a->n) && a->step == b->step;
	if (!ok)
		SAY("  persona instances held: %s: %s: unheld %02x %02x%02x %02x%02x %02x%02x (step %d) / held %02x %02x%02x %02x%02x "
		    "%02x%02x (step %d)\n", w, what, a->c[0], a->c[1], a->c[2], a->c[3], a->c[4], a->c[5], a->c[6], a->step, b->c[0],
		    b->c[1], b->c[2], b->c[3], b->c[4], b->c[5], b->c[6], b->step);
	return ok;
}
/* the requests of one case, on (cls, inst): every kind the rule names */
#define HD_N 21
static void hd_run(u16 cls, u16 inst, struct hd_ans *o)
{
	static const u8 g12[2] = { 0xc0, 0x00 }, s1[3] = { 0x80, 0x00, 0x11 }, s2[4] = { 0x40, 0x00, 0x12, 0x34 },
			s4[3] = { 0x10, 0x00, 0x01 }, s9[3] = { 0x00, 0x80, 0x01 }, g4[2] = { 0x10, 0x00 }, g9[2] = { 0x00, 0x80 },
			c1[1] = { 0x01 }, t1[1] = { 0x07 }, gc[2] = { 0x80, 0x00 }, g3[2] = { 0x20, 0x00 }, gn[4] = { 0x20, 0x00, 0x00, 0x00 },
			st[6] = { 0x20, 0x00, 0xaa, 0xbb, 0xcc, 0xdd };
	u32 k = 0;
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g12, 2);           /* 0 Get before any write */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, s1, 3);            /* 1 Set of a1 (RW) */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g12, 2);           /* 2 Get after it */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, s2, 4);            /* 3 Set of a2 (read-only) */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, s4, 3);            /* 4 Set of a4 (held unsupported) */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, s9, 3);            /* 5 Set of attribute 9 (the class lacks it) */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g4, 2);            /* 6 Get of a4 */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g9, 2);            /* 7 Get of attribute 9 */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g12, 2);           /* 8 Get after the refused Sets */
	o[k++] = hd_req(OMCI_ACT_CREATE, cls, inst, c1, 1);         /* 9 Create */
	o[k++] = hd_req(OMCI_ACT_TEST, cls, inst, t1, 1);           /* 10 Test */
	o[k++] = hd_req(OMCI_ACT_GET_CURRENT, cls, inst, gc, 2);    /* 11 Get current data */
	o[k++] = hd_req(OMCI_ACT_DELETE, cls, inst, NULL, 0);       /* 12 Delete (the class is not created by the OLT) */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g12, 2);           /* 13 Get after it */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, st, 6);            /* 14 a table row (Set of a3) */
	o[k++] = hd_req(OMCI_ACT_SET, cls, inst, st, 6);            /* 15 the same row again */
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g3, 2);            /* 16 Get of a3: its size */
	o[k++] = hd_req(OMCI_ACT_GET_NEXT, cls, inst, gn, 4);       /* 17 Get next 0: the row */
	for (u8 i = 0; i < 16; i++) {                              /* 16 more rows: the 17th answered, not kept */
		u8 r[6] = { 0x20, 0x00, 0x10, 0x20, 0x30, (u8)(0x40 + i) };
		(void)hd_req(OMCI_ACT_SET, cls, inst, r, 6);
	}
	o[k++] = hd_req(OMCI_ACT_GET, cls, inst, g3, 2);            /* 18 Get of a3: 16 rows */
	o[k++] = hd_req(OMCI_ACT_SET_TABLE, cls, inst, st, 6);      /* 19 Set table (the class takes none) */
	o[k++] = hd_req(OMCI_ACT_GET_NEXT, cls, inst, gc, 2);       /* 20 Get next of a1 (no table) */
}

static void hd_case(const struct ukv *uci, bool success)
{
	static const u8 g7[2] = { 0x02, 0x00 }, g1[2] = { 0x80, 0x00 }, s350[3] = { 0x80, 0x00, 0x2a }, c27[2] = { 0x01, 0x02 },
			s29[3] = { 0x80, 0x00, 0x09 }, s30[3] = { 0x80, 0x00, 0x09 }, g83[2] = { 0x80, 0x00 }, t1[1] = { 0x07 },
			gn83[4] = { 0x80, 0x00, 0x00, 0x00 };
	const char *w = success ? "success" : "refuse";
	struct hd_ans un[HD_N], he[HD_N], a, b;
	struct mib *m;
	struct me *x;
	int err = 0;
	bool ok, same = true, kept = false;
	syn_end();
	omcid_asked_reset();
	ok = sl_plant("synth_rows", UH_ROWS_FROM, HD_ROWS_TO, NULL, NULL) && ce_tab_x(HD_ADD) && bld(uci, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	if (!m || omcid_persona_unsupported() != (success ? OMCID_UNSUP_SUCCESS : OMCID_UNSUP_REFUSE) || !mib_class_lookup(m, 350) ||
	    !mib_class_lookup(m, 65426) || mib_me_find(m, 65426, 0) || !omcid_persona_row_unheld(m, 65426, 0)) {
		expect(0, "persona instances held: the planted build (the six classes registered, their row-stated ids not held)");
		bld_end();
		return;
	}
	/*@ (A) THE W942 SHAPE (D1): Get -> Set -> Get of the vendor entity's read-only attribute 7 — its value and its mask, never 0
	 * with mask 0 */
	a = hd_req(OMCI_ACT_GET, 350, 0, g7, 2);
	omcid_asked_reset();
	b = hd_req(OMCI_ACT_SET, 350, 0, s350, 3);
	/* (F) N1: the ledger — the first write the store KEPT (no entry before it) reads `kept` under both rules, never as_oem */
	for (u32 i = 0; omcid_asked_row_at(i); i++) {
		const struct omcid_asked_row *r = omcid_asked_row_at(i);
		if (r->cls == 350 && r->action == OMCI_ACT_SET)
			kept = r->kind == OMCID_ASK_KEPT && omcid_accept_kind(350, 0, NULL) == 2;
	}
	ok = a.res == 0 && get_be16(a.c + 1) == 0x0200 && a.c[3] == 0x03 && b.res == 0;
	a = hd_req(OMCI_ACT_GET, 350, 0, g7, 2);
	ok = ok && a.res == 0 && get_be16(a.c + 1) == 0x0200 && a.c[3] == 0x03;
	a = hd_req(OMCI_ACT_GET, 350, 0, g1, 2);
	ok = ok && a.res == 0 && get_be16(a.c + 1) == 0x8000 && a.c[3] == 0x2a;
	expect(ok, success ? "persona instances held: success — THE W942 SHAPE: Get / Set / Get of 350 #0 (its ids alone, omcid lacks the "
			     "class): attribute 7 reads 03 with its mask before the OLT's Set of attribute 1 and after it, attribute 1 "
			     "reads the value set — never 0 with mask 0"
			   : "persona instances held: refuse — THE W942 SHAPE: Get / Set / Get of 350 #0 (its ids alone, omcid lacks the "
			     "class): attribute 7 reads 03 with its mask before the OLT's Set of attribute 1 and after it, attribute 1 "
			     "reads the value set — never 0 with mask 0");
	/* (B) the held partner: 65426 #1 made by the module, its class's initial image laid (as the store's own) */
	x = mib_me_create_ex(omcid_test_cli_ctx(), m, 65426, 1, OMCID_MECREATE_ACTIVE, NULL, &err);
	if (x)
		(void)omcid_persona_image_of(omcid_persona_class_fact(65426), x->cls, 65426, 1, 0, x->data);
	hd_run(65426, 0, un);
	hd_run(65426, 1, he);
	for (u32 i = 0; i < HD_N; i++) {
		char what[32];
		snprintf(what, sizeof what, "request %u", (unsigned)i);
		same = hd_same(&un[i], &he[i], what, w) && same;
	}
	expect(x && same, success ? "persona instances held: success — 65426 #0 (a row's id the module does not hold) answers every request "
				    "as the held 65426 #1 does, byte for byte with the data-sync step: Get before / after a Set, a Set of a "
				    "read-only / held-unsupported / absent attribute, their Gets, Create, Test, Get current data, Delete, a "
				    "table row Set -> Get -> Get next, the 17th row, Set table, Get next of no table"
				  : "persona instances held: refuse — 65426 #0 (a row's id the module does not hold) answers every request "
				    "as the held 65426 #1 does, byte for byte with the data-sync step: Get before / after a Set, a Set of a "
				    "read-only / held-unsupported / absent attribute, their Gets, Create, Test, Get current data, Delete, a "
				    "table row Set -> Get -> Get next, the 17th row, Set table, Get next of no table");
	/* ... and the measured values (the known answers, by hand): a Get after the Set reads the default of what was not written;
	 * the table holds one row once, then 16 */
	expect(un[0].res == 0 && get_be16(un[0].c + 1) == 0xc000 && un[0].c[3] == 0x05 && un[0].c[4] == 0x0a && un[0].c[5] == 0x0b &&
	       un[2].res == 0 && un[2].c[3] == 0x11 && un[2].c[4] == 0x0a && un[2].c[5] == 0x0b && un[9].res == (success ? 0 : 7) &&
	       un[12].res == (success ? 0 : 2) && un[10].res == (success ? 2 : 2) && un[13].res == 0 && un[16].res == 0 &&
	       get_be32(un[16].c + 3) == 4u && un[17].res == 0 && !memcmp(un[17].c + 3, "\xaa\xbb\xcc\xdd", 4) &&
	       get_be32(un[18].c + 3) == 64u && omcid_accept_kind(65426, 0, NULL) == 2,
	       success ? "persona instances held: success — the values: a1 05 / a2 0a0b before, 11 / 0a0b after the Set; the Create and "
			 "the Delete 0 as a held instance's; the table 4 bytes after one row sent twice, 64 after 17 (16 kept); the "
			 "entry the store's, configured, never created"
		       : "persona instances held: refuse — the values: a1 05 / a2 0a0b before, 11 / 0a0b after the Set; the Create 7, "
			 "the Delete 2, the Test 2; the table 4 bytes after one row sent twice, 64 after 17 (16 kept); the entry the "
			 "store's, configured, never created");
	/* (C) a kept class's id the build does not make (83 #0x0501) against the build's 83 #0x0101: the requests the store does
	 * not serve answer the same */
	{
		struct hd_ans u[4], h[4];
		bool s83 = true;
		const struct { u8 act; const u8 *c; u32 n; } R[4] = { { OMCI_ACT_CREATE, NULL, 0 }, { OMCI_ACT_TEST, t1, 1 },
								     { OMCI_ACT_GET_NEXT, gn83, 4 }, { OMCI_ACT_DELETE, NULL, 0 } };
		for (u32 i = 0; i < 4; i++) {
			u[i] = hd_req(R[i].act, 83, 0x0501, R[i].c, R[i].n);
			h[i] = hd_req(R[i].act, 83, 0x0101, R[i].c, R[i].n);
			s83 = hd_same(&u[i], &h[i], i == 0 ? "83 Create" : i == 1 ? "83 Test" : i == 2 ? "83 Get next" : "83 Delete", w) && s83;
		}
		a = hd_req(OMCI_ACT_GET, 83, 0x0501, g83, 2);
		expect(s83 && u[0].res == (success ? 0 : 7) && omcid_accept_kind(83, 0x0501, NULL) == 0 && a.res == 0 &&
		       get_be16(a.c + 1) == 0x8000 && !mib_me_find(m, 83, 0x0501),
		       success ? "persona instances held: success — 83 #0x0501 (a kept class's id the build does not make): Create, Test, Get "
				 "next, Delete answered as the build's 83 #0x0101 (the success rule over the class's own), nothing stored; "
				 "a Get after them reads it present"
			       : "persona instances held: refuse — 83 #0x0501 (a kept class's id the build does not make): Create 7, Test, "
				 "Get next, Delete answered as the build's 83 #0x0101 (the class's own), nothing stored; a Get after them "
				 "reads it present");
	}
	/* (D) a class the OLT creates, at a row's id the module does not hold (65427 #0): the Create 7 (nothing stored, no step); the
	 * Delete — its handler would remove an instance the module does not have — not carried out: 1, the success rule's 0 */
	a = hd_req(OMCI_ACT_CREATE, 65427, 0, c27, 2);
	b = hd_req(OMCI_ACT_DELETE, 65427, 0, NULL, 0);
	expect(a.res == (success ? 0 : 7) && a.step == (success ? 1 : 0) && b.res == (success ? 0 : 1) &&
	       !omcid_accept_kind(65427, 0, NULL) && !mib_me_find(m, 65427, 0) && hd_req(OMCI_ACT_GET, 65427, 0, g1, 2).res == 0,
	       success ? "persona instances held: success — 65427 #0 (created by the OLT, a row's id): Create 0 with one data-sync step "
			 "(as a held one's 7 under the rule), Delete 0, nothing stored, nothing made; a Get reads it present"
		       : "persona instances held: refuse — 65427 #0 (created by the OLT, a row's id): Create 7 with no data-sync step, "
			 "Delete 1 (not carried out), nothing stored, nothing made; a Get reads it present");
	/* (E) a class with no Set (65429: its one attribute read-only): a Set answered as a held instance's, 2, nothing kept */
	a = hd_req(OMCI_ACT_SET, 65429, 0, s29, 3);
	expect(a.res == (success ? 0 : 2) && !omcid_accept_kind(65429, 0, NULL),
	       success ? "persona instances held: success — a Set of 65429 #0 (its class takes no Set): 0 by the rule, nothing kept"
		       : "persona instances held: refuse — a Set of 65429 #0 (its class takes no Set): 2, nothing kept");
	(void)s30;
	expect(kept, success ? "persona instances held: success — the ledger records the OLT's first Set of 350 #0, which the store "
			       "kept, as kept (the owner is never told \"nothing kept\" of a value read back)"
			     : "persona instances held: refuse — the ledger records the OLT's first Set of 350 #0, which the store kept, "
			       "as kept");
	omcid_test_cli_env_end();
	bld_end();
}

/*@ (G) D4: a table of a class the OLT CREATES (65428, no row states it): its rows kept in the store's discipline by the instance the
 * module holds, read back, gone with the instance — under the default policy (by name), `refuse` and `success` */
static void hd_table(const struct ukv *uci, const char *w)
{
	static const u8 c5[1] = { 0x01 }, r1[6] = { 0x40, 0x00, 0x01, 0x02, 0x03, 0x04 }, r2[6] = { 0x40, 0x00, 0x05, 0x06, 0x07, 0x08 },
			g2[2] = { 0x40, 0x00 }, gn[4] = { 0x40, 0x00, 0x00, 0x00 };
	struct hd_ans a[8];
	struct mib *m;
	bool ok;
	syn_end();
	ok = ce_tab_x(HD_ADD) && bld(uci, false);
	m = ok ? omcid_test_cli_mib() : NULL;
	if (!m || !mib_class_lookup(m, 65428)) {
		expect(0, "persona instances held: the planted build (65428 registered)");
		bld_end();
		return;
	}
	a[0] = hd_req(OMCI_ACT_CREATE, 65428, 5, c5, 1);
	a[1] = hd_req(OMCI_ACT_SET, 65428, 5, r1, 6);
	a[2] = hd_req(OMCI_ACT_SET, 65428, 5, r2, 6);
	a[3] = hd_req(OMCI_ACT_SET, 65428, 5, r1, 6);
	a[4] = hd_req(OMCI_ACT_GET, 65428, 5, g2, 2);
	a[5] = hd_req(OMCI_ACT_GET_NEXT, 65428, 5, gn, 4);
	a[6] = hd_req(OMCI_ACT_DELETE, 65428, 5, NULL, 0);
	(void)hd_req(OMCI_ACT_CREATE, 65428, 5, c5, 1);
	a[7] = hd_req(OMCI_ACT_GET, 65428, 5, g2, 2);
	ok = !a[0].res && !a[1].res && !a[2].res && !a[3].res && !a[4].res && get_be32(a[4].c + 3) == 8u && !a[5].res &&
	     !memcmp(a[5].c + 3, "\x01\x02\x03\x04\x05\x06\x07\x08", 8) && !a[6].res && !a[7].res && get_be32(a[7].c + 3) == 0u &&
	     mib_me_find(m, 65428, 5);
	if (!ok)
		SAY("  persona instances held: %s: 65428: Create %u Set %u %u %u Get %u size %u Get next %u Delete %u Get %u size %u\n", w,
		    a[0].res, a[1].res, a[2].res, a[3].res, a[4].res, (unsigned)get_be32(a[4].c + 3), a[5].res, a[6].res, a[7].res,
		    (unsigned)get_be32(a[7].c + 3));
	expect(ok, "persona instances held: a table of a class of the model's own the OLT created (65428 #5): two rows kept in arrival "
		   "order, the first sent again kept once (8 bytes), read back by Get next; deleted and created again, the table is "
		   "empty — by name, under refuse, under success");
	omcid_test_cli_env_end();
	bld_end();
	(void)w;
}

/* (H) absent_action=2 (a Set a class's word lacks, of an instance found, answered 2): a row's id the module does not hold is FOUND
 * (65430 #0: its word Get alone, its attribute writable) — 2, nothing kept */
static void hd_word(void)
{
	static const u8 s30[3] = { 0x80, 0x00, 0x09 };
	struct mib *m;
	u8 r;
	syn_end();
	if (!(sl_plant("synth_rows", UH_ROWS_FROM, HD_ROWS_TO, NULL, NULL) && ce_tab_x(HD_ADD) && bld(B_HD_POL, false))) {
		expect(0, "persona instances held: the planted build under absent_action=2");
		bld_end();
		return;
	}
	m = omcid_test_cli_mib();
	r = ce_req(OMCI_ACT_SET, 65430, 0, s30, 3);
	expect(omcid_persona_row_unheld(m, 65430, 0) && r == OMCI_MR_NOT_SUPPORTED && !omcid_accept_kind(65430, 0, NULL),
	       "persona instances held: absent_action=2 — a Set of 65430 #0 (a row's id, its class's word lacks Set) answered 2 as "
	       "for a held instance, nothing kept");
	omcid_test_cli_env_end();
	bld_end();
}

static void t_persona_inst_held(void)
{
	hd_case(B_HD_REFUSE, false);
	hd_case(B_HD_SUCCESS, true);
	hd_table(B_NAMED, "by name");
	hd_table(B_CE_REFUSE, "refuse");
	hd_table(B_CE_SUCCESS, "success");
	hd_word();
}
OMCID_UTEST(t_persona_inst_held);

/*@ ================================================== THE MIB's CLASS TABLE HOLDS EVERY MODEL THE LOADER ADMITS (part M33, D3)
 * The module's own classes (every handler group's, its capabilities included, and stock2's model's — by number) within
 * OMCID_MODULE_CLASSES_MAX; every shipped device by name registers with no class lost; synth_rows' table document PLANTED up to the
 * loader's bound (OMCID_LIB_TABLE_CLASSES_MAX entries: 512, each a class omcid has no layout of past the shipped ones) — every
 * class registered, none of the module's lost, ANI-G among them. Every check "persona classes bound: …" (test/cli_mutants.py IN) */
static char g_mb_tab[160000];
static bool mb_tab_to(u32 total)
{
	static char orig[sizeof g_tab];
	static char extra[150000];
	long n = omcid_test_lib_read(NULL, SYN_TAB, orig, sizeof orig);
	char *at = n > 0 ? strstr(orig, CE_LAST) : NULL;
	u32 have = 0, off = 0;
	for (const char *p = orig; n > 0 && (p = strstr(p, "{\"class\":")) != NULL; p++)
		have++;
	if (!at || have > total)
		return false;
	at += strlen(CE_LAST);
	for (u32 i = 0; i < total - have && off + 160 < sizeof extra; i++)
		off += (u32)snprintf(extra + off, sizeof extra - off, ",{\"class\":%u,\"name\":\"B%u\",\"actions\":256,\"attrs\":[{\"n\":1,"
				     "\"name\":\"A\",\"size\":1,\"access\":\"R\"}]}", 64000u + i, i);
	snprintf(g_mb_tab, sizeof g_mb_tab, "%.*s%s%s", (int)(at - orig), orig, extra, at);
	g_pl2_path = SYN_TAB;
	g_pl2_text = g_mb_tab;
	return true;
}
/* the module's own classes, by number: every group's (gated or not) and the model's */
static u32 mb_own(u16 *ids, u32 cap)
{
	u32 n = 0;
	for (u32 g = 0; g < omcid_group_count(); g++)
		for (u32 i = 0; i < omcid_group_at(g)->nclasses; i++) {
			u16 id = omcid_group_at(g)->classes[i]->class_id;
			bool dup = false;
			for (u32 k = 0; k < n; k++)
				dup = dup || ids[k] == id;
			if (!dup && n < cap)
				ids[n++] = id;
		}
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		bool dup = false;
		for (u32 k = 0; k < n; k++)
			dup = dup || ids[k] == omcid_model_classes[i].class_id;
		if (!dup && n < cap)
			ids[n++] = omcid_model_classes[i].class_id;
	}
	return n;
}
/* (part M34) the kept OLT record that puts mode k of w's modes in force (omcid_olt.c omcid_mode_for: the first mode whose `when`
 * holds on the record, the last unconditional): the identification mode k's own atoms describe (its vendor or another named one,
 * its version's lowest bytes), else none held — into line (the kept file's form: 36 hex digits, a space, the event; *kept NULL =
 * no record). false = neither puts mode k in force */
static bool cb_kept(const struct omcid_persona *w, u8 k, char *line, u32 cap, const char **kept)
{
	const struct omcid_mode *md = &w->modes[k];
	struct omcid_olt_id id;
	strbuf sb;
	memset(&id, 0, sizeof id);
	*kept = NULL;
	id.known = md->ident != 2u;
	memcpy(id.vendor, md->vendor_op == 1u ? (const char *)md->vendor : "ZZZZ", 4);
	if (md->ver.vlen && md->ver.voff + md->ver.vlen <= sizeof id.version)
		memcpy(id.version + md->ver.voff, md->ver.vmin, md->ver.vlen);
	if (id.known && omcid_mode_for(w, &id) == (int)k) {
		sb_init(&sb, line, cap);
		for (u32 i = 0; i < 18u; i++)
			sb_printf(&sb, "%02x", i < 4u ? id.vendor[i] : id.version[i - 4u]);
		sb_puts(&sb, " olt_g");
		*kept = line;
		return sb_ok(&sb);
	}
	memset(&id, 0, sizeof id);
	return omcid_mode_for(w, &id) == (int)k;
}
/* (part M34) EVERY SHIPPED DEVICE BY NAME, BUILT AS THE PRODUCT BUILDS IT: THE resolve of gpon.onu.persona = its name (no serial),
 * at each port type (pptp, veip) and in each mode of its walk (the kept OLT record that puts it in force, read at the build),
 * on the template the resolve names — its own text where it has one and the port type is its shape's, else the module template
 * (omcid_test_cli_env_byname). Until part M34 each device was attached and set by hand (omcid_profile_of: its shape in force
 * whatever template followed) and built on the module's VEIP template — a state no unit reaches: a model with rows beside its
 * text (the G-010G-R) met the template's own instance of a class its rows give (65530 #0, -10) */
static void cb_byname(u32 *built, u32 *lost, u32 *worst, const char **wname)
{
	static const char *const PORT[] = { "pptp", "veip" };
	static struct omcid_cfg c;
	const struct omcid_library *lib = omcid_library_current();
	u32 want = 0, own_text = 0, beside = 0, beside_own = 0, notin = 0, unreached = 0;
	char line[48];
	for (u32 i = 0; lib && i < lib->ndev; i++) {
		const char *const nm[] = { "gpon.onu.persona", lib->p[i].name, NULL };
		const struct omcid_persona *w;
		u32 nmode = 1;
		/* the walk's modes, read from the device's resolve (no record, nothing built) */
		omcid_test_cli_resolve_byname(&c, nm);
		w = omcid_olt_walk(&c.prof);
		nmode = w && w->nmodes ? w->nmodes : 1u;
		for (u32 u = 0; u < ARRAY_LEN(PORT); u++)
			for (u32 k = 0; k < nmode; k++) {
				const char *const uci[] = { "gpon.onu.persona", lib->p[i].name, "gpon.onu.uni_type", PORT[u], NULL };
				const char *kept = NULL;
				bool rows_text;
				want++;
				if (w && w->nmodes && !cb_kept(w, (u8)k, line, sizeof line, &kept)) {
					unreached++;
					SAY("  persona classes bound: %s, mode %s: no kept OLT record puts it in force\n", lib->p[i].name,
					    w->modes[k].name);
					continue;
				}
				if (!omcid_test_cli_env_byname(&c, uci, kept)) {
					omcid_test_cli_env_byname_end();
					continue;
				}
				if (!c.prof.base || !str_eq(c.prof.base->name, lib->p[i].name) ||
				    (w && w->nmodes && omcid_mode_of(omcid_olt_walk(omcid_profile_get())) != (int)k)) {
					notin++;
					SAY("  persona classes bound: %s %s mode %u: not the model in force by name, or not in that mode (%s)\n",
					    lib->p[i].name, PORT[u], (unsigned)k, c.prof.table_why);
				} else {
					struct mib *m = omcid_test_cli_mib();
					(*built)++;
					*lost += m->nclass_lost;
					if (m->nclass > *worst)
						*worst = m->nclass, *wname = lib->p[i].name;
					own_text += c.tmpl_src == OMCID_SRC_PERSONA;
					rows_text = c.prof.base->mib && c.prof.base->inst;
					beside += rows_text && c.prof.shape[OMCID_SH_UNI_TYPE].same != GK_CMP_DIFFERS;
					beside_own += rows_text && c.prof.shape[OMCID_SH_UNI_TYPE].same != GK_CMP_DIFFERS &&
						      c.tmpl_src == OMCID_SRC_PERSONA;
				}
				omcid_test_cli_env_byname_end();
			}
	}
	SAY("  persona classes bound: by name %u of %u builds (devices x port types x modes), %u on the model's own text, %u not in "
	    "force, %u modes unreached; rows beside a text at its own port type: %u, on that text %u\n", *built, want, own_text, notin,
	    unreached, beside, beside_own);
	expect(want > 0 && *built == want && !notin && !unreached && own_text > 0 && beside > 0 && beside_own == beside,
	       "persona classes bound: every shipped device by name, at each port type and in each mode of its walk, is built as the "
	       "resolve builds it (in force, in that mode; a model with rows beside its text on that text at its own port type)");
}
static void t_persona_classes_bound(void)
{
	static u16 own[OMCID_MIB_CLASSES];
	u32 nown = mb_own(own, OMCID_MIB_CLASSES), worst = 0, lost = 0, built = 0;
	const char *wname = "-";
	struct mib *m;
	bool all = true;
	expect(nown > 0 && nown <= OMCID_MODULE_CLASSES_MAX,
	       "persona classes bound: the module's own classes (every handler group's, its capabilities included, and stock2's model's) are "
	       "within OMCID_MODULE_CLASSES_MAX");
	SAY("  persona classes bound: the module's own %u (bound %u); the table %u\n", nown, (unsigned)OMCID_MODULE_CLASSES_MAX,
	    (unsigned)OMCID_MIB_CLASSES);
	/* every shipped device by name, as the product builds it (cb_byname): nothing lost; the most registered */
	syn_end();
	cb_byname(&built, &lost, &worst, &wname);
	SAY("  persona classes bound: %u shipped builds by name, the most classes registered %u (%s), lost %u\n", built, worst, wname,
	    lost);
	expect(built > 0 && lost == 0 && worst < OMCID_MIB_CLASSES,
	       "persona classes bound: every shipped device by name registers its classes with none lost, within the table");
	bld_end();
	/* the loader's bound: a table document of OMCID_LIB_TABLE_CLASSES_MAX entries — synth_rows by name, on the module template
	 * its resolve names (it has no text: the VEIP template, B_TMPL) */
	syn_end();
	if (mb_tab_to(OMCID_LIB_TABLE_CLASSES_MAX) && bld(B_NAMED, false) && str_eq(g_c.tmpl, "/etc/" B_TMPL)) {
		m = omcid_test_cli_mib();
		for (u32 i = 0; i < nown; i++)
			if (!mib_class_lookup(m, own[i]) && omcid_class_nlayouts(own[i])) {
				const struct me_class *k = omci_me_class_find(own[i]);
				if (!(k && (k->persona_gated || k->class_id == OMCID_ME_ENHANCED_SEC_CTRL))) {   /* config/persona-gated classes */
					all = false;
					SAY("  persona classes bound: class %u of the module's not registered\n", (unsigned)own[i]);
				}
			}
		expect(all && m->nclass_lost == 0 && mib_class_lookup(m, 263) && mib_class_lookup(m, 64000) &&
		       mib_class_lookup(m, (u16)(64000u + 400u)),
		       "persona classes bound: a table document at the loader's bound (512 entries, the planted ones classes omcid has no "
		       "layout of) — every class registered, none of the module's lost (ANI-G among them), nothing said lost");
		omcid_test_cli_env_end();
	} else {
		expect(0, "persona classes bound: the planted 512-entry table document builds");
	}
	bld_end();
}
OMCID_UTEST(t_persona_classes_bound);

/*@ W1440 S4c (omcid_test.h): synth_rows by name, its compiled rows document planted, its MIB built on the module's VEIP template
 * or a template TEXT — the binding rule's synthetic fixture (omcid_test_present_bind.c) */
struct mib *omcid_test_rows_planted(const char *from, const char *to, const char *tmpl_text, u32 tlen)
{
	return omcid_test_rows_planted2(from, to, NULL, NULL, tmpl_text, tlen);
}

struct mib *omcid_test_rows_planted2(const char *from, const char *to, const char *from2, const char *to2, const char *tmpl_text,
				     u32 tlen)
{
	static char tab[sizeof g_tab], orig[sizeof g_tab];
	syn_end();
	if (from && !sl_plant("synth_rows", from, to, from2, to2))
		return NULL;
	if (from) {   /* (the T-CONT's Alloc-ID and policy writable, as the module's own class has them: its table states them R) */
		/*@ (in 262's entry: its attributes 1 and 3 — the installed restatement carries no names, W1441 part FL) */
		static const char A1[] = "{\"n\":1,\"size\":2,\"access\":\"R\"}", A3[] = "{\"n\":3,\"size\":1,\"access\":\"R\"}";
		long n = omcid_test_lib_read(NULL, SYN_TAB, orig, sizeof orig);
		const char *k = n > 0 ? strstr(orig, "{\"class\":262,") : NULL;
		const char *a1 = k ? strstr(k, A1) : NULL;
		const char *a3 = a1 ? strstr(a1, A3) : NULL;
		if (!a1 || !a3 || (size_t)n + 4u >= sizeof tab)
			return NULL;
		snprintf(tab, sizeof tab, "%.*s{\"n\":1,\"size\":2,\"access\":\"RW\"}%.*s{\"n\":3,\"size\":1,\"access\":\"RW\"}%s",
			 (int)(a1 - orig), orig, (int)(a3 - a1 - (sizeof A1 - 1)), a1 + sizeof A1 - 1, a3 + sizeof A3 - 1);
		g_pl2_path = SYN_TAB;
		g_pl2_text = tab;
	}
	if (!kdoc(B_NAMED))
		return NULL;
	omcid_profile_set(&g_c.prof);
	if (!(tmpl_text ? omcid_test_cli_env_text(tmpl_text, tlen, 160u) : omcid_test_cli_env(B_TMPL)))
		return NULL;
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return omcid_persona_get() ? omcid_test_cli_mib() : NULL;
}

void omcid_test_rows_planted_end(void)
{
	bld_end();
}
