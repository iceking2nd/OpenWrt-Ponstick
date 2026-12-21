/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_persona.c — TASKS #687 / #672 requirement (1) (W1064): the persona mechanism (omcid_persona.h) and the FGW6
 * persona (build/personas.json, src/presets/persona/fgw6.ini — read at run time by the loader, W1091; library format 3, W1189:
 * t_persona_library tests the loader, t_persona_local the local profiles and the cache, t_persona_rows the row grammar). Every
 * expected answer below is the FGW6's own, as the W1062 capture
 * holds it (record numbers cited); the capture itself is never read here (git-ignored, D12) — the whole recording is the
 * corpus tool's (tools/corpus/oem_answer_diff.py).
 *
 *   t_persona_match    the identity selects the persona and nothing else does (another vendor / model, an identity no device
 *                      can hold, absent)
 *   t_persona_config   what the persona sets in the configuration — the template word, -o 134, the presented tm 1 — and what
 *                      wins over it (an explicit mib_file, omcc_version, tm_option); no identity = no change
 *   t_persona_mib      the FGW6 MIB: built with no "non-supported" line, the FGW6's classes and instances, the sink VEIP
 *   t_persona_answers  the FGW6's answers to the PTIN OLT's requests that omcid refused without the persona (#593-#623,
 *                      #6862), the cosmetic ones (#543, #767, #771, #521), the data sync (30 after 26 writes) and the owner's
 *                      record of what was accepted and not done; with the persona off, the same requests get omcid's own
 *                      answers (unchanged)
 */
#include "omcid_test.h"
#include "omcid_uni.h"   /* r684 part IH1: omcid_iphost_me */
#include "omcid_config.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_profile.h"
#include "omcid_ubusapi.h"
#include "omcid_rbjson.h"
#include "omcid_place.h"
#include "omcid_equip.h"   /* the ANI-G self-test result */ /*@ TASKS #736 */
#include "omcid_asked.h"   /* THE action words (the ledger's) */ /*@ W1189 */
#include "../common/omng_status.h"   /* OMNG_PERSONA_DOC_MAX: the persona document test buffer */
#include "../common/omng_prof_rows.h"
#include "str/str.h"
#include <errno.h>
#include <string.h>
#include <stdio.h>

struct pkv { const char *k, *v; };
static const struct pkv *g_uci;
static long p_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct pkv *p = g_uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int p_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name; (void)out; (void)cap;
	return -16;
}
static bool p_file(void *user, const char *path)
{
	(void)user;
	return str_eq(path, "/etc/mibs/data_1g_8q_us1280_ds512.ini");
}
static void p_resolve(struct omcid_cfg *c, const struct pkv *uci)
{
	struct omcid_cfg_io io = { NULL, p_uci, p_env, p_file, NULL, 0 };
	g_uci = uci;
	omcid_cfg_resolve(c, 0, &io);
}
static bool has_word(const struct omcid_cfg *c, const char *o, const char *v)
{
	for (int i = 0; i + 1 < c->argc; i++)
		if (str_eq(c->argv[i], o) && str_eq(c->argv[i + 1], v))
			return true;
	return false;
}

static void t_persona_match(void)
{
	const struct omcid_persona *f = omcid_persona_find("fgw6");
	expect(f != NULL && omcid_library_current()->ndev >= 1, "persona: the FGW6 persona is in the shipped library (read at run time)");
	/*@ (W1441 FLIP: the identity chooses the LIBRARY'S device; omcid_persona_find returns its attached copy, which a model with
	 * rows — the FGW6 since the flip — holds apart) */
	expect(omcid_persona_match("PTIN", "GR141IG") == omcid_persona_device("fgw6"), "persona match: PTIN + GR141IG -> fgw6");
	expect(omcid_persona_match(" PTIN ", "GR141IG\\x00\\x00") == omcid_persona_device("fgw6"), "persona match: trimmed, \\xHH decoded (config_onu's reading)");
	expect(omcid_persona_match("PTIN", "GR141IG_2226") == omcid_persona_device("fgw6"), "persona match: the equipment id is a PREFIX (the FGW6's own test)");
	/* the negative control is an identity NO device can hold: the FGW6's own vendor id and equipment id behind
	 * a control character — the loader refuses a match prefix holding one (omcid_library.c text_rule), so no landing claims it
	 * (the control was a real PTIN SFU's, GS0100GH, until a landed model of that box named it) */ /*@ W1334 part T25 */
	expect(omcid_persona_match("PTIN", "\\x01GR141IG") == NULL,
	       "persona match: the vendor id with an equipment id no device can hold (a control character first) -> none");
	expect(omcid_persona_match("ALCL", "GR141IG") == NULL, "persona match: another vendor id -> none");
	expect(omcid_persona_match("PTIN", "GR141I") == NULL, "persona match: a shorter equipment id -> none");
	expect(omcid_persona_match(NULL, "GR141IG") == NULL && omcid_persona_match("PTIN", NULL) == NULL,
	       "persona match: an absent option -> none");
	{
		/*@ the template word names its persona: the running one's own text, by name (W1310 R3) */
		u32 tl = 0, xl = 0;
		const char *tt;
		omcid_test_persona_set(f);
		tt = omcid_persona_template(omcid_persona_mib_word(f), &tl);
		expect(f && tt == f->mib && tl == f->mib_len && !omcid_persona_template("/etc/mibs/x.ini", &xl) &&
		       !omcid_persona_template("persona:gr241", &xl), "persona: the template word names its persona (the running one)");
		omcid_test_persona_set(NULL);
	}
	/*@ TASKS #688 (W1092): a reboot of ours is announced with a Dying_Gasp — the FGW6 states it (W1061), the module's own firmware
	 * does not (7.5.1 sends none, W967); a re-registration never is (W1107: t_rereg_seq). The rule in force is persona.json's row
	 * dying_gasp (omcid_test_profile.c), which the reboot path reads (omng_line.c) */
	const struct omcid_persona *own = omcid_persona_find("ma5671a_own");
	expect(own != NULL && f && f->dying_gasp && !own->dying_gasp,
	       "persona dying_gasp: the FGW6 states that it announces a reboot, ma5671a_own that it does not");
}
OMCID_UTEST(t_persona_match);

static const char *doc_of(const struct omcid_cfg *c);
static void t_persona_config(void)
{
	static struct omcid_cfg c;
	static const struct pkv id[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" }, { NULL, NULL } };
	static const struct pkv id_veip[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					      { "gpon.onu.uni_type", "veip" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
	static const struct pkv id_pptp[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					      { "gpon.onu.uni_type", "PPTP" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
	static const struct pkv id_omcc[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					      { "gpon.onu.omcc_version", "160" }, { "gpon.onu.persona", "u_p" }, { "gpon.u_p", "profile" },
					      { "gpon.u_p.cell", "256.4=2" }, { NULL, NULL } };
	static const struct pkv id_mib[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					     { "gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini" }, { NULL, NULL } };
	static const struct pkv other[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" }, { NULL, NULL } };
	const struct omcid_persona *f = omcid_persona_find("fgw6");

	p_resolve(&c, id);
	expect(c.prof.base == f && str_eq(c.tmpl, "persona:fgw6") && c.tmpl_src == OMCID_SRC_PERSONA && c.prof.shape_device,
	       "persona config: the FGW6 identity -> its template (persona:fgw6)");
	expect(has_word(&c, "-o", "160") && c.omcc_src == OMCID_SRC_DEFAULT && c.id.omcc == 134,
	       "persona config: ONU2-G presents OMCC 134 (the FGW6's 0x86) when unset; omcid runs -o 160 (its own tables)");
	expect(c.id.tm == 1, "persona config: ONU-G attribute 4 presented 1 (the FGW6's) when tm_option is unset");
	expect(c.xf.slot < 0 && !c.xf.prx126 && !c.xf.ip_hosts, "persona config: no transform over the device's own template");

	/*@ W1334 §5.6 R4 (part O4a): the owner's uni_type and pon_slot win under any base — the FGW6's own text included */
	p_resolve(&c, id_veip);
	expect(c.prof.base == f && str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.tmpl_src == OMCID_SRC_AUTO &&
	       !c.prof.shape_device && c.xf.slot == 3 && !c.xf.prx126 && !strstr(doc_of(&c), "\"unused\""),
	       "persona config: the owner's uni_type veip wins over the device's own PPTP template — the module's VEIP template, "
	       "his slot over it (the shape lists no unused option)");
	p_resolve(&c, id_pptp);
	expect(c.prof.base == f && str_eq(c.tmpl, "persona:fgw6") && c.prof.shape_device && c.xf.slot == 3 && c.xf.active &&
	       omcid_test_cell_in_force(doc_of(&c), "shape.template", "\"value\":\"fgw6.ini\",\"hex\":null,\"from\":\"model\"}") &&
	       omcid_test_cell_in_force(doc_of(&c), "shape.uni_type", "\"value\":\"pptp\"") &&
	       omcid_test_cell_in_force(doc_of(&c), "shape.veip_layout", "\"value\":null") &&
	       omcid_test_cell_in_force(doc_of(&c), "shape.pon_slot", "\"value\":\"3\"") &&
	       omcid_test_cell_in_force(doc_of(&c), "shape.ip_hosts", "\"value\":null") &&
	       /*@ (W1334 part O5c, W1422 L5: ONE grammar — THE validator takes the port type in any case, as the step reads it: the
	        * owner's PPTP is quoted, same) */
	       strstr(doc_of(&c), "\"value\":\"PPTP\",\"field\":\"shape.uni_type\",\"state\":\"same\",\"why\":null}"),
	       "persona config: the owner's uni_type equal to the device's own template's port type keeps that template (C3: same) — "
	       "his slot a transform over it");

	p_resolve(&c, id_omcc);
	expect(c.prof.base == f && has_word(&c, "-o", "160") && c.omcc_src == OMCID_SRC_UCI && c.id.tm == 2 && c.id.omcc == -1 &&
	       c.prof.profile && c.prof.base_by == OMCID_BASE_IDENTITY,
	       "persona config: the owner's omcc_version (the unit's) and TM option (his custom profile's cell 256.4, W1334 §5.6) win "
	       "over the persona's — the profile's base auto: the identity's FGW6");

	/*@ W1189 (R4): a named template replaces the SHAPE only — the device stays in force (until r680 it was set aside whole:
	 * omcid's own defaults then) */
	p_resolve(&c, id_mib);
	expect(c.prof.base == f && c.prof.matched == omcid_persona_device("fgw6") && c.tmpl_src == OMCID_SRC_UCI && !c.prof.shape_device &&
	       c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_UNIT && has_word(&c, "-o", "160") && c.id.tm == 1 && c.id.omcc == 134 &&
	       c.prof.unsupported == OMCID_UNSUP_SUCCESS,
	       "persona config: an explicit mib_file replaces the shape only: the FGW6 stays in force (its answers, its OMCC and "
	       "TM option presented)");

	p_resolve(&c, other);
	expect(c.prof.base == NULL && c.prof.matched == NULL && str_eq(c.tmpl, "/etc/mibs/data_1g_8q_us1280_ds512.ini") &&
	       has_word(&c, "-o", "160") && c.id.tm == -1, "persona config: another identity -> no persona, the defaults");
	p_resolve(&c, NULL);
	expect(c.prof.base == NULL && c.tmpl_src == OMCID_SRC_AUTO, "persona config: no identity -> no persona, the module's own "
	       "template");
}
OMCID_UTEST(t_persona_config);

/*@ ------------------------------------------------------------------------------- W1153: THE OWNER'S CHOICE (gpon.onu.persona)
 * empty / auto = the identity chooses (each library device by its own match list); a device name = that device whatever the
 * identity says; generic = no device (the serial maker's stack stays); a name the library lacks = logged, the identity chooses;
 * identity_match says whether the device in force is the one the identity names; the document carries who chose, the option,
 * what the identity names and the devices (the label-only ones left out of the version-1 list) */
static char g_say[2048];
static void say_cat(void *user, const char *line)
{
	(void)user;
	strlcat(g_say, line, sizeof g_say);
	strlcat(g_say, "\n", sizeof g_say);
}

static const char *doc_of(const struct omcid_cfg *c)
{
	static char buf[32768];
	static const struct omcid_opts o = { .omcc = 160 };
	struct omcid_rbjson j;
	strbuf sb;
	const struct omcid_rb_ops *rb;
	sb_init(&sb, buf, sizeof buf);
	rb = omcid_rbjson_init(&j, &sb, true);
	rb->table_open(rb->u, NULL);
	omcid_profile_render(rb, c, &o);
	omcid_profile_owner_render(rb, c, &o);   /*@ (W1419 P1: the owner's settings as read, owner.json's member) */
	rb->table_close(rb->u);
	return sb.overflow ? "" : buf;
}

/*@ ------------------------------------------------------------------------------- the loader's test vehicles (W1189, format 3)
 * q:        a test's JSON, written with ' for "
 * mini_lib: a SMALL format-3 library parsed by THE loader — the devices `devs` (the content of the devices list) and the stack
 *           s1 (maker code AAAA; `s1x` = more members of it, each starting with a comma), then `stacks` (more stacks, each
 *           starting with a comma). It is loaded with omcid_library_refresh (omcid_test_lib_load) and is CURRENT until the next
 *           one or mini_end; each load first sweeps the previous one (the tests' library current again)
 * mfs:      a directory of local profiles held in memory — the reader and the lister the tests hand the loader (every other
 *           path is read from the disk: the shipped library's templates) */
static void q(char *s)
{
	for (; *s; s++)
		if (*s == '\'')
			*s = '"';
}

static char g_mini[OMCID_LIB_TEXT_MAX];
static const struct omcid_library *mini_text(const char *text)
{
	omcid_test_lib_sweep();
	strlcpy(g_mini, text, sizeof g_mini);
	q(g_mini);
	return omcid_test_lib_load(g_mini, NULL, NULL, NULL);
}

static const struct omcid_library *mini_lib(const char *devs, const char *s1x, const char *stacks)
{
	static char t[OMCID_LIB_TEXT_MAX];
	snprintf(t, sizeof t, "{'format': 4, 'devices': [%s], 'families': [{'name': 's1', 'label': 'S one', 'maker': 'M', "
		 "'software': 'st', 'maker_codes': ['AAAA']%s}%s]}", devs, s1x ? s1x : "", stacks ? stacks : "");
	return mini_text(t);
}

static void mini_end(void)
{
	omcid_test_lib_sweep();
}

static const struct omcid_persona *in_lib(const struct omcid_library *l, const char *name)
{
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, name))
			return &l->p[i];
	return NULL;
}

#define MFS_DIR "LOCAL/"
struct mfile { const char *name, *text; };   /* a file of MFS_DIR ('…' JSON); text NULL = larger than the loader reads */
static const struct mfile *g_mfs;
static u32 g_nmfs;
static long mfs_read(void *user, const char *path, char *buf, u32 cap)
{
	if (strncmp(path, MFS_DIR, sizeof MFS_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	for (u32 i = 0; i < g_nmfs; i++)
		if (str_eq(g_mfs[i].name, path + sizeof MFS_DIR - 1)) {
			size_t n = g_mfs[i].text ? strlen(g_mfs[i].text) : 0;
			if (!g_mfs[i].text || n >= cap)
				return -EFBIG;
			memcpy(buf, g_mfs[i].text, n + 1);
			q(buf);
			return strstr(path, ".json") ? omcid_test_fmt4(buf, cap) : (long)n;
		}
	return -ENOENT;
}
static long mfs_list(void *user, const char *dir, char *names, u32 cap)
{
	u32 o = 0;
	(void)user;
	if (!str_eq(dir, MFS_DIR))
		return -ENOENT;
	for (u32 i = 0; i < g_nmfs; i++) {
		size_t n = strlen(g_mfs[i].name) + 1;
		if (o + n > cap)
			return -EFBIG;
		memcpy(names + o, g_mfs[i].name, n);
		o += (u32)n;
	}
	return (long)o;
}
static void mfs_set(const struct mfile *f, u32 n)
{
	g_mfs = f;
	g_nmfs = n;
}

static const struct omcid_lib_local *local_row(const struct omcid_library *l, const char *file)
{
	for (u32 i = 0; l && i < l->nlocal; i++)
		if (str_eq(l->local[i].file, file))
			return &l->local[i];
	return NULL;
}

static void t_persona_owner(void)
{
	static struct omcid_cfg c;
	static struct pkv u[6];
	const struct omcid_library *lib = omcid_library_current();
	const struct omcid_persona *f = omcid_persona_find("fgw6"), *own = omcid_persona_find("ma5671a_own");
	u32 nid = 0;
	char t[160];
	/* auto: every AUTOMATIC device (a match list, evidence model | maker) is chosen by its first identity, and by nothing else */
	for (u32 i = 0; i < lib->ndev; i++) {
		const struct omcid_persona *d = &lib->p[i];
		if (!omcid_persona_automatic(d))
			continue;
		nid++;
		u[0] = (struct pkv){ "gpon.onu.vendor_id", d->ids[0].vendor };
		u[1] = (struct pkv){ "gpon.onu.equipment_id", d->ids[0].equip };
		u[2] = (struct pkv){ NULL, NULL };
		p_resolve(&c, u);
		snprintf(t, sizeof t, "persona owner auto: %s / %s -> %s, chosen by the identity, identity_match", d->ids[0].vendor,
			 d->ids[0].equip, d->name);
		/*@ (W1303: the base is the device with its OEM table merged — the same copy each time) */
		expect(c.prof.base == omcid_library_attach(d, NULL, 0) && c.prof.matched == d && c.prof.matched_id == &d->ids[0] &&
		       c.prof.base_by == OMCID_BASE_IDENTITY && !c.prof.base_bad && c.prof.idmatch == 1, t);
		u[2] = (struct pkv){ "gpon.onu.persona", "auto" };
		u[3] = (struct pkv){ NULL, NULL };
		p_resolve(&c, u);
		snprintf(t, sizeof t, "persona owner auto: the option 'auto' is the automatic choice (%s)", d->name);
		expect(c.prof.base == omcid_library_attach(d, NULL, 0) && c.prof.base_by == OMCID_BASE_IDENTITY && !c.prof.base_bad &&
		       str_eq(c.persona_opt, "auto"), t);
	}
	expect(nid >= 3 && own && !own->nids, "persona owner auto: the library's identity devices were tried; ma5671a_own has none");
	/* the owner names each device, with an identity that names none (HWTC / HG8010H) */
	for (u32 i = 0; i < lib->ndev; i++) {
		const struct omcid_persona *d = &lib->p[i];
		static const struct pkv base[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" } };
		u[0] = base[0];
		u[1] = base[1];
		u[2] = (struct pkv){ "gpon.onu.persona", d->name };
		u[3] = (struct pkv){ NULL, NULL };
		p_resolve(&c, u);
		snprintf(t, sizeof t, "persona owner device: gpon.onu.persona %s -> that device, chosen by the owner, identity_match %s",
			 d->name, d->nids ? "false" : "null");
		expect(c.prof.base == omcid_library_attach(d, NULL, 0) && c.prof.base_by == OMCID_BASE_OWNER && !c.prof.matched &&
		       !c.prof.base_bad && !c.prof.table_dev &&
		       c.prof.idmatch == (d->nids ? 0 : -1) && (omcid_persona_shape(d) ? c.tmpl_src == OMCID_SRC_PERSONA :
								c.tmpl_src == OMCID_SRC_AUTO), t);
	}
	/* the owner names the device the identity names: identity_match true */
	{
		static const struct pkv pf[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
						 { "gpon.onu.persona", "fgw6" }, { NULL, NULL } };
		p_resolve(&c, pf);
		expect(c.prof.base == f && c.prof.base_by == OMCID_BASE_OWNER && c.prof.matched == omcid_persona_device("fgw6") && c.prof.idmatch == 1,
		       "persona owner device: fgw6 over its own identity -> identity_match true");
	}
	/*@ generic: no device, the serial maker's family stays (a cloned HWTC serial: PTIN names no family since W1414) */
	{
		static const struct pkv pg[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
						 { "gpon.onu.nSerial", "HWTC12345678" }, { "gpon.onu.persona", "generic" },
						 { NULL, NULL } };
		p_resolve(&c, pg);
		expect(!c.prof.base && c.prof.generic && c.prof.base_by == OMCID_BASE_OWNER && c.prof.matched == omcid_persona_device("fgw6") &&
		       c.prof.idmatch == -1 && c.tmpl_src == OMCID_SRC_AUTO && c.prof.family && str_eq(c.prof.family->name, "huawei") &&
		       c.prof.family_by == OMCID_FAM_SERIAL,
		       "persona owner generic: no device (the PTIN identity's fgw6 set aside), the auto template, the family of the "
		       "serial's maker code (HWTC: huawei)");
		g_say[0] = 0;
		omcid_cfg_log(&c, say_cat, NULL);
		expect(strstr(g_say, "gpon.onu.persona generic") != NULL, "persona owner generic: logged");
	}
	/* a name the library lacks, and words that are not the option's: logged, the identity chooses, nothing else lost */
	{
		static const char *const bad[] = { "no_such_device", "Auto", "FGW6", "huawei", "fgw6 x", "../fgw6" };
		char q[64];
		for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
			u[0] = (struct pkv){ "gpon.onu.vendor_id", "PTIN" };
			u[1] = (struct pkv){ "gpon.onu.equipment_id", "GR141IG" };
			u[2] = (struct pkv){ "gpon.onu.persona", bad[i] };
			u[3] = (struct pkv){ "gpon.onu.ont_version", "OWNV" };
			u[4] = (struct pkv){ NULL, NULL };
			p_resolve(&c, u);
			g_say[0] = 0;
			omcid_cfg_log(&c, say_cat, NULL);
			snprintf(t, sizeof t, "persona owner refused: '%s' -> rejected, logged (named, never quoted: W1419 P1), the "
				 "identity's fgw6, the ONT version kept", bad[i]);
			snprintf(q, sizeof q, "'%s'", bad[i]);
			expect(c.prof.base_bad && c.prof.base == f && c.prof.base_by == OMCID_BASE_IDENTITY && c.id.version_set &&
			       !memcmp(c.id.version, "OWNV\0", 5) &&
			       strstr(g_say, "gpon.onu.persona is not a device of the persona library") && !strstr(g_say, q), t);
		}
	}
	/* the identity_match warning is logged */
	{
		static const struct pkv pz[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
						 { "gpon.onu.persona", "zte_f601" }, { NULL, NULL } };
		p_resolve(&c, pz);
		g_say[0] = 0;
		omcid_cfg_log(&c, say_cat, NULL);
		expect(c.prof.base && str_eq(c.prof.base->name, "zte_f601") && c.prof.idmatch == 0 &&
		       strstr(g_say, "the OLT may refuse the module") && strstr(g_say, "chosen in the settings"),
		       "persona owner device: a device the identity does not name -> identity_match false, said in the log");
		/* the document: who chose, the option, what the identity names — and NO device list (the library document's) */
		{
			const char *d = doc_of(&c);
			expect(strstr(d, "\"base\":{\"by\":\"owner\"") &&
			       strstr(d, "\"option\":{\"value\":\"zte_f601\",\"rejected\":false}") &&
			       strstr(d, "\"matched\":{\"device\":\"fgw6\"") && strstr(d, "\"vendor_id\":\"PTIN\",\"equipment_id_prefix\":\"GR141IG\"") &&
			       strstr(d, "\"identity_match\":false") && !strstr(d, "\"devices\":[") && !strstr(d, "\"chosen_by\"") &&
			       !strstr(d, "\"rule\"") && !strstr(d, "\"select\"") && !strstr(d, "\"overlay\""),
			       "persona doc: base.by owner, the option, what the identity names, identity_match false; no version-1 member, "
			       "no device list");
		}
	}
	/* the document under auto, no device */
	{
		static const struct pkv ph[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" }, { NULL, NULL } };
		const char *d;
		p_resolve(&c, ph);
		d = doc_of(&c);
		expect(strstr(d, "\"base\":{\"by\":\"none\"") && strstr(d, "\"option\":{\"value\":null,\"rejected\":false}") &&
		       strstr(d, "\"matched\":null") && strstr(d, "\"identity_match\":null"),
		       "persona doc: auto with no device -> base.by none, matched null, identity_match null, option null");
	}
	/* a library may not name a device auto or generic (the option's words) */
	{
		const struct omcid_library *l = mini_lib("{'name': 'generic', 'label': 'x'}", NULL, NULL);
		expect(l && !l->loaded && strstr(l->error, "reserved"),
		       "persona owner library: a device named generic is refused (the option's word)");
		mini_end();
	}
	/* a device with a match list and PROVISIONAL evidence is offered by name, never chosen by the identity (the
	 * GR241: one line must run on it first) */ /*@ W1189 §1.2 */
	{
		static const struct pkv pg[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR241AG" }, { NULL, NULL } };
		static const struct pkv pn[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR241AG" },
						 { "gpon.onu.persona", "gr241" }, { NULL, NULL } };
		const struct omcid_persona *g = omcid_persona_find("gr241");
		p_resolve(&c, pg);
		expect(g && g->nids && g->evidence == OMCID_PEV_PROVISIONAL && !omcid_persona_automatic(g) && !c.prof.base &&
		       !c.prof.matched && c.prof.idmatch == -1,
		       "persona owner provisional: the GR241's own identity chooses no device (a provisional device is never automatic)");
		p_resolve(&c, pn);
		expect(c.prof.base == g && c.prof.base_by == OMCID_BASE_OWNER && !c.prof.matched && c.prof.idmatch == 1 &&
		       c.tmpl_src == OMCID_SRC_PERSONA,
		       "persona owner provisional: gpon.onu.persona gr241 -> that device, its own identity matched, its template");
	}
}
OMCID_UTEST(t_persona_owner);

/* ------------------------------------------------------------------------------------------------ THE LOADER
 * omcid_library.h, library format 3: the built library loads; every field is typed and bounded (the fence: an unknown field,
 * a bad word or number refuses the library, and says why); a provisional fact of a stack or an automatic device is HELD, a
 * device chosen only by name applies every fact; the owner's local profiles are devices of the library, a file that does not
 * load disables only itself; a reload of unchanged files is the same library, and the cache frees what no configuration
 * holds (t_persona_local). The row grammar of the owner's changes: t_persona_rows */ /*@ W1091; W1189 */
struct bad { char kind; const char *json, *why; };   /* kind: d = members of the device d1 (each starting with a comma) ·
						       * D = the devices list's content · s = members of the stack s1 · S = more
						       * stacks (each starting with a comma) · T = the whole text */
static const struct omcid_library *bad_parse(const struct bad *b)
{
	static char t[8192];
	switch (b->kind) {
	case 'd':
		snprintf(t, sizeof t, "{'name': 'd1', 'label': 'x'%s}", b->json);
		return mini_lib(t, NULL, NULL);
	case 'D': return mini_lib(b->json, NULL, NULL);
	case 's': return mini_lib("", b->json, NULL);
	case 'S': return mini_lib("", NULL, b->json);
	default:  return mini_text(b->json);
	}
}

static void t_persona_library(void)
{
	const struct omcid_library *l, *base = omcid_test_library();
	const struct omcid_persona *p;
	char t[240];
	expect(base && base->loaded && base->ndev >= 87 && base->n - base->ndev >= 6 && !base->nlocal,
	       "persona library: the built library loads (the devices of devices.d, the label devices, the stacks), no local profile");
	p = in_lib(base, "fgw6");
	expect(p && p->mib && p->mib_len > 1000 && str_eq(p->mib_file, "fgw6.ini") && p->kind == OMCID_PK_MODEL &&
	       p->evidence == OMCID_PEV_MODEL && omcid_persona_automatic(p) && !p->local,
	       "persona library: the FGW6 device reads its template file (persona/fgw6.ini)");
	/* the format-3 fields of the built library: the stack a device names, its label values, its lines, its router advice */
	expect(p && str_eq(p->family_name, "broadcom") && in_lib(base, "broadcom") && str_eq(omcid_test_ctext(p, "256.1"), "PTIN") &&
	       str_eq(omcid_test_ctext(p, "257.1"), "GR141IG") && str_eq(omcid_test_ctext(p, "256.2"), "3NTRGW1330r020") &&
	       omcid_test_ctext(p, "7.0.1") && omcid_persona_picture(p) && p->nlines == 1 &&
	       p->noperators == 1 && str_eq(p->operators[0], "MEO") && p->nadvice == 5 &&
	       p->advice[0].kind == OMCID_RA_WAN_VLAN && p->advice[0].num == 12 && p->advice[0].tagged && p->advice[0].required &&
	       p->advice[0].evidence == OMCID_PEV_MODEL && p->advice[0].lines == 1 && p->advice[1].kind == OMCID_RA_WAN_PROTO &&
	       str_eq(p->advice[1].text, "dhcp") && p->advice[2].kind == OMCID_RA_DHCP_VENDOR_CLASS &&
	       str_eq(p->advice[2].text, "meods00") && !p->advice[2].required && p->advice[3].kind == OMCID_RA_IGMP_VERSION &&
	       p->advice[3].num == 2 && p->advice[4].kind == OMCID_RA_WAN_MAC_GATEWAY &&
	       p->advice[4].evidence == OMCID_PEV_PROVISIONAL,
	       "persona library: the FGW6's stack (broadcom), label values, line, operator and router advice (VLAN 12 tagged, DHCP, "
	       "the vendor class, IGMP 2, the gateway's MAC)");
	p = in_lib(base, "g010g_r");
	expect(p && str_eq(p->family_name, "cig") && p->card_stated && omcid_card_word(p->card) == OMCID_ME6_VERSION && str_eq(omcid_test_ctext(p, "7.0.1"),
	       "3FE49717AOCK38") && !omcid_persona_picture(p) && p->nlines == 2 && p->policy_set &&
	       p->policy.slot[OMCID_POL_UNKNOWN_CLASS] == OMCID_UC_4 && p->policy.slot[OMCID_POL_ABSENT_INSTANCE] == OMCID_AI_5,
	       "persona library: the G-010G-R's stack (cig), its card identity (cp_hw_ver_sync 1), its software version sample");
	p = in_lib(base, "ma5671a_own");
	expect(p && str_eq(p->family_name, "lantiq") && in_lib(base, "lantiq") && !in_lib(base, "lantiq")->nmaker_codes && !p->nids &&
	       !omcid_persona_automatic(p) && p->unsupported == OMCID_UNSUP_REFUSE && !p->dying_gasp && p->dying_gasp_set &&
	       in_lib(base, "fgw6")->dying_gasp && in_lib(base, "gr141dg")->dying_gasp && !in_lib(base, "gr141dg")->dying_gasp_set &&
	       in_lib(base, "g010g_r")->dying_gasp && in_lib(base, "g010g_r")->dying_gasp_set,   /* the G-010G-R states its own */ /*@ W1327 */
	       "persona library: ma5671a_own names the lantiq stack (no maker code: only a device names it), is chosen by name "
	       "only, strict; dying_gasp (W1092) read at run time — absent = on, false for the module's own firmware");
	/*@ the label devices (labels.json's: omcid_test_label_device — W1334 part T29): provisional, no match, by name only; a plain
	 * scalar (omcc, uni_type) is the device's */
	{
		u32 nlabel = 0, nomcc = 0, nuni = 0;
		bool ok = true;
		for (u32 i = 0; i < base->ndev; i++) {
			const struct omcid_persona *d = &base->p[i];
			if (!omcid_test_label_device(d))
				continue;
			nlabel++;
			nomcc += omcid_test_cnum(d, "257.2") >= 0;
			nuni += d->uni_type != NULL;
			ok = ok && omcid_test_ctext(d, "256.1") && !omcid_persona_automatic(d) && d->evidence == OMCID_PEV_PROVISIONAL &&
			     d->unsupported == OMCID_UNSUP_DEFAULT && !d->policy_set;
		}
		/*@ (W1334 part T21: no floor on a count a landing lowers — a label leaves when its box lands as a model: every one
		 * checked, at least one of each) */
		expect(ok && nlabel >= 1 && nomcc >= 1 && nuni >= 1,
		       "persona library: the label devices — a vendor id sample each, never automatic, provisional (chosen by name: the "
		       "owner's pick applies them); an OMCC version or a port type where their source gives one");
	}
	/*@ W1189 §1.4 R6, W1372 (W1334 §5.5) — EVIDENCE: every statement is loaded with its OWN evidence (no held twin): the
	 * resolver holds a family's provisional one (omcid_profile.h R6 (A)) */
	p = in_lib(base, "fiberhome");
	expect(p && p->nknown > 100 && p->nsuccess == 5 && p->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL &&
	       p->fact_ev[OMCID_PF_SUCCESS] == OMCID_PEV_PROVISIONAL && p->kind == OMCID_PK_FAMILY && str_eq(p->name, "fiberhome"),
	       "persona library: a stack's provisional facts are loaded with their evidence (FiberHome's class set and success "
	       "classes: one image) — the resolver holds them");
	p = in_lib(base, "huawei");
	expect(p && p->nknown > 100 && p->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_MAKER && omcid_test_cnum(p, "257.2") == 0x85 &&
	       omcid_test_cev(p, "257.2") == OMCID_PEV_MAKER && p->policy_set && (p->policy.behaviours & OMCID_PQ_ANIG_TEST_ANY) &&
	       p->fact_ev[OMCID_PF_POLICY] == OMCID_PEV_MAKER,
	       "persona library: the Huawei stack's facts (evidence maker) are loaded as maker statements: nothing to hold");
	l = mini_lib("{'name': 'd1', 'label': 'x', 'evidence': 'maker', 'match': [{'vendor_id': 'AAAA', 'equipment_id_prefix': 'E1'}], "
		     "'known_classes': {'v': [2, 5], 'evidence': 'provisional'}, 'refusals': [{'class': 7, 'actions': ['get'], "
		     "'result': 2}, {'class': 9, 'actions': ['set'], 'evidence': 'provisional'}], 'classes': [{'class': 65001, "
		     "'attrs': [{'n': 1, 'size': 2, 'access': 'R'}], 'get_values': [{'n': 1, 'hex': '0102'}], 'evidence': 'provisional'}, "
		     "{'class': 65002, 'attrs': [{'n': 1, 'size': 1, 'access': 'RW'}]}]}, "
		     "{'name': 'd2', 'label': 'y', 'evidence': 'provisional', 'match': [{'vendor_id': 'AAAA', 'equipment_id_prefix': "
		     "'E1'}], 'known_classes': {'v': [2, 5]}, 'refusals': [{'class': 9, 'actions': ['set']}]}",
		     ", 'cells': {'257.2': {'v': 160, 'evidence': 'provisional'}}, 'policy': {'v': {'behaviours': ['cp_type_any']}, 'evidence': 'provisional'}, "
		     "'ext_lengths': {'v': [{'actions': ['create'], 'len': 3}], 'evidence': 'provisional'}", NULL);
	p = in_lib(l, "d1");
	expect(l && l->loaded && p && omcid_persona_automatic(p) && p->nknown == 2 &&
	       p->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL && p->nrefusals == 2 && p->refusals[0].cls == 7 &&
	       p->refusals[0].evidence == OMCID_PEV_MAKER && p->refusals[1].cls == 9 &&
	       p->refusals[1].evidence == OMCID_PEV_PROVISIONAL && p->nclasses == 2 && p->classes[0].cls.class_id == 65001 &&
	       p->classes[0].evidence == OMCID_PEV_PROVISIONAL && p->classes[1].cls.class_id == 65002 &&
	       p->classes[1].evidence == OMCID_PEV_MAKER && p->ngets == 1 && p->gets[0].cls == 65001,
	       "persona library: an AUTOMATIC device's statements each keep their evidence, row by row (a class set, one refusal "
	       "row of two, one class of two with its get value) — the resolver holds the provisional ones");
	p = in_lib(l, "d2");
	{
		/*@ (W1372: the consent is the resolver's — a model only a name can choose is always the owner's pick, however the
		 * profile was made: its provisional statements apply) */
		static struct omcid_profile pr;
		bool on = false;
		if (p) {
			omcid_profile_of(&pr, p, NULL, false, NULL);
			on = omcid_prof_refusal(&pr, 9, OMCI_ACT_SET) != NULL && !omcid_prof_known(&pr, 7);
		}
		expect(p && !omcid_persona_automatic(p) && p->nknown == 2 && p->nrefusals == 1 &&
		       p->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL && on,
		       "persona library: a device chosen only by name (provisional evidence) applies every fact it states provisional "
		       "— the owner's pick is the consent; its match list may overlap an automatic device's (it is never chosen by "
		       "the identity)");
	}
	p = in_lib(l, "s1");
	expect(p && omcid_test_cnum(p, "257.2") == 160 && omcid_test_cev(p, "257.2") == OMCID_PEV_PROVISIONAL && p->policy_set && omcid_test_pol(&p->policy, 0, 0, 0, 0, OMCID_PQ_CP_TYPE_ANY) &&
	       p->fact_ev[OMCID_PF_POLICY] == OMCID_PEV_PROVISIONAL && p->next_len == 1 &&
	       p->fact_ev[OMCID_PF_EXT_LEN] == OMCID_PEV_PROVISIONAL,
	       "persona library: a stack's provisional omcc, quirks and ext_lengths are loaded with their evidence (the resolver "
	       "holds them: not presented, not applied)");
	if (l && !l->loaded)
		SAY("  persona library: %s\n", l->error);

	/* EVERY NEW FIELD of format 3, accepted */ /*@ W1189 §1.2 */
	l = mini_lib("{'name': 'd1', 'label': 'Dev one', 'oem': 'an ONT', 'evidence': 'maker', 'family': 's2', "
		     "'match': [{'vendor_id': 'AAAA', 'equipment_id_prefix': 'E1'}], "
		     "'label_values': {'vendor_id': 'AAAA', 'equipment_id': 'E1-X\\\\x00', 'ont_version': 'V1', 'src': 'a provenance text'}, "
		     "'sw_images': [{'image': 0, 'version': '5357300000000000000000000000'}, {'image': 1, 'version': '5357310000000000000000000000'}], "   /* SW0, SW1 */
		     "'lines': [{'operator': 'Op', 'country': 'PT', 'olt_vendor': 'HWTC', 'image': 'r680'}, {'olt_vendor': 'ALCL'}], "
		     "'operators': ['Op', 'Other'], "
		     "'router_advice': [{'kind': 'wan_vlan', 'vid': 4094, 'tagged': false, 'required': true, 'evidence': 'model', "
		     "'lines': 3}, {'kind': 'wan_proto', 'proto': 'pppoe', 'required': true}, {'kind': 'dhcp_vendor_class', 'text': "
		     "'abc 1', 'required': false}, {'kind': 'dhcp_client_id', 'form': 'mac', 'required': false}, {'kind': "
		     "'wan_mac_gateway', 'required': true, 'evidence': 'provisional'}, {'kind': 'igmp_version', 'v': 3, 'required': "
		     "false}, {'kind': 'mtu', 'bytes': 1492, 'required': false}], "
		     "'omcc': 133, 'tm_option': 2, 'ident_pad': 'space', 'cp_hw_ver_sync': 'all', 'iop_mask': 4294967295, "
		     "'module_mib': 'data_1v_8q.ini', 'uni_type': 'veip', 'veip_layout': 'prx126', 'pon_slot': 14, 'ip_hosts': 2, "
		     "'dying_gasp': false, 'policy': {'unknown_class': '4'}, "
		     "'fixed_answers': [{'class': 7, 'action': 'get_current_data', 'result': 0}, {'class': 0, 'action': 'set', "
		     "'instance': 65535, 'result': 9, 'evidence': 'provisional'}], "
		     "'absent_classes': {'v': [300, 2], 'evidence': 'maker'}}", NULL,
		     ", {'name': 's2', 'label': 'S two', 'maker': 'M2', 'software': 'st2', 'maker_codes': [], 'evidence': 'maker', "
		     "'fixed_answers': [{'class': 11, 'action': 'test', 'result': 3}], 'absent_classes': {'v': [5], 'evidence': "
		     "'provisional'}}, {'name': 's3', 'label': 'S three', 'maker': 'M3', 'software': 'st3'}");
	p = in_lib(l, "d1");
	if (l && !l->loaded)
		SAY("  persona library: %s\n", l->error);
	expect(l && l->loaded && p && str_eq(p->family_name, "s2") && str_eq(p->oem, "an ONT") && p->evidence == OMCID_PEV_MAKER,
	       "persona library format 3: stack — a device names its OMCI software family, a stack of the library");
	expect(p && str_eq(omcid_test_ctext(p, "256.1"), "AAAA") && str_eq(omcid_test_ctext(p, "257.1"), "E1-X") &&
	       str_eq(omcid_test_ctext(p, "256.2"), "V1") && str_eq(omcid_test_ctext(p, "7.0.1"), "SW0") &&
	       str_eq(omcid_test_ctext(p, "7.1.1"), "SW1"),
	       "persona library: the cells — the three identity texts (one written with an escape: its bytes), the two software "
	       "versions without flags (W1382: a model's identity is its cells)");
	expect(p && !omcid_persona_picture(p), "persona library: versions without flags are no ME 7 picture");
	expect(p && p->nlines == 2 && p->noperators == 2 && str_eq(p->operators[1], "Other"),
	       "persona library format 3: lines (the count is kept) and operators");
	expect(p && p->nadvice == 7 && p->advice[0].kind == OMCID_RA_WAN_VLAN && p->advice[0].num == 4094 && !p->advice[0].tagged &&
	       p->advice[0].lines == 3 && p->advice[1].kind == OMCID_RA_WAN_PROTO && str_eq(p->advice[1].text, "pppoe") &&
	       p->advice[1].evidence == OMCID_PEV_MAKER && p->advice[2].kind == OMCID_RA_DHCP_VENDOR_CLASS &&
	       str_eq(p->advice[2].text, "abc 1") && p->advice[3].kind == OMCID_RA_DHCP_CLIENT_ID && str_eq(p->advice[3].text, "mac") &&
	       p->advice[4].kind == OMCID_RA_WAN_MAC_GATEWAY && p->advice[4].required &&
	       p->advice[4].evidence == OMCID_PEV_PROVISIONAL && p->advice[5].kind == OMCID_RA_IGMP_VERSION && p->advice[5].num == 3 &&
	       p->advice[6].kind == OMCID_RA_MTU && p->advice[6].num == 1492,
	       "persona library format 3: router_advice — the seven kinds, each with its own members, required, evidence (default: "
	       "the device's), lines");
	expect(p && omcid_test_cnum(p, "257.2") == 133 && omcid_test_cnum(p, "256.4") == 2 && !p->mib && p->ident_pad == 2 && p->card_stated && omcid_card_word(p->card) == OMCID_ME6_ALL && p->iop_set &&
	       p->iop_mask == 0xffffffffu && str_eq(p->module_mib, "data_1v_8q.ini") && str_eq(p->uni_type, "veip") &&
	       str_eq(p->veip_layout, "prx126") && str_eq(p->pon_slot, "14") && str_eq(p->ip_hosts, "2") && !p->dying_gasp,
	       "persona library format 3: the model fields a device without a template of its own carries — omcc, tm_option, "
	       "ident_pad, cp_hw_ver_sync, iop_mask, module_mib, uni_type, veip_layout, pon_slot, ip_hosts; dying_gasp false needs no "
	       "provenance text at run time");
	expect(p && p->nfixed == 2 && p->fixed[0].cls == 7 && p->fixed[0].action == OMCI_ACT_GET_CURRENT && p->fixed[0].any_inst &&
	       p->fixed[0].result == 0 && p->fixed[0].evidence == OMCID_PEV_MAKER && p->fixed[1].cls == 0 &&
	       p->fixed[1].action == OMCI_ACT_SET && !p->fixed[1].any_inst && p->fixed[1].inst == 65535 && p->fixed[1].result == 9 &&
	       p->fixed[1].evidence == OMCID_PEV_PROVISIONAL &&
	       p->nabsent == 2 && p->absent[0] == 2 && p->absent[1] == 300 && p->fact_ev[OMCID_PF_ABSENT] == OMCID_PEV_MAKER,
	       "persona library format 3: fixed_answers (class, action, an instance or every instance, result; a provisional row "
	       "with its evidence) and absent_classes (sorted)");
	p = in_lib(l, "s2");
	expect(p && !p->nmaker_codes && p->nfixed == 1 && p->fixed[0].action == OMCI_ACT_TEST && p->fixed[0].result == 3 &&
	       p->nabsent == 1 && p->absent[0] == 5 && p->fact_ev[OMCID_PF_ABSENT] == OMCID_PEV_PROVISIONAL && in_lib(l, "s3") &&
	       !in_lib(l, "s3")->nmaker_codes &&
	       in_lib(l, "s1") && omcid_persona_family_of("AAAA") == in_lib(l, "s1"),
	       "persona library format 3: a stack with no maker code (prefixes [] or absent: only a device names it; the code AAAA "
	       "finds s1, the stack that has it), its fixed_answers and absent_classes facts");
	/* a fixed answer keyed on the request's attribute mask (the same class and action with another mask, or none, is
	 * another row); what a device's evidence was confirmed from */ /*@ W1208 */
	l = mini_lib("{'name': 'd1', 'label': 'x', 'evidence': 'model', 'evidence_from': ['recording', 'firmware'], 'fixed_answers': "
		     "[{'class': 281, 'action': 'set', 'mask': 128, 'result': 0}, {'class': 281, 'action': 'set', 'result': 2}, "
		     "{'class': 281, 'action': 'get', 'mask': 65535, 'instance': 3, 'result': 6}]}, "
		     "{'name': 'd2', 'label': 'y', 'evidence_from': ['firmware']}, {'name': 'd3', 'label': 'z'}", NULL, NULL);
	p = in_lib(l, "d1");
	if (l && !l->loaded)
		SAY("  persona library: %s\n", l->error);
	expect(l && l->loaded && p && p->nfixed == 3 && p->fixed[0].mask == 128 && p->fixed[0].action == OMCI_ACT_SET &&
	       p->fixed[1].mask == 0 && p->fixed[1].result == 2 && p->fixed[2].mask == 0xffff && !p->fixed[2].any_inst &&
	       p->fixed[2].inst == 3,
	       "persona library format 3: fixed_answers mask (W1208) — the request's attribute mask a row keys on; the same class and "
	       "action with no mask is another row");
	expect(p && p->evidence_from == (OMCID_PEF_FIRMWARE | OMCID_PEF_RECORDING) && in_lib(l, "d2") &&
	       in_lib(l, "d2")->evidence_from == OMCID_PEF_FIRMWARE && in_lib(l, "d3") && !in_lib(l, "d3")->evidence_from,
	       "persona library format 3: evidence_from (W1208) — the words a device states, as a set; none stated = 0");
	l = mini_lib("{'name': 'd1', 'label': 'x', 'cp_hw_ver_sync': '1', 'mib': 'fgw6.ini', 'label_values': {'ont_version': "
		     "'VER\\\\x41'}, 'sink_classes': [329], 'router_point': 11}", NULL, NULL);
	p = in_lib(l, "d1");
	expect(l && l->loaded && p && p->card_stated && omcid_card_word(p->card) == OMCID_ME6_VERSION && !omcid_test_pol_words(&p->policy) &&
	       str_eq(omcid_test_ctext(p, "256.2"), "VERA") && p->nsink == 1 && p->router_cls == 11,
	       "persona library format 3: cp_hw_ver_sync and the ont_version sample are the entry's own fields (the resolver reads "
	       "them: no quirk bit, no decoded copy)");

	/* THE FENCE: every refusal says why, and no entry of the text is loaded */
	{
		static const struct bad bad[] = {
			/* the document */
			/*@ W1334 Part 4: an older format has ONE plain reason, read before any member; another format is not format 4 */
			{ 'T', "{'format': 3, 'devices': [], 'families': []}", "the library was made by an earlier firmware: make it again on this one" },
			{ 'T', "{'format': 3, 'devices': [], 'stacks': []}", "the library was made by an earlier firmware: make it again on this one" },
			{ 'T', "{'format': 5, 'devices': [], 'families': []}", "not format 4" },
			{ 'T', "{'format': 4, 'overlay': true}", "unknown field \"overlay\"" },
			{ 'T', "{'format': 4, 'devices': [], 'use': {'device': 'x'}}", "unknown field \"use\"" },
			{ 'T', "{'format': 4,", "JSON" },
			{ 'D', "{'name': 'd1', 'label': 'x'}, {'name': 'd1', 'label': 'y'}", "two devices named d1" },
			{ 'D', "{'name': 'x_local', 'label': 'x'}", "a name starting x_ is a local profile's" },
			{ 'D', "{'name': 's1', 'label': 'x'}", "names a device and a family" },
			{ 'S', ", {'name': 'x_s', 'label': 'x', 'maker': 'm', 'software': 's'}", "a name starting x_" },
			/* what format 3 removed */
			{ 'd', ", 'select': 'use'", "unknown field \"select\"" },
			{ 'd', ", 'ont_version': 'V1'", "unknown field \"ont_version\"" },
			{ 'd', ", 'policy': {'behaviours': ['cp_version_onu_g']}", "behaviour \"cp_version_onu_g\" is not one of its words" },
			{ 'd', ", 'refusals': [{'class': 7, 'actions': ['get_current']}]", "refusal action \"get_current\"" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['get_current'], 'len': 7}], 'evidence': 'maker'}",
			  "ext_lengths action \"get_current\"" },
			/* the fields the loader had */ /*@ TASKS #688 / #707 / #745, W1164 */
			{ 'd', ", 'bogus': 1", "unknown field \"bogus\"" },
			{ 'd', ", 'evidence': 'sure'", "evidence" },
			{ 's', ", 'known_classes': {'v': [70000], 'evidence': 'maker'}", "1-65535" },
			{ 's', ", 'answers': {'v': 'strict', 'evidence': 'sure'}", "evidence" },
			{ 'd', ", 'mib': '../../etc/passwd.ini'", "plain file name" },
			/* a restatement of omcid's class (its attribute SET, omcid's sizes), a replacement, a PM class, its
			 * sources, the OLT-release entries, not_uploaded */ /*@ W1297 */
			/* a restatement TAKES its access (what the OLT is shown); it still gives no source, and an
			 * attribute omcid's class lacks is appended (a derived class) only with its access, never a table, never inside
			 * omcid's own numbering; an access word outside the six */ /*@ W1342 (TASKS #782) */
			{ 'd', ", 'classes': [{'class': 11, 'attrs': [{'n': 1, 'size': 1, 'source': 'gem_rx_frames'}]}]",
			  "a restatement gives no source" },
			{ 'd', ", 'classes': [{'class': 11, 'attrs': [{'n': 1, 'size': 3}]}]", "another class under that number" },
			{ 'd', ", 'classes': [{'class': 5, 'attrs': [{'n': 10, 'size': 1}]}]", "omcid's class lacks it — appended, it needs "
			  "its access" },
			{ 'd', ", 'classes': [{'class': 5, 'attrs': [{'n': 10, 'size': 1, 'access': 'R', 'table': true}]}]",
			  "a table attribute omcid's class lacks" },
			{ 'd', ", 'classes': [{'class': 11, 'attrs': [{'n': 1, 'size': 1, 'access': 'RX'}]}]", "access" },
			{ 'd', ", 'classes': [{'class': 5, 'absent': [6], 'attrs': [{'n': 1, 'size': 1}]}]",
			  "a restatement states the attribute set itself" },
			{ 'd', ", 'classes': [{'class': 11, 'replaces': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'R'}]}]",
			  "replaces a class whose layout agrees" },
			{ 'd', ", 'classes': [{'class': 60001, 'replaces': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'R'}]}]",
			  "omcid has no class of that number" },
			{ 'd', ", 'classes': [{'class': 60001, 'attrs': [{'n': 1, 'size': 1, 'access': 'R', 'source': 'gem.rx_frames.sum'}]}]",
			  "a source counts a PM class" },
			{ 'd', ", 'classes': [{'class': 60001, 'creatable': true, 'pm': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'R'}, "
			  "{'n': 2, 'size': 2, 'access': 'RWS'}, {'n': 3, 'size': 4, 'access': 'R', 'source': 'gem.nope'}]}]",
			  "source \"gem.nope\" is not one of its words" },
			{ 'd', ", 'classes': [{'class': 60001, 'creatable': true, 'pm': true, 'attrs': [{'n': 1, 'size': 2, 'access': 'R'}, "
			  "{'n': 2, 'size': 2, 'access': 'RWS'}]}]", "a PM class has attribute 1 of 1 byte" },
			{ 'd', ", 'classes': [{'class': 60001, 'pm': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'R'}, "
			  "{'n': 2, 'size': 2, 'access': 'RWS'}]}]", "a PM class is created by the OLT" },
			{ 'd', ", 'classes': [{'class': 60001, 'attrs': []}, {'class': 60001, 'attrs': []}]", "class 60001 twice" },
			{ 'd', ", 'classes': [{'class': 60001, 'when': {'olt_version': ['04', '0406']}, 'attrs': []}]", "the same length" },
			/* a class entry's `when` is a release (version atoms only): the OLT's maker is a mode */ /*@ W1344 */
			{ 'd', ", 'classes': [{'class': 60001, 'when': {'olt_vendor': 'ALCL'}, 'attrs': []}]", "unknown field \"olt_vendor\"" },
			{ 'd', ", 'classes': [{'class': 60001, 'when': {'olt_identified': true}, 'attrs': []}]",
			  "unknown field \"olt_identified\"" },
			/* the named modes (a device's, a stack's) and what names them */ /*@ W1344 */
			{ 'd', ", 'modes': [{'name': 'a'}]", "modes: a list of 2-8 named modes" },
			{ 'd', ", 'modes': [{'name': 'a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'b', 'when': {'olt_vendor': 'HWTC'}}]",
			  "every mode but the last states when" },
			{ 'd', ", 'modes': [{'name': 'a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'a'}]", "modes: a named twice" },
			{ 'd', ", 'modes': [{'name': 'A', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'b'}]", "is not a-z, 0-9, _" },
			{ 'd', ", 'modes': [{'name': 'a', 'when': {'olt_vendor': 'ALC'}}, {'name': 'b'}]", "4 characters" },
			{ 'd', ", 'modes': [{'name': 'a', 'when': {}}, {'name': 'b'}]", "when states no condition" },
			{ 'd', ", 'modes': [{'name': 'm_a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'm_b'}], 'classes': [{'class': 60001, 'mode': 'm_c', 'attrs': []}]",
			  "mode m_c is not one of the entry's modes" },
			{ 'd', ", 'classes': [{'class': 60001, 'mode': 'm_a', 'attrs': []}]", "mode m_a is not one of the entry's modes" },
			{ 'd', ", 'modes': [{'name': 'm_a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'm_b'}], 'mib_not_known': ['m_c']", "mib_not_known: m_c is not one of its modes" },
			{ 'd', ", 'modes': [{'name': 'm_a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'm_b'}], 'oem_tables': {'id': 'cig_3FE49717AOCK38', 'sha256': '"
			  "432fa47b0000000000000000000000000000000000000000000000000000000000'}", "modes beside oem_tables" },
			{ 'd', ", 'classes': [{'class': 5, 'absent': [6], 'not_uploaded': [6]}]", "both absent and not_uploaded" },
			/* an OEM table named by id + content hash — one this library lacks, or holds with another content */ /*@ W1299 */
			{ 'd', ", 'oem_tables': {'id': 'nosuch', 'sha256': '" "0000000000000000000000000000000000000000000000000000000000000000'}",
			  "tables of a newer firmware: update the module first" },
			{ 'T', "{'format': 4, 'oem_tables': [{'id': 't1', 'sha256': '"
			  "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}], "
			  "'devices': [{'name': 'd1', 'label': 'x', 'oem_tables': {'id': 't1', 'sha256': '"
			  "0000000000000000000000000000000000000000000000000000000000000000', 'label': 'Nokia G-010G-R'}}], 'families': []}",
			  "needs the Nokia G-010G-R tables of a newer firmware" },   /*@ W1306 M1: another OEM binary = not in this library */
			{ 'd', ", 'oem_tables': {'id': 'cig_3FE49717AOCK38'}", "oem_tables is {" },
			/* the index names a table; its classes are its own document's, never the index's */ /*@ W1303 */
			{ 'T', "{'format': 4, 'oem_tables': [{'id': 't1', 'sha256': '"
			  "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', 'classes': []}], 'devices': [], 'families': []}",
			  "unknown field \"classes\"" },
			{ 's', ", 'dying_gasp': true", "dying_gasp: only a model states it" },
			{ 'd', ", 'dying_gasp': 1", "dying_gasp must be true or false" },
			{ 's', ", 'cells': {'257.2': {'v': 300, 'evidence': 'maker'}}", "cells: 257.2 must be a whole number 0-255" },
			{ 's', ", 'cells': {'256.1': {'text': 'AAAA'}}", "only a model states it, a family its OMCC version (257.2) alone" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['set'], 'len': 0}], 'evidence': 'maker'}", "ext_lengths len" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['mib_upload_next'], 'len': 3}], 'evidence': 'maker'}",
			  "ext_lengths action" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['mib_upload'], 'result': 0, 'len': 2}], 'evidence': 'maker'}",
			  "carries no result" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['set'], 'len': 1, 'size': 2}], 'evidence': 'maker'}", "unknown field" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['set'], 'result': [0, 12], 'len': 1}], 'evidence': 'maker'}",
			  "ext_lengths result" },
			{ 's', ", 'ext_lengths': {'v': [{'actions': ['set'], 'result': [], 'len': 1}], 'evidence': 'maker'}", "result list" },
			{ 's', ", 'classes': [{'class': 256, 'evidence': 'maker', 'refuse': [{'n': 2, 'result': 3}]}]", "of at most 4 bytes" },
			{ 's', ", 'classes': [{'class': 256, 'evidence': 'maker', 'refuse': [{'n': 6, 'result': 8}]}]", "the OEM's result" },
			{ 's', ", 'classes': [{'class': 256, 'evidence': 'maker', 'refuse': [{'n': 6, 'min': 2, 'max': 1, 'result': 3}]}]",
			  "refuse max" },
			{ 's', ", 'classes': [{'class': 256, 'evidence': 'maker', 'refuse': [{'n': 6, 'result': 3, 'olt': 'maker'}]}]",
			  "unknown field \"olt\"" },
			{ 's', ", 'modes': [{'name': 'm_a', 'when': {'olt_vendor': 'ALCL'}}, {'name': 'm_b'}], 'classes': [{'class': 256, 'evidence': 'maker', 'refuse': [{'n': 6, 'result': 3, "
			  "'mode': 'm_c'}]}]", "mode m_c is not one of the entry's modes" },
			/* the selection */
			{ 'd', ", 'match': []", "match must be a list of 1-32 identities" },
			{ 'D', "{'name': 'd1', 'label': 'x', 'match': [{'vendor_id': 'AAAA', 'equipment_id_prefix': 'E12'}]}, "
			       "{'name': 'd2', 'label': 'y', 'evidence': 'maker', 'match': [{'vendor_id': 'AAAA', 'equipment_id_prefix': "
			       "'E1'}]}", "overlap" },
			{ 'd', ", 'family': 'nobody'", "family \"nobody\" is not a family of the library" },
			/* a model's `leaves` — fact kinds a family states, each once; a family states none */ /*@ W1334 §5.6 (part O4b) */
			{ 'd', ", 'leaves': ['instances']", "leaves: instances is not a fact a family states" },
			{ 'd', ", 'leaves': ['nosuch']", "leaves: nosuch is not a fact a family states" },
			{ 'd', ", 'leaves': ['policy', 'policy']", "leaves: policy named twice" },
			{ 'd', ", 'leaves': []", "leaves: a list of 1-" },
			{ 'd', ", 'leaves': 'policy'", "leaves: a list of 1-" },
			{ 's', ", 'leaves': ['policy']", "leaves: only a model states it, never a family" },
			{ 'd', ", 'family': 'No Stack'", "is not a family of the library" },
			{ 'S', ", {'name': 's2', 'label': 'x', 'maker': 'm', 'software': 's', 'maker_codes': ['AAA']}", "maker_codes: 4 characters each" },
			{ 'S', ", {'name': 's2', 'label': 'x', 'maker': 'm', 'software': 's', 'maker_codes': ['B001', 'B002', 'B003', 'B004', "
			       "'B005', 'B006', 'B007', 'B008', 'B009']}", "maker_codes: at most 8 serial maker codes" },
			{ 'S', ", {'name': 's2', 'label': 'x', 'maker': 'm', 'software': 's', 'maker_codes': ['AAAA']}", "both claim the maker code" },
			/* the cells — a model's identity — refused by the loader itself (the raw form) */ /*@ W1382 (W1334 §5.5) */
			{ 'd', ", 'cells': ['AAAA']", "cells must be an object {coordinate: cell}" },
			{ 'd', ", 'cells': {'256.9': {'text': 'AAAA'}}", "cells: 256.9 is not a coordinate the library takes" },
			{ 'd', ", 'cells': {'256.1': {'text': 'ABCDE'}}", "cells: 256.1 is a text of 1-4 printable characters" },
			{ 'd', ", 'cells': {'257.1': {'text': ''}}", "cells: 257.1 is a text of 1-20 printable characters" },
			{ 'd', ", 'cells': {'256.2': {'text': 'A234567890123456'}}", "cells: 256.2 is a text of 1-14" },
			{ 'd', ", 'cells': {'256.1': {'text': 'AAAA', 'per_unit': 'the unit'}}", "cells: 256.1 in one state" },
			{ 'd', ", 'cells': {'257.2': {'v': 160, 'evidence': 'maker'}}", "a model's cell is at its entry's evidence" },
			{ 'd', ", 'cells': {'7.0.1': {'per_unit': ''}}", "per_unit / not_known say in words" },
			{ 'd', ", 'cells': {'7.0.1': {'not_known': 'a label', 'inferred': 'x'}}", "inferred says what a VALUE is inferred from" },
			{ 'd', ", 'cells': {'7.0.1': {'text': 'V1'}, '7.0.2': {'v': 1}}", "values for both images, all three each, or for neither" },
			{ 'd', ", 'cells': {'7.0.1': {'text': 'V1'}, '7.0.2': {'v': 1}, '7.0.3': {'v': 1}, '7.0.4': {'v': 1}}",
			  "values for both images, all three each, or for neither" },
			{ 'd', ", 'cells': {'7.0.1': {'text': 'V1'}, '7.1.1': {'per_unit': 'the other bank'}, '7.0.2': {'v': 1}, '7.0.3': {'v': 1}, "
			       "'7.0.4': {'v': 1}, '7.1.2': {'v': 0}, '7.1.3': {'v': 0}, '7.1.4': {'v': 1}}", "an ME 7 picture is both images" },
			{ 'd', ", 'cells': {'7.0.1': {'hex': '0000000000000000000000000000'}}", "cells: 7.0.1 is a text the option omcid_version takes" },
			{ 'd', ", 'cells': {'7.1.5': {'text': 'CXC'}}", "rides on its version (7.1.1), which is no value" },
			{ 'd', ", 'cells': {'7.0.6': {'hex': '00'}}", "cells: 7.0.6: hex of 16 byte(s) expected" },
			{ 'd', ", 'cells': {'256.1': {'hex': '00414141'}}", "cells: 256.1 is a text the option vendor_id takes" },
			{ 'd', ", 'cells': {'7.0.1': {'text': 'V1'}, '7.1.1': {'text': 'V2'}, '7.0.2': {'v': 1}, '7.1.2': {'v': 0}}",
			  "values for both images, all three each, or for neither" },
			{ 'd', ", 'cells': {'256.1': {'text': 'AAAA', 'serial': 'x'}}", "cells: unknown field \"serial\"" },
			/* lines, operators */
			{ 'd', ", 'lines': {'operator': 'x'}", "lines must be a list of at most 16 lines" },
			{ 'd', ", 'lines': [{'operator': 'x', 'serial': 'y'}]", "lines: unknown field \"serial\"" },
			{ 'd', ", 'lines': [{'country': 'pt'}]", "lines: country is two capital letters" },
			{ 'd', ", 'lines': [{'olt_vendor': 'HW'}]", "lines: olt_vendor is 4 characters" },
			{ 'd', ", 'lines': [{'operator': ''}]", "lines: operator is a text of 1-40 characters" },
			{ 'd', ", 'lines': [{'image': ''}]", "lines: image is a text of 1-24 characters" },
			{ 'd', ", 'operators': 'MEO'", "operators must be a list of at most 16 names" },
			{ 'd', ", 'operators': ['']", "operators: a name is a text of 1-40 characters" },
			/* router_advice: a closed list of kinds, each with its own keys — never a value that identifies a unit */
			{ 'd', ", 'router_advice': {'kind': 'mtu'}", "router_advice must be a list of at most 8 rows" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_mac', 'required': true}]", "router_advice kind \"wan_mac\"" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_mac_gateway', 'required': true, 'mac': '00:11:22:33:44:55'}]",
			  "router_advice wan_mac_gateway: unknown field \"mac\"" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_proto', 'proto': 'static', 'required': true, 'address': '192.0.2.1'}]",
			  "router_advice wan_proto: unknown field \"address\"" },
			{ 'd', ", 'router_advice': [{'kind': 'mtu', 'bytes': 1500}]", "router_advice mtu: required is true or false" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_vlan', 'vid': 4095, 'tagged': true, 'required': true}]", "vid" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_vlan', 'vid': 12, 'required': true}]", "vid 1-4094 and tagged" },
			{ 'd', ", 'router_advice': [{'kind': 'wan_proto', 'proto': 'bootp', 'required': true}]", "proto \"bootp\"" },
			{ 'd', ", 'router_advice': [{'kind': 'dhcp_vendor_class', 'text': '', 'required': true}]", "text of 1-32 characters" },
			{ 'd', ", 'router_advice': [{'kind': 'dhcp_vendor_class', 'text': 'a\\u00e9b', 'required': true}]",
			  "text of plain characters" },   /* (part M7: a control character is the text rule's, refused first) */
			{ 'd', ", 'router_advice': [{'kind': 'dhcp_client_id', 'form': 'serial', 'required': true}]", "form \"serial\"" },
			{ 'd', ", 'router_advice': [{'kind': 'igmp_version', 'v': 1, 'required': true}]", "v must be a whole number 2-3" },
			{ 'd', ", 'router_advice': [{'kind': 'mtu', 'bytes': 100, 'required': true}]", "bytes must be a whole number" },
			{ 'd', ", 'router_advice': [{'kind': 'mtu', 'bytes': 1500, 'required': true, 'evidence': 'sure'}]", "evidence" },
			{ 'd', ", 'router_advice': [{'kind': 'mtu', 'bytes': 1500, 'required': true, 'lines': 300}]", "router_advice lines" },
			/* the model fields */
			{ 'd', ", 'ident_pad': 'tab'", "ident_pad \"tab\" is not one of its values (enum:nul|space)" },
			/*@ (W1334 §5.6, part O3: a word of THE vocabulary's row card_identity — its option left the registry) */
			{ 'd', ", 'cp_hw_ver_sync': '2'", "cp_hw_ver_sync \"2\" is not one of its words" },
			{ 'd', ", 'cp_hw_ver_sync': 1", "cp_hw_ver_sync must be one of its words" },
			{ 'd', ", 'iop_mask': 4294967296", "iop_mask must be a whole number" },
			{ 'd', ", 'iop_mask': '0x10'", "iop_mask must be a whole number" },
			{ 'd', ", 'uni_type': 'lan'", "uni_type \"lan\" is not a value of the option uni_type" },
			{ 'd', ", 'veip_layout': 'flat'", "veip_layout \"flat\" is not a value of the option veip_layout" },
			{ 'd', ", 'pon_slot': 256", "pon_slot \"256\" is not a value of the option pon_slot" },
			{ 'd', ", 'pon_slot': '1'", "pon_slot must be a whole number" },
			{ 'd', ", 'ip_hosts': 0", "ip_hosts \"0\" is not a value of the option ip_hosts" },
			{ 'd', ", 'ip_hosts': 11", "ip_hosts \"11\" is not a value of the option ip_hosts" },
			{ 'd', ", 'module_mib': 'a/b.ini'", "module_mib \"a/b.ini\" is not a value of the option mib_file" },
			{ 'd', ", 'mib': 'fgw6.ini', 'module_mib': 'data_1v_8q.ini'", "mib and module_mib: a device has one template" },
			/*@ (W1334 §5.6 R4, part O4a: the port type and the VEIP layout choose the module's template; a slot and IP hosts
			 * transform any text — t_persona_resolve_r4 loads a text device with both) */
			{ 'd', ", 'mib': 'fgw6.ini', 'uni_type': 'veip'", "choose the module's template" },
			{ 'd', ", 'mib': 'fgw6.ini', 'veip_layout': 'prx126'", "choose the module's template" },
			{ 'd', ", 'sink_classes': [329]", "shape a template device (mib)" },
			{ 'd', ", 'router_point': 11", "shape a template device (mib)" },
			{ 'd', ", 'mib_text': '256 0'", "unknown field \"mib_text\"" },
			{ 'd', ", 'cells': {'257.2': {'v': 256}}", "cells: 257.2 must be a whole number 0-255" },
			{ 'd', ", 'cells': {'256.4': {'v': 3}}", "cells: 256.4 is one of 0|1|2" },
			/* fixed_answers, absent_classes */
			{ 'd', ", 'fixed_answers': {'class': 7}", "fixed_answers must be a list of at most 32 rows" },
			{ 'd', ", 'fixed_answers': [{'action': 'get', 'result': 0}]", "a fixed answer names its class (0-65535)" },
			{ 'd', ", 'fixed_answers': [{'class': 70000, 'action': 'get', 'result': 0}]", "fixed answer class" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'mib_reset', 'result': 0}]", "fixed answer action \"mib_reset\"" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get_current', 'result': 0}]", "fixed answer action \"get_current\"" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'result': 8}]", "result 0-7 or 9" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get'}]", "result 0-7 or 9" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'instance': 65536, 'result': 0}]", "fixed answer instance" },
			/* a row's attribute mask — 1-65535, only for a request that carries one, a part of the row's identity */ /*@ W1208 */
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'result': 0, 'mask': 0}]", "fixed answer mask must be a whole "
			  "number 1-65535" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'result': 0, 'mask': 65536}]", "fixed answer mask must be a "
			  "whole number 1-65535" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'set', 'result': 0, 'mask': '0x0080'}]", "fixed answer mask must be "
			  "a whole number" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'create', 'result': 0, 'mask': 128}]", "a mask is only for a request "
			  "that carries one" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'delete', 'result': 0, 'mask': 128}]", "a mask is only for a request "
			  "that carries one" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'test', 'result': 0, 'mask': 128}]", "a mask is only for a request "
			  "that carries one" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'set', 'mask': 128, 'result': 0}, {'class': 7, 'action': 'set', "
			  "'mask': 128, 'result': 4}]", "is answered twice" },
			/* evidence_from — 1-2 distinct words of firmware, recording */ /*@ W1208 */
			{ 'd', ", 'evidence_from': 'firmware'", "evidence_from must be a list of 1-2 of: firmware, recording" },
			{ 'd', ", 'evidence_from': []", "evidence_from must be a list of 1-2 of: firmware, recording" },
			{ 'd', ", 'evidence_from': ['firmware', 'recording', 'firmware']", "evidence_from must be a list of 1-2" },
			{ 'd', ", 'evidence_from': ['vendor']", "evidence_from \"vendor\" is not one of its words" },
			{ 'd', ", 'evidence_from': ['recording', 'recording']", "evidence_from: \"recording\" listed twice" },
			{ 's', ", 'evidence_from': ['firmware']", "unknown field \"evidence_from\"" },
			{ 'd', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'result': 0}, {'class': 7, 'action': 'get', 'result': 4}]",
			  "is answered twice" },
			{ 's', ", 'fixed_answers': [{'class': 7, 'action': 'get', 'result': 0, 'evidence': 'sure'}]", "evidence" },
			{ 'd', ", 'absent_classes': [300]", "\"absent_classes\" must be an object" },
			{ 'd', ", 'absent_classes': {'v': [0]}", "absent_classes must be a whole number 1-65535" },
			{ 'd', ", 'absent_classes': {'v': [300]}, 'known_classes': {'v': [2]}", "absent_classes beside known_classes" },
			{ 's', ", 'absent_classes': {'v': [300], 'evidence': 'maker'}, 'known_classes': {'v': [2], 'evidence': 'maker'}",
			  "absent_classes beside known_classes" },
		};
		for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
			l = bad_parse(&bad[i]);
			snprintf(t, sizeof t, "persona library refuses: %s", bad[i].why);
			expect(l && !l->loaded && !l->n && strstr(l->error, bad[i].why) != NULL, t);
			if (l && !strstr(l->error, bad[i].why))
				SAY("  persona library: case %u: \"%s\" (wanted \"%s\")\n", (unsigned)i, l->error, bad[i].why);
		}
	}
	/* the bounds: devices (the local profiles' room kept), stacks, the rows of a list */
	{
		static char devs[64 * 1024];
		static const struct { const char *item, *head, *tail, *why; u32 n; bool dev; } many[] = {
			{ "{'name': 'd%u', 'label': 'x'}", "", "", "more than 512 devices", OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX + 1u, true },
			{ "{'name': 't%u', 'label': 'x', 'maker': 'm', 'software': 's'}", "", "", "more than 64 families", OMCID_LIB_STK_MAX, false },
			{ "{'class': %u, 'action': 'get', 'result': 0}", "{'name': 'd1', 'label': 'x', 'fixed_answers': [", "]}",
			  "fixed_answers must be a list of at most 32 rows", 33, true },
			{ "{'olt_vendor': 'A%03u'}", "{'name': 'd1', 'label': 'x', 'lines': [", "]}", "at most 16 lines", 17, true },
			{ "'op %u'", "{'name': 'd1', 'label': 'x', 'operators': [", "]}", "at most 16 names", 17, true },
			{ "{'kind': 'mtu', 'bytes': 15%02u, 'required': false}", "{'name': 'd1', 'label': 'x', 'router_advice': [", "]}",
			  "at most 8 rows", 9, true },
		};
		for (u32 i = 0; i < ARRAY_LEN(many); i++) {
			strbuf sb;
			sb_init(&sb, devs, sizeof devs);
			sb_puts(&sb, many[i].head);
			for (u32 k = 0; k < many[i].n; k++) {
				char one[96];
				snprintf(one, sizeof one, many[i].item, (unsigned)k);
				sb_printf(&sb, k ? ", %s" : "%s", one);
			}
			sb_puts(&sb, many[i].tail);
			if (many[i].dev) {
				l = mini_lib(devs, NULL, NULL);
			} else {
				/* (the stacks beside s1: the list's content after a comma) */
				static char st[64 * 1024];
				snprintf(st, sizeof st, ", %s", devs);
				l = mini_lib("", NULL, st);
			}
			snprintf(t, sizeof t, "persona library refuses: %s", many[i].why);
			expect(!sb.overflow && l && !l->loaded && strstr(l->error, many[i].why) != NULL, t);
			if (l && !strstr(l->error, many[i].why))
				SAY("  persona library: bound %u: \"%s\"\n", (unsigned)i, l->error);
		}
		/* ... and the largest library loads: 512 devices, 64 stacks */
		{
			static char st[64 * 1024];
			strbuf sb, ss;
			sb_init(&sb, devs, sizeof devs);
			sb_init(&ss, st, sizeof st);
			for (u32 k = 0; k < OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX; k++)
				sb_printf(&sb, k ? ", {'name': 'd%u', 'label': 'x'}" : "{'name': 'd%u', 'label': 'x'}", (unsigned)k);
			for (u32 k = 0; k < OMCID_LIB_STK_MAX - 1u; k++)
				sb_printf(&ss, ", {'name': 't%u', 'label': 'x', 'maker': 'm', 'software': 's'}", (unsigned)k);
			l = mini_lib(devs, NULL, st);
			expect(l && l->loaded && l->ndev == OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX && l->n - l->ndev == OMCID_LIB_STK_MAX,
			       "persona library: the bounds — 512 shipped devices (516 with the local profiles) and 64 stacks load");
		}
	}
	/* the Huawei stack's extended answer lengths (11 HGU stacks' OMCI_PRO_SetOutMsgLength table) — the
	 * Set refused with 9 first (5), Start / End download 6 / 5, then a Set 1; ma5671a_own states stock2's (a list of results: the
	 * result-only refusals 2 / 4 / 5 / 7 first); the CIG stack's (one Nokia recording) is provisional: held */ /*@ TASKS #745 (W1163, W1164) */
	p = in_lib(base, "huawei");
	expect(p && p->next_len == 7 && p->ext_len[0].actions == 1u << OMCI_ACT_SET && p->ext_len[0].results == 1u << 9 &&
	       p->ext_len[0].len == 5 && p->ext_len[4].actions == 1u << OMCI_ACT_SW_DL_START && p->ext_len[4].len == 6 &&
	       p->ext_len[5].actions == 1u << OMCI_ACT_SW_DL_END && p->ext_len[5].len == 5 &&
	       (p->ext_len[6].actions & 1u << OMCI_ACT_SET) && !p->ext_len[6].results && p->ext_len[6].len == 1 &&
	       !in_lib(base, "zte")->next_len && in_lib(base, "cig")->next_len &&
	       in_lib(base, "cig")->fact_ev[OMCID_PF_EXT_LEN] == OMCID_PEV_PROVISIONAL,
	       "persona library: the Huawei stack's ext_lengths (Set 9 -> 5 first, Start / End download 6 / 5, Set -> 1); the "
	       "ZTE stack states none, the CIG stack's is provisional");
	p = in_lib(base, "ma5671a_own");
	expect(p && p->next_len == 8 && p->ext_len[0].results == (1u << 2 | 1u << 4 | 1u << 5 | 1u << 7) && p->ext_len[0].len == 1 &&
	       (p->ext_len[0].actions & 1u << OMCI_ACT_CREATE) && p->ext_len[1].actions == 1u << OMCI_ACT_CREATE &&
	       !p->ext_len[1].results && p->ext_len[1].len == 3 && p->ext_len[2].results == (1u << 0 | 1u << 3 | 1u << 9) &&
	       (p->ext_len[0].actions & 1u << OMCI_ACT_GET_CURRENT),
	       "persona library: ma5671a_own states stock2's lengths (the result-only refusals 2 / 4 / 5 / 7 -> 1 first, a Create "
	       "3, a Set 0 / 3 / 9 -> 5); the action word get_current_data is the ledger's");
	{
		p = in_lib(base, "cig");
		expect(p && p->next_len >= 1 && p->fact_ev[OMCID_PF_EXT_LEN] == OMCID_PEV_PROVISIONAL,
		       "persona library: the CIG stack's ext_lengths (one Nokia ONT recorded) are stated provisional (the resolver "
		       "holds them)");
	}
	/* the Huawei ONU-G's VALUE rules (`refuse`) and attribute 4's access */ /*@ W1164 */
	{
		const struct omcid_lib_class *c256 = NULL;
		p = in_lib(base, "huawei");
		for (u32 i = 0; p && i < p->nclasses; i++)
			if (p->classes[i].cls.class_id == 256)
				c256 = &p->classes[i];
		expect(c256 && c256->wr_on == 0x1000u && c256->nrefuse == 3 && c256->refuse[0].n == 4 && c256->refuse[0].min == 2 &&
		       c256->refuse[0].max == 255 && c256->refuse[0].result == 3 && !c256->refuse[0].mode &&
		       c256->refuse[2].n == 6 && c256->refuse[2].min == 1 && c256->refuse[2].max == 1 && c256->refuse[2].result == 9 &&
		       c256->refuse[2].mode && p->nmodes == 2 && str_eq(p->modes[c256->refuse[2].mode - 1].name, "huawei"),
		       "persona library: the Huawei ONU-G - attribute 4 RW; attribute 4 above 1 -> 3, attribute 6 = 1 -> 9 in the "
		       "huawei engine's mode `huawei` (its own maker's OLT)");
	}
	mini_end();
}
OMCID_UTEST(t_persona_library);

/* THE OEM TABLE IN FORCE — the library's index names each table; its document is read for the persona in force alone
 * (omcid_library_attach), shared by the entries naming it, and swept with the bases that hold it: the daemon's memory is the
 * index plus the tables in force, however many OEMs the library ships */ /*@ W1303 */
#define AT_SHA "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
static void at_sweep(const struct omcid_persona *const *bases, u32 nb)
{
	const struct omcid_library *live[1] = { omcid_test_library() };
	omcid_library_keep(live, 1, bases, nb);
}

static void t_persona_oem_attach(void)
{
	static const char L[] = "{'format': 4, 'oem_tables': [{'id': 't1', 'sha256': '" AT_SHA "', 'label': 'Table one'}], "
				"'devices': [{'name': 'd1', 'label': 'x', 'evidence': 'provisional', 'oem_tables': {'id': 't1', "
				"'sha256': '" AT_SHA "'}, 'classes': [{'class': 256, 'absent': [6]}]}], "
				"'families': []}";
	/*@ (W1334 C2: every entry of a table document carries its table's actions word) */
	static const char GOOD[] = "{'id': 't1', 'sha256': '" AT_SHA "', 'known_classes': {'v': [2, 256]}, 'classes': [{'class': 5, "
				   "'actions': 384, 'absent': [6]}, {'class': 256, 'actions': 384, 'absent': [7]}]}";
	static const struct { const char *text; const char *want; } BAD[] = {
		{ "", "are absent" },
		{ NULL, "larger than the loader reads" },
		{ "{'id': 't2', 'sha256': '" AT_SHA "', 'known_classes': {'v': [2]}, 'classes': []}", "not the one the library's index" },
		{ "{'id': 't1', 'sha256': '" AT_SHA "', 'label': 'x', 'known_classes': {'v': [2]}, 'classes': []}", "unknown field" },
		/*@ (W1334 C4: the entry states its actions member, so the case is the provisional fact alone — the parser refuses an
		 * entry without the member before the table's facts are judged) */
		{ "{'id': 't1', 'sha256': '" AT_SHA "', 'known_classes': {'v': [2]}, 'classes': [{'class': 5, 'evidence': "
		  "'provisional', 'actions': 384, 'absent': [6]}]}", "of evidence model" },
	};
	struct mfile fs[2] = { { "personas.json", L }, { "oem_tables/" AT_SHA ".json", GOOD } };
	const struct omcid_library *lib = omcid_library_current(), *l;
	const struct omcid_persona *raw, *a, *b, *f = omcid_persona_find("fgw6"), *gr, *gd;
	struct omcid_profile pr;
	u32 docs = 9, n;
	char why[192];
	bool bad = false;
	/* the shipped library: its tables all load; a device naming none is itself; one naming a table merges it, once */
	bad = !omcid_library_check_tables(lib, why, sizeof why) || why[0];
	if (bad)
		printf("    oem attach: %s\n", why);   /* the loader's own reason, so a refused table says why */ /*@ W1323 */
	expect(!bad, "oem attach: every OEM table the shipped library's devices name loads (the build's validator)");
	bad = false;
	gr = omcid_persona_device("g010g_r");
	gd = omcid_persona_device("g010g_d");
	a = omcid_library_attach(gd, why, sizeof why);
	b = omcid_library_attach(gd, NULL, 0);
	expect(f && omcid_library_attach(f, NULL, 0) == f && gr && gd && gd->oem_id && !gd->oem_merged && !gd->nknown && a && a == b &&
	       a != gd && a->oem_merged && a->oem_known && a->nknown > 100 && a->nclasses > gd->nclasses &&
	       omcid_library_attach(a, NULL, 0) == a && omcid_persona_find("g010g_d") == a && str_eq(a->name, "g010g_d"),
	       "oem attach: the library's entry only names its table; the attached copy holds the class set and classes (the same "
	       "copy each time; a device naming none is itself)");
	/*@ the sweep: no holder and no base names a copy -> every copy and every table document goes; the next attach reads it
	 * again (W1310: the running profile and the MIB are holders — none here) */
	omcid_test_persona_set(NULL);
	omcid_persona_mib_bind();
	at_sweep(NULL, 0);
	n = omcid_library_tables_held(&docs, NULL);
	expect(n == 0 && docs == 0, "oem attach: with no base in force no table is held (the copies and the documents freed)");
	a = omcid_library_attach(gd, NULL, 0);
	b = omcid_library_attach(gr, NULL, 0);
	{
		const struct omcid_persona *const live[] = { a };
		n = omcid_library_tables_held(&docs, NULL);
		expect(a && b && n == 2 && docs == 2, "oem attach: two devices on two OEMs' tables -> two copies, two documents");
		at_sweep(live, 1);
		n = omcid_library_tables_held(&docs, NULL);
		expect(n == 1 && docs == 1 && omcid_library_attach(gd, NULL, 0) == a,
		       "oem attach: the sweep keeps the base in force (its copy and its table) and frees the other");
	}
	/* a HOLDER keeps a copy no configuration names — the running profile's base survives a sweep naming no base, and goes
	 * once the profile lets it go and the MIB was rebuilt */ /*@ W1310 */
	at_sweep(NULL, 0);
	a = omcid_library_attach(gd, NULL, 0);
	omcid_test_persona_set(a);
	at_sweep(NULL, 0);
	n = omcid_library_tables_held(&docs, NULL);
	expect(a && n == 1 && docs == 1 && omcid_persona_get() == a && omcid_library_attach(gd, NULL, 0) == a,
	       "oem attach: the running profile holds its base: a sweep naming no base keeps it");
	omcid_test_persona_set(NULL);
	omcid_persona_mib_bind();
	at_sweep(NULL, 0);
	n = omcid_library_tables_held(&docs, NULL);
	expect(n == 0 && docs == 0, "oem attach: let go by the profile and no MIB built on it -> the next sweep frees it");
	/* a library of our own (its files beside it: LOCAL/personas.json, LOCAL/oem_tables/<sha>.json) */
	for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
		fs[1].text = BAD[i].text;
		mfs_set(fs, BAD[i].text && !BAD[i].text[0] ? 1u : 2u);
		l = omcid_library_refresh(MFS_DIR "personas.json", omcid_test_lib_tmpl(), NULL, mfs_read, NULL, NULL);
		raw = l && l->loaded && l->ndev == 1 ? &l->p[0] : NULL;
		why[0] = 0;
		a = raw ? omcid_library_attach(raw, why, sizeof why) : raw;
		omcid_profile_of(&pr, raw, NULL, true, NULL);
		bad = bad || !raw || a || !strstr(why, BAD[i].want) || pr.base || pr.base_by != OMCID_BASE_NONE ||
		      omcid_library_tables_held(&docs, NULL) || docs;
		if (bad)
			printf("    oem attach case %u: %s\n", (unsigned)i, raw ? why : l ? l->error : "no library");
	}
	expect(!bad, "oem attach: a table document absent, too large, of another table, with an unknown field or a provisional "
	       "fact -> no copy, the reason named, no base; nothing held");
	fs[1].text = GOOD;
	mfs_set(fs, 2);
	l = omcid_library_refresh(MFS_DIR "personas.json", omcid_test_lib_tmpl(), NULL, mfs_read, NULL, NULL);
	raw = l && l->loaded && l->ndev == 1 ? &l->p[0] : NULL;
	a = raw ? omcid_library_attach(raw, why, sizeof why) : NULL;
	expect(raw && a && a->nknown == 2 && a->known[1] == 256 && a->nclasses == 2 && a->classes[0].cls.class_id == 5 &&
	       a->classes[0].lib && a->classes[1].cls.class_id == 256 && !a->classes[1].lib && (a->classes[1].absent & 0x0400u) &&
	       !(a->classes[1].absent & 0x0200u),
	       "oem attach: the document's class set and entries merged; the entry's own class 256 in place of the table's");
	mfs_set(NULL, 0);
	omcid_test_lib_sweep();   /* (the tests' library current again; ours and its copy freed) */
	n = omcid_library_tables_held(&docs, NULL);
	expect(omcid_library_current() == lib && n == 0 && docs == 0,
	       "oem attach: the library swept -> the copies of its entries go with it");
}
#undef AT_SHA
OMCID_UTEST(t_persona_oem_attach);

/* ------------------------------------------------------------------------------- THE LOCAL PROFILES AND THE CACHE
 * /etc/omci-ng/models/x_<name>.json through the caller's lister: a device of the library after the shipped ones, its
 * evidence forced provisional, its template beside it; at most 4; a file that does not load disables ONLY itself and is
 * named. A reload of unchanged files is the same library; the sweep frees what no live configuration holds — an install /
 * remove cycle repeats without a bound */ /*@ W1189 §1.2 */
#define L_ONE "{'format': 4, 'device': {'name': 'x_one', 'label': 'Local one', 'evidence': 'model', " \
	      "'evidence_from': ['firmware'], 'family': 'huawei', " \
	      "'match': [{'vendor_id': 'PTIN', 'equipment_id_prefix': 'GR141IG'}], 'label_values': {'vendor_id': 'LOCA'}, " \
	      "'omcc': 128, 'known_classes': {'v': [2, 256], 'evidence': 'provisional'}, 'unsupported': 'refuse'}}"
#define L_TWO "{'format': 4, 'device': {'name': 'x_two', 'label': 'Local two', " \
	      "'mib_text': '# a comment\\n256 0 LOCA 0 0 0 0\\n\\n257 0 x 160\\n', 'router_point': 11}}"
#define L_TWO_MIB "{'format': 4, 'device': {'name': 'x_two', 'label': 'Local two', 'mib': 'x_two.ini', 'router_point': 11}}"
/*@ a cell's words at the loader's bound (255 bytes: vstr's buffer) and one byte past it (W1334 part O6b: the text one byte past
 * wrote its terminator one byte past the loader's buffer until then — ASan's stack-buffer-overflow) */
#define L_W16 "abcdefghijklmnop"
#define L_W64 L_W16 L_W16 L_W16 L_W16
#define L_W255 L_W64 L_W64 L_W64 L_W16 L_W16 L_W16 "abcdefghijklmno"
#define L_WORDS(name, w) "{'format': 4, 'device': {'name': '" name "', 'label': 'x', 'cells': {'256.4': {'not_known': '" w "'}}}}"

/*@ one profile document ('…' JSON) checked against lib (ONE file: its template inline, W1334 part O6b) */
static bool chk_profile(const struct omcid_library *lib, const char *json, struct omcid_lib_local *res)
{
	static char x[4096];
	strlcpy(x, json, sizeof x);
	q(x);
	(void)omcid_test_fmt4(x, sizeof x);
	return omcid_library_check_profile(lib, NULL, x, (u32)strlen(x), res);
}

_Static_assert(OMCID_LIB_LOCAL_TEXT_MAX == 448u * 1024u, "the refusal t_persona_local names: larger than 448 KiB");
static void t_persona_local(void)
{
	const struct omcid_library *base = omcid_test_library(), *l, *l2;
	const struct omcid_persona *p;
	const struct omcid_lib_local *r;
	u32 texts = 0;
	char t[200];
	{
		static const struct mfile fs[] = { { "x_two.json", L_TWO }, { "x_two.ini", "256 0 OLDF 0 0 0 0\n" },
						   { "x_one.json", L_ONE }, { "notes.txt", "nothing" } };
		mfs_set(fs, ARRAY_LEN(fs));
		l = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
		expect(l && l->loaded && l->ndev == base->ndev + 2 && l->n == base->n + 2 && l->nlocal == 2 && !l->local_more &&
		       str_eq(l->p[base->ndev].name, "x_one") && str_eq(l->p[base->ndev + 1].name, "x_two") &&
		       l->p[l->ndev].kind == OMCID_PK_FAMILY && str_eq(l->p[0].name, base->p[0].name),
		       "persona local: two local profiles are devices of the library — after the shipped devices, in name order, "
		       "before the stacks");
		r = local_row(l, "x_one.json");
		expect(r && r->loaded && str_eq(r->name, "x_one") && !r->error[0] && local_row(l, "x_two.json") &&
		       local_row(l, "x_two.json")->loaded && !local_row(l, "notes.txt") && !local_row(l, "x_two.ini"),
		       "persona local: each profile file is named (file, device, loaded); a template file beside it and any other file "
		       "are no profile");
		p = in_lib(l, "x_one");
		expect(p && p->local && p->evidence == OMCID_PEV_PROVISIONAL && !p->evidence_from && p->nids == 1 &&
		       !omcid_persona_automatic(p) &&
		       str_eq(p->family_name, "huawei") && omcid_test_cnum(p, "257.2") == 128 && p->unsupported == OMCID_UNSUP_REFUSE && p->nknown == 2 &&
		       p->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL &&
		       str_eq(omcid_test_ctext(p, "256.1"), "LOCA") && !in_lib(l, "fgw6")->local,
		       "persona local: a local device's evidence is forced provisional (its file said model) and confirmed from "
		       "nothing (its file said firmware: W1208): never automatic, every fact applied; it names a shipped stack");
		p = in_lib(l, "x_two");
		expect(p && p->local && p->mib && str_eq(p->mib_file, "x_two.ini") && str_eq(p->mib, "256 0 LOCA 0 0 0 0\n257 0 x 160\n") &&
		       p->router_cls == 11, "persona local: a local template device carries its template inline (mib_text; named "
		       "<name>.ini) — a template file beside it is not read");
		/* the configuration: chosen by name only, whatever the identity says */
		if (l && l->loaded) {
			static struct omcid_cfg c;
			static const struct pkv id[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
							 { NULL, NULL } };
			static const struct pkv byname[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
							     { "gpon.onu.persona", "x_one" }, { NULL, NULL } };
			p_resolve(&c, id);
			expect(c.prof.base && str_eq(c.prof.base->name, "fgw6") && c.prof.base_by == OMCID_BASE_IDENTITY,
			       "persona local: the identity still chooses the shipped device (a local profile is never automatic)");
			p_resolve(&c, byname);
			expect(c.prof.base && str_eq(c.prof.base->name, "x_one") && c.prof.base->local && c.prof.base_by == OMCID_BASE_OWNER &&
			       !c.prof.base_bad && c.prof.idmatch == 1 && c.id.omcc == 128 && c.lib == l,
			       "persona local: gpon.onu.persona names it (the option's validator takes the local names)");
			expect(strstr(doc_of(&c), "\"local\":[{\"file\":\"x_one.json\",\"name\":\"x_one\",\"loaded\":true,\"error\":null}") &&
			       strstr(doc_of(&c), "\"base\":{\"by\":\"owner\",\"local\":true"),
			       "persona local: the document's library.local[] names each file; the base in force is the local one");
			omcid_test_lib_base();
		}
		omcid_test_lib_sweep();
	}
	/* a file that does not load disables ONLY itself, and says why */
	{
		static const struct { const char *file, *text, *ini, *why; } bad[] = {
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_bad', 'label': 'x', 'bogus': 1}}", NULL, "unknown field \"bogus\"" },
			{ "x_bad.json", "{'format': 4,", NULL, "not one JSON object" },
			/*@ W1334 Part 4: a local profile r681-r683 installed — either form of its software versions — is refused with ONE plain
			 * reason, named in local[] by its file; another format is not format 4 */
			{ "x_bad.json", "{'format': 3, 'device': {'name': 'x_bad', 'label': 'x', 'label_values': {'sw_version': 'V1'}}}", NULL,
			  "made by an earlier firmware: make it again on this one" },
			{ "x_bad.json", "{'format': 3, 'device': {'name': 'x_bad', 'label': 'x', 'sw_images': [{'version': 'V1'}]}, 'use': 1}",
			  NULL, "made by an earlier firmware: make it again on this one" },
			{ "x_bad.json", "{'format': 5, 'device': {'name': 'x_bad', 'label': 'x'}}", NULL, "not format 4" },
			{ "x_bad.json", "{'format': 4, 'devices': []}", NULL, "the profile: unknown field \"devices\"" },
			{ "x_bad.json", "{'format': 4}", NULL, "\"device\" is missing" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'fgw6', 'label': 'x'}}", NULL, "the device's name must start x_" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_', 'label': 'x'}}", NULL, "the device's name must start x_" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_other', 'label': 'x'}}", NULL, "its file must be x_other.json" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_bad', 'label': 'x', 'family': 'nobody'}}", NULL,
			  "family \"nobody\" is not a family of the library" },
			/* ONE file — a template is carried inline (mib_text), never named by `mib` (a shipped name or
			 * the old x_<name>.ini beside it alike) */ /*@ W1334 part O6b */
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_bad', 'label': 'x', 'mib': 'fgw6.ini'}}", NULL,
			  "mib: a profile document carries its template inline (mib_text)" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_bad', 'label': 'x', 'mib': 'x_bad.ini'}}", "256 0 OLDF\n",
			  "mib: a profile document carries its template inline (mib_text)" },
			{ "x_bad.json", "{'format': 4, 'device': {'name': 'x_bad', 'label': 'x', 'mib_text': 5}}", NULL,
			  "mib_text must be a template's text of at most 32 KiB" },
			{ "x_bad.json", "{'format': 4, 'kind': 'export', 'device': {'name': 'x_bad', 'label': 'x'}}", NULL,
			  "the profile: unknown field \"kind\"" },
			{ "x_bad.json", NULL, NULL, "larger than 448 KiB" },   /* (OMCID_LIB_LOCAL_TEXT_MAX) */
			{ "x_bad.json", L_WORDS("x_bad", L_W255 "p"), NULL, "per_unit / not_known must be a text of at most 255 characters" },
			{ "x_bad.json", "", NULL, "empty" },
		};
		for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
			struct mfile fs[] = { { "x_one.json", L_ONE }, { bad[i].file, bad[i].text }, { "x_bad.ini", bad[i].ini },
					      { "x_two.json", L_TWO } };
			if (!bad[i].ini)
				fs[2] = fs[3];   /* (no template file beside it) */
			mfs_set(fs, bad[i].ini ? ARRAY_LEN(fs) : 3);
			l = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
			r = local_row(l, bad[i].file);
			snprintf(t, sizeof t, "persona local refuses: %s — and loads the others", bad[i].why);
			expect(l && l->loaded && l->ndev == base->ndev + 2 && in_lib(l, "x_one") && in_lib(l, "x_two") && in_lib(l, "fgw6") &&
			       !in_lib(l, "x_bad") && l->nlocal == 3 && r && !r->loaded && strstr(r->error, bad[i].why) != NULL, t);
			if (r && !strstr(r->error, bad[i].why))
				SAY("  persona local: case %u: \"%s\" (wanted \"%s\")\n", (unsigned)i, r->error, bad[i].why);
			omcid_test_lib_sweep();
		}
	}
	/* the control of the words' bound above: 255 bytes load */
	{
		struct mfile fs[] = { { "x_one.json", L_ONE }, { "x_wd.json", L_WORDS("x_wd", L_W255) } };
		mfs_set(fs, 2);
		l = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
		r = local_row(l, "x_wd.json");
		expect(l && l->loaded && in_lib(l, "x_wd") && r && r->loaded, "persona local: a cell's words at the loader's bound (255 "
		       "bytes) load");
		if (r && !r->loaded)
			SAY("  persona local: the words at their bound: %s\n", r->error);
		omcid_test_lib_sweep();
	}
	/*@ a file whose name is no local document's (x_<name>.json): COUNTED, never named — its name is no text the loader took, so
	 * no status document quotes it (W1334 part O6b; §5.6 THE STATUS DOCUMENTS (4)); the others load */
	{
		static const char *const FOREIGN[] = { "x_Bad.json", "fgw6.json",
						       "a name of the directory far longer than any local document's own name.json" };
		for (u32 i = 0; i < ARRAY_LEN(FOREIGN); i++) {
			struct mfile fs[] = { { "x_one.json", L_ONE }, { FOREIGN[i], "{'format': 4, 'device': {'name': 'x_bad'}}" } };
			mfs_set(fs, 2);
			l = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
			snprintf(t, sizeof t, "persona local: a file named %.40s… is counted, never named — the others load", FOREIGN[i]);
			expect(l && l->loaded && in_lib(l, "x_one") && l->nlocal == 1 && l->local_more == 1 && !local_row(l, FOREIGN[i]), t);
			omcid_test_lib_sweep();
		}
	}
	/* at most 4 are read (the first four in name order); every further one is named, up to 8, then counted */
	{
		static char names[12][16], texts12[12][96];
		static struct mfile fs[12];
		u32 loaded = 0, refused = 0;
		for (u32 i = 0; i < 12; i++) {
			snprintf(names[i], sizeof names[i], "x_p%02u.json", (unsigned)(11 - i));
			snprintf(texts12[i], sizeof texts12[i], "{'format': 4, 'device': {'name': 'x_p%02u', 'label': 'p'}}", (unsigned)(11 - i));
			fs[i] = (struct mfile){ names[i], texts12[i] };
		}
		mfs_set(fs, 12);
		l = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
		for (u32 i = 0; l && i < l->nlocal; i++) {
			loaded += l->local[i].loaded;
			refused += !l->local[i].loaded && strstr(l->local[i].error, "more local profiles than the library takes") != NULL;
		}
		expect(l && l->loaded && l->ndev == base->ndev + OMCID_LIB_LOCAL_MAX && in_lib(l, "x_p00") && in_lib(l, "x_p03") &&
		       !in_lib(l, "x_p04") && l->nlocal == OMCID_LIB_LOCAL_SHOWN && loaded == 4 && refused == 4 && l->local_more == 4,
		       "persona local: 12 profiles -> the first 4 by name load, 4 more are named as not read, 4 are counted");
		omcid_test_lib_sweep();
	}
	/* the directory itself: absent = no local profile; unreadable = said, the shipped library loads */
	mfs_set(NULL, 0);
	l = omcid_test_lib_load(NULL, "NOWHERE/", mfs_read, mfs_list);
	expect(l && l->loaded && l->ndev == base->ndev && !l->nlocal, "persona local: no directory -> the shipped library alone");
	omcid_test_lib_sweep();

	/* ONE PROFILE DOCUMENT CHECKED, nothing installed (the import's check): a local profile, an export document */
	{
		struct omcid_lib_local res;
		static char x[2048];
#define CHK(json) chk_profile(base, json, &res)
		u32 nv = omcid_library_cached(&texts);
		expect(CHK(L_ONE) && res.loaded && str_eq(res.name, "x_one") && !res.error[0] &&
		       CHK(L_TWO) && str_eq(res.name, "x_two"),
		       "persona check: a local profile is checked against the installed library (its template inline)");
		expect(!CHK(L_TWO_MIB) && strstr(res.error, "a profile document carries its template inline (mib_text)") &&
		       str_eq(res.name, "x_two") && !res.loaded, "persona check: refused with the loader's own sentence, the device named");
		expect(CHK("{'format': 4, 'kind': 'export', 'made_with': 'r681', 'device': {'name': 'x_exp', 'label': 'An export', "
			   "'family': 'broadcom', 'evidence': 'provisional', 'mib_text': '256 0 LOCA\\n257 0 x\\n', 'router_point': 11, "
			   "'label_values': {'vendor_id': 'PTIN'}, 'unsupported': 'success'}, 'based_on': {'name': 'fgw6', 'key': "
			   "'0123456789abcdef', 'label': 'x'}, 'changes': [{'field': 'quirks', 'row': '+unknown_class_4'}], "
			   "'line': {'operator': 'Op', 'country': 'PT', 'olt': "
			   "null}, 'verdict': {'o5': true}}") && str_eq(res.name, "x_exp"),
		       "persona check: an export document — its own members beside the device, the template inline (mib_text)");
		/*@ (W1334 part O6b: the family's switches are folded into the model document — an export carrying r683's stack rows
		 * is refused by name) */
		expect(!CHK("{'format': 4, 'kind': 'export', 'device': {'name': 'x_exp', 'label': 'x'}, 'stack_rows': ['+family.policy']}") && strstr(res.error, "unknown field \"stack_rows\"") &&
		       !CHK("{'format': 4, 'kind': 'import', 'device': {'name': 'x_exp', 'label': 'x'}}") &&
		       strstr(res.error, "kind must be \"export\"") &&
		       !CHK("{'format': 4, 'kind': 'export', 'device': {'name': 'x_exp', 'label': 'x', 'mib': 'x_exp.ini', 'mib_text': "
			    "'256 0'}}") && strstr(res.error, "a profile document carries its template inline (mib_text)") &&
		       !CHK("{'format': 4, 'kind': 'export', 'device': {'name': 'x_exp', 'label': 'x'}, 'serial': 'PTIN12345678'}") &&
		       strstr(res.error, "unknown field \"serial\"") &&
		       !CHK("{'format': 4, 'kind': 'export', 'device': {'name': 'x_exp', 'label': 'x'}, 'changes': 'none'}") &&
		       strstr(res.error, "changes must be a list"),
		       "persona check: an export's fence — a stack row of another scope, another kind, two templates, an unknown member");
		strlcpy(x, L_ONE, sizeof x);
		q(x);
		(void)omcid_test_fmt4(x, sizeof x);
		expect(!omcid_library_check_profile(base, "x_else.json", x, (u32)strlen(x), &res) &&
		       strstr(res.error, "its file must be x_one.json") &&
		       omcid_library_check_profile(base, "x_one.json", x, (u32)strlen(x), NULL) &&
		       !omcid_library_check_profile(NULL, NULL, x, (u32)strlen(x), &res) && strstr(res.error, "not loaded"),
		       "persona check: the file name it would be installed under is the device's; no library, no check");
		/*@ (W1334 part O6b: a name no local document has is refused, never copied — res.file holds a local name whole or none) */
		expect(!omcid_library_check_profile(base, "a name far longer than a local document's own x_one.json", x, (u32)strlen(x),
						    &res) && strstr(res.error, "not a local profile's file name") && !res.file[0],
		       "persona check: a file name that is no local document's is refused, not copied");
		expect(omcid_library_cached(&texts) == nv && !in_lib(omcid_library_current(), "x_one"),
		       "persona check: nothing is kept or installed");
		/* a model's identity is its CELLS — a document stating it the older ways (label_values.sw_version /
		 * sw_version2, label_values beside sw_images) is refused by name; the older form's reader is gone */ /*@ W1382 (W1334 §5.5) */
#define L_OLD "{'format': 4, 'device': {'name': 'x_old', 'label': 'Older', 'label_values': {'vendor_id': 'LOCA', " \
	      "'sw_version': 'OLD-S0', 'sw_version2': 'OLD-S1'}}}"
#define L_NEW "{'format': 4, 'device': {'name': 'x_new', 'label': 'Newer', 'label_values': {'vendor_id': 'LOCA'}, " \
	      "'sw_images': [{'image': 0, 'version': '4e45572d53300000000000000000'}, {'image': 1, 'version': '4e45572d53310000000000000000'}]}}"
		expect(!CHK(L_OLD) && !res.loaded && strstr(res.error, "label_values"),
		       "persona check: the older form (label_values.sw_version) is refused, by name");
		expect(CHK(L_NEW) && res.loaded,
		       "persona check: a profile document whose identity the cells carry loads");
		expect(!CHK("{'format': 4, 'kind': 'export', 'device': {'name': 'x_exp', 'label': 'x', 'label_values': {'sw_version': "
			   "'EXP-S0'}}}") && strstr(res.error, "label_values"),
		       "persona check: an export document of the older form is refused too, by name");
		expect(!CHK("{'format': 4, 'device': {'name': 'x_old', 'label': 'x', 'label_values': {'sw_version': 'V1'}, 'sw_images': "
			    "[{'image': 0, 'version': '5631000000000000000000000000'}]}}") && strstr(res.error, "label_values") &&
		       !CHK("{'format': 4, 'device': {'name': 'x_old', 'label': 'x', 'label_values': {'sw_version': 'V1'}, 'sw_images': "
			    "[{'image': 0, 'version': '5631000000000000000000000000', 'committed': 1, 'active': 1, 'valid': 1}, {'image': 1, 'version': '5632000000000000000000000000', "
			    "'committed': 0, 'active': 0, 'valid': 1}]}}") && strstr(res.error, "label_values"),
		       "persona local: the older software versions beside the images' cells are refused (one carrier)");
		{
			static const struct mfile fo[] = { { "x_old.json", L_OLD }, { "x_new.json", L_NEW } };
			const struct omcid_library *lo;
			const struct omcid_persona *po, *pn;
			mfs_set(fo, ARRAY_LEN(fo));
			lo = omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);
			po = in_lib(lo, "x_old");
			pn = in_lib(lo, "x_new");
			expect(lo && lo->loaded && lo->nlocal == 2 && !po && pn && local_row(lo, "x_old.json") &&
			       !local_row(lo, "x_old.json")->loaded && strstr(local_row(lo, "x_old.json")->error, "label_values") &&
			       local_row(lo, "x_new.json")->loaded,
			       "persona local: an installed profile of the older form is listed refused, its reason named; one in the cells "
			       "loads");
			expect(!po && pn && str_eq(omcid_test_ctext(pn, "7.0.1"), "NEW-S0") &&
			       str_eq(omcid_test_ctext(pn, "7.1.1"), "NEW-S1") && !omcid_persona_picture(pn),
			       "persona local: the cells give the owner's software versions as written, no ME 7 picture");
			mfs_set(NULL, 0);
			(void)omcid_test_lib_load(NULL, MFS_DIR, mfs_read, mfs_list);   /* (the shipped library alone is current again) */
		}
#undef L_OLD
#undef L_NEW
#undef CHK
	}

	/* THE CACHE: unchanged files -> the SAME library (configuration copies keep pointers into it); a changed one is another;
	 * the sweep (the daemon's, after each refresh) frees every library no live configuration holds, and its parsed texts */
	{
		static const struct mfile one[] = { { "x_one.json", L_ONE } };
		static char cyc[32][160];
		const struct omcid_library *live[2] = { base, NULL };
		u32 nv0, nt0 = 0, nv, bad = 0;
		omcid_library_keep(live, 1, NULL, 0);   /* (what earlier tests left in the cache goes; the tests' library stays) */
		nv0 = omcid_library_cached(&nt0);
		mfs_set(NULL, 0);
		l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
		expect(l == base && nv0 == 1 && nt0 == 1, "persona cache: the shipped file with no local profile is the library the "
		       "tests loaded (one library, one parsed text)");
		mfs_set(one, 1);
		l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
		l2 = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
		nv = omcid_library_cached(&texts);
		expect(l && l != base && l == l2 && omcid_library_current() == l && in_lib(l, "x_one") && nv == 2 && texts == 2,
		       "persona cache: a local profile installed -> another library; unchanged files -> the same one (the shipped text "
		       "parsed once: two libraries, two texts)");
		/* a configuration resolved with it keeps it alive across the next refresh and the sweep */
		{
			static struct omcid_cfg c;
			static const struct pkv byname[] = { { "gpon.onu.persona", "x_one" }, { NULL, NULL } };
			p_resolve(&c, byname);
			mfs_set(NULL, 0);
			l2 = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
			live[1] = c.lib;
			omcid_library_keep(live, 2, NULL, 0);
			expect(l2 == base && c.lib == l && c.prof.base && str_eq(c.prof.base->name, "x_one") &&
			       str_eq(c.prof.base->label, "Local one") &&
			       omcid_library_cached(&texts) == 2 && texts == 2,
			       "persona cache: the profile removed -> the first library again; the library a live configuration holds is kept "
			       "(its device still read)");
			live[1] = NULL;
			omcid_library_keep(live, 2, NULL, 0);
			expect(omcid_library_cached(&texts) == 1 && texts == 1,
			       "persona cache: no configuration holds it any more -> freed, with its parsed text");
		}
		/* 32 install / remove cycles, each a profile of another content, in one process: none refused, nothing piles up */
		for (u32 i = 0; i < 32; i++) {
			struct mfile f[1];
			snprintf(cyc[i], sizeof cyc[i], "{'format': 4, 'device': {'name': 'x_cyc', 'label': 'cycle %u', 'omcc': %u}}",
				 (unsigned)i, (unsigned)(128 + i));
			f[0] = (struct mfile){ "x_cyc.json", cyc[i] };
			mfs_set(f, 1);
			l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
			p = in_lib(l, "x_cyc");
			snprintf(t, sizeof t, "cycle %u", (unsigned)i);
			live[1] = l;
			omcid_library_keep(live, 2, NULL, 0);
			bad += !(l && l != base && l->loaded && p && str_eq(p->label, t) && omcid_test_cnum(p, "257.2") == (int)(128 + i) &&
				 omcid_library_cached(&texts) == 2 && texts == 2);
			mfs_set(NULL, 0);
			l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
			live[1] = NULL;
			omcid_library_keep(live, 2, NULL, 0);
			bad += !(l == base && omcid_library_cached(&texts) == 1 && texts == 1);
		}
		expect(!bad, "persona cache: 32 install / remove cycles in one process — each loads its own content, the cache frees "
		       "the last (one library and one text after each)");
		/* without a sweep nothing is refused either (the bound of 8 libraries is gone); one sweep frees them all */
		bad = 0;
		for (u32 i = 0; i < 32; i++) {
			struct mfile f[1] = { { "x_cyc.json", cyc[i] } };
			mfs_set(f, 1);
			l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
			bad += !(l && l->loaded && in_lib(l, "x_cyc") && omcid_test_cnum(in_lib(l, "x_cyc"), "257.2") == (int)(128 + i));
		}
		nv = omcid_library_cached(&texts);
		mfs_set(NULL, 0);
		l = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), MFS_DIR, mfs_read, mfs_list, NULL);
		omcid_library_keep(live, 1, NULL, 0);
		expect(!bad && nv == 33 && texts == 33 && l == base && omcid_library_cached(&texts) == 1 && texts == 1,
		       "persona cache: 32 distinct libraries without a sweep all load (no bound); one sweep frees every one of them");
		omcid_test_lib_base();
	}
	mfs_set(NULL, 0);
}
OMCID_UTEST(t_persona_local);

/*@ ------------------------------------------------------------------------------- THE ROW GRAMMAR (W1189 §1.3, omng_prof_rows.h)
 * one parser for the owner's row options, the loader's words and the registry's per-item check: the vectors (accepted with
 * their canonical text, refused), parse(format(r)) == r, and each word table tied to its user — the quirk words to the
 * loader's bits, the action words to the ledger's names and to the loader's fixed answers */
static void t_persona_rows(void)
{
	static const struct { u8 kind; const char *item, *canon; } V[] = {   /* canon NULL = refused */
		{ OMNG_PROW_POLICY, "unknown_class=4", "unknown_class=4" },
		{ OMNG_PROW_POLICY, "dyn_pwr_later=off", "dyn_pwr_later=off" },
		{ OMNG_PROW_POLICY, "ext_vlan_tpid_8100=on", "ext_vlan_tpid_8100=on" },
		{ OMNG_PROW_POLICY, "iop_mask=0x10", "iop_mask=16" },
		{ OMNG_PROW_POLICY, "unknown_class", NULL },
		{ OMNG_PROW_POLICY, "=", NULL },
		{ OMNG_PROW_POLICY, "", NULL },
		{ OMNG_PROW_POLICY, "cp_version_onu_g=on", NULL },
		{ OMNG_PROW_POLICY, "Unknown_class=4", NULL },
		{ OMNG_PROW_POLICY, "unknown_class=4 ", NULL },
		{ OMNG_PROW_POLICY, " unknown_class=4", NULL },
		{ OMNG_PROW_POLICY, "unknown_class=5", NULL },
		{ OMNG_PROW_POLICY, "+unknown_class_4", NULL },   /*@ (r683's quirk grammar: retired with its option, W1334 §5.6) */
		{ OMNG_PROW_ANSWER, "7.get=0", "7.get=0" },
		{ OMNG_PROW_ANSWER, "65535.get_current_data.65535=9", "65535.get_current_data.65535=9" },
		{ OMNG_PROW_ANSWER, "0.create.0=7", "0.create.0=7" },
		{ OMNG_PROW_ANSWER, "007.set_table.01=3", "7.set_table.1=3" },
		{ OMNG_PROW_ANSWER, "256.get_next=1", "256.get_next=1" },
		{ OMNG_PROW_ANSWER, "256.delete=2", "256.delete=2" },
		{ OMNG_PROW_ANSWER, "256.test=4", "256.test=4" },
		{ OMNG_PROW_ANSWER, "256.set=5", "256.set=5" },
		{ OMNG_PROW_ANSWER, "256.set=6", "256.set=6" },
		{ OMNG_PROW_ANSWER, "256.set=8", NULL },
		{ OMNG_PROW_ANSWER, "256.set=10", NULL },
		{ OMNG_PROW_ANSWER, "256.set=", NULL },
		{ OMNG_PROW_ANSWER, "256.set", NULL },
		{ OMNG_PROW_ANSWER, "65536.set=0", NULL },
		{ OMNG_PROW_ANSWER, "256.set.65536=0", NULL },
		{ OMNG_PROW_ANSWER, "256.set.=0", NULL },
		{ OMNG_PROW_ANSWER, "256.get_current=0", NULL },
		{ OMNG_PROW_ANSWER, "256.mib_reset=0", NULL },
		{ OMNG_PROW_ANSWER, "256.SET=0", NULL },
		{ OMNG_PROW_ANSWER, ".set=0", NULL },
		{ OMNG_PROW_ANSWER, "256 .set=0", NULL },
		{ OMNG_PROW_ANSWER, "256.set=0 ", NULL },
		{ OMNG_PROW_ANSWER, "0x100.set=0", NULL },
		{ OMNG_PROW_ANSWER, "-1.set=0", NULL },
		{ OMNG_PROW_ANSWER, "000256.set=0", NULL },
		/* /MASK — 0x and 1-4 hex digits, 0x0001-0xffff, only for an action whose request carries an attribute mask */ /*@ W1208 */
		{ OMNG_PROW_ANSWER, "281.set/0x0080=0", "281.set/0x0080=0" },
		{ OMNG_PROW_ANSWER, "281.set/0x80=0", "281.set/0x0080=0" },
		{ OMNG_PROW_ANSWER, "256.set.0/0X0400=2", NULL },
		{ OMNG_PROW_ANSWER, "256.set.0/0x0400=2", "256.set.0/0x0400=2" },
		{ OMNG_PROW_ANSWER, "256.get/0xFFFF=6", "256.get/0xffff=6" },
		{ OMNG_PROW_ANSWER, "256.get_next/0x1=1", "256.get_next/0x0001=1" },
		{ OMNG_PROW_ANSWER, "256.get_current_data/0x8000=0", "256.get_current_data/0x8000=0" },
		{ OMNG_PROW_ANSWER, "49.set_table.3/0x4000=3", "49.set_table.3/0x4000=3" },
		{ OMNG_PROW_ANSWER, "281.set/0x0000=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/0x10000=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/0x=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/128=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/0x0g=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/=0", NULL },
		{ OMNG_PROW_ANSWER, "281.set/0x0080.1=0", NULL },
		{ OMNG_PROW_ANSWER, "281.create/0x0080=0", NULL },
		{ OMNG_PROW_ANSWER, "281.delete/0x0080=0", NULL },
		{ OMNG_PROW_ANSWER, "281.test/0x0080=0", NULL },
		{ OMNG_PROW_ATTR, "256.4=rw", "256.4=rw" },
		{ OMNG_PROW_ATTR, "256.16=r", "256.16=r" },
		{ OMNG_PROW_ATTR, "257.01=absent", "257.1=absent" },
		{ OMNG_PROW_ATTR, "0.1=present", "0.1=present" },
		{ OMNG_PROW_ATTR, "256.0=rw", NULL },
		{ OMNG_PROW_ATTR, "256.17=rw", NULL },
		{ OMNG_PROW_ATTR, "256.4=RW", NULL },
		{ OMNG_PROW_ATTR, "256.4=rws", NULL },
		{ OMNG_PROW_ATTR, "256.4", NULL },
		{ OMNG_PROW_ATTR, "256=absent", NULL },
		{ OMNG_PROW_ATTR, "256.4=", NULL },
		{ OMNG_PROW_ATTR, "256.004=rw", NULL },
		{ OMNG_PROW_ATTR, "65536.4=rw", NULL },
		{ OMNG_PROW_CLASS, "441=absent", "441=absent" },
		{ OMNG_PROW_CLASS, "00441=present", "441=present" },
		{ OMNG_PROW_CLASS, "441=r", NULL },
		{ OMNG_PROW_CLASS, "441=rw", NULL },
		{ OMNG_PROW_CLASS, "441", NULL },
		{ OMNG_PROW_CLASS, "441.1=absent", NULL },
		{ OMNG_PROW_CLASS, "=absent", NULL },
		{ OMNG_PROW_CLASS, "65536=absent", NULL },
		{ OMNG_PROW_SWITCH, "+family.ext_lengths", "+family.ext_lengths" },
		{ OMNG_PROW_SWITCH, "-model.known_classes", "-model.known_classes" },
		{ OMNG_PROW_SWITCH, "-family.refusals", "-family.refusals" },
		{ OMNG_PROW_SWITCH, "+family.omcc", "+family.omcc" },
		{ OMNG_PROW_SWITCH, "+model.fixed_answers", "+model.fixed_answers" },
		{ OMNG_PROW_SWITCH, "+family.absent_classes", "+family.absent_classes" },
		{ OMNG_PROW_SWITCH, "-family.policy", "-family.policy" },
		{ OMNG_PROW_SWITCH, "family.refusals", NULL },
		{ OMNG_PROW_SWITCH, "+refusals", NULL },
		{ OMNG_PROW_SWITCH, "+module.refusals", NULL },
		{ OMNG_PROW_SWITCH, "+family.sink_classes", NULL },   /* (a model's plain field: no switch names it) */
		{ OMNG_PROW_SWITCH, "+family.", NULL },
		{ OMNG_PROW_SWITCH, "+.refusals", NULL },
		{ OMNG_PROW_SWITCH, "+family.refusals.x", NULL },
		{ OMNG_PROW_SWITCH, "+Family.refusals", NULL },
		{ OMNG_PROW_SWITCH, "-stack.refusals", NULL },   /*@ (r683's scopes and its word quirks: retired, W1334 §5.6) */
		{ OMNG_PROW_SWITCH, "-family.quirks", NULL },
	};
	u32 bad_accept = 0, bad_refuse = 0, bad_canon = 0, bad_round = 0, bad_why = 0, nq = 0, bits = 0, nacc = 0;
	const char *const *aw = omng_prow_action_words();
	char t[160], why[200];
	for (u32 i = 0; i < ARRAY_LEN(V); i++) {
		struct omng_prow r, r2;
		bool ok = omng_prow_parse((enum omng_prow_kind)V[i].kind, V[i].item, &r, why, sizeof why);
		if (!V[i].canon) {
			bad_refuse += ok;
			/* a refusal says why in plain words: no reference to a file, a task or a spec */
			bad_why += !ok && (strlen(why) < 20 || strlen(why) > 160 || strstr(why, "omng_") || strstr(why, "W1189") ||
					   strstr(why, "#"));
			if (ok)
				SAY("  persona rows: accepted \"%s\"\n", V[i].item);
			continue;
		}
		nacc++;
		bad_accept += !ok;
		if (!ok) {
			SAY("  persona rows: refused \"%s\": %s\n", V[i].item, why);
			continue;
		}
		omng_prow_format(&r, t, sizeof t);
		bad_canon += !str_eq(t, V[i].canon) || r.kind != V[i].kind;
		bad_round += !omng_prow_parse((enum omng_prow_kind)V[i].kind, t, &r2, NULL, 0) || memcmp(&r, &r2, sizeof r);
	}
	expect(!bad_accept && nacc >= 20, "persona rows: every row of the grammar is taken (policy, answer, attr, class, fact)");
	expect(!bad_refuse, "persona rows: what is no row is refused (a blank, another case, a number out of range, an action or "
	       "a word the tables lack, the retired quirk word and the old action word)");
	expect(!bad_why, "persona rows: a refusal says why in one plain sentence (at most 160 characters, no reference)");
	expect(!bad_canon, "persona rows: the canonical text (no leading zero) and the row's kind");
	expect(!bad_round, "persona rows: parse(format(r)) == r");
	{
		struct omng_prow r;
		bool ok = omng_prow_parse(OMNG_PROW_ANSWER, "257.get_current_data.3=5", &r, NULL, 0);
		expect(ok && r.kind == OMNG_PROW_ANSWER && r.cls == 257 && r.action == OMNG_PACT_GET_CURRENT_DATA && !r.any_inst &&
		       r.inst == 3 && r.result == 5 && !r.on && !r.word && !r.attr && !r.access && !r.scope && !r.mask &&
		       omng_prow_parse(OMNG_PROW_ANSWER, "281.set.0/0x0080=0", &r, NULL, 0) && r.mask == 0x0080 && !r.any_inst &&
		       r.action == OMNG_PACT_SET && !r.result &&
		       omng_prow_parse(OMNG_PROW_ANSWER, "257.test=0", &r, NULL, 0) && r.any_inst && !r.inst && r.action == OMNG_PACT_TEST &&
		       omng_prow_parse(OMNG_PROW_ATTR, "256.4=absent", &r, NULL, 0) && r.cls == 256 && r.attr == 4 &&
		       r.access == OMNG_PA_ABSENT && omng_prow_parse(OMNG_PROW_CLASS, "5=present", &r, NULL, 0) && r.cls == 5 &&
		       r.access == OMNG_PA_PRESENT && omng_prow_parse(OMNG_PROW_SWITCH, "-family.policy", &r, NULL, 0) && !r.on &&
		       r.scope == OMNG_PL_FAMILY && r.pick == OMNG_SW_KIND && r.word == OMCID_PF_POLICY &&
		       omng_prow_parse(OMNG_PROW_SWITCH, "+model.omcc", &r, NULL, 0) && r.on && r.scope == OMNG_PL_MODEL &&
		       r.pick == OMNG_SW_CELL && r.word < PROFILE_FIELDS_N && str_eq(PROFILE_FIELDS[r.word].id, "omcc") &&
		       omng_prow_parse(OMNG_PROW_POLICY, "cp_type_any=on", &r, NULL, 0) && r.word == PP_CP_TYPE_ANY && r.pick == 1u &&
		       !r.on && !r.cls,
		       "persona rows: the parsed row's members — a switch's KIND is the kind itself (or a cell's row), a policy item its "
		       "row — and the ones a kind does not use are 0");
	}
	/*@ THE POLICY'S ITEMS (W1334 §5.5, §5.6 — part O3): every word of the vocabulary but a slot's first, in its order, is ONE
	 * item: stated in a model's policy it loads as that item alone (the loader), and an owner's item of the custom profile's
	 * `list policy` laid over an empty policy gives that item alone (the resolver: one item, one slot or behaviour) */
	{
		u32 k = 0;
		for (u32 r = 0; r < PP_SLOT_N + PP_BEH_N; r++) {
			u32 row = r < PP_SLOT_N ? r : PP_BEH0 + (r - PP_SLOT_N);
			char w[16], item[48];
			for (u32 i = 1; profile_list_item(PROFILE_POLICY[row].words, i, w, sizeof w); i++, k++) {
				const struct omcid_library *l;
				struct omcid_profile op;
				struct omcid_prof_opts own;
				u32 bit = 1u << k;
				if (row >= PP_BEH0)
					snprintf(t, sizeof t, "{'name': 'd1', 'label': 'x', 'policy': {'behaviours': ['%s']}}",
						 PROFILE_POLICY[row].name);
				else
					snprintf(t, sizeof t, "{'name': 'd1', 'label': 'x', 'policy': {'%s': '%s'}}", PROFILE_POLICY[row].name, w);
				snprintf(item, sizeof item, "%s=%s", PROFILE_POLICY[row].name, w);
				memset(&own, 0, sizeof own);
				own.rows[OMNG_PROW_POLICY] = item;
				omcid_profile_of(&op, NULL, NULL, false, &own);
				l = mini_lib(t, NULL, NULL);
				nq += !(bits & bit) && l && l->loaded && in_lib(l, "d1") && omcid_test_pol_words(&in_lib(l, "d1")->policy) == bit &&
				      omcid_test_pol_words(&op.policy) == bit && op.rows[OMNG_PROW_POLICY].n == 1 &&
				      op.rows[OMNG_PROW_POLICY].state[0] == OMCID_CS_APPLIED;
				bits |= bit;
			}
		}
		expect(nq == TQ_ITEMS && k == TQ_ITEMS && bits == (1u << TQ_ITEMS) - 1u,
		       "persona rows: the policy's items — each word of the vocabulary but a slot's first is one item: a model stating it "
		       "loads that item alone, an owner's `list policy` item over no layer gives that item alone; twenty distinct items");
	}
	{
		static const u8 acts[OMNG_PACT__N] = { OMCI_ACT_CREATE, OMCI_ACT_DELETE, OMCI_ACT_SET, OMCI_ACT_GET, OMCI_ACT_GET_NEXT,
						       OMCI_ACT_GET_CURRENT, OMCI_ACT_SET_TABLE, OMCI_ACT_TEST };
		u32 nok = 0, n = 0;
		for (u32 i = 0; aw[i]; i++, n++) {
			const struct omcid_library *l;
			snprintf(t, sizeof t, "{'name': 'd1', 'label': 'x', 'fixed_answers': [{'class': 7, 'action': '%s', 'result': 0}]}", aw[i]);
			l = mini_lib(t, NULL, NULL);
			nok += i < OMNG_PACT__N && str_eq(aw[i], omcid_asked_action_name(acts[i])) && l && l->loaded &&
			       in_lib(l, "d1")->nfixed == 1 && in_lib(l, "d1")->fixed[0].action == acts[i];
		}
		expect(nok == n && n == OMNG_PACT__N, "persona rows: the action words are the ledger's names (ONE vocabulary: "
		       "get_current_data), in OMNG_PACT_* order, and a fixed answer of each loads with that request");
	}
	{
		/* the KINDs a switch may name are THE vocabulary's — PROFILE_FACTS' `sw` rows in the enum's order,
		 * then every cell row — and each parses back to its own row (a kind: its index, a cell: its PROFILE_FIELDS row) */ /*@ W1334 §5.6 (part O3) */
		static const char *const kinds[] = { "policy", "known_classes", "absent_classes", "success_classes", "refusals",
						     "fixed_answers", "classes", "ext_lengths", "instances" };
		u32 nok = 0, n = 0, ncell = 0;
		const char *s;
		for (u32 i = 0; (s = omng_prow_switch_word(i)); i++, n++) {
			struct omng_prow r;
			snprintf(t, sizeof t, "+model.%s", s);
			if (!omng_prow_parse(OMNG_PROW_SWITCH, t, &r, NULL, 0) || !str_eq(omng_prow_switch_kind(&r), s))
				continue;
			if (i < ARRAY_LEN(kinds))
				nok += r.pick == OMNG_SW_KIND && str_eq(s, kinds[i]) && PROFILE_FACTS[r.word].sw &&
				       str_eq(omcid_persona_fact_name(r.word), s);
			else
				ncell += r.pick == OMNG_SW_CELL && PROFILE_FIELDS[r.word].cell != NULL;
		}
		expect(nok == ARRAY_LEN(kinds) && nok + ncell == n && ncell >= 12,
		       "persona rows: the KINDs a switch may name — the fact kinds a switch names, in the enum's order, then the cell "
		       "rows; each parses to its own row (a kind's IS the kind)");
	}
	mini_end();
}
OMCID_UTEST(t_persona_rows);

/* a model's daemon MIB as a start builds it — the model in force by name (gpon.onu.persona), the identity
 * the cell loop resolves for it set (the inits lay its cells over the text's filler: omcid_me_equip.c), its template, -o 160;
 * the OLT's origin. NULL = it did not build */ /*@ W1400 (W1334 §5.5) */
static const struct omcid_persona *model_env(const char *name)
{
	static struct omcid_cfg mc;
	const struct pkv uci[] = { { "gpon.onu.persona", name }, { NULL, NULL } };
	const struct omcid_persona *f = omcid_persona_find(name);
	omcid_test_persona_set(f);
	p_resolve(&mc, uci);
	omcid_ident_set(f && mc.prof.base == f ? &mc.id : NULL);
	if (!f || mc.prof.base != f || !omcid_test_cli_env_text(f->mib, f->mib_len, 160u)) {
		omcid_ident_set(NULL);
		omcid_test_persona_set(NULL);
		return NULL;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return f;
}
/*@ (W1334 §5.3 row L3) a ROWS model's daemon MIB as a start builds it by name: model_env's resolve and identity, over the module's
 * template of the model's port type (the fixture tmpl) — no text of its own: the MIB is the module's template with the model's
 * rows in force (omcid_mibfile.c THE MODEL'S ROWS). The base in force is the library's ATTACHED copy (omcid_library_attach: its
 * rows and table read), so it is compared by name. NULL = it did not build */
static const struct omcid_persona *rows_model_env(const char *name, const char *tmpl)
{
	static struct omcid_cfg mc;
	const struct pkv uci[] = { { "gpon.onu.persona", name }, { NULL, NULL } };
	const struct omcid_persona *f = omcid_persona_find(name), *b;
	omcid_test_persona_set(f);
	p_resolve(&mc, uci);
	b = mc.prof.base;
	omcid_ident_set(b && str_eq(b->name, name) ? &mc.id : NULL);
	if (!f || !b || !str_eq(b->name, name) || b->mib || !b->inst || !omcid_test_cli_env_omcc(tmpl, 160u)) {
		omcid_ident_set(NULL);
		omcid_test_persona_set(NULL);
		return NULL;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return b;
}
static void model_end(void)
{
	omcid_test_cli_env_end();
	omcid_ident_set(NULL);
	omcid_test_persona_set(NULL);
}

/* the FGW6's daemon MIB (model_env) */
static bool fgw6_env(void)
{
	return model_env("fgw6") != NULL;
}
static void fgw6_end(void)
{
	model_end();
}

/* attribute `attr`'s bytes (n of them) as the MIB upload carries them — the first record of the ME whose mask holds it,
 * the values packed in the class's attribute order */ /*@ W1400 */
static bool upload_attr(struct mib *m, u16 cls, u16 inst, u8 attr, u8 *out, u32 n)
{
	const struct omcid_model_class *k = omcid_model_find(cls);
	for (u32 i = 0; k && i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		u32 off = 0;
		if (!e || e->class_id != cls || e->instance != inst || !(e->attr_mask & (0x8000u >> (attr - 1u))))
			continue;
		for (u32 a = 0; a < k->nattr; a++) {
			if (k->attrs[a].n == attr) {
				if (off + n > e->nvalues)
					return false;
				memcpy(out, e->values + off, n);
				return true;
			}
			if (e->attr_mask & (0x8000u >> (k->attrs[a].n - 1u)))
				off += k->attrs[a].size;
		}
	}
	return false;
}

static bool uploads(struct mib *m, u16 cls, u16 inst)
{
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return true;
	}
	return false;
}

/*@ W1334 §5.2.1 F1: the snapshot holds a record of exactly this mask for the ME */
static bool upload_record(struct mib *m, u16 cls, u16 inst, u16 mask)
{
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst && e->attr_mask == mask)
			return true;
	}
	return false;
}

/* the attributes an ME's upload messages carry (OR of their masks; 0 = not uploaded) */
static u16 upload_mask(struct mib *m, u16 cls, u16 inst)
{
	u16 k = 0;
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			k |= e->attr_mask;
	}
	return k;
}

static void t_persona_mib(void)
{
	struct mib *dm;
	const struct omcid_mibfile_res *res;
	if (!fgw6_env()) {
		expect(0, "persona mib: the FGW6 daemon MIB builds");
		return;
	}
	dm = omcid_test_cli_mib();
	res = omcid_test_cli_tmpl_res();
	{
		u32 lines = 0;
		for (u32 i = 0; i < omcid_persona_find("fgw6")->mib_len; i++)
			lines += omcid_persona_find("fgw6")->mib[i] == '\n';
		expect(res->err == 0 && res->unsupported == 0 && res->created == lines,
	       "persona mib: the FGW6 template loads, every line one ME of the persona's MIB (none passed over)");
	}
	if (res->err || res->unsupported)
		SAY("  persona mib: %u created, %u unsupported, line %u: %s\n", res->created, res->unsupported, res->err_line, res->msg);
	expect(mib_class_lookup(dm, 329) == omcid_model_find(329)->fallback, "persona mib: ME 329 (VEIP) is a SINK (the model's "
	       "store-only stand-in, nothing driven)");
	expect(mib_class_lookup(dm, 82) && mib_class_lookup(dm, 90) && mib_class_lookup(dm, 330) && mib_class_lookup(dm, 350) &&
	       mib_class_lookup(dm, 367) && mib_class_lookup(dm, 373) && mib_class_lookup(dm, 65296) &&
	       mib_class_lookup(dm, 65297), "persona mib: the FGW6's classes omcid lacks are registered");
	{
		static const u16 want[][2] = { { 5, 0x0101 }, { 5, 0x0104 }, { 5, 0x0180 }, { 5, 0x0100 }, { 5, 0x0103 },
					       { 6, 0x0101 }, { 6, 0x0180 }, { 11, 0x0101 }, { 82, 0x0301 }, { 90, 0 },
					       { 134, 1 }, { 329, 0x0101 }, { 350, 0 }, { 367, 0 }, { 373, 0 }, { 65296, 0 },
					       { 65297, 0x0101 }, { 263, 0x8001 }, { 264, 0x0101 } };
		bool ok = true;
		for (u32 i = 0; i < ARRAY_LEN(want); i++)
			ok = ok && uploads(dm, want[i][0], want[i][1]);
		expect(ok, "persona mib: the upload holds the FGW6's instances (cardholders / circuit packs at its slots, the video "
		       "UNI / ANI, the VEIP, IP host 1, its vendor MEs)");
	}
	{
		const struct me *cp = mib_me_find(dm, 6, 0x0180);
		expect(cp && !memcmp(cp->data + 24, "BRCM", 4) && cp->data[0] == 0,
		       "persona mib: the circuit packs keep the FGW6's vendor id BRCM and type 0 at the ANI slot");
	}
	expect(!uploads(dm, 158, 0) && !uploads(dm, 65530, 0) && !uploads(dm, 297, 0) && mib_me_find(dm, 158, 0),
	       "persona mib: what the FGW6 does not upload is not uploaded (158 stays in the MIB)");
	/* r684 part IH1: the FGW6 holds ONE IP host, instance 1 — no companion 0 — and it is the module's own, bound
	 * to the host interface (omcid_me_uni.c THE IP HOST) */ /*@ TASKS #825 */
	expect(!mib_me_find(dm, 134, 0) && omcid_iphost_me(dm) && omcid_iphost_me(dm)->instance == 1,
	       "persona mib: the FGW6's one IP host (1) is in the MIB alone, bound to the host interface");
	/* the identity rows of the FGW6 ledger, each as the FGW6 uploads it */ /*@ TASKS #736; W1062 */
	{
		u16 m257 = 0, m336 = 0;
		const struct me *d336 = mib_me_find(dm, 336, 0);
		for (u32 i = 0; i < dm->copy_num; i++) {
			const struct mib_copy_entry *e = mib_copy_at(dm, i);
			if (e && e->class_id == 257)
				m257 |= e->attr_mask;
			if (e && e->class_id == 336)
				m336 |= e->attr_mask;
		}
		expect(m257 && !(m257 & 0x0004u), "persona mib: ONU2-G uploaded without attribute 14 (the FGW6's upload #101 / #103)");
		expect(m336 == 0xfff0u && d336 && d336->data[0] == 0x04 && get_be32(d336->data + 30) == 4 &&
		       mib_class_lookup(dm, 336) && mib_class_lookup(dm, 336)->nattr == 12,
		       "persona mib: ME 336 in G.988's 12-attribute layout, capability 0x04, bursts threshold 4 (#485 / #487)");
		expect(uploads(dm, 347, 2), "persona mib: IPv6 host 2 uploaded at OMCC 0xA0 (the FGW6's #489)");
		expect((upload_mask(dm, 347, 2) & 0x000au) == 0x000au,
		       "persona mib: IPv6 host 2 uploads attributes 13 and 15 (G.988's relay agent options; the FGW6's #505)");
	}
	{
		const struct me *i0 = mib_me_find(dm, 7, 0), *i1 = mib_me_find(dm, 7, 1);
		static const u8 v0[14] = { 0x00, 0x54, 0xed, 0xa6, 0x20, 0xdc, 0xff, 0xae, 0x20, 0xdc, 0xff, 0xae, 0x06, 0x00 };
		expect(i0 && i1 && !memcmp(i0->data, v0, 14) && i0->data[14] == 0 && i0->data[15] == 0 && i0->data[16] == 1 &&
		       !memcmp(i1->data, "3HDMSW00000000", 14) && i1->data[14] == 1 && i1->data[15] == 1 && i1->data[16] == 1,
		       "persona mib: ME 7 as the FGW6 presents it (image 1 3HDMSW00000000 committed + active; image 0 valid, "
		       "neither; #67 / #69)");
	}
	{
		u8 frame[OMCI_FRAME_MAX];
		struct omci_msg r;
		int n = omcid_equip_test_result(omcid_test_cli_ctx(), 263, 0x8001, 0x2da8, OMCI_DEV_BASELINE, frame, sizeof frame);
		expect(n > 0 && omci_parse(frame, (u32)n, &r) == 0 && r.content[0] == 1 && r.content[3] == 3 &&
		       r.content[6] == 5 && r.content[9] == 9 && r.content[12] == 12 && r.content[15] == 7 &&
		       get_be16(r.content + 16) == 0x32c3 && r.content[18] == 0,
		       "persona mib: the ANI-G self-test result carries the FGW6's sixth reading, type 7 (#6861)");
	}
	fgw6_end();
}
OMCID_UTEST(t_persona_mib);

/*@ TASKS #748 (W1171): the G-010G-R's daemon MIB (persona set, its template g010g_r.ini) — the upload CIG's MecMgr gives a Nokia
 * ISAM in ALU mode (W1137 §2, the harness re-run by W1171), the module's QoS and PPTP lines excepted (the ledger's rows) */
static void t_persona_g010gr_mib(void)
{
	const struct omcid_persona *g = model_env("g010g_r");
	const struct omcid_mibfile_res *res;
	struct mib *dm;
	if (!g || !g->mib) {
		expect(0, "persona g010g_r: the G-010G-R daemon MIB builds from its template");
		return;
	}
	dm = omcid_test_cli_mib();
	res = omcid_test_cli_tmpl_res();
	{
		/*@ (W1334 part M5 (2b): the model's rows — M5_2a.md M5.1 — make three instances of their own at start beside the
		 * text's lines: the list rows 161 [0x0101, 0x0180] and 65530 [0]; the parent rows' companions come only with an
		 * OLT's Create of 45 / 47) */
		u32 lines = 0, own = 0;
		for (u32 i = 0; i < g->mib_len; i++)
			lines += g->mib[i] == '\n';
		for (u32 r = 0; g->inst && r < g->inst->nrows; r++)
			own += g->inst->rows[r].parent || g->inst->rows[r].cls == 262 || g->inst->rows[r].cls == 277 ||
			       g->inst->rows[r].cls == 278 || omcid_shown_over_owned(g->inst->rows[r].cls) ? 0u : g->inst->rows[r].nids;
			       /*@ (W1441 FLIP: the QoS rows make none: shown; W1443 ND3 / W1444 N4: nor the UNI / UNI-G rows beside the
			        * text's own lines) */
		expect(res->err == 0 && res->unsupported == 0 && own == 3 && res->created == lines + own,
		       "persona g010g_r: the template loads, every line one ME (none passed over), and its rows' three own instances");
		if (res->err || res->unsupported)
			SAY("  persona g010g_r: %u created, %u unsupported, line %u: %s\n", res->created, res->unsupported, res->err_line,
			    res->msg);
	}
	{
		static const u16 want[][2] = { { 256, 0 }, { 257, 0 }, { 2, 0 }, { 7, 0 }, { 7, 1 }, { 5, 0x0101 }, { 5, 0x0180 },
					       { 6, 0x0101 }, { 6, 0x0180 }, { 40, 0x8001 }, { 263, 0x8001 }, { 11, 0x0101 },
					       { 264, 0x0101 }, { 134, 0 }, { 131, 0 }, { 133, 0 }, { 160, 0 }, { 65296, 0 },
					       { 65297, 0x0101 }, { 65301, 0x0101 }, { 65302, 0 }, { 65304, 0 }, { 65305, 0x0101 },
					       { 65308, 0x0101 }, { 65318, 0x0101 }, { 65528, 0 } };
		bool ok = true;
		for (u32 i = 0; i < ARRAY_LEN(want); i++) {
			if (!uploads(dm, want[i][0], want[i][1]))
				SAY("  persona g010g_r: %u #0x%04x not uploaded\n", want[i][0], want[i][1]);
			ok = ok && uploads(dm, want[i][0], want[i][1]);
		}
		expect(ok, "persona g010g_r: the upload holds the G-010G-R's instances (cardholders / circuit packs at slots 1 and "
		       "0x80, ME 40, the nine ALU MEs on an ISAM)");
	}
	expect(!uploads(dm, 48, 0x0101) && !uploads(dm, 79, 0x0101) && !uploads(dm, 297, 0) && !uploads(dm, 336, 0) &&
	       !uploads(dm, 65529, 0) && !uploads(dm, 65530, 0) && !uploads(dm, 158, 0) && !uploads(dm, 5, 0xff01) &&
	       mib_me_find(dm, 158, 0), "persona g010g_r: no 48 / 79 / 297 / 336 / 65529 / 65530 / 158 in its upload (W1137 §3.1 s)");
	/*@ W1293: the MEs the module keeps beside each bridge port (48 / 79 — sudo's r682 MIB held four of each) stay out of a
	 * later upload (a non-zero data sync re-takes the snapshot): the G-010G-R has no such class and answers 4 for it. Since its
	 * model has rows (W1334 landing M5 (2b)) two rules hold them out and the first reached is the instance rule (the module's own
	 * companions no row gives, part M3b); the class rule's own check is omcid_test_request.c's "request unknown: upload" (278) */
	{
		struct me *b48 = mib_me_create(dm, 48, 0x1102, NULL), *b79 = mib_me_create(dm, 79, 0x1102, NULL);
		dm->mib_data_sync = 5;
		(void)mib_copy_ex(NULL, dm);
		expect(b48 && b79 && !uploads(dm, 48, 0x1102) && !uploads(dm, 79, 0x1102) && uploads(dm, 65296, 0) &&
		       omcid_persona_class_denied(48) && omcid_persona_class_denied(79) && !omcid_persona_class_denied(49),
		       "persona g010g_r: a re-upload leaves out the module's own 48 / 79 (classes the G-010G-R denies), keeps the rest");
		(void)mib_me_delete(dm, 48, 0x1102);
		(void)mib_me_delete(dm, 79, 0x1102);
	}
	expect(upload_mask(dm, 40, 0x8001) == 0 && mib_class_lookup(dm, 40) && mib_class_lookup(dm, 40)->nattr == 0,
	       "persona g010g_r: ME 40 0x8001 uploaded with mask 0 (its class has no OLT-readable attribute)");
	expect(upload_mask(dm, 5, 0x0101) == 0xf800u && upload_mask(dm, 131, 0) == 0xe000u && upload_mask(dm, 65528, 0) == 0xe000u,
	       "persona g010g_r: cardholders upload attributes 1-5, OLT-G 1-3, ME 65528 1-3 (the class facts' absent)");
	expect((upload_mask(dm, 256, 0) & 0xfff0u) == 0xfff0u && !(upload_mask(dm, 256, 0) & 0x0008u),
	       "persona g010g_r: ONU-G uploads attributes 1-12 at OMCC 0xA0 (the class fact's present: 10-12), not 13");
	{
		const struct me *u = mib_me_find(dm, 257, 0), *o = mib_me_find(dm, 256, 0), *ch = mib_me_find(dm, 5, 0x0180),
				*cp = mib_me_find(dm, 6, 0x0101), *a = mib_me_find(dm, 263, 0x8001), *ug = mib_me_find(dm, 264, 0x0101);
		expect(u && u->data[20] == 0xa0 && get_be16(u->data + 25) == 64 && u->data[27] == 8 && get_be16(u->data + 29) == 32 &&
		       u->data[37] == 6 && get_be16(u->data + 38) == 0x0002 && get_be16(u->data + 40) == 1,
		       "persona g010g_r: ONU2-G OMCC 0xA0, 64 queues, 8 schedulers, 32 GEM ports, current mode 6, QoS 0x0002, scale 1");
		expect(o && o->data[26] == 2 && o->data[28] == 1, "persona g010g_r: ONU-G option 2, battery backup 1");
		expect(ch && ch->data[0] == 248 && ch->data[1] == 248 && ch->data[2] == 1,
		       "persona g010g_r: the ANI cardholder 0x0180 is type 248 with one port");
		expect(cp && cp->data[0] == 47 && cp->data[1] == 1 && cp->data[29] == 0,
		       "persona g010g_r: the UNI circuit pack 0x0101 type 47, one port, operational state 0");
		expect(a && a->data[0] == 1 && a->data[10] == 5 && get_be16(a->data + 15) == 35000 && a->data[19] == 0 &&
		       a->data[20] == 0x0a, "persona g010g_r: ANI-G SR 1, ARC interval 5, response 35000, transmit thresholds 0 / 0x0a");
		expect(ug && get_be16(ug->data) == 0 && ug->data[3] == 2,
		       "persona g010g_r: UNI-G management capability 2 (its option status 0x000e refused by stock2's mask: ledgered)");
	}
	{
		const struct me *a = mib_me_find(dm, 65296, 0), *l = mib_me_find(dm, 65528, 0), *t = mib_me_find(dm, 65305, 0x0101),
				*n = mib_me_find(dm, 65304, 0);
		expect(a && a->data[0] == 1 && get_be32(a->data + 9) == 0xd03986f8u && get_be32(a->data + 27) == 0x21u &&
		       a->data[31] == 0x04 && a->data[33] == 0x0c,
		       "persona g010g_r: 65296 IGMP snooping 1, capability bitmap d03986f8 (MEC_AluResetMib's, not libmib's d0398738)");
		expect(l && !memcmp(l->data, "CTC", 4) && get_be16(l->data + 4) == 1 && get_be16(l->data + 6) == 1 &&
		       mib_class_lookup(dm, 65528) == omcid_model_find(65528)->fallback,
		       "persona g010g_r: 65528 operator CTC, loop detection 1, looped port down 1 — a SINK (never driven)");
		expect(t && t->data[0] == 2 && n && !memcmp(n->data + 17, "MIB_ATTR_DEF_ZER", 16),
		       "persona g010g_r: 65305 DefaultTxMode 2; 65304 NtpKey \"MIB_ATTR_DEF_ZER\" (MecMgr's upload)");
	}
	/* a template line may carry an attribute the stock ONT in force has at an OMCC version where
	 * stock2's record leaves it out (its class fact `present`: the G-010G-R's ONU-G 10-12) — the loader takes it, as the MIB
	 * upload sends it; with no such fact the line ends at that attribute, as stock2's loader */ /*@ W1189 (the GR241's hand-over) */
	{
		static const char LINE[] = "256 0 ALCL 3FE49165BDAA\\0\\0 00000000 2 0 1 0 0 0 LOGICALONUID1 PASSWORD12 3";
		char line[sizeof LINE];
		struct omcid_mibfile_res r;
		static u8 data[OMCID_ME_DATA_MAX];
		const struct me_class *k = mib_class_lookup(dm, 256);
		u16 cls = 0, inst = 0, off10 = 0xffff, off12 = 0xffff;
		u32 flags = 0;
		int rc;
		for (u8 i = 0; k && i < k->nattr; i++) {
			if (k->attrs[i].number == 10)
				off10 = k->attrs[i].offset;
			if (k->attrs[i].number == 12)
				off12 = k->attrs[i].offset;
		}
		memset(&r, 0, sizeof r);
		memcpy(line, LINE, sizeof LINE);
		rc = omcid_mibfile_line(omcid_test_cli_ctx(), dm, line, &r, &cls, &inst, &flags, data);
		expect(rc == 1 && cls == 256 && off10 != 0xffff && off12 != 0xffff && !memcmp(data + off10, "LOGICALONUID1", 13) &&
		       data[off12] == 3 && !strstr(r.msg, "version mask"),
		       "persona g010g_r: a template line carries the attributes the device states present (ONU-G 10-12 at OMCC 0xA0)");
		if (rc != 1 || strstr(r.msg, "version mask"))
			SAY("  persona g010g_r: template line rc %d: %s\n", rc, r.msg);
		omcid_test_persona_set(NULL);
		memset(&r, 0, sizeof r);
		memcpy(line, LINE, sizeof LINE);
		rc = omcid_mibfile_line(omcid_test_cli_ctx(), dm, line, &r, &cls, &inst, &flags, data);
		expect(rc == 1 && off10 != 0xffff && !data[off10] && !data[off12] && strstr(r.msg, "Attribute #10:  version mask"),
		       "persona g010g_r: a template line — with no persona the line ends at the first attribute the OMCC version lacks "
		       "(stock2's loader)");
		omcid_test_persona_set(g);
	}
	{
		/*@ cp_hw_ver_sync 1 (W1189: the quirk word it replaces is gone from the library): a circuit pack the module creates carries the ONU-G version it presents (the configured
		 * gpon.onu.ont_version or the persona's), as MecMgr copies the ONU-G row into each circuit pack */
		static const u8 zero14[14];
		static struct omcid_cfg cc;
		static const struct pkv gid[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
						  { NULL, NULL } };
		static const struct pkv hid[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" },
						  { "gpon.onu.ont_version", "3FE49165BDAA" }, { NULL, NULL } };
		const struct me *p, *q;
		bool base_sync;
		/*@ (W1189 R3: the G-010G-R's entry states cp_hw_ver_sync 1 and its ONT version sample; the resolver turns the two into
		 * the identity the circuit pack's init reads — no quirk bit) */
		p_resolve(&cc, gid);
		base_sync = cc.prof.base == g && cc.id.card_word == OMCID_ME6_VERSION && omcid_prof_from(&cc.prof, "card_identity") == OMCID_BY_MODEL &&
			    t_card(&cc.id, 6, 4) && !memcmp(t_card(&cc.id, 6, 4), "3FE49165BDAA\0\0", 14) &&
			    omcid_prof_from(&cc.prof, "ont_version") == OMCID_BY_MODEL &&
			    !(omcid_test_pol_words(&cc.prof.policy) & (TQ_GET_UNDEF_1 | TQ_GET_UNDEF_3 | TQ_GET_UNDEF_9_BARE));
		omcid_ident_set(&cc.id);
		p = mib_me_create(dm, 6, 0x0102, NULL);
		omcid_test_persona_set(NULL);
		p_resolve(&cc, hid);   /* no device: the same version typed, cp_hw_ver_sync off */
		omcid_ident_set(&cc.id);
		q = mib_me_create(dm, 6, 0x0103, NULL);
		omcid_ident_set(NULL);
		expect(base_sync && p && !memcmp(p->data + 10, "3FE49165BDAA\0\0", 14) && q && !memcmp(q->data + 10, zero14, 14),
		       "persona g010g_r: a circuit pack carries the ONU-G version (its cp_hw_ver_sync 1); with no persona it does "
		       "not (cp_hw_ver_sync off)");
	}
	model_end();
}
OMCID_UTEST(t_persona_g010gr_mib);

/*@ W1226: TM's three OEM gateways (devices dlink_dpn_fx3060v, cwtc_gn630v, cwtc_sk_g7220 — firmware-only, W1221 / W1222): the
 * phone port (POTS UNI, VoIP line status, VoIP config data, the POTS cardholder / circuit pack), the VEIP and the TR-069
 * management server at its id are uploaded; the VEIP is a REAL VEIP (the router point, not a sink); the class facts shape the
 * upload (ONU-G 10-12 present at OMCC 0xA0; the D-Link's ONU-G 9, ANI-G 13 and cardholder 6-7 absent); W1400 (W1334 §5.5):
 * ONU2-G's OMCC version and vendor product code are the model's cells, laid by the cell loop — stored and uploaded (the CWTC
 * models' 0x0154, the D-Link's 0).
 * THE D-LINK is a TEXT model: its template loads with every line one ME, over the module's one LAN port, a PPTP Ethernet UNI at
 * the VEIP's own id that is never uploaded (veip_update finds the port through it).
 * THE TWO CWTC models are ROWS models since their decodes landed (W1334 §5.3 row L3: W1371's row documents replace the hand
 * texts): no text of their own — the daemon MIB is the module's VEIP template (their service point is the VEIP) with the rows in
 * force (rows_model_env). Every id and value below is the row document's (W1371_data/skyworth_*.mib.json): 53 / 141 #0x0401,
 * 138 #0, 5 / 6 #0x0104 (type 0x20) and #0x0101 (type 0x2f, 4 ports on the GN630V, 5 on the SK-G7220), 340 at 0x0e01 (GN630V) /
 * 0x0a01 (SK-G7220), 134 #0 / #1, 158 #0, 318 #0, 440 #0 and 65528 #0 — the last a row of both (the hand texts left it out); the
 * table document's ONU-G holds attributes 1-13 (9-13 uploaded). The VEIP's own id under rows is the configuration's slot
 * transform (W1334 part M14: omcid_config.c Phase 7b, which this harness does not run — the by-name build of the input gate and
 * t_persona_inst_slot hold it), so the rows' checks read 340 at the VEIP's id and the VEIP class, not 329's instance */
static void t_persona_tm_mib(void)
{
	static const struct {
		const char *name;
		u16 veip, pots, pots_cp, ch_eth_ports;
		u8 omcc;
		bool dlink, rows;
		u16 product;
	} TM[] = {
		{ "dlink_dpn_fx3060v", 0x0e01, 0x0201, 0x0102, 4, 0x80, true, false, 0 },
		{ "cwtc_gn630v", 0x0e01, 0x0401, 0x0104, 4, 0xa0, false, true, 0x0154 },
		{ "cwtc_sk_g7220", 0x0a01, 0x0401, 0x0104, 5, 0xa0, false, true, 0x0154 },
	};
	char t[240];
	for (u32 i = 0; i < ARRAY_LEN(TM); i++) {
		const struct omcid_persona *g = TM[i].rows ? rows_model_env(TM[i].name, "mibs/data_1v_8q.ini") : model_env(TM[i].name);
		const struct omcid_mibfile_res *res;
		struct mib *dm;
		u32 lines = 0;
		if (!g || (!TM[i].rows && !g->mib)) {
			snprintf(t, sizeof t, TM[i].rows ? "persona %s: the daemon MIB builds from its rows on the module's VEIP template" :
				 "persona %s: the daemon MIB builds from its template", TM[i].name);
			expect(0, t);
			continue;
		}
		dm = omcid_test_cli_mib();
		res = omcid_test_cli_tmpl_res();
		if (TM[i].rows) {
			snprintf(t, sizeof t, "persona %s: a rows model (no text of its own) — the daemon MIB builds from its rows on the "
				 "module's VEIP template", TM[i].name);
			expect(res->err == 0 && res->unsupported == 0 && !g->mib && g->inst, t);
			if (res->err || res->unsupported)
				SAY("  persona %s: %u created, %u unsupported, line %u: %s\n", TM[i].name, res->created, res->unsupported,
				    res->err_line, res->msg);
		} else {
			for (u32 k = 0; k < g->mib_len; k++)
				lines += g->mib[k] == '\n';
			snprintf(t, sizeof t, "persona %s: the template loads, every line one ME (none passed over)", TM[i].name);
			expect(res->err == 0 && res->unsupported == 0 && res->created == lines, t);
			if (res->err || res->unsupported || res->created != lines)
				SAY("  persona %s: %u created of %u lines, %u unsupported, line %u: %s\n", TM[i].name, res->created, lines,
				    res->unsupported, res->err_line, res->msg);
		}
		snprintf(t, sizeof t, "persona %s: the phone port (53 / 141 0x%04x, 138 0, cardholder + circuit pack 0x%04x type 32), %s "
			 "at 0x%04x, IP hosts 0 and 1 uploaded; the Ethernet cardholder 0x0101 type 47 with %u ports%s; 158 in the MIB, not "
			 "uploaded", TM[i].name, TM[i].pots, TM[i].pots_cp, TM[i].rows ? "340" : "the VEIP and 340", TM[i].veip,
			 TM[i].ch_eth_ports, TM[i].rows ? "" : "; the one PPTP Ethernet UNI at the VEIP's id, not uploaded");
		{
			const struct me *ch = mib_me_find(dm, 5, TM[i].pots_cp), *eth = mib_me_find(dm, 5, 0x0101);
			bool okp = uploads(dm, 53, TM[i].pots) && uploads(dm, 141, TM[i].pots) && uploads(dm, 138, 0) &&
			       uploads(dm, 5, TM[i].pots_cp) && uploads(dm, 6, TM[i].pots_cp) && ch && ch->data[0] == 32 &&
			       (TM[i].rows || uploads(dm, 329, TM[i].veip)) && uploads(dm, 340, TM[i].veip) && uploads(dm, 134, 0) &&
			       uploads(dm, 134, 1) && !uploads(dm, 158, 0) && mib_me_find(dm, 158, 0) &&
			       eth && eth->data[0] == 47 && eth->data[2] == TM[i].ch_eth_ports &&
			       (TM[i].rows || (mib_me_find(dm, 11, TM[i].veip) && !uploads(dm, 11, TM[i].veip) &&
					       !mib_me_find(dm, 11, 0x0101)));
			expect(okp, t);
			if (!okp)
				SAY("  persona %s: 53 %d 141 %d 138 %d 5 %d 6 %d type %d 329 at the VEIP's id %d 340 %d 134.0 %d "
				    "134.1 %d 158 %d/%d eth %d %d 65528 %d 318 %d 440 %d og %04x\n", TM[i].name, uploads(dm, 53, TM[i].pots), uploads(dm, 141, TM[i].pots),
				    uploads(dm, 138, 0), uploads(dm, 5, TM[i].pots_cp), uploads(dm, 6, TM[i].pots_cp), ch ? ch->data[0] : -1,
				    uploads(dm, 329, TM[i].veip), uploads(dm, 340, TM[i].veip), uploads(dm, 134, 0), uploads(dm, 134, 1),
				    mib_me_find(dm, 158, 0) != NULL, uploads(dm, 158, 0), eth ? eth->data[0] : -1, eth ? eth->data[2] : -1,
				    uploads(dm, 65528, 0), uploads(dm, 318, 0), uploads(dm, 440, 0), upload_mask(dm, 256, 0));
		}
		snprintf(t, sizeof t, "persona %s: the VEIP is the router point (omcid's VEIP class, not a sink); 141 / 340 are the "
			 "device's classes", TM[i].name);
		expect(mib_class_lookup(dm, 329) && mib_class_lookup(dm, 329) != omcid_model_find(329)->fallback &&
		       mib_class_lookup(dm, 141) && mib_class_lookup(dm, 340), t);
		{
			const struct me *u = mib_me_find(dm, 257, 0);
			u16 og = upload_mask(dm, 256, 0);
			snprintf(t, sizeof t, "persona %s: ONU2-G OMCC 0x%02x; ONU-G uploads attributes 10-12 (the class fact's present)%s",
				 TM[i].name, TM[i].omcc, TM[i].dlink ? ", not 9 (absent); ANI-G not 13, cardholders not 6-7" :
				 TM[i].rows ? ", 9 and 13 (the table's); 318, 440 and the row's 65528 uploaded" : " and 9");
			expect(u && u->data[20] == TM[i].omcc && (og & 0x0070u) == 0x0070u && !(og & 0x0008u) == !TM[i].rows &&
			       (TM[i].dlink ? !(og & 0x0080u) && !(upload_mask(dm, 263, 0x8001) & 0x0008u) &&
					      !(upload_mask(dm, 5, 0x0101) & 0x0600u) && uploads(dm, 134, 2) &&
					      !uploads(dm, 65530, 0) && mib_me_find(dm, 65530, 0) && uploads(dm, 65294, 0) :
					      (og & 0x0080u) && (TM[i].rows ? uploads(dm, 65528, 0) : !mib_me_find(dm, 65528, 0)) &&
					      uploads(dm, 318, 0) && uploads(dm, 440, 0)), t);
		}
		{
			const struct me *u = mib_me_find(dm, 257, 0);
			u8 up[2] = { 0xff, 0xff };
			snprintf(t, sizeof t, "persona %s: ONU2-G vendor product code 0x%04x — the model's cell%s, stored and uploaded",
				 TM[i].name, TM[i].product, TM[i].rows ? "" : " over the text's filler");
			expect(u && get_be16(u->data + 21) == TM[i].product && upload_attr(dm, 257, 0, 3, up, 2) &&
			       get_be16(up) == TM[i].product, t);
		}
		model_end();
	}
}
OMCID_UTEST(t_persona_tm_mib);

/*@ TASKS #736 (W1163): ME 347 attribute 15 (G.988's Relay agent options, OMCID-FIX(ipv6 host relay options)) is uploaded unless
 * the stock ONT's class lacks it - Huawei's MA5671A firmware (ma5671a_own, its omcid's 14-attribute record) and the Huawei
 * stack (its only ME 347 is the MA5671A's) do not upload it; the ZTE stack's one image is provisional (listed, not applied);
 * no persona: G.988's class. A template with an IPv6 host at OMCC 0xA2 (where the class is shown). W1334 part M34: the device is
 * built BY NAME as a unit builds it (omcid_test_cli_env_byname) — that template named by the owner (gpon.onu.mib_file), the
 * version by gpon.onu.omcc_version; a device set by hand on a template would have its own text's shape in force there, a
 * state no unit reaches */
static void t_persona_ip6h_upload(void)
{
	static const struct { const char *dev, *stack, *what; bool a15; } cs[] = {
		{ NULL, NULL, "no persona", true },
		{ "ma5671a_own", NULL, "ma5671a_own (Huawei's MA5671A firmware)", false },
		{ NULL, "HWTC", "the Huawei stack", false },
		{ NULL, "ZTEG", "the ZTE stack (one image: provisional, not applied)", true },
	};
	static struct omcid_cfg bc;
	for (u32 i = 0; i < ARRAY_LEN(cs); i++) {
		const char *const by[] = { "gpon.onu.persona", cs[i].dev, "gpon.onu.mib_file", "data_1v_8q.ini",
					   "gpon.onu.omcc_version", "162", NULL };
		char t[160];
		u16 k;
		u8 rsp[OMCI_FRAME_MAX];
		struct omci_msg r;
		bool built;
		if (cs[i].dev) {
			built = omcid_test_cli_env_byname(&bc, by, NULL) && bc.prof.base &&
				str_eq(bc.prof.base->name, cs[i].dev) && bc.tmpl_src == OMCID_SRC_UCI && bc.prof.omcc_run == 0xa2u;
		} else {
			omcid_test_persona_set(NULL);
			omcid_test_stack_set(cs[i].stack ? omcid_persona_family_of(cs[i].stack) : NULL);
			built = omcid_test_cli_env_omcc("mibs/data_1v_8q.ini", 0xa2u);
		}
		if (!built) {
			expect(0, "persona ip6h: the env builds");
			if (cs[i].dev)
				omcid_test_cli_env_byname_end();
			break;
		}
		(void)xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x3470, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
		k = upload_mask(omcid_test_cli_mib(), 347, 1);
		snprintf(t, sizeof t, "persona ip6h: %s -> ME 347 uploaded %s attribute 15 (mask 0x%04x)", cs[i].what,
			 cs[i].a15 ? "with" : "without", k);
		expect((k & 0x8000u) && !!(k & 0x0002u) == cs[i].a15, t);
		if (cs[i].dev)
			omcid_test_cli_env_byname_end();
		else
			omcid_test_cli_env_end();
	}
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
	{
		const struct omcid_persona *z = omcid_persona_family_of("ZTEG");
		bool listed = false;
		for (u32 i = 0; z && i < z->nclasses; i++)
			listed |= z->classes[i].cls.class_id == 347 && z->classes[i].evidence == OMCID_PEV_PROVISIONAL;
		expect(z && listed, "persona ip6h: the ZTE stack states its ME 347 fact provisional");
	}
}
OMCID_UTEST(t_persona_ip6h_upload);

static int send1(u16 tci, u8 act, u16 cls, u16 inst, const u8 *c, u32 n, struct omci_msg *r, u8 *rsp)
{
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci, act, cls, inst, c, n, rsp, r);
}
static bool zero_after(const struct omci_msg *r, u32 from)
{
	for (u32 i = from; i < r->content_len; i++)
		if (r->content[i])
			return false;
	return true;
}

/*@ the PTIN OLT's requests (W1062: their content, DATA — the provisioning #547-#623 in the order the OLT sent them, cut to
 * what each test needs) */
static void ptin_session(bool persona, u8 *results, u8 *mds)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 c[32];
	u32 k = 0;
	memset(c, 0, sizeof c);
	c[0] = 0x80; c[2] = 3;                                                     /*@ #537 Set MDS = 3 */
	(void)send1(0x2150, OMCI_ACT_SET, 2, 0, c, 3, &r, rsp);
	memset(c, 0, sizeof c);
	c[0] = 0x80;                                                               /*@ #593 Set VEIP 0x0101 admin 0 */
	results[k++] = send1(0x216c, OMCI_ACT_SET, 329, 0x0101, c, 3, &r, rsp) == 0 ? r.content[0] : 0xff;
	memset(c, 0, sizeof c);
	c[0] = 10; c[1] = 0x01; c[2] = 0x01;                                       /*@ #597 Create 171 0x0006 assoc 10 -> 0x0101 */
	results[k++] = send1(0x216e, OMCI_ACT_CREATE, 171, 0x0006, c, 3, &r, rsp) == 0 ? r.content[0] : 0xff;
	memset(c, 0, sizeof c);
	c[0] = 0x08;                                                               /*@ #599 Set 171 0x0006 ds mode 0 */
	results[k++] = send1(0x216f, OMCI_ACT_SET, 171, 0x0006, c, 3, &r, rsp) == 0 ? r.content[0] : 0xff;
	memset(c, 0, sizeof c);                                                    /*@ #605 Create 330 0x0101 */
	results[k++] = send1(0x2172, OMCI_ACT_CREATE, 330, 0x0101, c, 1, &r, rsp) == 0 ? r.content[0] : 0xff;
	c[0] = 0x10; c[3] = 0x09;                                                  /*@ #615 Set VEIP TCP/UDP pointer 0x0009 */
	results[k++] = send1(0x2177, OMCI_ACT_SET, 329, 0x0101, c, 4, &r, rsp) == 0 ? r.content[0] : 0xff;
	memset(c, 0, sizeof c);
	c[0] = 0x80;                                                               /*@ #619 Set 82 0x0301 admin 0 */
	results[k++] = send1(0x2179, OMCI_ACT_SET, 82, 0x0301, c, 3, &r, rsp) == 0 ? r.content[0] : 0xff;
	c[0] = 0x80; c[2] = 0x02;                                                  /*@ #621 Set 65302 0 attr 1 */
	results[k++] = send1(0x217a, OMCI_ACT_SET, 65302, 0, c, 4, &r, rsp) == 0 ? r.content[0] : 0xff;
	if (persona)
		expect(zero_after(&r, 0), "persona answers: #621 Set 65302 -> every content byte 0 (the FGW6's answer)");
	c[0] = 0x80; c[2] = 0x00; c[3] = 0x30;                                     /*@ #623 Set 65303 0x0301 attr 1 */
	results[k++] = send1(0x217b, OMCI_ACT_SET, 65303, 0x0301, c, 5, &r, rsp) == 0 ? r.content[0] : 0xff;
	memset(c, 0, sizeof c);
	c[0] = 0x41;                                                               /* #6862 Get 90 attrs 2 + 8 */
	results[k++] = send1(0x2da9, OMCI_ACT_GET, 90, 0, c, 2, &r, rsp) == 0 ? r.content[0] : 0xff;
	if (persona)
		expect(r.content[0] == 0 && get_be16(r.content + 1) == 0x4100 && r.content[3] == 0x00 && r.content[4] == 0x19 &&
		       zero_after(&r, 5) && 1, "persona answers: #6862 Get 90 0x4100 -> 0, 0x4100, op state 0, level 0x19 (the FGW6's)");
	c[0] = 0x80;
	(void)send1(0x2178, OMCI_ACT_GET, 2, 0, c, 2, &r, rsp);
	*mds = r.content[3];
}

static void t_persona_answers(void)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 c[32], res[10], mds = 0;
	const struct omcid_persona_note *nt;
	u32 total = 0, n;
	if (!fgw6_env()) {
		expect(0, "persona answers: the FGW6 daemon MIB builds");
		return;
	}
	ptin_session(true, res, &mds);
	expect(res[0] == 0 && res[1] == 0 && res[2] == 0 && res[3] == 0 && res[4] == 0 && res[5] == 0 && res[6] == 0 &&
	       res[7] == 0 && res[8] == 0, "persona answers: the FGW6's result 0 to the VEIP Sets, the ME 171 assoc-10 Create / "
	       "Set, the ME 330 Create, the ME 82 / 65302 / 65303 Sets and the ME 90 Get");
	/* MDS = 3 -> 4 (the Set counts), + 8 writes = 12 */
	expect(mds == 12, "persona answers: the data sync counts every accepted write, the promiscuous ones included (the FGW6's "
	       "rule: 4 + 26 = 30 at #617)");
	n = omcid_persona_notes(&nt, &total);
	for (u32 i = 0; i < n && (n != 2 || total != 2); i++)
		SAY("  persona note: class %u inst 0x%04x action %u result %u count %u\n", nt[i].cls, nt[i].inst, nt[i].action,
		    nt[i].result, nt[i].count);
	expect(n == 2 && total == 2 && nt[0].cls == 65302 && nt[0].action == OMCI_ACT_SET && nt[0].result == 4 &&
	       nt[1].cls == 65303, "persona answers: the owner's record names the two Sets accepted and not done (65302 / 65303, "
	       "omcid's own answer 4)");
	/* the stored and read back */
	{
		const struct me *v = mib_me_find(omcid_test_cli_mib(), 329, 0x0101), *u = mib_me_find(omcid_test_cli_mib(), 82, 0x0301);
		expect(v && get_be16(v->data + 27) == 0x0009 && u && u->data[0] == 0 && mib_me_find(omcid_test_cli_mib(), 330, 0x0101),
		       "persona answers: the VEIP's TCP/UDP pointer, the video UNI's admin state and the ME 330 are STORED");
	}
	/*@ #543 Get OLT-G attr 4: 14 zero bytes */
	memset(c, 0, sizeof c);
	c[0] = 0x10;
	expect(send1(0x2153, OMCI_ACT_GET, 131, 0, c, 2, &r, rsp) == 0 && r.content[0] == 0 && zero_after(&r, 3),
	       "persona answers: #543 Get OLT-G time of day -> 14 zero bytes (the FGW6's; omcid's default template answers ASCII)");
	/*@ #521 Get 287 attr 1: the FGW6's 93 classes */
	c[0] = 0x80;
	expect(send1(0x2148, OMCI_ACT_GET, 287, 0, c, 2, &r, rsp) == 0 && r.content[0] == 0 && get_be32(r.content + 3) == 186,
	       "persona answers: #521 Get ME 287 ME type table -> 186 bytes (the FGW6's 93 classes)");
	/*@ #555 Create 171 0x0003 assoc 2 -> PPTP 0x0101, #767 Get TPIDs, #771 Get 0x4400 */
	memset(c, 0, sizeof c);
	c[0] = 2; c[1] = 0x01; c[2] = 0x01;
	expect(send1(0x2159, OMCI_ACT_CREATE, 171, 0x0003, c, 3, &r, rsp) == 0 && r.content[0] == 0,
	       "persona answers: #555 Create 171 0x0003 on the PPTP -> 0");
	memset(c, 0, sizeof c);
	c[0] = 0x38;
	expect(send1(0x22ff, OMCI_ACT_GET, 171, 0x0003, c, 2, &r, rsp) == 0 && r.content[0] == 0 &&
	       get_be16(r.content + 1) == 0x3800 && get_be16(r.content + 3) == 0x8100 && get_be16(r.content + 5) == 0x8100,
	       "persona answers: #767 Get 171 TPIDs -> 0x8100 / 0x8100 (the FGW6's default)");
	c[0] = 0x44;
	expect(send1(0x2303, OMCI_ACT_GET, 171, 0x0003, c, 2, &r, rsp) == 0 && r.content[0] == 0 &&
	       get_be16(r.content + 1) == 0x4400 && get_be16(r.content + 3) == 0 && get_be32(r.content + 5) == 48 &&
	       zero_after(&r, 9), "persona answers: #771 Get 171 0x4400 -> 0, 0x4400, attribute 2 = 0, table size 48 (the FGW6's)");
	/* a Get naming an attribute the ME lacks at this OMCC version (ONU-G attr 13 Ext TC options: 0xA2 only) answers 0
	 * with the supported subset (the FGW6's promiscuous Get); omcid's own answer is 1 (below, persona off) */ /*@ W1065 */
	memset(c, 0, sizeof c);
	c[0] = 0x80; c[1] = 0x08;
	expect(send1(0x2400, OMCI_ACT_GET, 256, 0, c, 2, &r, rsp) == 0 && r.content[0] == 0 && get_be16(r.content + 1) == 0x8000,
	       "persona answers: Get ONU-G attrs 1 + 13 -> 0 with attribute 1 only (the FGW6's promiscuous Get)");
	/*@ the router point stays the PPTP (personas.json router_point): #549 Create 45 0x0002, #553 Create 47 0x0003 TP 1 -> 0x0101 */
	memset(c, 0, sizeof c);
	msbp_content(c, 1, 1, 0, 0, 300);
	(void)send1(0x2156, OMCI_ACT_CREATE, 45, 0x0002, c, 32, &r, rsp);
	mbpcd_content(c, 0x0002, 1, 0x0101, 0);
	expect(send1(0x2158, OMCI_ACT_CREATE, 47, 0x0003, c, 32, &r, rsp) == 0 && r.content[0] == 0 &&
	       omcid_place_lan_owner(omcid_test_cli_ctx(), 0x0003),
	       "persona answers: the PPTP's bridge port owns the LAN (the router point is the PPTP, not the VEIP sink)");
	/* ONU2-G attribute 2 PRESENTS the FGW6's OMCC 0x86 (the identity's omcc), omcid running at 160 */
	{
		static struct omcid_ident id;
		memset(&id, 0, sizeof id);
		id.on = true;
		id.tm = -1;
		id.omcc = 134;
		omcid_ident_set(&id);
		memset(c, 0, sizeof c);
		c[0] = 0x40;
		expect(send1(0x2401, OMCI_ACT_GET, 257, 0, c, 2, &r, rsp) == 0 && r.content[0] == 0 && r.content[3] == 0x86,
		       "persona answers: ONU2-G OMCC version presented 0x86 (the FGW6's)");
		omcid_ident_set(NULL);
	}
	/* the owner's document carries the persona */
	{
		static char buf[OMNG_PERSONA_DOC_MAX];   /* (persona.json's bound: cells[] made the member larger than 8 KiB, part O5a (4)) */
		struct omcid_rbjson j;
		strbuf sb;
		const struct omcid_rb_ops *rb;
		sb_init(&sb, buf, sizeof buf);
		rb = omcid_rbjson_init(&j, &sb, true);
		rb->table_open(rb->u, NULL);
		omcid_test_persona_render(rb);
		rb->table_close(rb->u);
		expect(!sb.overflow && omcid_test_cell_in_force(buf, "dying_gasp", "\"value\":\"on\",\"hex\":null,\"from\":\"model\"}"),
		       "persona doc: the row dying_gasp is the persona's decision (TASKS #688: a reboot of ours reads it)");
		expect(!sb.overflow && strstr(buf, "\"name\":\"fgw6\"") &&
		       omcid_test_cell_in_force(buf, "unsupported", "\"value\":\"success\",\"hex\":null,\"from\":\"model\"}") &&
		       strstr(buf, "\"class\":90") && strstr(buf, "\"class\":329") &&
		       strstr(buf, "\"accepted_unapplied\":3") && strstr(buf, "\"class\":65302"),
		       "persona doc: the status names the persona, what it does not deliver and what it accepted without doing");
		if (sb.overflow || !strstr(buf, "\"class\":329"))
			SAY("  persona doc (%u bytes%s): %s\n", (unsigned)sb.len, sb.overflow ? ", OVERFLOW" : "", buf);
	}
	fgw6_end();

	/*@ the persona OFF (the default template, -o 160): the DEFAULT POLICY (TASKS #689, W1066; omcid_test_accept.c has its
	 * rules one by one) — omcid's own refusals of the writes (W1062 §4.1: 5 3 5 4 5 4 4 4) are answered done and stored, the
	 * Get of ME 90 (nobody created it: a probe) is answered as present (W1079: 0), and NOTHING is a persona's: no promiscuous
	 * Get subset */
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini")) {
		expect(0, "persona off: the default daemon MIB builds");
		return;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	ptin_session(false, res, &mds);
	expect(res[0] == 0 && res[1] == 0 && res[2] == 0 && res[3] == 0 && res[4] == 0 && res[5] == 0 && res[6] == 0 &&
	       res[7] == 0 && res[8] == 0, "persona off: the default policy answers the 8 refused writes done and the probe Get 90 "
	       "as present");
	expect(mds == 12, "persona off: the writes answered done count in the data sync as carried-out ones (4 + 8)");
	memset(c, 0, sizeof c);
	c[0] = 0x80; c[1] = 0x08;
	expect(send1(0x2400, OMCI_ACT_GET, 256, 0, c, 2, &r, rsp) == 0 && r.content[0] != 0,
	       "persona off: Get ONU-G attrs 1 + 13 -> omcid's own refusal (no persona: no promiscuous Get)");
	n = omcid_persona_notes(&nt, &total);
	expect(total == 9, "persona off: the 8 writes answered done and the faked probe are in the owner's record");
	/*@ W1140 F2: the OLT's MIB reset rebuilds the MIB, and the record of what was kept / refused for the old one goes with it
	 * (the bench spare kept thaad's 27 entries across a MIB rebuild; on fibre every rejoin added to them) */
	memset(c, 0, sizeof c);
	(void)send1(0x2500, OMCI_ACT_MIB_RESET, 2, 0, c, 0, &r, rsp);
	n = omcid_persona_notes(&nt, &total);
	expect(n == 0 && total == 0, "persona off: an OLT MIB reset empties the owner's record (it belonged to the old MIB)");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_persona_answers);

/*@ ============================================================================================ W1342 (W1334 step 2)
 * (A) TASKS #782 (W1306 A1): what the OLT is SHOWN of an attribute — defined, readable, writable, set by create, uploaded — is
 * the stock ONT's class where the profile states it, through ONE accessor (omcid_mib.c omcid_attr_shown): the Get pre-check,
 * the Set permission, the upload. Under the G-010G-R (its template, its OEM table, W1306's rows): ME 268's attributes 6 / 8
 * (stock2: not supported) are read; the four attributes its class makes writable and stock2's model read-only are written; the
 * nine it makes read-only and stock2's writable answer 9; W1334 §5.2.1 F4: an attribute its class words readable where
 * stock2's model is write-only (ME 138 attribute 8: rd_on) is read. W1334 §5.2.1 F1: which INSTANCES the upload carries stays
 * the module's rule — the LCT's 83:257 and an OLT-created PM ME (24) stay out under the G-010G-R as with no persona, 158:0 and
 * 83:257 under the MitraStar. (B) W1333 R1: ME 7's product code (attribute 5, which stock2's class lacks) is appended — a
 * DERIVED class — stored from the model's cell 7.0.5, read, uploaded (a record of mask 0x0800 per instance), never driven. */
static u16 g_sh_tci = 0x3400;
static struct omci_msg g_sh_r;
static u8 g_sh_rsp[OMCI_FRAME_MAX];
static u8 sh_req(u8 act, u16 cls, u16 inst, u16 mask, const u8 *v, u32 nv)
{
	u8 c[OMCI_BASELINE_CONTENT];
	u32 n = 0;
	memset(c, 0, sizeof c);
	if (act != OMCI_ACT_CREATE) {
		set_be16(c, mask);
		n = 2;
	}
	if (nv && n + nv <= sizeof c) {
		memcpy(c + n, v, nv);
		n += nv;
	}
	return send1(g_sh_tci++, act, cls, inst, c, n, &g_sh_r, g_sh_rsp) == 0 && g_sh_r.content_len ? g_sh_r.content[0] : 0xff;
}

static bool sh_env(const char *dev, bool own_template)
{
	const struct omcid_persona *p = dev ? omcid_persona_find(dev) : NULL;
	omcid_test_persona_set(p);
	if ((dev && !p) || !(own_template ? p && p->mib && omcid_test_cli_env_text(p->mib, p->mib_len, 160u)
					: omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))) {
		omcid_test_persona_set(NULL);
		return false;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return true;
}

static void sh_end(void)
{
	omcid_test_cli_env_end();
	omcid_test_persona_set(NULL);
}

static void t_persona_shown(void)
{
	static const struct { u16 cls, inst; u8 attr, len; bool wr; } ROWS[] = {
		/*@ W1306 A1's thirteen: OEM-writable where stock2's model is read-only ... */
		{ 5, 0x0101, 3, 1, true }, { 5, 0x0101, 4, 20, true }, { 6, 0x0101, 1, 1, true }, { 256, 0, 4, 1, true },
		/* ... and OEM read-only where stock2's model is writable */
		{ 133, 0, 11, 2, false }, { 134, 0, 2, 6, false }, { 136, 1, 1, 2, false }, { 136, 1, 2, 1, false },
		{ 136, 1, 4, 2, false }, { 138, 0, 8, 25, false }, { 160, 0, 1, 2, false }, { 262, 0x8000, 3, 1, false },
		{ 65530, 0, 1, 4, false },
	};
	struct mib *dm;
	struct me *m268;
	const struct me_class *k7;
	const struct omcid_lib_class *l7;
	char t[200];
	if (!sh_env("g010g_r", true)) {
		expect(0, "persona shown: the G-010G-R daemon MIB builds from its template");
		return;
	}
	dm = omcid_test_cli_mib();
	m268 = mib_me_create(dm, 268, 0x0101, NULL);
	if (m268) {
		m268->data[9] = 0x66;   /* attribute 6, UNI counter (1 B @9) */
		m268->data[12] = 0x88;  /* attribute 8, encryption state (1 B @12) */
	}
	expect(m268 && sh_req(OMCI_ACT_GET, 268, 0x0101, 0x0500, NULL, 0) == OMCI_MR_OK && get_be16(g_sh_r.content + 1) == 0x0500 &&
	       g_sh_r.content[3] == 0x66 && g_sh_r.content[4] == 0x88,
	       "persona shown: the G-010G-R, Get 268 attributes 6 / 8 -> 0 with both values (its class defines them; stock2's "
	       "prop 0x100 answered 9)");
	for (u32 i = 0; i < ARRAY_LEN(ROWS); i++) {
		u8 v[25], want = ROWS[i].wr ? (u8)OMCI_MR_OK : (u8)OMCI_MR_ATTR_FAILED, got;
		u16 mask = omci_attr_bit(ROWS[i].attr);
		const struct me *m = mib_me_find(dm, ROWS[i].cls, ROWS[i].inst);
		if (!m)
			m = mib_me_create(dm, ROWS[i].cls, ROWS[i].inst, NULL);
		memset(v, 0, sizeof v);
		if (ROWS[i].cls == 6)
			v[0] = 47;              /* the circuit pack's own type (a value its validator takes) */
		else if (ROWS[i].cls == 256)
			v[0] = 2;               /* the option the G-010G-R presents */
		else if (ROWS[i].cls == 5 && ROWS[i].attr == 3)
			v[0] = 1;
		got = m ? sh_req(OMCI_ACT_SET, ROWS[i].cls, ROWS[i].inst, mask, v, ROWS[i].len) : 0xfe;
		snprintf(t, sizeof t, "persona shown: the G-010G-R, Set %u #0x%04x attribute %u -> %u (its class: %s; stock2's model "
			 "the other way)", ROWS[i].cls, ROWS[i].inst, ROWS[i].attr, want, ROWS[i].wr ? "writable" : "read-only");
		expect(got == want && (ROWS[i].wr || get_be16(g_sh_r.content + 3) == mask), t);
		if (got != want)
			SAY("  persona shown: got %u\n", got);
	}
	/* (B) ME 7: the derived class */
	k7 = mib_class_lookup(dm, 7);
	l7 = k7 ? omcid_persona_lib_of(k7) : NULL;
	expect(k7 && k7->nattr == 5 && l7 && l7->added == 0x0800 && k7->attrs[4].number == 5 && k7->attrs[4].size == 25 &&
	       k7->attrs[4].offset == 17 && (omcid_me_drive_mask(dm, k7) & 0xf800) == 0xf000,
	       "persona shown: the G-010G-R's ME 7 is a derived class — stock2's four attributes + the OEM's product code (5, 25 "
	       "bytes after stock2's 17), never driven");
	expect(sh_req(OMCI_ACT_GET, 7, 0, 0x0800, NULL, 0) == OMCI_MR_OK && get_be16(g_sh_r.content + 1) == 0x0800 &&
	       !memcmp(g_sh_r.content + 3, "CXC 173 3067/1 R1A\0\0\0\0\0\0\0", 25),
	       "persona shown: Get ME 7 #0 attribute 5 -> the model's cell 7.0.5 \"CXC 173 3067/1 R1A\", NUL-padded (MecMgr's "
	       "upload row 4)");
	expect(sh_req(OMCI_ACT_GET, 7, 1, 0x0800, NULL, 0) == OMCI_MR_OK && get_be16(g_sh_r.content + 1) == 0x0800 &&
	       !memcmp(g_sh_r.content + 3, "CXC 173 3067/1 R1A\0\0\0\0\0\0\0", 25),
	       "persona shown: Get ME 7 #1 attribute 5 -> the model's cell 7.1.5 \"CXC 173 3067/1 R1A\" beside the unit's own "
	       "version (W1462 FV2: a product code stands beside a per-unit version; every build's ES_PRO_CODE)");
	(void)mib_copy_ex(NULL, dm);
	expect((upload_mask(dm, 7, 0) & 0xf800) == 0xf800 && upload_record(dm, 7, 0, 0x0800) && upload_record(dm, 7, 1, 0x0800),
	       "persona shown: the G-010G-R uploads ME 7's product code, both instances, each a record of mask 0x0800 (as MecMgr)");
	/*@ W1334 §5.2.1 F1: the class's own entry is the module's rule — the LCT's ME 83 (mib_lct_create, every template; the
	 * G-010G-R's table states class 83) stays out of the snapshot, and so does an OLT-created PM ME (stock2's PM flag; an OEM's
	 * own upload rule per class is step 3's) */
	expect(mib_me_find(dm, 83, 0x0101) && !uploads(dm, 83, 0x0101),
	       "persona shown: the G-010G-R's snapshot holds no 83:257 (the module's own LCT, stock2's no-upload class)");
	{
		struct me *pm = mib_me_create(dm, 24, 0x0101, NULL);
		dm->mib_data_sync = 7;
		(void)mib_copy_ex(NULL, dm);
		expect(pm && !uploads(dm, 24, 0x0101), "persona shown: the G-010G-R, an ME 24 the OLT created is not in the next "
		       "snapshot (stock2's PM flag: the module's rule)");
		(void)mib_me_delete(dm, 24, 0x0101);
	}
	/*@ W1334 §5.2.1 F4: ME 138 attribute 8 — CIG's table words it R, stock2's model has it write-only: rd_on — a Get answers 0
	 * with the stored bytes */
	{
		struct me *m138 = mib_me_find(dm, 138, 0);
		const struct me_attr *a8 = NULL;
		if (!m138)
			m138 = mib_me_create(dm, 138, 0, NULL);
		for (u8 i = 0; m138 && i < m138->cls->nattr; i++)
			if (m138->cls->attrs[i].number == 8)
				a8 = &m138->cls->attrs[i];
		if (a8)
			memset(m138->data + a8->offset, 0x5a, a8->size);
		expect(a8 && a8->size <= 25 && sh_req(OMCI_ACT_GET, 138, 0, 0x0100, NULL, 0) == OMCI_MR_OK &&
		       get_be16(g_sh_r.content + 1) == 0x0100 && g_sh_r.content[3] == 0x5a && g_sh_r.content[2 + a8->size] == 0x5a,
		       "persona shown: the G-010G-R, Get 138 #0 attribute 8 -> 0 with the stored bytes (its class words it R; stock2's "
		       "model write-only: rd_on)");
		dm->mib_data_sync = 7;
		(void)mib_copy_ex(NULL, dm);
		expect(m138 && (upload_mask(dm, 138, 0) & 0x0100), "persona shown: the G-010G-R's snapshot carries 138 #0 attribute 8 "
		       "(rd_on: the upload's readable test is the accessor's)");
	}
	sh_end();
	if (!sh_env(NULL, false)) {
		expect(0, "persona shown: the module's daemon MIB builds");
		return;
	}
	dm = omcid_test_cli_mib();
	m268 = mib_me_create(dm, 268, 0x0101, NULL);
	expect(m268 && sh_req(OMCI_ACT_GET, 268, 0x0101, 0x0500, NULL, 0) == OMCI_MR_ATTR_FAILED &&
	       get_be16(g_sh_r.content + 30) == 0x0500, "persona shown: no persona, Get 268 attributes 6 / 8 -> stock2's 9, "
	       "execution 0x0500");
	{
		struct me *pm = mib_me_create(dm, 267, 0x0101, NULL);
		dm->mib_data_sync = 7;
		(void)mib_copy_ex(NULL, dm);
		expect(pm && !uploads(dm, 267, 0x0101) && mib_class_lookup(dm, 7)->nattr == 4,
		       "persona shown: no persona, a PM ME stays out of the upload and ME 7 is stock2's four attributes");
	}
	{
		struct me *m138 = mib_me_create(dm, 138, 0, NULL);
		expect(m138 && sh_req(OMCI_ACT_GET, 138, 0, 0x0100, NULL, 0) == OMCI_MR_ATTR_FAILED,
		       "persona shown: no persona, Get 138 #0 attribute 8 -> 9 (stock2's model: write-only)");
	}
	sh_end();
	/*@ W1334 §5.2.1 F1 under the MitraStar on the module's shape: its table states 83 and 158, the module's template holds 158:0
	 * and the LCT's 83:257 — neither enters the snapshot */
	if (!sh_env("mstc_gpt2742gx4x5v6", false)) {
		expect(0, "persona shown: the MitraStar's daemon MIB (the module's shape) builds");
		return;
	}
	dm = omcid_test_cli_mib();
	dm->mib_data_sync = 7;
	(void)mib_copy_ex(NULL, dm);
	expect(mib_me_find(dm, 158, 0) && mib_me_find(dm, 83, 0x0101) && !uploads(dm, 158, 0) && !uploads(dm, 83, 0x0101) &&
	       dm->copy_num > 0, "persona shown: the MitraStar's snapshot holds neither 158:0 nor 83:257 (the module's own; "
	       "stock2's no-upload classes)");
	sh_end();
	/*@ W1334 §5.2.1 F4: EVERY attribute the four OEM table documents word readable where stock2's model has it write-only — the
	 * rd_on bits each device loads, and no other (W1334's build spec, the step 2 fix's section, lists them) */
	{
		static const struct { const char *dev; u16 cls, rd_on; } RD[] = {
			{ "g010g_r", 138, 0x0100 },             /* CIG: 138 attribute 8 R */
			{ "g010g_d", 138, 0x0300 }, { "g010g_d", 158, 0x4000 }, { "g010g_d", 290, 0x4000 },   /* Nokia: 138 7-8, 158 2, 290 2, */
			{ "g010g_d", 441, 0x0280 },             /* 441 7 / 9 (omcid's capability: write-only actions) */
			{ "g010g_d", 332, 0x8200 },             /* 332 1 / 7 (supported when omci_psk is enabled) */
			{ "mstc_gpt2742gx4x5v6", 138, 0x0300 }, /* MitraStar: 138 7-8 */
			{ "mstc_gpt2742gx4x5v6", 332, 0x8200 },
			{ "sercomm_fg1000r", 138, 0x0300 },     /* Sercomm: 138 7-8 */
			{ "sercomm_fg1000r", 332, 0x8200 },
		};
		static const char *const DEV[] = { "g010g_r", "g010g_d", "mstc_gpt2742gx4x5v6", "sercomm_fg1000r" };
		u32 seen = 0, extra = 0;
		for (u32 d = 0; d < ARRAY_LEN(DEV); d++) {
			const struct omcid_persona *p = omcid_persona_find(DEV[d]);
			for (u32 i = 0; p && i < p->nclasses; i++) {
				const struct omcid_lib_class *lc = &p->classes[i];
				bool listed = false;
				if (!lc->rd_on)
					continue;
				for (u32 j = 0; j < ARRAY_LEN(RD); j++)
					if (str_eq(RD[j].dev, DEV[d]) && RD[j].cls == lc->cls.class_id && RD[j].rd_on == lc->rd_on)
						listed = true;
				seen += listed;
				extra += !listed;
				if (!listed)
					SAY("  persona shown: %s class %u rd_on 0x%04x not listed\n", DEV[d], lc->cls.class_id, lc->rd_on);
			}
		}
		snprintf(t, sizeof t, "persona shown: the rd_on bits the four table devices load are exactly the ten listed (seen %u, "
			 "unlisted %u)", seen, extra);
		expect(seen == ARRAY_LEN(RD) && !extra, t);
	}
	/*@ the accessor's two masks no shipped table difference exercises (W1342: rd_off, sbc_on / sbc_off) — a restatement's access
	 * word over omcid's model: ME 11 attribute 1 (stock2: RW, set by create no) as "W" (not readable) and attribute 3 as "RWS" */
	{
		const struct omcid_library *l = mini_lib("{'name': 'w1', 'label': 'x', 'classes': [{'class': 11, 'attrs': [{'n': 1, "
							 "'size': 1, 'access': 'W'}, {'n': 3, 'size': 1, 'access': 'RWS'}]}]}", NULL, NULL);
		const struct omcid_persona *w = in_lib(l, "w1");
		struct omcid_attr_shown a1, a3, b1;
		const struct me_class *k11 = omcid_class_resolve(11);
		omcid_test_persona_set(w);
		omcid_attr_shown(NULL, k11, 1, &a1);
		omcid_attr_shown(NULL, k11, 3, &a3);
		omcid_test_persona_set(NULL);
		omcid_attr_shown(NULL, k11, 1, &b1);
		expect(w && k11 && a1.defined && !a1.readable && a1.writable && !a1.set_by_create && a3.set_by_create && a3.writable &&
		       b1.readable && b1.writable, "persona shown: the accessor reads the restatement's word — readable (W: not), set by "
		       "create (RWS) — over stock2's model, which answers with no persona");
		mini_end();
	}
}
OMCID_UTEST(t_persona_shown);

/*@ (C) W1333 M2 (W1329 §6.1, TASKS #780's symptom): `absent_instance_5` answers 5 only against a CLOSED instance set — the base's
 * own MIB text in force (the G-010G-R), or a model's own rows in force. The G-010G-D, the FG1000R and the MitraStar run the
 * module's shape with their rows; since W1439 part RG they are provisional (by name only), so their rows are never held as on a
 * model the identity chose: each of W1329's eight requests is answered 5 exactly where it names an instance the closure says the
 * stock ONT lacks, and by the default policy (0) elsewhere — the Set of ME 290 #257 too (TASKS #780). (No shipped automatic
 * model with absent_instance_5 runs an open instance set any more.) */
static void sh_absent8(u8 out[8])
{
	u8 z[2] = { 0, 0 }, one = 1, a2[2] = { 0x04, 0x00 };
	out[0] = sh_req(OMCI_ACT_SET, 11, 0x0102, 0x0800, z, 1);
	out[1] = sh_req(OMCI_ACT_SET, 262, 0x8008, 0x8000, a2, 2);
	out[2] = sh_req(OMCI_ACT_GET, 6, 0x0101, 0xf000, NULL, 0);
	out[3] = sh_req(OMCI_ACT_GET, 5, 0x0101, 0x8000, NULL, 0);
	out[4] = sh_req(OMCI_ACT_GET, 263, 0x8000, 0x4000, NULL, 0);
	out[5] = sh_req(OMCI_ACT_SET, 277, 0xff00, 0x0400, z, 2);
	out[6] = sh_req(OMCI_ACT_SET, 264, 0x0102, 0x4000, &one, 1);
	out[7] = sh_req(OMCI_ACT_GET, 134, 1, 0x8000, NULL, 0);
}

static void t_persona_closed(void)
{
	static const char *const ROWS[] = { "g010g_d", "sercomm_fg1000r", "mstc_gpt2742gx4x5v6" };
	static const struct { u16 cls, inst; } AT[8] = { { 11, 0x0102 }, { 262, 0x8008 }, { 6, 0x0101 }, { 5, 0x0101 },
							 { 263, 0x8000 }, { 277, 0xff00 }, { 264, 0x0102 }, { 134, 1 } };
	char t[240];
	for (u32 i = 0; i < ARRAY_LEN(ROWS); i++) {
		u8 r[8], one = 1, d290 = 0;
		u32 n5 = 0;
		bool each = true, nokia = str_eq(ROWS[i], "g010g_d"), fg = str_eq(ROWS[i], "sercomm_fg1000r");
		if (!sh_env(ROWS[i], false)) {
			snprintf(t, sizeof t, "persona closed: %s's daemon MIB (the module's shape) builds", ROWS[i]);
			expect(0, t);
			continue;
		}
		sh_absent8(r);
		/*@ (the FG1000R's own table makes UNI-G attribute 2 read-only — realtek_oem_tables.py: AdminState read, not write — so
		 * its Set of an instance answered as present is the OEM's 9, TASKS #782; every other present one is answered done) */
		for (u32 k = 0; k < 8; k++) {
			bool lacks = omcid_persona_instances_closed(NULL, AT[k].cls, AT[k].inst);
			n5 += lacks;
			each = each && r[k] == (lacks ? (u8)OMCI_MR_UNKNOWN_ME_INST :
						fg && k == 6 ? (u8)OMCI_MR_ATTR_FAILED : (u8)OMCI_MR_OK);
		}
		if (nokia)   /* the G-010G-D creates ME 290 per UNI itself */ /*@ TASKS #780 */
			d290 = sh_req(OMCI_ACT_SET, 290, 0x0101, 0x8000, &one, 1);
		snprintf(t, sizeof t, "persona closed: %s (provisional: by name only) with its rows in force — W1329's eight requests "
			 "answered 5 where its closed set lacks the instance, else by the default policy%s", ROWS[i],
			 nokia ? "; Set 290 #257 -> 0" : "");
		expect(omcid_persona_slot(OMCID_POL_ABSENT_INSTANCE) == OMCID_AI_5 && each && n5 > 0 && n5 < 8 && d290 == OMCI_MR_OK, t);
		if (!each || !n5 || n5 == 8 || d290)
			SAY("  persona closed %s: %u %u %u %u %u %u %u %u (closed %u) / 290: %u\n", ROWS[i], r[0], r[1], r[2], r[3], r[4],
			    r[5], r[6], r[7], (unsigned)n5, d290);
		sh_end();
	}
	if (!sh_env("g010g_r", true)) {
		expect(0, "persona closed: the G-010G-R daemon MIB builds from its template");
		return;
	}
	{
		u8 r[8];
		sh_absent8(r);
		expect(omcid_persona_instances_closed(NULL, 11, 0x0102) && r[0] == OMCI_MR_UNKNOWN_ME_INST && r[4] == OMCI_MR_UNKNOWN_ME_INST &&
		       r[5] == OMCI_MR_UNKNOWN_ME_INST && r[6] == OMCI_MR_UNKNOWN_ME_INST && r[7] == OMCI_MR_UNKNOWN_ME_INST &&
		       r[2] == OMCI_MR_OK && r[3] == OMCI_MR_OK,
		       "persona closed: the G-010G-R on its own MIB text — an instance its template lacks -> 5 (PPTP 0x0102, ANI-G "
		       "0x8000, queue 0xff00, UNI-G 0x0102, IP host 1); the circuit pack / cardholder 0x0101 it has -> 0");
		if (r[0] != 5 || r[4] != 5)
			SAY("  persona closed g010g_r: %u %u %u %u %u %u %u %u\n", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
	}
	sh_end();
}
OMCID_UTEST(t_persona_closed);
