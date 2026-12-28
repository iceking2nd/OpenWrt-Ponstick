/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid unit test — THE THREE HUAWEI MODELS OVER THE SHIPPED LIBRARY (the landing L5 (b), its re-landing: W1435 §6 condition 2).
 *
 * A Huawei OLT that reads the vendor id HWTC reads ME 373 attribute 1 and ME 350 attribute 7 BEFORE its MIB reset, and resets the
 * MIB again while either is refused 4 or answered 0 with mask 0 (W942: two recorded lines). Those reads come before the point a
 * replay of a recorded session starts, so no walk sees them: this test asks them, under each of the three models chosen by name
 * (huawei_hg8240h, huawei_eg8145v5, huawei_hg8010h), on the module's PPTP template, with the OLT kept as a Huawei OLT (the
 * models' mode `huawei`). Each model's rows state 350 #0 and 373 #0 in their ids alone — the stock ONT makes both at start; the
 * module has no layout of either class and holds no instance: the class is registered from the model's table entry (part M32
 * (1)) and the row-stated id answers every request as a held instance of its class (M32 (2), M33). The OLT's Create of ME 351
 * (its PM history class, created by the OLT in each model's table) is carried out and read back. Then 65529 #0's upload by
 * mode (M32 (3): a row's upload statement follows its id): the R013 pair's rows withhold it from a third-party OLT, the
 * EG8145V5's row states no upload rule. AN ID THE ROWS STATE THAT THE MODULE DOES NOT HOLD — on a unit's build too (350 #0, 134
 * #1: decode_compile_check's by-name census) — answers as a held instance (M33): a Create 7, a message its class has no handler
 * for 2, one a handler would carry out 1 (not carried out). THE HUAWEI CORE'S FACTS PER MODEL, each where its own build's evidence
 * shows it (the models' get_undefined_src, behaviours_src, ext_lengths, classes): an attribute past the class's count answered 9
 * with every mask 0 (the HG8240H, the EG8145V5 take get_undefined; the HG8010H, whose core no evidence reads, keeps G.988's 9 with
 * the attribute in the optional mask); an ANI-G Test with select 0 answered as the family alone answers it (the EG8145V5 takes the
 * behaviour; the R013 pair keeps omcid's 3); an extended Set's content length Huawei's 1 (the HG8240H, the EG8145V5 state the
 * core's table; the HG8010H keeps G.988's 5); ONU-G battery backup = 1 refused 9 on a Huawei OLT (the EG8145V5 states its core's
 * refusal; the R013 pair stores it, 0). The known answers are the shipped documents' (src/presets/models/huawei_*.json,
 * oem_tables/huawei_*.json), written here by hand. Read and printed, never judged: the Gets of the other row-stated ids the module
 * does not hold (370, 65427, 65398). Every check is named "huawei models: …". */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_ubusapi.h"
#include "omcid_olt.h"
#include "str/str.h"
#include "crc32/crc32.h"
#include <stdio.h>
#include <string.h>

#define HW_TMPL "mibs/data_1g_8q_us1280_ds512.ini"   /* the module's PPTP template: the service point every model runs */

static struct omci_msg g_hr;
static u8 g_hrsp[OMCI_FRAME_MAX];

/* an OLT request on the build's MIB: its result (0xff = no answer), g_hr its answer */
static u8 hreq(u8 act, u16 cls, u16 inst, const u8 *c, u32 n)
{
	static u16 tci = 0x7100;
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, act, cls, inst, c, n, g_hrsp, &g_hr) == 0 &&
	       g_hr.content_len ? g_hr.content[0] : 0xff;
}
/* a Get of one mask: its result; *am the attribute mask answered (0 when the answer carries none) */
static u8 hget(u16 cls, u16 inst, u16 mask, u16 *am)
{
	u8 c[2], r;
	set_be16(c, mask);
	r = hreq(OMCI_ACT_GET, cls, inst, c, 2);
	*am = g_hr.content_len >= 3 ? get_be16(g_hr.content + 1) : 0;
	return r;
}
/* a Get of one mask: its result and the answer's attribute / optional-attribute / execution masks */
static u8 hget3(u16 cls, u16 inst, u16 mask, u16 m[3])
{
	u8 r = hget(cls, inst, mask, &m[0]);
	m[1] = g_hr.content_len >= 32 ? get_be16(g_hr.content + 28) : 0;
	m[2] = g_hr.content_len >= 32 ? get_be16(g_hr.content + 30) : 0;
	return r;
}
/* an EXTENDED Set of ONU-G attribute 6 = 0 (carried out): its answer's content length, -1 = no answer */
static int hext_set_len(void)
{
	static u8 req[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX];
	static const u8 c[3] = { 0x04, 0x00, 0x00 };
	struct omci_msg r;
	u32 crc;
	int n;
	set_be16(req, 0x7180);
	req[2] = (u8)(OMCI_ACT_SET | OMCI_MT_AR);
	req[3] = OMCI_DEV_EXTENDED;
	set_be16(req + 4, 256);
	set_be16(req + 6, 0);
	set_be16(req + 8, sizeof c);
	memcpy(req + 10, c, sizeof c);
	crc = crc32_aal5(req, 10 + sizeof c);
	req[13] = (u8)(crc >> 24); req[14] = (u8)(crc >> 16); req[15] = (u8)(crc >> 8); req[16] = (u8)crc;
	n = msg_handle(omcid_test_cli_ctx(), omcid_test_cli_mib(), req, 17, rsp, OMCI_FRAME_MAX);
	return n > 0 && omci_parse(rsp, (u32)n, &r) == 0 ? (int)r.content_len : -1;
}
static const u8 g_sel0[1] = { 0x00 };

/* (cls, inst) in the MIB upload */
static bool hup(struct mib *m, u16 cls, u16 inst)
{
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return true;
	}
	return false;
}
/* the OLT kept is v (an OLT-G row stored and identified), the MIB built again: the mode in force, by name ("" = none) */
static const char *hmode(struct mib *m, const char *v)
{
	const struct omcid_persona *p = omcid_persona_get();
	int k;
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	omcid_test_olt_row(m, v, NULL);
	omcid_olt_set(m);
	(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	k = p ? omcid_mode_of(p) : -1;
	return k >= 0 && k < (int)p->nmodes ? p->modes[k].name : "";
}
/* the module's own MIB again, no persona, no OLT kept */
static void hend(void)
{
	omcid_test_cli_env_end();
	omcid_test_persona_set(NULL);
	omcid_olt_reset();
	if (omcid_test_cli_env(HW_TMPL))
		omcid_test_cli_env_end();
}

struct hw_model {
	const char *dev;
	bool r013;            /* its row withholds 65529 #0 from a third-party OLT (not_uploaded_in third_party) */
	bool dasan;           /* its table states a mode for a DASAN OLT */
	bool undef_bare;      /* it takes get_undefined (9 with every mask 0) */
	bool anig_any;        /* it takes the behaviour ani_g_test_any_select */
	bool ext_huawei;      /* it states the core's extended answer lengths (a Set 1) */
	bool battery_9;       /* it states the core's ONU-G refusal (battery backup 1 -> 9 on a Huawei OLT) */
};
static u8 g_family_anig = 0xff;   /* the huawei family alone's answer to the ANI-G Test with select 0 (hw_family) */

static void hw_case(const struct hw_model *t)
{
	static const u8 s350[3] = { 0x80, 0x00, 0x01 }, c351[2] = { 0x00, 0x00 };
	const struct omcid_persona *p = omcid_persona_find(t->dev);
	char what[240];
	struct mib *m;
	const char *mode;
	u16 a7, a1, ac, a7s, gx;
	u8 g7, g1, cr, gc, s1, g7s, g370, g65427, g65398, g370z, g65427z;
	bool sh, st, mt, sd = true;
	omcid_olt_reset();
	omcid_test_persona_set(p);
	if (!p || !p->inst || !omcid_test_cli_env(HW_TMPL)) {
		snprintf(what, sizeof what, "huawei models: %s is in the shipped library with its rows and builds on the PPTP template", t->dev);
		expect(0, what);
		hend();
		return;
	}
	m = omcid_test_cli_mib();
	mode = hmode(m, "HWTC");
	snprintf(what, sizeof what, "huawei models: %s by name, a Huawei OLT kept — the mode in force is `huawei`", t->dev);
	expect(str_eq(mode, "huawei"), what);
	/*@ W942's two reads, and the OLT's Create of its PM class */
	g7 = hget(350, 0, 0x0200, &a7);
	g1 = hget(373, 0, 0x8000, &a1);
	cr = hreq(OMCI_ACT_CREATE, 351, 0x0101, c351, sizeof c351);
	gc = hget(351, 0x0101, 0x4000, &ac);
	snprintf(what, sizeof what, "huawei models: %s — Get 350 #0 attribute 7 -> 0 with the mask asked (0200), never 4 or mask 0 "
		 "(W942: what a Huawei OLT resets the MIB on)", t->dev);
	expect(g7 == OMCI_MR_OK && a7 == 0x0200 && !mib_me_find(m, 350, 0), what);
	snprintf(what, sizeof what, "huawei models: %s — Get 373 #0 attribute 1 -> 0 with mask 8000", t->dev);
	expect(g1 == OMCI_MR_OK && a1 == 0x8000 && !mib_me_find(m, 373, 0), what);
	snprintf(what, sizeof what, "huawei models: %s — the OLT's Create of ME 351 #0x0101 (its table: created by the OLT) -> 0, "
		 "made, its Get -> 0 with the mask asked", t->dev);
	expect(cr == OMCI_MR_OK && mib_me_find(m, 351, 0x0101) && gc == OMCI_MR_OK && ac == 0x4000, what);
	/* the same Get after a Set of a writable attribute of 350 #0 (its table: attribute 1 RW) */
	s1 = hreq(OMCI_ACT_SET, 350, 0, s350, sizeof s350);
	g7s = hget(350, 0, 0x0200, &a7s);
	snprintf(what, sizeof what, "huawei models: %s — a Set of 350 #0 attribute 1 (writable) -> 0, then Get 350 #0 attribute 7 "
		 "-> 0 with mask 0200 again", t->dev);
	expect(s1 == OMCI_MR_OK && g7s == OMCI_MR_OK && a7s == 0x0200, what);
	/* an attribute past the class's count: 373 #0 attribute 14 (its class has 13), ONU-G #0 attribute 16 */
	{
		u16 k14[3], k16[3];
		u8 r14 = hget3(373, 0, 0x0004, k14), r16 = hget3(256, 0, 0x0001, k16);
		bool ok14 = r14 == OMCI_MR_ATTR_FAILED && !k14[0] && !k14[2] && k14[1] == (t->undef_bare ? 0 : 0x0004);
		bool ok16 = r16 == OMCI_MR_ATTR_FAILED && !k16[0] && !k16[2] && k16[1] == (t->undef_bare ? 0 : 0x0001);
		snprintf(what, sizeof what, t->undef_bare ? "huawei models: %s — Get 373 #0 a14 and ONU-G a16 (past the class's count) -> 9 "
							    "with every mask 0 (it takes get_undefined: its core examines 1..count-1)"
							  : "huawei models: %s — Get 373 #0 a14 and ONU-G a16 (past the class's count) -> 9 with the "
							    "attribute in the optional mask (G.988's: no evidence reads this core)", t->dev);
		expect(ok14 && ok16, what);
		if (!ok14 || !ok16)
			SAY("  huawei models: %s: 373 a14 %u (%04x %04x %04x), 256 a16 %u (%04x %04x %04x)\n", t->dev, r14, k14[0], k14[1],
			    k14[2], r16, k16[0], k16[1], k16[2]);
	}
	/* an ANI-G Test with select 0, an extended Set's length, ONU-G battery backup = 1 (stored or refused) */
	{
		static const u8 b1[3] = { 0x04, 0x00, 0x01 };
		u8 rt = hreq(OMCI_ACT_TEST, 263, 0x8001, g_sel0, sizeof g_sel0), rb;
		int el = hext_set_len();
		rb = hreq(OMCI_ACT_SET, 256, 0, b1, sizeof b1);
		snprintf(what, sizeof what, t->anig_any ? "huawei models: %s — an ANI-G Test with select 0 answered as the family alone "
							  "answers it (it takes ani_g_test_any_select)"
							: "huawei models: %s — an ANI-G Test with select 0 -> 3 (omcid's: no evidence reads this core)",
			 t->dev);
		expect(t->anig_any ? (g_family_anig != 0xff && rt == g_family_anig) : rt == OMCI_MR_PARAM_ERR, what);
		snprintf(what, sizeof what, "huawei models: %s — an extended Set's answer content %s", t->dev,
			 t->ext_huawei ? "1 byte (it states its core's lengths)" : "5 bytes (G.988's: no evidence reads this core)");
		expect(el == (t->ext_huawei ? 1 : 5), what);
		snprintf(what, sizeof what, t->battery_9 ? "huawei models: %s — ONU-G battery backup = 1 on a Huawei OLT -> 9 (its core's "
							   "refusal, stated), nothing stored"
							 : "huawei models: %s — ONU-G battery backup = 1 -> 0, stored (no evidence reads this core's "
							   "handler)", t->dev);
		expect(rb == (t->battery_9 ? OMCI_MR_ATTR_FAILED : OMCI_MR_OK), what);
		if ((t->anig_any ? rt != g_family_anig : rt != OMCI_MR_PARAM_ERR) || el != (t->ext_huawei ? 1 : 5) ||
		    rb != (t->battery_9 ? OMCI_MR_ATTR_FAILED : OMCI_MR_OK))
			SAY("  huawei models: %s: ANI-G Test %u (family %u), extended Set length %d, battery 1 %u\n", t->dev, rt,
			    g_family_anig, el, rb);
	}
	/* M33 at ids the module does not hold on a unit's build either: 350 #0, 134 #1 */
	{
		static const u8 t1[1] = { 0x01 };
		u8 rc = hreq(OMCI_ACT_CREATE, 350, 0, NULL, 0), rn = hreq(OMCI_ACT_TEST, 350, 0, t1, sizeof t1),
		   rh = hreq(OMCI_ACT_TEST, 134, 1, t1, sizeof t1);
		snprintf(what, sizeof what, "huawei models: %s — at row-stated ids the module does not hold: Create 350 #0 -> 7, a Test of "
			 "350 #0 (no handler) -> 2, a Test of 134 #1 (a handler would carry it out) -> 1, nothing made", t->dev);
		expect(rc == OMCI_MR_INSTANCE_EXISTS && rn == OMCI_MR_NOT_SUPPORTED && rh == OMCI_MR_PROC_ERR &&
		       !mib_me_find(m, 350, 0) && !mib_me_find(m, 134, 1), what);
		if (rc != OMCI_MR_INSTANCE_EXISTS || rn != OMCI_MR_NOT_SUPPORTED || rh != OMCI_MR_PROC_ERR)
			SAY("  huawei models: %s: Create 350 %u, Test 350 %u, Test 134 #1 %u\n", t->dev, rc, rn, rh);
	}
	/*@ READ, NOT JUDGED (the reader's): the other row-stated ids the module does not hold — 370 #0x0101, 65427 #350, 65398 #0 —
	 * and #0 of 370 / 65427 (no row states it) */
	g370 = hget(370, 0x0101, 0x8000, &gx);
	g65427 = hget(65427, 350, 0x8000, &gx);
	g65398 = hget(65398, 0, 0x8000, &gx);
	g370z = hget(370, 0, 0x8000, &gx);
	g65427z = hget(65427, 0, 0x8000, &gx);
	SAY("  huawei models: %s (mode %s): READ 370 #0x0101 a1 -> %u; 65427 #350 a1 -> %u; 65398 #0 a1 -> %u; 370 #0 -> %u; 65427 #0 "
	    "-> %u\n", t->dev, mode, g370, g65427, g65398, g370z, g65427z);
	if (g7 || a7 != 0x0200 || g1 || cr || gc || s1 || g7s || a7s != 0x0200)
		SAY("  huawei models: %s: Get 350 a7 %u (%04x), 373 a1 %u (%04x), Create 351 %u, its Get %u (%04x), Set 350 a1 %u, Get 350 "
		    "a7 %u (%04x)\n", t->dev, g7, a7, g1, a1, cr, gc, ac, s1, g7s, a7s);
	/* 65529 #0's upload by mode */
	sh = hup(m, 65529, 0);
	mode = hmode(m, "ZTEG");
	mt = str_eq(mode, "third_party");
	st = hup(m, 65529, 0);
	if (t->dasan) {
		const char *md = hmode(m, "DSNW");
		sd = str_eq(md, "dasan") && hup(m, 65529, 0);
	}
	snprintf(what, sizeof what, t->r013 ? "huawei models: %s — 65529 #0 uploaded to a Huawei OLT, withheld from a third-party OLT "
					     "(its row: not_uploaded_in third_party)"
					   : "huawei models: %s — 65529 #0 uploaded in every mode (its row states no upload rule)", t->dev);
	expect(mib_me_find(m, 65529, 0) && mt && sh && st == !t->r013 && sd, what);
	if (!mt || !sh || st != !t->r013 || !sd)
		SAY("  huawei models: %s: 65529 #0 uploaded huawei %d, third_party %d (mode %s), dasan %d\n", t->dev, sh, st, mode, sd);
	hend();
}

/* the huawei family alone (no model), a Huawei OLT kept: its ANI-G Test answer with select 0 — the answer a model taking the
 * behaviour gives (no Test-result hook in the unit test: the family answers as its handler does here) */
static void hw_family(void)
{
	const struct omcid_persona *f = omcid_persona_find("huawei");
	g_family_anig = 0xff;
	omcid_olt_reset();
	omcid_test_persona_set(f);
	if (f && omcid_test_cli_env(HW_TMPL)) {
		(void)hmode(omcid_test_cli_mib(), "HWTC");
		g_family_anig = hreq(OMCI_ACT_TEST, 263, 0x8001, g_sel0, sizeof g_sel0);
	}
	expect(f && g_family_anig != 0xff && g_family_anig != OMCI_MR_PARAM_ERR,
	       "huawei models: the huawei family alone answers an ANI-G Test with select 0 (not 3)");
	hend();
}

static void t_huawei_models(void)
{
	static const struct hw_model T[] = {
		{ "huawei_hg8240h", true, false, true, false, true, false },
		{ "huawei_eg8145v5", false, true, true, true, true, true },
		{ "huawei_hg8010h", true, false, false, false, false, false },
	};
	hw_family();
	for (u32 i = 0; i < ARRAY_LEN(T); i++)
		hw_case(&T[i]);
}
OMCID_UTEST(t_huawei_models);

/*@ THE HN8145X6N PROFILE'S OWN FACTS: its two behaviours and its four answers for ME 303 (the firmware has no
 * libomci_ethoam.so, so class 303 is unknown: result 4 for every message type, the OLT's two Sets included) */
static void t_huawei_hn8145x6n(void)
{
	const struct omcid_persona *p = omcid_persona_find("huawei_hn8145x6n");
	const struct omng_prow *row = NULL;
	struct omci_msg r;
	u8 res = 0, c[4];
	omcid_olt_reset();
	omcid_test_persona_set(p);
	expect(p && omcid_persona_quirk(OMCID_PQ_EXT_PM_ANY_PARENT) && omcid_persona_quirk(OMCID_PQ_VLAN_TAG_ANY_MODE),
	       "huawei hn8145x6n: the model states ext_pm_any_parent and vlan_tag_any_mode");
	expect(omcid_persona_fixed(303, OMCI_ACT_SET, 0, 0x2000, &res, &row) && res == OMCI_MR_UNKNOWN_ME,
	       "huawei hn8145x6n: Set 303 #0 mask 0x2000 is a fixed answer 4");
	res = 0;
	expect(omcid_persona_fixed(303, OMCI_ACT_SET, 0, 0xc000, &res, &row) && res == OMCI_MR_UNKNOWN_ME,
	       "huawei hn8145x6n: Set 303 #0 mask 0xc000 is a fixed answer 4");
	if (omcid_test_cli_env(HW_TMPL)) {
		u8 a, g;
		(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
		set_be16(c, 0x2000);
		c[2] = 0;
		c[3] = 0;
		a = hreq(OMCI_ACT_SET, 303, 0, c, 4);
		set_be16(c, 0x8000);
		g = hreq(OMCI_ACT_GET, 303, 0, c, 2);
		expect(a == OMCI_MR_UNKNOWN_ME && g == OMCI_MR_UNKNOWN_ME && !mib_me_find(omcid_test_cli_mib(), 303, 0),
		       "huawei hn8145x6n: dispatch answers ME 303 #0 Set and Get 4, nothing made");
	} else {
		expect(0, "huawei hn8145x6n: the PPTP template builds under the model");
	}
	hend();
}
OMCID_UTEST(t_huawei_hn8145x6n);
