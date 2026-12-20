/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_equip.c — the ONU / equipment group's tests: ONU-G 256, ONU2-G 257, ANI-G 263, OLT-G 131,
 * Cardholder 5, Circuit pack 6, power shedding 133, dyn power mgmt 336, the 287 table contents, the conversions.
 * Each test builds its own ctx + MIB (cap_ctx + mib_init), configures the group's hooks BEFORE mib_init, and clears them
 * (omcid_equip_config_reset) at the end. Driver answers come from a per-test response table layered on the capture shim:
 * the captured event is the REQUEST, the response bytes are copied in afterwards. Every struct is checked as the BE bytes
 * the MIPS kernel sees (omcid_equip.h "BYTE ORDER"). */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omcid_validate.h"   /* omcid_vd_class: the A4 layout */ /*@ TASKS #629 */
#include "omcid_oltreq.h"     /* the log hook: the ME 336 capability bound */ /*@ TASKS #629 */
#include "omcid_equip.h"
#include "omcid_cli.h"      /* the read-out's core */ /*@ W1135 */
#include "omcid_alarm.h"   /* the ARC timer (omcid_alarm_tick / _next_deadline) */
#include "omcid_qos.h"
#include "omcid_vlan.h"     /* omci_olt_vendor_is (stock2's ctx+2: the OLT-G row) */ /*@ W1344 */
#include "omcid_config.h"   /* the identity omcid sets */ /*@ TASKS #621 */
#include "omcid_persona.h"  /* the stock ONT's rules and presented readings */ /*@ TASKS #735 / #736 */
#include "../config_onu/co_pure.h"   /* co_omcc_bit, the one OMCC table */ /*@ W1334 part M28 */
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <sys/socket.h>

/* ---------------------------------------------------------------- driver answers: (device, cmd) -> rc + bytes */
struct eq_resp { u8 dev; u32 cmd; int rc; u8 data[64]; u32 n; };
static struct eq_resp g_resp[16];
static u32 g_nresp;

static void resp_clear(void) { g_nresp = 0; }
static void resp_add(u8 dev, u32 cmd, int rc, const u8 *d, u32 n)
{
	struct eq_resp *r = &g_resp[g_nresp++];
	r->dev = dev; r->cmd = cmd; r->rc = rc; r->n = n;
	memset(r->data, 0, sizeof r->data);
	if (d)
		memcpy(r->data, d, n);
}
static int answer(u8 dev, u32 cmd, void *data, u32 size)
{
	for (u32 i = 0; i < g_nresp; i++)
		if (g_resp[i].dev == dev && g_resp[i].cmd == cmd) {
			if (g_resp[i].n)
				memcpy(data, g_resp[i].data, g_resp[i].n < size ? g_resp[i].n : size);
			return g_resp[i].rc;
		}
	return 0;
}
static int eq_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	(void)cap_issue(ctx, cmd, data, size);
	return answer(CAP_ONU, cmd, data, size);
}
static int eq_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	(void)cap_issue_optic(ctx, cmd, data, size);
	return answer(CAP_OPTIC, cmd, data, size);
}

/* ---------------------------------------------------------------- the hook recorders */
static struct {
	u8  eeprom[2][640];
	int eeprom_rc;
	u32 sfp_calls, sfp_dev, sfp_cmd, sfp_size;
	u8  sfp_hdr[4];
	const char *env_name[4], *env_value[4];  /* env_get table */
	u32 nenv;
	int env_rc;                               /* != 0: every env_get returns it */
	u32 nenv_olt;                             /*@ env_get calls for "olt_type" (must stay 0: TASKS #632 N2.0 (d)) */
	char ot_cur[32];                          /* the olt_type store: its content ("" = absent) */
	int ot_get_rc;                            /* != 0: every olt_type_get returns it */
	char ot_value[32];                        /* the last value olt_type_set wrote */
	u32 not_set, not_get;
	u64 clock;
	u32 ndefer, defer_delay; u16 defer_class, defer_inst, defer_tci; u8 defer_dev;
	int defer_rc;
	u32 nreboot, reboot_delay;
	int uni_rc;
	u16 uni_locked[8];
	u32 nuni;
} H;

static int h_sfp(void *user, u32 dev, u32 cmd, void *payload, u32 size)
{
	u8 *p = payload;
	u16 cnt = get_be16(p), start = get_be16(p + 2);
	(void)user;
	H.sfp_calls++; H.sfp_dev = dev; H.sfp_cmd = cmd; H.sfp_size = size;
	memcpy(H.sfp_hdr, p, 4);
	if (H.eeprom_rc)
		return H.eeprom_rc;
	if (dev < 2 && (u32)start + cnt <= 640)
		memcpy(p + 4, H.eeprom[dev] + start, cnt);
	return 0;
}
static int h_env_get(void *user, const char *name, char *buf, u32 cap)
{
	(void)user;
	if (strcmp(name, "olt_type") == 0)
		H.nenv_olt++;
	if (H.env_rc)
		return H.env_rc;
	for (u32 i = 0; i < H.nenv; i++)
		if (strcmp(H.env_name[i], name) == 0) {
			strlcpy(buf, H.env_value[i], cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
/*@ (no env-write hook: omcid has no U-Boot env writer since TASKS #632 (b) — OMCID-FIX(o7 latch not in the env); an env
 * write by this group is impossible by construction, the daemon's is omcid_exec_diff's check_env_writes) */
/*@ the olt_type store (OMCID-FIX(olt type not in the env)): a one-value file model */
static int h_ot_get(void *user, char *buf, u32 cap)
{
	(void)user;
	H.not_get++;
	if (H.ot_get_rc)
		return H.ot_get_rc;
	if (!H.ot_cur[0])
		return OMCID_ENV_ABSENT;
	strlcpy(buf, H.ot_cur, cap);
	return 0;
}
static int h_ot_set(void *user, const char *value)
{
	(void)user;
	strlcpy(H.ot_value, value, sizeof H.ot_value);
	strlcpy(H.ot_cur, value, sizeof H.ot_cur);
	H.not_set++;
	return 0;
}
static u64 h_clock(void *user) { (void)user; return H.clock; }
static int h_defer(void *user, u32 delay, u16 cls, u16 inst, u16 tci, u8 dev)
{
	(void)user;
	H.ndefer++; H.defer_delay = delay; H.defer_class = cls; H.defer_inst = inst; H.defer_tci = tci; H.defer_dev = dev;
	return H.defer_rc;
}
static int h_reboot(void *user, u32 delay) { (void)user; H.nreboot++; H.reboot_delay = delay; return 0; }
static int h_uni_lock(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx;
	if (H.nuni < 8)
		H.uni_locked[H.nuni++] = me_id;
	return H.uni_rc;
}

static void hooks_all(void)
{
	struct omcid_equip_hooks h;
	memset(&h, 0, sizeof h);
	h.sfp_ioctl = h_sfp; h.env_get = h_env_get; h.clock_us = h_clock;
	h.olt_type_get = h_ot_get; h.olt_type_set = h_ot_set;
	h.test_defer = h_defer; h.reboot = h_reboot; h.uni_lock = h_uni_lock;
	omcid_equip_hooks_set(&h);
}

/* every test starts here: H cleared, hooks set (or not), OMCC version, then ctx + MIB */
static void eq_setup(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, bool hooks, u8 omcc)
{
	memset(&H, 0, sizeof H);
	resp_clear();
	if (hooks)
		hooks_all();
	else
		omcid_equip_hooks_set(NULL);
	omcid_omcc_version_set(omcc);
	mib_init(mib);
	cap_ctx(ctx, mib, cap);
	ctx->dev_issue = eq_issue;
	ctx->dev_issue_optic = eq_issue_optic;
}
static void eq_done(void) { omcid_equip_config_reset(); resp_clear(); }

/* a class slot the walk can find, without registering a class another group owns (UNI 11 / VEIP 329) */
static u32 g_fake_updates;
static u16 g_fake_updated[8];
static enum omci_result fake_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib;
	if (g_fake_updates < 8)
		g_fake_updated[g_fake_updates] = me->instance;
	g_fake_updates++;
	return OMCI_MR_OK;
}
static const struct me_class fake_uni = { .class_id = 11, .name = "fake PPTP", .update = fake_update };
static const struct me_class fake_veip = { .class_id = 329, .name = "fake VEIP", .update = fake_update };
/*@ a test double for a class: REPLACES the registered class when one exists (since the merge of 2026-10-13 the UNI group
 * registers real 11 and 157 — the double's update counter must still be the one the walk reaches), else appends one */
static void add_fake_class(struct mib *m, const struct me_class *c)
{
	for (u32 i = 0; i < m->nclass; i++)
		if (m->classes[i].class_id == c->class_id) {
			m->classes[i].cls = c;
			return;
		}
	m->classes[m->nclass].class_id = c->class_id;
	m->classes[m->nclass].cls = c;
	m->classes[m->nclass].head = -1;
	m->nclass++;
}

static u32 find_ev(const struct cap *c, u8 dev, u32 cmd, u32 from)
{
	for (u32 i = from; i < c->n; i++)
		if (c->ev[i].dev == dev && c->ev[i].cmd == cmd)
			return i;
	return 0xffffffffu;
}

/* ================================================================================ registry + OMCC */
static void t_eq_registry(void)
{
	static const u16 mine[] = { 5, 6, 131, 133, 263, 336 };
	const struct me_class *g = omci_me_class_find(256), *g2 = omci_me_class_find(257);
	for (u32 i = 0; i < ARRAY_LEN(mine); i++)
		expect(omci_me_class_find(mine[i]) != NULL, "equip: class registered");
	expect(omci_me_class_find(288) != NULL && omci_me_class_find(289) != NULL,
	       "equip: 288/289 registered (by the selfdesc group, omcid_me_selfdesc.c — on-demand instances)");
	expect(omci_me_class_find(287) != NULL && omci_me_class_find(287)->tbl != NULL,
	       "287 registered by the selfdesc group (omcid_me_selfdesc.c) with this group's table contents");
	expect(g && g->update == omcid_onu_g_update && g->validate == omcid_onu_g_validate, "equip: ONU-G hooks wired");
	expect(g && g->actions[18] == omcid_onu_g_test && g->actions[24] == omcid_onu_g_sync_time &&
	       g->actions[25] == omcid_reboot && g->actions[16] == NULL, "equip: ONU-G Test at 18 (not 16), SyncTime 24, Reboot 25");
	expect(g2 && g2->update == omcid_onu2_g_update && g2->shutdown == omcid_onu2_g_shutdown, "equip: ONU2-G hooks wired");
	expect(omci_me_class_find(263)->actions[18] != NULL && omci_me_class_find(6)->actions[25] == omcid_reboot,
	       "equip: ANI-G Test, circuit pack Reboot");
}
OMCID_UTEST(t_eq_registry);

static void t_eq_omcc(void)
{
	static const struct { u8 v, ver; u32 bit; } k[] = {
		{ 0x80, 0x80, 0x40 }, { 0x81, 0x81, 0x40 }, { 0x82, 0x82, 0x4 }, { 0x86, 0x86, 0x40 }, { 0x96, 0x96, 0x40 }, { 0xa0, 0xa0, 0x80 },
		{ 0xa2, 0xa2, 0x200 }, { 0xa3, 0xa3, 0x200 }, { 0xa4, 0xa4, 0x200 }, { 0xb0, 0xb0, 0x80 }, { 0xb3, 0xb3, 0x200 },
		{ 0xb4, 0xb4, 0x200 },
		{ 0x87, 0x82, 0x4 }, { 0x7f, 0x82, 0x4 }, { 0xa5, 0x82, 0x4 }, { 0xb5, 0x82, 0x4 }, { 0x95, 0x82, 0x4 },
	};
	bool ok = true;
	for (u32 i = 0; i < ARRAY_LEN(k); i++) {
		omcid_omcc_version_set(k[i].v);
		if (omcid_omcc_version() != k[i].ver || omcid_omcc_bit() != k[i].bit)
			ok = false;
	}
	expect(ok, "omcc: the 0x408318 mapping (one-hot bit; unknown -> 0x82/bit 4; 0xA3/0xA4/0xB3/0xB4 -> 0xA2's bit 0x200, "
	       "OMCID-FIX(omcc a3 and later); 0x80/0x81 -> 0x86's bit 0x040, omcc 80 and 81)");
	{
		u32 nk = 0;
		for (u32 v = 0; v < 0x200u; v++)
			nk += omcid_omcc_known(v);
		expect(nk == 18 && omcid_omcc_known(0x96) && omcid_omcc_known(0xb4) && !omcid_omcc_known(0x87) &&
		       !omcid_omcc_known(0xa5) && !omcid_omcc_known(0x1a0), "omcc: 18 known versions (0x80-0x86, 0x96, 0xA0-0xA4, 0xB0-0xB4)");
	}
	/* THE ONE TABLE (co_pure.c co_omcc_bit, which the library compiler reads too) against stock2's mapping as its
	 * code computes it (0x408318: 1 << (v & 15) for 0x80-0x86 / 0x96, 1 << ((v & 15) + 7) for 0xA0-0xA4 / 0xB0-0xB4, else the
	 * 0x82 / bit 4 default) with the two fixes (a bit past 0x200 -> 0x200; 0x001 / 0x002 -> 0x040) — every value 0-0xff through
	 * the setter, and the table's own answer 0-0x1ff (0 = not a version presented, exactly where the list says unknown) */ /*@ W1334 part M28 */
	{
		u32 bad = 0;
		for (u32 v = 0; v < 0x200u; v++) {
			u32 want = 0;
			if ((v >= 0x80u && v <= 0x86u) || v == 0x96u)
				want = 1u << (v & 15u);
			else if ((v >= 0xA0u && v <= 0xA4u) || (v >= 0xB0u && v <= 0xB4u))
				want = 1u << ((v & 15u) + 7u);
			if (want > 0x200u)
				want = 0x200u;
			if (want == 0x1u || want == 0x2u)
				want = 0x40u;
			bad += co_omcc_bit(v) != want || omcid_omcc_known(v) != (want != 0);
			if (v <= 0xffu) {
				omcid_omcc_version_set((u8)v);
				bad += omcid_omcc_version() != (want ? v : 0x82u) || omcid_omcc_bit() != (want ? want : 4u);
			}
		}
		expect(!bad, "omcc: the one table (co_omcc_bit) and the setter map every value as stock2's code with the two fixes");
	}
	/* every attribute mask the model carries is supported at a G.988-later version (stock2: none at 0xA3/0xA4) */
	omcid_omcc_version_set(0xa3);
	expect(omcid_omcc_supports(0x3ff) && omcid_omcc_supports(0x3fc) && omcid_omcc_supports(0x300) &&
	       omcid_omcc_supports(0x200) && omcid_omcc_supports(0x380) && omcid_omcc_version() == 0xa3,
	       "omcc 0xA3: reports 0xA3, supports every attribute mask (0x3ff/0x3fc/0x300/0x200) and the 0x380 VLAN table");
	omcid_omcc_version_set(0xa0);
	expect(omcid_omcc_supports(0x3fc) && !omcid_omcc_supports(0x300), "omcc: 0xA0 is in 0x3fc, not in 0x300");
	omcid_omcc_version_set(0x80);
	expect(omcid_omcc_supports(0x3fc) && !omcid_omcc_supports(0x300) && !omcid_omcc_supports(0x380) &&
	       omcid_omcc_version() == 0x80, "omcc 80 and 81: 0x80 reports 0x80, is in 0x3fc (stock2: not), not in 0x300 / 0x380");
	eq_done();
	expect(omcid_omcc_version() == 0xa0, "omcc: config reset -> 0xA0 (omcid.sh default)");
}
OMCID_UTEST(t_eq_omcc);

/*@ W1334 part M28: AN ATTRIBUTE A TABLE DOCUMENT MASKS OUT AT ITS ONT'S VERSION IS ABSENT. The OMCC-mask test library
 * (src/presets/test/lib_omcc — its ONU-G record carries 10-12 at OMCC mask 0x300 and 13 at 0x3ff, lists no 9; its model states
 * 257.2 = 160), compiled by the real compiler at build time (build/lib_omcc: src/presets/tool.mk; never committed compiled).
 * Under its device, at OMCC 0xA0 (bit 0x080): the class fact holds 9-12 absent and 13 present; a Get of attribute 10 is answered
 * exactly as a Get of 9 (absent by the whole list) is — where under no device the module answers 10 with its value
 * (OMCID-FIX(onu-g logical at any omcc)), so the probe tells the answers apart; a Get of 13, masked IN, answers its value — where
 * the module's own class (mask 0x200) leaves it out at 0xA0 */
struct onug_ans { u8 res; u16 mask, opt, exec; };
static struct onug_ans onug_get(struct omci_ctx *ctx, struct mib *mib, u16 tci, u16 mask)
{
	struct onug_ans a;
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	memset(&a, 0xff, sizeof a);
	set_be16(c, mask);
	if (xfer(ctx, mib, tci, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r) == 0 && r.content_len >= 32) {
		a.res = r.content[0];
		a.mask = get_be16(r.content + 1);
		a.opt = get_be16(r.content + 28);
		a.exec = get_be16(r.content + 30);
	}
	return a;
}

/* two Get answers alike: the result and the attribute mask equal, and each of the optional / execution masks either empty in both
 * or naming each its own asked attribute (bx, by) and nothing else */
static bool answered_alike(struct onug_ans x, u16 bx, struct onug_ans y, u16 by)
{
	return x.res == y.res && x.mask == y.mask && (x.opt == 0 || x.opt == bx) && (y.opt == 0 || y.opt == by) &&
	       !x.opt == !y.opt && (x.exec == 0 || x.exec == bx) && (y.exec == 0 || y.exec == by) && !x.exec == !y.exec;
}

static void t_eq_onu_g_omcc_absent(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	const struct omcid_library *sl = omcid_library_refresh("build/lib_omcc/personas.json", "src/presets/test/lib_rows/persona/",
								 NULL, omcid_test_lib_read, NULL, NULL);
	const struct omcid_persona *d = NULL;
	const struct omcid_lib_class *lc;
	struct onug_ans own10, a9, a10, a13;
	for (u32 k = 0; sl && sl->loaded && k < sl->ndev; k++)
		if (sl->p[k].name && !strcmp(sl->p[k].name, "synth_omcc"))
			d = &sl->p[k];
	expect(d != NULL, "onu-g omcc mask: the OMCC-mask test library (build/lib_omcc) loaded, its device synth_omcc found");
	if (!d) {
		omcid_test_lib_sweep();
		return;
	}
	omcid_onu_g_logical_set(true);
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	ctx.omcc_mask = omcid_omcc_bit();
	own10 = onug_get(&ctx, &mib, 1, 0x0040);
	omcid_test_persona_set(d);
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	ctx.omcc_mask = omcid_omcc_bit();
	lc = omcid_persona_class_fact(256);
	a9 = onug_get(&ctx, &mib, 2, 0x0080);
	a10 = onug_get(&ctx, &mib, 3, 0x0040);
	a13 = onug_get(&ctx, &mib, 4, 0x0008);
	SAY("  onu-g omcc mask: no device Get 10 %u mask 0x%04x; under synth_omcc Get 9 %u 0x%04x opt 0x%04x exec 0x%04x, Get 10 %u "
	    "0x%04x opt 0x%04x exec 0x%04x, Get 13 %u 0x%04x; fact absent 0x%04x present 0x%04x\n", own10.res, own10.mask, a9.res,
	    a9.mask, a9.opt, a9.exec, a10.res, a10.mask, a10.opt, a10.exec, a13.res, a13.mask, lc ? lc->absent : 0xffffu,
	    lc ? lc->present : 0xffffu);
	expect(own10.res == OMCI_MR_OK && own10.mask == 0x0040,
	       "onu-g omcc mask: the control — under no device a Get of attribute 10 at OMCC 0xA0 answers its value");
	expect(lc && (lc->absent & 0x00f0u) == 0x00f0u && !(lc->present & 0x00f0u) && (lc->present & 0x0008u),
	       "onu-g omcc mask: the class fact — 9 (not listed) and 10-12 (masked out at 160) absent, 13 (masked in) present");
	expect(a10.res != OMCI_MR_OK && answered_alike(a10, 0x0040, a9, 0x0080),
	       "onu-g omcc mask: a Get of 10 (masked out) is answered as a Get of 9 (absent by the list) is — its result, an empty "
	       "attribute mask, the optional / execution masks naming the asked attribute alike");
	expect(a13.res == OMCI_MR_OK && a13.mask == 0x0008,
	       "onu-g omcc mask: a Get of 13 (masked in at 160, the module's own mask 0x200) answers its value");
	omcid_test_persona_set(NULL);
	omcid_test_lib_sweep();
	eq_done();
}
OMCID_UTEST(t_eq_onu_g_omcc_absent);

/* ================================================================================ conversions (spot values) */
static void t_eq_conv(void)
{
	expect(omcid_conv_rx_power(0, 0) == 0x8000, "conv rx: p == 0 -> 0x8000");
	expect(omcid_conv_rx_power(131072, 0) == 0, "conv rx: 1 mW -> 0 dBm");
	expect(omcid_conv_rx_power(1310720, 0) == 5000, "conv rx: 10 mW -> +10 dBm = 5000 (exact power of ten)");
	expect(omcid_conv_rx_power(1310720, 30) == 20000, "conv rx: test offset 30 dB -> dBuW");
	expect(omcid_conv_rx_power(1311, 0) == (u16)-9999, "conv rx: 1311/2^17 mW = -19.99907 dBm -> -9999 (toward zero)");
	expect(omcid_conv_tx_power(7680, 0, 0, 0, 0) == 0x8000 && omcid_conv_tx_power(7680, 100, 0, 200, 0) == 0x8000,
	       "conv tx: no or negative power -> 0x8000 (OMCID-FIX(tx level no power))");
	/* slope 7680/64 = 120 uW/mA, I = 16 mA: P = 1920 uW -> 1.92 mW -> 10log10 = 2.833 dBm -> 1416 */
	expect(omcid_conv_tx_power(7680, 16 * 256, 0, 0, 0) == 1416, "conv tx: 120 uW/mA * 16 mA = 1.92 mW -> 1416");
	expect(omcid_conv_tx_power(7680, 16 * 256, 0, 0, 30) == 16416, "conv tx: test +30 dB");
	expect(omcid_conv_tx_power(7680, 4096, 2048, 1024, 0) == 1416 && omcid_conv_tx_power(7680, 4096, 0, 1024, 0) == 791,
	       "conv tx: I = bias + mod/2 - threshold (16 + 4 - 4 mA; 16 - 4 mA -> 1.44 mW -> 791)");
	expect(omcid_conv_rx_threshold(0, true) == 131072 && omcid_conv_rx_threshold(20, false) == 13107 &&
	       omcid_conv_rx_threshold(255, true) == 41448 && omcid_conv_rx_threshold(255, false) == 65,
	       "conv rx thr: 2^17 * 10^(-x/20); 255 -> stock literals 41448 / 65");
	expect(omcid_conv_tx_threshold(129, 7680, true) == 9529 && omcid_conv_tx_threshold(129, 7680, false) == 425,
	       "conv tx thr: defaults 4466.8 / 199.5 uW over 120 uW/mA, Q8");
	expect(omcid_conv_tx_threshold(0, 0, true) == 0xffff, "conv tx thr: slope 0 -> saturated");
	expect(omcid_conv_tx_threshold(127, 1, true) == 0xffff, "conv tx thr: >= 2^32 saturates");
	expect(omcid_conv_temperature(0xffff) == 0xff80 && omcid_conv_temperature(313) == 0x2800 &&
	       omcid_conv_temperature(263) == 0xf600, "conv temp: K -> 1/256 degC, 0xffff -> -128");
	expect(omcid_conv_voltage(983) == 3 && omcid_conv_voltage(21627) == 66 && omcid_conv_voltage(0x10000000u) == (u16)((50u * 0x10000000u + 10u) >> 14),
	       "conv voltage: (50v+10)>>14, 32-bit wrap");
	expect(omcid_conv_bias(256) == 500 && omcid_conv_bias(65535) == 0xffff, "conv bias: 2 uA units, clamp 0xffff");
}
OMCID_UTEST(t_eq_conv);

/* ================================================================================ ONU-G */
static void t_eq_onu_g_init(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	struct me *g;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	g = mib_me_find(&mib, 256, 0);
	expect(g && memcmp(g->data, "HWTC", 4) == 0, "onu-g init: no EEPROM hook -> the template vendor kept");

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	memcpy(H.eeprom[1] + 532, "ABCD", 4);
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	expect(g && memcmp(g->data, "ABCD", 4) == 0, "onu-g init: vendor id from /dev/sfp_eeprom1 offset 532");
	expect(H.sfp_dev == 1 && H.sfp_cmd == 0xc2845301u && H.sfp_size == 644, "onu-g init: the EEPROM GET ioctl (dev 1, 644 B)");
	expect(get_be16(H.sfp_hdr) == 20 && get_be16(H.sfp_hdr + 2) == 512, "onu-g init: the LAST EEPROM read is ONU2-G's (count 20, start 512)");

	memset(H.eeprom[1] + 532, 0, 4);
	mib_init(&mib);
	expect(memcmp(mib_me_find(&mib, 256, 0)->data, "SPGA", 4) == 0, "onu-g init: empty EEPROM -> the default SPGA");
	H.eeprom_rc = -5;
	mib_init(&mib);
	expect(memcmp(mib_me_find(&mib, 256, 0)->data, "SPGA", 4) == 0, "onu-g init: EEPROM error -> zeroed -> SPGA");
	H.eeprom_rc = 0;

	/* LOID / password only when OMCC supports 0x300 */
	H.env_name[0] = "omci_loid"; H.env_value[0] = "LOID1234";
	H.env_name[1] = "omci_lpwd"; H.env_value[1] = "pw";
	H.nenv = 2;
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	expect(g->data[32] == 0, "onu-g init: OMCC 0xA0 -> logical ONU id not read");
	omcid_omcc_version_set(0xa2);
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	expect(memcmp(g->data + 32, "LOID1234", 8) == 0 && g->data[40] == 0 && memcmp(g->data + 56, "pw", 2) == 0 &&
	       g->data[58] == 0, "onu-g init: OMCC 0xA2 -> env omci_loid / omci_lpwd strncpy'd (24 / 12 B, NUL padded)");
	eq_done();
}
OMCID_UTEST(t_eq_onu_g_init);

static void t_eq_onu_g_set(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[8], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct me *g;

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	g = mib_me_find(&mib, 256, 0);
	/* battery backup: no driver call, traffic option latched from @26 */
	set_be16(c, 0x0400); c[2] = 1;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "onu-g set battery: OK");
	expect(cap.n == 0 && g->data[28] == 1 && omcid_onu_g_traff_mgmt_latched() == g->data[26] &&
	       omcid_traffic_management_opt(&ctx) == g->data[26] &&
	       omcid_equip_api_traff_mgmt_opt() == g->data[26], "onu-g set battery: no ioctl, traffic option latched");
	/* read-only attribute */
	set_be16(c, 0x1000); c[2] = 0;
	xfer(&ctx, &mib, 2, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED, "onu-g set traffic option (R) -> ATTR_FAILED");
	/* admin state out of range -> PARAM_ERR + exec mask, nothing stored */
	set_be16(c, 0x0200); c[2] = 2;
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0200 && g->data[29] == 0,
	       "onu-g set admin 2 -> PARAM_ERR, exec 0x0200 (default validate [0,1])");

	/* admin lock walks the PPTP UNIs */
	add_fake_class(&mib, &fake_uni);
	mib_me_create(&mib, 11, 0x0101, NULL);
	mib_me_create(&mib, 11, 0x0102, NULL);
	set_be16(c, 0x0200); c[2] = 1;
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nuni == 2 && H.uni_locked[0] == 0x0101 && H.uni_locked[1] == 0x0102,
	       "onu-g admin lock: each class-11 UNI locked through the UNI hook, in instance order");
	g_fake_updates = 0;
	c[2] = 0;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && g_fake_updates == 2,
	       "onu-g admin unlock: each UNI's own update re-run (me_refresh), flag cleared");
	/* a UNI lock failure fails the Set (and nothing is stored) */
	H.uni_rc = -1;
	c[2] = 1;
	xfer(&ctx, &mib, 6, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0200,
	       "onu-g admin lock: UNI lock error -> 3 + exec 0x0200 (stock2 Set core 0x42a03a)");
	/* battery alone does NOT walk */
	H.uni_rc = 0; H.nuni = 0;
	set_be16(c, 0x0400); c[2] = 0;
	xfer(&ctx, &mib, 7, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(H.nuni == 0 && g_fake_updates == 2, "onu-g set without attr 7: no UNI walk");
	eq_done();
}
OMCID_UTEST(t_eq_onu_g_set);

static void t_eq_onu_g_validate(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 d[OMCID_ME_DATA_MAX];
	u16 ex;
	struct me *g;
	eq_setup(&ctx, &mib, &cap, false, 0x80);
	g = mib_me_find(&mib, 256, 0);
	memcpy(d, g->data, sizeof d);
	d[26] = 2;
	ex = 0; omcid_onu_g_validate(&mib, g, d, &ex);
	/*@ stock2: 0x80 is not in 0x3fc, so option 2 is refused (the -7 at every shipped template's ONU-G line); OMCID-FIX(omcc 80
	 * and 81) runs 0x80 at 0x86's bit — no OMCC version omcid accepts is outside 0x3fc any more */
	expect(ex == 0, "onu-g validate: traffic option 2 valid at OMCC 0x80 (omcc 80 and 81; stock2: invalid)");
	omcid_omcc_version_set(0xa0);
	ex = 0; omcid_onu_g_validate(&mib, g, d, &ex);
	expect(ex == 0, "onu-g validate: traffic option 2 valid at OMCC 0xA0");
	d[26] = 3; d[27] = 1; d[68] = 5;
	ex = 0; omcid_onu_g_validate(&mib, g, d, &ex);
	expect(ex == (0x1000 | 0x0800 | 0x0010), "onu-g validate: cp {0,1,2} attr 4, VP/VC [0,0] attr 5, credentials cp attr 12");
	eq_done();
}
OMCID_UTEST(t_eq_onu_g_validate);

static void t_eq_onu_g_get(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[2], rsp[OMCI_FRAME_MAX], sn[8] = { 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b };
	struct omci_msg r;
	struct me *g;
	eq_setup(&ctx, &mib, &cap, false, 0xa2);
	ctx.omcc_mask = omcid_omcc_bit();   /* OMCC 0xA2 (bit 0x200): attr 13 (OMCC mask 0x200) is valid */
	resp_add(CAP_ONU, OMCID_IOC_GTC_SERIAL_NUMBER_GET, 0, sn, 8);
	set_be16(c, 0x2008);   /* attrs 3 + 13 */
	xfer(&ctx, &mib, 1, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && memcmp(r.content + 3, sn, 8) == 0 && get_be16(r.content + 11) == 0x0003,
	       "onu-g get: serial live from GTC, Ext TC options 0x0003");
	expect(cap.n == 2 && cap.ev[0].cmd == 0x40080314u && cap.ev[0].size == 8 && cap.ev[0].dev == CAP_ONU &&
	       cap.ev[1].cmd == 0x40080314u,
	       "onu-g get of 2 attributes: FIO_GTC_SERIAL_NUMBER_GET 0x40080314 (8 B, /dev/onu0) TWICE — every getter once per "
	       "requested attribute (stock2 get_handle_helper 0x429aec; harness --hand k1)");
	g = mib_me_find(&mib, 256, 0);
	expect(g->data[18] == 0 && g->data[70] == 0, "onu-g get: a getter's value is never stored in the ME");
	resp_clear();
	resp_add(CAP_ONU, OMCID_IOC_GTC_SERIAL_NUMBER_GET, -5, NULL, 0);
	set_be16(c, 0x2000);
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR, "onu-g get: serial ioctl error -> PROC_ERR");
	resp_clear();
	resp_add(CAP_ONU, OMCID_IOC_GTC_SERIAL_NUMBER_GET, 0, sn, 8);
	cap.n = 0;
	set_be16(c, 0x8000);
	xfer(&ctx, &mib, 3, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && cap.n == 1 && cap.ev[0].cmd == 0x40080314u,
	       "onu-g get vendor (1 attribute): one whole-ME read -> the serial getter runs once (stock2 0x429aec)");
	/*@ at OMCC 0xA0 (bit 0x80) attrs 10..13 are outside their OMCC masks (0x300 / 0x200): the class's invalid mask
	 * (record+1624, mib_create @0x40c91a) -> stock2 result 1, every mask 0 (DATA: the harness, tester2 k4 / k5, stock2's Gets
	 * of attr 10 and 11 at -o 160); ours with OMCID-FIX(onu-g logical at any omcc) switched off and no persona: G.988's 9 with
	 * the attribute in the optional-attribute mask (TASKS #686, omcid_get_result) */
	ctx.omcc_mask = 0x80u;
	omcid_omcc_version_set(0xa0);
	omcid_onu_g_logical_set(false);
	set_be16(c, 0x0040);
	xfer(&ctx, &mib, 4, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0x0040 &&
	       get_be16(r.content + 30) == 0,
	       "onu-g get of attr 10 at OMCC 0xA0, logical-any-OMCC off: an OMCC-gated attribute is undefined -> 9, optional 0x0040");
	/*@ attr 13 at 0xA0 (outside its mask 0x200): result 1 and NO value bytes — stock2's getter 0x42040c does not run there
	 * (DATA: omcid_exec_diff hand_onug_logical.txt k3 at -o 160, 2026-10-17: stock2 all zero, ours had 0x0003) */
	omcid_onu_g_logical_set(true);
	set_be16(c, 0x0008);
	xfer(&ctx, &mib, 5, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0 &&
	       get_be16(r.content + 28) == 0x0008,
	       "onu-g get of attr 13 at OMCC 0xA0: 9, optional 0x0008, no 0x0003 in the value bytes (stock2: 1, the same bytes)");
	eq_done();
}
OMCID_UTEST(t_eq_onu_g_get);

/* the attribute mask the MIB upload carries for ONU-G 0 (every upload-next row of it ORed); *rows = those rows */
static u16 onu_g_upload_mask(struct omci_ctx *ctx, struct mib *mib, u32 *rows)
{
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u16 m = 0, total;
	*rows = 0;
	if (xfer(ctx, mib, 0x7000, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) != 0)
		return 0;
	total = get_be16(r.content);
	for (u16 i = 0; i < total; i++) {
		set_be16(c, i);
		if (xfer(ctx, mib, (u16)(0x7001 + i), OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) != 0)
			break;
		if (get_be16(r.content) == 256 && get_be16(r.content + 2) == 0) {
			m |= get_be16(r.content + 4);
			(*rows)++;
		}
	}
	return m;
}

/*@ OMCID-FIX(onu-g logical at any omcc): ONU-G attributes 10-12 at OMCC 0xA0 — the Get answers the env's LOID pair (read at
 * the Get, never stored in the ME), a Set of 12 is stored and validated, the MIB upload is unchanged (no 0x0070 bits);
 * switched off -> stock2's answers; at 0xA2 the init holds the pair as stock2's (t_eq_onu_g_init) */
static void t_eq_onu_g_logical(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[3], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct me *g;
	u32 n;
	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	ctx.omcc_mask = 0x80u;
	H.env_name[0] = "omci_loid"; H.env_value[0] = "LOIDTEST0123456789ABCDEFXYZ";   /* 27 chars: cut at 24 */
	H.env_name[1] = "omci_lpwd"; H.env_value[1] = "pw";
	H.nenv = 2;
	expect(omcid_onu_g_logical_any_omcc(), "onu-g logical: on by default (omcid_equip_config_reset)");
	g = mib_me_find(&mib, 256, 0);
	expect(g && g->data[32] == 0 && g->data[56] == 0, "onu-g logical at 0xA0: the init still does not read the pair (stock2)");
	set_be16(c, 0x0040);
	xfer(&ctx, &mib, 1, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0040 &&
	       memcmp(r.content + 3, "LOIDTEST0123456789ABCDEF", 24) == 0,
	       "onu-g logical: Get attr 10 at 0xA0 -> 0, mask 0x0040, the env's omci_loid (24 B, cut)");
	set_be16(c, 0x0020);
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0020 && memcmp(r.content + 3, "pw", 2) == 0 &&
	       r.content[5] == 0 && r.content[14] == 0, "onu-g logical: Get attr 11 at 0xA0 -> the env's omci_lpwd, NUL padded");
	expect(g->data[32] == 0 && g->data[56] == 0, "onu-g logical: the Get's values are never stored in the ME");
	/* the owner's read-out (meadg / me.get / mib.dump) asks the same validity rule and reads 10 / 11 as the Get does */ /*@ W1135 */
	{
		u8 v[32];
		u32 sz = 0;
		expect(omcid_core_attr_get(&ctx, &mib, 256, 0, 10, v, sizeof v, &sz) == 0 && sz == 24 &&
		       memcmp(v, "LOIDTEST0123456789ABCDEF", 24) == 0,
		       "onu-g logical: read-out of attr 10 at 0xA0 -> the Get's value (the env's omci_loid)");
		expect(omcid_core_attr_get(&ctx, &mib, 256, 0, 11, v, sizeof v, &sz) == 0 && sz == 12 && memcmp(v, "pw\0", 3) == 0,
		       "onu-g logical: read-out of attr 11 at 0xA0 -> the Get's value (the env's omci_lpwd)");
		expect(omcid_core_attr_check(&ctx, &mib, 256, 0, 13) == -14,
		       "onu-g logical: read-out of attr 13 at 0xA0 -> -14 (gated for the OLT too)");
		expect(g->data[32] == 0 && g->data[56] == 0, "onu-g logical: the read-out's values are never stored in the ME");
		/* an owner's write of attribute 12 (meads / the API's set: a read-modify-write of the whole image) stores 12 and
		 * never the LOID pair the read-out shows */
		v[0] = 1;
		expect(omcid_core_attr_set(&ctx, &mib, 256, 0, 12, v, 1, false, NULL, NULL) == 0 && g->data[68] == 1 &&
		       g->data[32] == 0 && g->data[56] == 0,
		       "onu-g logical: read-out: an owner's Set of attr 12 stores it, never the LOID pair");
		v[0] = 0;
		(void)omcid_core_attr_set(&ctx, &mib, 256, 0, 12, v, 1, false, NULL, NULL);
	}
	{
		/* the configured LOID answers the Get-time read too (the same pair ME 65530 answers) */ /*@ D37 (W804) */
		static struct omcid_ident id;
		memset(&id, 0, sizeof id);
		id.on = true;
		id.tm = -1;
		id.cred_src[0] = OMCID_CRED_CONFIG;
		strlcpy(id.cred[0], "CFG-LOID", sizeof id.cred[0]);
		omcid_ident_set(&id);
		set_be16(c, 0x0040);
		xfer(&ctx, &mib, 0x21, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
		expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0040 &&
		       !memcmp(r.content + 3, "CFG-LOID\0", 9) && r.content[3 + 23] == 0,
		       "onu-g logical: a configured LOID answers attr 10 at 0xA0 (D37)");
		set_be16(c, 0x0020);
		xfer(&ctx, &mib, 0x22, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
		expect(r.content[0] == OMCI_MR_OK && !memcmp(r.content + 3, "pw\0", 3),
		       "onu-g logical: the absent password option answers the env's (stock2's source)");
		omcid_ident_set(NULL);
	}
	/* Set attr 12 (RW): stored, read back; outside the code points -> 3 + exec 0x0010 (stock2 at 0xA2, hand k7) */
	set_be16(c, 0x0010); c[2] = 2;
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && g->data[68] == 2, "onu-g logical: Set attr 12 = 2 at 0xA0 -> 0, stored");
	set_be16(c, 0x0010);
	xfer(&ctx, &mib, 4, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0010 && r.content[3] == 2,
	       "onu-g logical: Get attr 12 -> the stored 2");
	set_be16(c, 0x0010); c[2] = 5;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && g->data[68] == 2, "onu-g logical: Set attr 12 = 5 -> 3, not stored");
	/* attr 10 stays read-only */
	{
		u8 s[26] = { 0x00, 0x40, 'X' };
		xfer(&ctx, &mib, 6, OMCI_ACT_SET, 256, 0, s, 26, rsp, &r);
		expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 3) == 0x0040 && g->data[32] == 0,
		       "onu-g logical: Set attr 10 (R) -> 9, exec 0x0040");
	}
	/* an env read that FAILS (not absent) -> that attribute 9 */
	H.env_rc = -5;
	set_be16(c, 0x0060);
	xfer(&ctx, &mib, 7, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 30) == 0x0060,
	       "onu-g logical: env read error -> 9, exec 0x0060");
	H.env_rc = 0;
	/* the MIB upload keeps stock2's OMCC gate: no ONU-G row carries attrs 10-12 at 0xA0 */
	{
		u16 m = onu_g_upload_mask(&ctx, &mib, &n);
		expect(n > 0 && (m & 0xff80u) == 0xff80u, "onu-g logical: the MIB upload carries ONU-G's attrs 1-9");
		expect(!(m & 0x0070u), "onu-g logical: the MIB upload at 0xA0 carries no attr 10-12 (stock2's gate kept)");
	}
	/* switched off: stock2's answers */
	omcid_onu_g_logical_set(false);
	set_be16(c, 0x0020);
	xfer(&ctx, &mib, 8, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && r.content[3] == 0 &&
	       get_be16(r.content + 28) == 0x0020,
	       "onu-g logical off: Get attr 11 at 0xA0 -> 9, optional 0x0020, no value (stock2 1: TASKS #686)");
	set_be16(c, 0x0010); c[2] = 1;
	xfer(&ctx, &mib, 9, OMCI_ACT_SET, 256, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 3) == 0x0010 && g->data[68] == 2,
	       "onu-g logical off: Set attr 12 at 0xA0 -> 9, exec 0x0010 (stock2)");
	eq_done();
	expect(omcid_onu_g_logical_any_omcc(), "onu-g logical: omcid_equip_config_reset switches it back on");
}
OMCID_UTEST(t_eq_onu_g_logical);

static void t_eq_test_action(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[1], rsp[OMCI_FRAME_MAX], frame[OMCI_FRAME_MAX];
	struct omci_msg r;
	int n;
	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	c[0] = 7;
	xfer(&ctx, &mib, 0x1234, OMCID_MT_TEST, 256, 0, c, 1, rsp, &r);
	expect(r.action == OMCID_MT_TEST && r.content[0] == OMCI_MR_OK, "onu-g test 7: accepted");
	expect(H.ndefer == 1 && H.defer_delay == 1000 && H.defer_class == 256 && H.defer_inst == 0 && H.defer_tci == 0x1234 &&
	       H.defer_dev == OMCI_DEV_BASELINE, "onu-g test 7: the result deferred 1 s with (class, inst, tci, dev)");
	n = omcid_equip_test_result(&ctx, 256, 0, 0x1234, OMCI_DEV_BASELINE, frame, sizeof frame);
	expect(n == OMCI_BASELINE_LEN && omci_parse(frame, (u32)n, &r) == 0 && r.mt == 27 && r.class_id == 256 &&
	       r.instance == 0 && r.tci == 0x1234 && r.content[0] == 0 && r.content[1] == 2 && r.content[2] == 0,
	       "onu-g test result: MT 27 (no AR/AK), content {0, 2} (stock2 0x4205a4), MIC valid");
	c[0] = 5;
	xfer(&ctx, &mib, 2, OMCID_MT_TEST, 256, 0, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && H.ndefer == 1, "onu-g test 5: PARAM_ERR, nothing deferred");
	H.defer_rc = -1; c[0] = 7;
	xfer(&ctx, &mib, 3, OMCID_MT_TEST, 256, 0, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR, "onu-g test: defer failure -> PROC_ERR");
	eq_done();
}
OMCID_UTEST(t_eq_test_action);

static void t_eq_sync_reboot(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[7] = { 0x07, 0xea, 10, 13, 12, 0, 0 };
	struct omci_msg r;
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	xfer(&ctx, &mib, 1, OMCI_ACT_SYNC_TIME, 256, 0, c, 7, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && cap.n == 1 && cap.ev[0].cmd == 0x80080109u && cap.ev[0].size == 8 &&
	       get_be16(cap.ev[0].buf + 2) == 1 && get_be16(cap.ev[0].buf + 6) == 0 && get_be16(cap.ev[0].buf) == 0,
	       "sync time: FIO_ONU_SYNC_TIME_SET {interval_enable 1, ext 0}, result 0");
	resp_add(CAP_ONU, OMCID_IOC_ONU_SYNC_TIME_SET, -5, NULL, 0);
	xfer(&ctx, &mib, 2, OMCI_ACT_SYNC_TIME, 256, 0, c, 7, rsp, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR, "sync time: ioctl error -> result 1");
	/* reboot: no hook -> 1, and the pending count is taken (stock2 increments before the api) */
	xfer(&ctx, &mib, 3, OMCI_ACT_REBOOT, 256, 0, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR, "reboot: no reboot hook -> PROC_ERR");
	xfer(&ctx, &mib, 4, OMCI_ACT_REBOOT, 256, 0, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_DEVICE_BUSY, "reboot: second request -> DEVICE_BUSY (6)");
	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	xfer(&ctx, &mib, 5, OMCI_ACT_REBOOT, 256, 0, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nreboot == 1 && H.reboot_delay == 10000, "reboot: scheduled in 10 s, result 0");
	xfer(&ctx, &mib, 6, OMCI_ACT_REBOOT, 256, 0, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_DEVICE_BUSY && H.nreboot == 1, "reboot: pending -> busy, not re-scheduled");
	eq_done();
}
OMCID_UTEST(t_eq_sync_reboot);

/* ================================================================================ ONU2-G */
static void t_eq_onu2_g(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[4], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct me *g;
	u32 i;

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	g = mib_me_find(&mib, 257, 0);
	expect(memcmp(g->data, "SPGMAC", 7) == 0 && g->data[19] == 0, "onu2-g init: empty EEPROM -> SPGMAC");
	memcpy(H.eeprom[1] + 512, "MA5671A-EQUIPMENT-ID", 20);
	mib_init(&mib);
	g = mib_me_find(&mib, 257, 0);
	expect(memcmp(g->data, "MA5671A-EQUIPMENT-ID", 20) == 0, "onu2-g init: equipment id from EEPROM 512 (20 B)");
	expect(get_be16(g->data + 40) == 1,
	       "pq scale own: the init keeps the template's attribute 14 (the class image's 1 here): the OLT reads it, nothing runs it");

	set_be16(c, 0x4040);   /* attrs 2 + 10 */
	H.clock += 12345678;   /* 12.345678 s after the hooks were set */
	xfer(&ctx, &mib, 1, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && r.content[3] == 0xa0 && get_be16(r.content + 4) == 0 && get_be16(r.content + 6) == 1234,
	       "onu2-g get: OMCC version 0xA0, SysUpTime 1234 x 10 ms (monotonic, OMCID-FIX(sysuptime))");
	omcid_omcc_version_set(0xb2);
	H.clock += 500;    /* +0.5 ms: still 1234 (truncation) */
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(r.content[3] == 0xb2 && get_be16(r.content + 6) == 1234, "onu2-g get: OMCC follows the configured version");

	/*@ the prio queue scale factor (attr 14) is what the OLT reads; the GPE GEM block length is the scale the module runs
	 * (OMCID-FIX(pq scale own)): every update hands the driver 48, whatever attribute 14 holds — the template's (the base
	 * init's 1 here, a model's 257 line or row) or an OLT's write — and the write is stored and read back */
	cap.n = 0;
	set_be16(c, 0x0004); set_be16(c + 2, 0);
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 257, 0, c, 4, rsp, &r);
	i = find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_CFG_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && i != 0xffffffffu && get_be32(cap.ev[i].buf) == 48 &&
	       omcid_equip_api_gem_blk_override() == 48 && get_be16(mib_me_find(&mib, 257, 0)->data + 40) == 0,
	       "pq scale own: onu2-g set scale 0 (the ZTE OLT's write) -> stored 0; the driver keeps 48, override 48");
	cap.n = 0;
	set_be16(c + 2, 1);
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 257, 0, c, 4, rsp, &r);
	i = find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_CFG_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && cap.n == 2 && cap.ev[0].cmd == OMCID_IOC_GPE_CFG_GET && i == 1 &&
	       cap.ev[1].size == 32 && get_be32(cap.ev[1].buf) == OMCID_PQ_SCALE_OWN && OMCID_PQ_SCALE_OWN == 48u &&
	       omcid_equip_api_gem_blk_override() == 48 && get_be16(mib_me_find(&mib, 257, 0)->data + 40) == 1,
	       "pq scale own: onu2-g set scale 1 -> stored 1; GPE_CFG GET then SET with gem_blk_len 48 (the module's), override 48");
	set_be16(c, 0x0004);
	xfer(&ctx, &mib, 9, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0004 && get_be16(r.content + 3) == 1,
	       "pq scale own: a Get of attribute 14 answers the 1 written (what the OLT reads), never the module's 48");
	set_be16(c, 0x0800); c[2] = 2;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 257, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR, "onu2-g set security mode 2 -> PARAM_ERR (cp {1})");
	/* GPE GET failure -> PROC_ERR */
	cap.n = 0;
	resp_add(CAP_ONU, OMCID_IOC_GPE_CFG_GET, -5, NULL, 0);
	set_be16(c, 0x0004); set_be16(c + 2, 7);
	xfer(&ctx, &mib, 6, OMCI_ACT_SET, 257, 0, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0004 &&
	       find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_CFG_SET, 0) == 0xffffffffu,
	       "onu2-g: GPE_CFG_GET error -> 3 + exec 0x0004 (failed update), no SET");
	/* MIB reset runs the shutdown: override back to 0 */
	resp_clear();
	set_be16(c + 2, 9);
	xfer(&ctx, &mib, 7, OMCI_ACT_SET, 257, 0, c, 4, rsp, &r);
	expect(omcid_equip_api_gem_blk_override() == 48 && get_be16(mib_me_find(&mib, 257, 0)->data + 40) == 9,
	       "pq scale own: onu2-g set scale 9 -> stored 9, override 48 before the reset");
	xfer(&ctx, &mib, 8, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r);
	expect(omcid_equip_api_gem_blk_override() == 0, "onu2-g shutdown (MIB reset): override cleared");
	eq_done();
}
OMCID_UTEST(t_eq_onu2_g);

/* ================================================================================ OLT-G */
static void olt_set(struct omci_ctx *ctx, struct mib *mib, const char *vendor, u16 ver45, const u8 *tod, struct omci_msg *r)
{
	static u8 rsp[OMCI_FRAME_MAX];   /* static: r->content points into it after we return */
	u8 c[32];
	u32 n = 2;
	u16 mask = 0;
	memset(c, 0, sizeof c);
	if (vendor) {
		mask |= 0x8000;
		memcpy(c + n, vendor, 4);
		n += 4;
	}
	if (ver45 != 0xffff) {
		mask |= 0x2000;
		memset(c + n, ' ', 14);
		if (ver45 != 0xfffe)
			set_be16(c + n + 4, ver45);
		n += 14;
	}
	set_be16(c, mask);
	if (mask)
		xfer(ctx, mib, 9, OMCI_ACT_SET, 131, 0, c, n, rsp, r);
	if (tod) {   /* attr 4 alone: 14 bytes do not fit with the others in a baseline Set */
		memset(c, 0, sizeof c);
		set_be16(c, 0x1000);
		memcpy(c + 2, tod, 14);
		xfer(ctx, mib, 10, OMCI_ACT_SET, 131, 0, c, 16, rsp, r);
	}
}

static void t_eq_olt_g(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	struct omci_msg r;
	struct me *o;
	u8 tod[14] = { 0x00, 0x01, 0x02, 0x03, 0x00, 0x05, 0x10, 0x11, 0x12, 0x13, 0x20, 0x21, 0x22, 0x23 };
	/* the first ToD-only Set's value: a Set equal to the stored ToD is a no-op (stock2 Set core 0x429f3a), so each later
	 * ToD Set below carries a CHANGED value */
	u8 tod0[14] = { 0x00, 0x01, 0x02, 0x03, 0x00, 0x05, 0x10, 0x11, 0x12, 0x13, 0x20, 0x21, 0x22, 0x24 };
	u8 todget[20];
	u32 g, s;

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	o = mib_me_create(&mib, 131, 0, NULL);
	/* the vendor cache (stock2 ctx+2) is only written by a Set carrying attr 1: a fresh context holds 4 zero bytes, which
	 * are neither ALCL nor "    " -> olt_type 0 (INFERENCE: stock2's context starts zeroed) */
	olt_set(&ctx, &mib, NULL, 0xffff, tod0, &r);
	expect(H.not_set == 1 && strcmp(H.ot_value, "0") == 0,
	       "olt-g ToD-only Set on a fresh context: cache is zero -> olt_type 0");
	H.not_set = 0;
	H.ot_cur[0] = 0;
	expect(o && o->data[0] == ' ' && o->data[23] == ' ' && o->data[37] == ' ' && o->data[38] == 0,
	       "olt-g init: vendor/equipment/version spaces, ToD 0");
	olt_set(&ctx, &mib, "ALCL", 1, NULL, &r);
	expect(r.content[0] == OMCI_MR_OK && omci_olt_vendor_is(&ctx, "ALCL") && H.not_set == 1 &&
	       strcmp(H.ot_value, "1") == 0,
	       "olt-g ALCL, version[4..5] = 1: olt_type store <- 1 (absent before)");
	olt_set(&ctx, &mib, "ALCL", 1, NULL, &r);
	expect(H.not_set == 1, "olt-g: olt_type already 1 -> no store write");
	olt_set(&ctx, &mib, "ALCL", 5, NULL, &r);
	expect(H.not_set == 2 && strcmp(H.ot_value, "0") == 0, "olt-g ALCL type 5 -> forced 0");
	olt_set(&ctx, &mib, "ALCL", 0xfffe, NULL, &r);
	expect(H.not_set == 2, "olt-g ALCL with a blank version: no store access");
	strlcpy(H.ot_cur, "1", sizeof H.ot_cur);   /* a store that holds another class: the vendor change must rewrite it */
	olt_set(&ctx, &mib, "HWTC", 0xffff, NULL, &r);
	expect(H.not_set == 3 && strcmp(H.ot_value, "0") == 0, "olt-g other vendor -> olt_type 0");
	olt_set(&ctx, &mib, "    ", 0xffff, NULL, &r);
	expect(H.not_set == 3, "olt-g blank vendor: nothing");
	expect(H.nenv_olt == 0,
	       "olt-g: the U-Boot env is never read or written for olt_type (OMCID-FIX(olt type not in the env))");
	/* ToD: GET (keep tod_offset_pico_seconds) then SET */
	memset(todget, 0, sizeof todget);
	set_be32(todget + 16, 0xdeadbeef);
	resp_add(CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_GET, 0, todget, 20);
	cap.n = 0;
	olt_set(&ctx, &mib, NULL, 0xffff, tod, &r);
	g = find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_GET, 0);
	s = find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && g == 0 && s == 1 && cap.ev[s].size == 20 &&
	       get_be32(cap.ev[s].buf) == 0x00010203 && get_be32(cap.ev[s].buf + 4) == 0x10111213 &&
	       get_be32(cap.ev[s].buf + 8) == 5 && get_be32(cap.ev[s].buf + 12) == 0x20212223 &&
	       get_be32(cap.ev[s].buf + 16) == 0xdeadbeef,
	       "olt-g ToD: GET, then SET multiframe@0 seconds@4 ext@8 nanos@12, pico offset kept from GET");
	expect(H.not_set == 3 && o->data[0] == ' ', "olt-g ToD-only Set: cached vendor still blank, no store");
	omcid_omcc_version_set(0x80);
	cap.n = 0;
	tod[13] ^= 1;   /* a changed ToD: the update runs, the gate is what keeps the driver out */
	olt_set(&ctx, &mib, NULL, 0xffff, tod, &r);
	expect(r.content[0] == OMCI_MR_OK && find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_SET, 0) != 0xffffffffu,
	       "olt-g ToD at OMCC 0x80: applied (omcc 80 and 81: 0x80 is in 0x3fc; stock2's 0x3fc gate kept it out)");
	omcid_omcc_version_set(0xa0);
	resp_clear();
	resp_add(CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_GET, -5, NULL, 0);
	cap.n = 0;
	tod[13] ^= 2;
	olt_set(&ctx, &mib, NULL, 0xffff, tod, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_TOD_SYNC_SET, 0) == 0xffffffffu,
	       "olt-g ToD GET error -> the update fails: 3 (stock2 Set core 0x42a03a), no SET");
	eq_done();
}
OMCID_UTEST(t_eq_olt_g);

/*@ TASKS #632 N2.0 (d), OMCID-FIX(olt type not in the env): stock2's olt_type_store (0x41f6a0) reads the env and writes it
 * when the value differs; ours does the same read-compare-write on the olt_type store (the daemon: /etc/omci-ng/olt_type),
 * and the env is neither read nor written — even when it holds a value. The value derivation is olt_g_update's, unchanged
 * (t_eq_olt_g). */
static void t_olt_type(void)
{
	static const struct { u16 ver45; const char *want; } cls[] = { { 0, "0" }, { 1, "1" }, { 2, "2" }, { 3, "0" },
								       { 0x8000, "0" } };
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	struct omci_msg r;

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	(void)mib_me_create(&mib, 131, 0, NULL);
	H.env_name[0] = "olt_type"; H.env_value[0] = "2"; H.nenv = 1;   /* an env that already holds a value */
	for (u32 i = 0; i < ARRAY_LEN(cls); i++) {
		H.ot_cur[0] = 0;
		H.not_set = 0;
		char name[112];
		olt_set(&ctx, &mib, "ALCL", cls[i].ver45, NULL, &r);
		snprintf(name, sizeof name, "olt_type: ALCL Version[4..5] = %u -> store %s (absent before; the env's 2 is not "
			    "consulted)", cls[i].ver45, cls[i].want);
		expect(r.content[0] == OMCI_MR_OK && H.not_set == 1 && strcmp(H.ot_value, cls[i].want) == 0, name);
	}
	/* the compare before the write (flash once per change of class): a Set whose data CHANGED (the Set core runs the
	 * update only then — an identical Set is a no-op, stock2 0x429f3a) but derives the stored value writes nothing */
	H.ot_cur[0] = 0; H.not_set = 0;
	olt_set(&ctx, &mib, "ALCL", 3, NULL, &r);
	olt_set(&ctx, &mib, "ALCL", 5, NULL, &r);
	expect(H.not_set == 1 && strcmp(H.ot_cur, "0") == 0,
	       "olt_type: ALCL Version 3 then 5 (both type 0, the data changed) -> one write (flash once per change of class)");
	strlcpy(H.ot_cur, "1", sizeof H.ot_cur);   /* a store an earlier boot left */
	H.not_set = 0;
	olt_set(&ctx, &mib, "ALCL", 1, NULL, &r);
	expect(H.not_set == 0, "olt_type: the store already holds the derived 1 (an earlier boot) -> no write");
	H.ot_cur[0] = 0; H.not_set = 0;
	olt_set(&ctx, &mib, "ALCL", 2, NULL, &r);
	expect(H.not_set == 1 && strcmp(H.ot_cur, "2") == 0, "olt_type: ALCL type 2 -> store 2");
	olt_set(&ctx, &mib, "ZTEG", 0xffff, NULL, &r);
	expect(H.not_set == 2 && strcmp(H.ot_cur, "0") == 0, "olt_type: another OLT class -> the store becomes 0");
	H.ot_get_rc = -5;
	olt_set(&ctx, &mib, "ALCL", 1, NULL, &r);
	expect(r.content[0] == OMCI_MR_OK && H.not_set == 2,
	       "olt_type: a store read error (not absent) -> no write, the Set still answers 0 (stock2: the result is only "
	       "printed)");
	H.ot_get_rc = 0;
	expect(H.nenv_olt == 0, "olt_type: 0 env reads of olt_type over the whole test (and no env writer exists)");
	/* no store hooks at all (the unit tests that wire only the env, a fuzz build): nothing is written anywhere */
	{
		struct omcid_equip_hooks h;
		memset(&h, 0, sizeof h);
		h.env_get = h_env_get;
		omcid_equip_hooks_set(&h);
		olt_set(&ctx, &mib, "ALCL", 2, NULL, &r);
		olt_set(&ctx, &mib, "HWTC", 0xffff, NULL, &r);
		expect(r.content[0] == OMCI_MR_OK && H.nenv_olt == 0,
		       "olt_type: with no store hook the env is still never touched");
	}
	eq_done();
}
OMCID_UTEST(t_olt_type);

/* ================================================================================ ANI-G */
static struct me *ani_g_make(struct mib *mib)
{
	struct me *a = mib_me_create(mib, 263, 0x8001, NULL);
	/* data_1g_8q.ini: "263 0x8001 1 8 48 0 0 5 9 0 0 0 0xff 0xff 0 0 0x81 0x81" */
	static const u8 tpl[21] = { 1, 0, 8, 0, 48, 0, 0, 5, 9, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0, 0, 0x81, 0x81 };
	memcpy(a->data, tpl, sizeof tpl);
	return a;
}

static void t_eq_ani_g_update(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[4], rsp[OMCI_FRAME_MAX], gtc[58], txs[24];
	struct omci_msg r;
	u32 i;
	static const u32 seq[] = { OMCID_IOC_GTC_CFG_GET, OMCID_IOC_GTC_CFG_SET, OMCID_IOC_GPE_CFG_GET, OMCID_IOC_GPE_CFG_SET,
				   OMCID_IOC_BOSA_TX_CFG_GET, OMCID_IOC_BOSA_RX_CFG_GET, OMCID_IOC_BOSA_RX_CFG_SET,
				   OMCID_IOC_BOSA_TX_STATUS_GET, OMCID_IOC_BOSA_TX_CFG_SET };
	static const u8 dev[] = { CAP_ONU, CAP_ONU, CAP_ONU, CAP_ONU, CAP_OPTIC, CAP_OPTIC, CAP_OPTIC, CAP_OPTIC, CAP_OPTIC };
	static const u32 sz[] = { 58, 58, 32, 32, 34, 22, 22, 24, 34 };
	bool ok = true;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	ani_g_make(&mib);
	for (i = 0; i < sizeof gtc; i++)
		gtc[i] = (u8)(0x40 + i);
	resp_add(CAP_ONU, OMCID_IOC_GTC_CFG_GET, 0, gtc, 58);
	memset(txs, 0, sizeof txs);
	set_be16(txs + 0x0e, 7680);   /* slope 120 uW/mA */
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_TX_STATUS_GET, 0, txs, 24);
	set_be16(c, 0x0400); c[2] = 6;   /* SF threshold 6 */
	xfer(&ctx, &mib, 1, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && cap.n == ARRAY_LEN(seq), "ani-g set: 9 ioctls");
	for (i = 0; i < ARRAY_LEN(seq) && i < cap.n; i++)
		if (cap.ev[i].cmd != seq[i] || cap.ev[i].dev != dev[i] || cap.ev[i].size != sz[i])
			ok = false;
	expect(ok, "ani-g set: GTC GET/SET, GPE GET/SET on onu0; BOSA TX/RX CFG GET, RX SET, TX STATUS, TX SET on optic0");
	expect(get_be32(cap.ev[1].buf + 4) == 6 && get_be32(cap.ev[1].buf + 8) == 9 && cap.ev[1].buf[0] == 0x40 &&
	       cap.ev[1].buf[57] == 0x40 + 57, "ani-g: GTC_CFG sf@4 = 6, sd@8 = 9, the rest read-modify-written");
	expect(get_be32(cap.ev[3].buf) == 48, "ani-g: GPE gem_blk_len = attr 3 (48)");
	expect(get_be32(cap.ev[6].buf + 14) == 41448 && get_be32(cap.ev[6].buf + 18) == 65,
	       "ani-g: BOSA RX power_threshold_high@14 / low@18 from 0xff defaults (41448 / 65)");
	expect(get_be16(cap.ev[8].buf + 30) == 9529 && get_be16(cap.ev[8].buf + 32) == 425,
	       "ani-g: BOSA TX current_threshold_high@30 / low@32 from 0x81 defaults over slope 7680");
	/* distinct thresholds: upper optical (attr 12) 0 -> 2^17, lower (attr 11) 40 -> 1310; tx upper (16) 0 / lower (15) -6 */
	cap.n = 0;
	set_be16(c, 0x0030); c[2] = 40; c[3] = 0;
	xfer(&ctx, &mib, 7, OMCI_ACT_SET, 263, 0x8001, c, 4, rsp, &r);
	i = find_ev(&cap, CAP_OPTIC, OMCID_IOC_BOSA_RX_CFG_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && i != 0xffffffffu && get_be32(cap.ev[i].buf + 14) == 131072 &&
	       get_be32(cap.ev[i].buf + 18) == omcid_conv_rx_threshold(40, false) && omcid_conv_rx_threshold(40, false) == 1310,
	       "ani-g: upper optical threshold -> power_threshold_high, lower -> power_threshold_low");
	cap.n = 0;
	set_be16(c, 0x0003); c[2] = (u8)-6; c[3] = 0;
	xfer(&ctx, &mib, 8, OMCI_ACT_SET, 263, 0x8001, c, 4, rsp, &r);
	i = find_ev(&cap, CAP_OPTIC, OMCID_IOC_BOSA_TX_CFG_SET, 0);
	expect(r.content[0] == OMCI_MR_OK && i != 0xffffffffu && get_be16(cap.ev[i].buf + 30) == omcid_conv_tx_threshold(0, 7680, true) &&
	       get_be16(cap.ev[i].buf + 32) == omcid_conv_tx_threshold((u8)-6, 7680, false) &&
	       get_be16(cap.ev[i].buf + 30) != get_be16(cap.ev[i].buf + 32), "ani-g: upper tx -> current_threshold_high, lower -> low");
	/*@ the ONU2-G update's scale overrides the GEM block length (ctx+15048) — the scale the module runs, never attribute 14
	 * (OMCID-FIX(pq scale own)): an attribute 14 of 30 and an ANI-G GEM block length of 32 both leave the driver at 48 */
	cap.n = 0;
	set_be16(c, 0x0004); set_be16(c + 2, 30);
	xfer(&ctx, &mib, 2, OMCI_ACT_SET, 257, 0, c, 4, rsp, &r);
	set_be16(mib_me_find(&mib, 263, 0x8001)->data + 3, 32);
	cap.n = 0;
	set_be16(c, 0x0400); c[2] = 5;
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(get_be32(cap.ev[3].buf) == OMCID_PQ_SCALE_OWN,
	       "pq scale own: ani-g's GEM block length is the module's 48 (ctx+15048), not attribute 14's 30 nor ANI-G's 32");
	/* range: SF 9 */
	cap.n = 0;
	c[2] = 9;
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0400 && cap.n == 0,
	       "ani-g: SF 9 outside [3,8] -> PARAM_ERR, no ioctl");
	/*@ GPE GET failure -> only the GTC config restored (OMCID-FIX(ani-g gpe restore)) */
	resp_add(CAP_ONU, OMCID_IOC_GPE_CFG_GET, -5, NULL, 0);
	cap.n = 0;
	c[2] = 4;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0400 && cap.n == 4 &&
	       cap.ev[3].cmd == OMCID_IOC_GTC_CFG_SET &&
	       memcmp(cap.ev[3].buf, gtc, 58) == 0 && find_ev(&cap, CAP_ONU, OMCID_IOC_GPE_CFG_SET, 0) == 0xffffffffu,
	       "ani-g: GPE GET error -> 3 + exec (failed update), GTC restored from its copy, no GPE SET of an unread buffer");
	/* GPE SET failure -> both restored */
	resp_clear();
	resp_add(CAP_ONU, OMCID_IOC_GTC_CFG_GET, 0, gtc, 58);
	resp_add(CAP_ONU, OMCID_IOC_GPE_CFG_SET, -5, NULL, 0);
	cap.n = 0;
	xfer(&ctx, &mib, 6, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && cap.n == 6 && cap.ev[4].cmd == OMCID_IOC_GTC_CFG_SET &&
	       cap.ev[5].cmd == OMCID_IOC_GPE_CFG_SET,
	       "ani-g: GPE SET error -> GTC and GPE restored (the failed Set stored nothing: SF 4 is a change again)");
	eq_done();
}
OMCID_UTEST(t_eq_ani_g_update);

static void t_eq_ani_g_validate(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	struct me *a;
	u8 d[OMCID_ME_DATA_MAX];
	u16 ex;
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	a = ani_g_make(&mib);
	memcpy(d, a->data, sizeof d);
	ex = 0; a->cls->validate(&mib, a, d, &ex);
	expect(ex == 0, "ani-g validate: the template is valid");
	d[5] = 2;
	ex = 0; a->cls->validate(&mib, a, d, &ex);
	expect(ex == 0x1000, "ani-g validate: piggyback 2 invalid at OMCC 0xA0 (in 0x3fc)");
	omcid_omcc_version_set(0x80);
	ex = 0; a->cls->validate(&mib, a, d, &ex);
	expect(ex == 0x1000, "ani-g validate: piggyback 2 invalid at OMCC 0x80 too (omcc 80 and 81: in 0x3fc; stock2: valid)");
	d[5] = 0; d[6] = 1; d[8] = 3; d[9] = 2;
	ex = 0; a->cls->validate(&mib, a, d, &ex);
	expect(ex == (0x0800 | 0x0200 | 0x0100), "ani-g validate: whole-ONT DBA [0,0], SD [4,10], ARC [0,1]");
	eq_done();
}
OMCID_UTEST(t_eq_ani_g_validate);

static void t_eq_ani_g_get(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[2], rsp[OMCI_FRAME_MAX], rxs[32], txs[24], gs[44], data[OMCID_ME_DATA_MAX];
	struct omci_msg r;
	struct me *a;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	a = ani_g_make(&mib);
	memset(rxs, 0, sizeof rxs); set_be32(rxs + 4, 1310720);
	memset(txs, 0, sizeof txs); set_be16(txs + 0x0e, 7680); set_be16(txs + 4, 16 * 256);
	memset(gs, 0, sizeof gs); set_be32(gs + 0x24, 0x12348ca0);
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_RX_STATUS_GET, 0, rxs, 32);
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_TX_STATUS_GET, 0, txs, 24);
	resp_add(CAP_ONU, OMCID_IOC_GTC_STATUS_GET, 0, gs, 44);
	{
		u32 per;
		set_be16(c, 0x8000);   /* one attribute: one whole-ME read = every ANI-G getter once */
		xfer(&ctx, &mib, 9, OMCI_ACT_GET, 263, 0x8001, c, 2, rsp, &r);
		per = cap.n;
		cap.n = 0;
		set_be16(c, 0x804c);   /* attrs 1, 10, 13, 14 */
		xfer(&ctx, &mib, 1, OMCI_ACT_GET, 263, 0x8001, c, 2, rsp, &r);
		expect(per == 3 && cap.n == 4 * per,
		       "ani-g get of 4 attributes: 4 whole-ME reads of 3 ioctls each (stock2 get_handle_helper 0x429aec)");
	}
	expect(r.content[0] == OMCI_MR_OK && r.content[3] == 1 && get_be16(r.content + 4) == 5000 && get_be16(r.content + 6) == 0x8ca0 &&
	       get_be16(r.content + 8) == 1416, "ani-g get: SR 1, optical 5000 (+10 dBm), response time (u16), tx 1416");
	expect(find_ev(&cap, CAP_OPTIC, 0x4020cf0cu, 0) != 0xffffffffu &&
	       find_ev(&cap, CAP_OPTIC, 0x4018cf0du, 0) != 0xffffffffu && find_ev(&cap, CAP_ONU, 0x402c0304u, 0) != 0xffffffffu,
	       "ani-g get: BOSA_RX_STATUS 0x4020cf0c + BOSA_TX_STATUS 0x4018cf0d on optic0, GTC_STATUS 0x402c0304 on onu0");
	expect(get_be16(a->data + 11) == 0 && get_be16(a->data + 17) == 0, "ani-g get: measured values not stored");
	/* the MIB-upload path: optical / tx answer 0 without a driver read */
	cap.n = 0;
	memcpy(data, a->data, sizeof data);
	data[11] = data[12] = 0x55;
	expect(omcid_equip_volatile_read(&ctx, a, data, 0x0044, true) == OMCI_MR_OK && cap.n == 0 && get_be16(data + 11) == 0 &&
	       get_be16(data + 17) == 0, "ani-g upload read: attrs 10/14 = 0, no optic ioctl (stock2 ctx+1304)");
	/* a PRX300 (omcid_main.c): the upload reads them as a Get does, as the operator's ONT uploads them */
	omcid_equip_upload_levels_set(true);
	cap.n = 0;
	memcpy(data, a->data, sizeof data);
	expect(omcid_equip_volatile_read(&ctx, a, data, 0x0044, true) == OMCI_MR_OK && cap.n == 2 && get_be16(data + 11) == 5000 &&
	       get_be16(data + 17) == 1416, "ani-g upload read, upload_levels: attrs 10/14 read live (5000, 1416), 2 optic ioctls");
	expect(get_be16(a->data + 11) == 0 && get_be16(a->data + 17) == 0, "ani-g upload read, upload_levels: nothing stored");
	omcid_equip_upload_levels_set(false);
	resp_clear();
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_RX_STATUS_GET, -5, NULL, 0);
	set_be16(c, 0x0040);
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 263, 0x8001, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_PROC_ERR, "ani-g get: optic error -> PROC_ERR");
	eq_done();
}
OMCID_UTEST(t_eq_ani_g_get);

/* a PRX300 (omcid_main.c, omcid_equip_uptime_from_boot_set): SysUpTime from the clock's zero, the boot, as the operator's ONT
 * counts it (the XSR151DK: 8670 at 86.7 s after its boot), not from the daemon's start; hooks_set(NULL) turns both switches off */
static void t_eq_sysuptime_from_boot(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	H.clock = 50000000u;     /* the hooks are set 50 s after the boot */
	hooks_all();
	H.clock += 12345678u;    /* 12.345678 s later */
	set_be16(c, 0x0040);
	xfer(&ctx, &mib, 1, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0040 && get_be32(r.content + 3) == 1234,
	       "sysuptime: from the hooks' setting by default (1234 x 10 ms)");
	omcid_equip_uptime_from_boot_set(true);
	omcid_equip_upload_levels_set(true);
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 6234, "sysuptime from boot: 62.345678 s -> 6234 x 10 ms");
	omcid_equip_hooks_set(NULL);
	hooks_all();             /* set again at 62.345678 s */
	H.clock += 1000000u;
	xfer(&ctx, &mib, 3, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r);
	expect(get_be32(r.content + 3) == 100 && !omcid_equip_upload_levels(),
	       "hooks_set(NULL) turns both switches off: 1 s from the new setting (100), upload levels off");
	eq_done();
}
OMCID_UTEST(t_eq_sysuptime_from_boot);

static void t_eq_ani_g_test(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[1], rsp[OMCI_FRAME_MAX], frame[OMCI_FRAME_MAX], rxs[32], txs[24], t[2], v[4];
	struct omci_msg r;
	int n;
	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	ani_g_make(&mib);
	c[0] = 7;
	xfer(&ctx, &mib, 0x4321, OMCID_MT_TEST, 263, 0x8001, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.defer_class == 263 && H.defer_inst == 0x8001 && H.defer_tci == 0x4321,
	       "ani-g test 7: accepted and deferred");
	memset(rxs, 0, sizeof rxs); set_be32(rxs + 4, 131072);
	memset(txs, 0, sizeof txs); set_be16(txs + 0x0e, 7680); set_be16(txs + 4, 16 * 256);
	set_be16(t, 313);
	set_be32(v, 21627);
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_RX_STATUS_GET, 0, rxs, 32);
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_TX_STATUS_GET, 0, txs, 24);
	resp_add(CAP_OPTIC, OMCID_IOC_MM_LASER_TEMPERATURE_GET, 0, t, 2);
	resp_add(CAP_OPTIC, OMCID_IOC_MM_DDMI_ELECTRICAL_VOLTAGE_GET, 0, v, 4);
	n = omcid_equip_test_result(&ctx, 263, 0x8001, 0x4321, OMCI_DEV_BASELINE, frame, sizeof frame);
	expect(n == OMCI_BASELINE_LEN && omci_parse(frame, (u32)n, &r) == 0 && r.mt == 27 && r.class_id == 263 &&
	       r.instance == 0x8001, "ani-g test result: MT 27 for ANI-G 0x8001");
	expect(r.content[0] == 1 && get_be16(r.content + 1) == 66 && r.content[3] == 3 && get_be16(r.content + 4) == 15000 &&
	       r.content[6] == 5 && get_be16(r.content + 7) == 16416 && r.content[9] == 9 && get_be16(r.content + 10) == 8000 &&
	       r.content[12] == 12 && get_be16(r.content + 13) == 0x2800 && r.content[15] == 0,
	       "ani-g test result: {1 V=66} {3 Rx=0 dBm+30} {5 Tx} {9 bias 16 mA=8000} {12 40 degC=0x2800}");
	resp_clear();
	resp_add(CAP_OPTIC, OMCID_IOC_MM_LASER_TEMPERATURE_GET, -5, NULL, 0);
	n = omcid_equip_test_result(&ctx, 263, 0x8001, 1, OMCI_DEV_EXTENDED, frame, sizeof frame);
	expect(n > 0 && omci_parse(frame, (u32)n, &r) == 0 && r.extended && r.content_len == 15 && r.content[12] == 12 &&
	       get_be16(r.content + 13) == 0, "ani-g test result extended: length 15, a failed read leaves its value 0");
	eq_done();
}
OMCID_UTEST(t_eq_ani_g_test);

/*@ TASKS #735: the ANI-G Test the Huawei lines refused (Laz / Micallan r677: result 3 every 5-15 min). The HYPOTHESIS that the
 * extended message path reads the select byte wrong is REFUTED here: an extended Test with select 7 is accepted like a baseline
 * one (and the r677 traces hold no extended frame: no " [extended]" record). What differs is the select: a Huawei OLT sends 0x00
 * too (odi-oss live-bundle 231), and every Huawei stack read runs the self test whatever the select (the library's huawei
 * quirks: ani_g_test_any_select). Without that quirk (no stack, another maker's, Huawei's own MA5671A = ma5671a_own) stock2's 3
 * stands. */
static int ext_test(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 sel, u8 *rsp, struct omci_msg *r)
{
	u8 req[16];
	int n;
	set_be16(req, tci);
	req[2] = (u8)(OMCI_MT_AR | OMCID_MT_TEST);
	req[3] = OMCI_DEV_EXTENDED;
	set_be16(req + 4, 263);
	set_be16(req + 6, 0x8001);
	set_be16(req + 8, 1);   /* the content length */
	req[10] = sel;
	n = msg_handle(ctx, mib, req, 11, rsp, OMCI_FRAME_MAX);
	return n > 0 ? omci_parse(rsp, (u32)n, r) : -1;
}
static void t_mode_anig_select(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[1], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	ani_g_make(&mib);
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
	expect(ext_test(&ctx, &mib, 0x5101, 7, rsp, &r) == 0 && r.extended && r.content_len == 1 &&
	       r.content[0] == OMCI_MR_OK && H.defer_tci == 0x5101,
	       "ani-g test extended select 7: accepted and deferred (the extended path reads the select at byte 10)");
	c[0] = 0;
	H.defer_tci = 0;
	xfer(&ctx, &mib, 0x5102, OMCID_MT_TEST, 263, 0x8001, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && H.defer_tci == 0,
	       "ani-g test select 0, no stack: stock2's 3 (parameter error), nothing deferred");
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	xfer(&ctx, &mib, 0x5103, OMCID_MT_TEST, 263, 0x8001, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.defer_class == 263 && H.defer_tci == 0x5103,
	       "ani-g test select 0, the Huawei stack: 0 and the self test deferred (the Huawei ONT's answer)");
	expect(ext_test(&ctx, &mib, 0x5104, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && H.defer_tci == 0x5104,
	       "ani-g test extended select 0, the Huawei stack: 0 and deferred");
	H.defer_tci = 0;
	xfer(&ctx, &mib, 0x5105, OMCID_MT_TEST, 256, 0, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && H.defer_tci == 0,
	       "onu-g test select 0, the Huawei stack: still 3 (the rule is ANI-G's)");
	omcid_test_persona_set(omcid_persona_find("ma5671a_own"));
	xfer(&ctx, &mib, 0x5106, OMCID_MT_TEST, 263, 0x8001, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && H.defer_tci == 0,
	       "ani-g test select 0, ma5671a_own with an HWTC serial: 3 (Huawei's MA5671A is the Lantiq omcid: the device wins)");
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(omcid_persona_family_of("ZTEG"));
	xfer(&ctx, &mib, 0x5107, OMCID_MT_TEST, 263, 0x8001, c, 1, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR, "ani-g test select 0, the ZTE stack (no such rule): 3");
	omcid_test_stack_set(NULL);
	eq_done();
}
OMCID_UTEST(t_mode_anig_select);

/* ================================================================================ cardholder / circuit pack */
static void t_eq_circuit_pack(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[4], rsp[OMCI_FRAME_MAX], sn[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	struct omci_msg r;
	struct me *p, *h;

	eq_setup(&ctx, &mib, &cap, true, 0xa0);
	memcpy(H.eeprom[1] + 532, "XYZW", 4);
	p = mib_me_create(&mib, 6, 0x0101, NULL);
	expect(p && memcmp(p->data + 24, "XYZW", 4) == 0, "circuit pack init: vendor id (attr 5, @24) from EEPROM 532");
	p->data[0] = 47;
	add_fake_class(&mib, &fake_uni);
	add_fake_class(&mib, &fake_veip);
	mib_me_create(&mib, 11, 0x0101, NULL);
	mib_me_create(&mib, 329, 0x0e01, NULL);
	set_be16(c, 0x0400); c[2] = 1;
	xfer(&ctx, &mib, 1, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nuni == 1 && H.uni_locked[0] == 0x0101,
	       "circuit pack type 47 admin lock: the class-11 UNI locked");
	H.nuni = 0;
	set_be16(c, 0x0100); c[2] = 1;   /* attr 8 alone: the admin state (still 1) is not in the Set */
	xfer(&ctx, &mib, 11, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nuni == 0, "circuit pack Set without attr 6: no walk");
	set_be16(c, 0x0400); c[2] = 1;
	p->data[0] = 48; H.nuni = 0;
	p->data[28] = 0;   /* stored admin 0: a Set of the stored value is a no-op (stock2 Set core 0x429f3a) */
	xfer(&ctx, &mib, 2, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(H.nuni == 1 && H.uni_locked[0] == 0x0e01, "circuit pack type 48 admin lock: the VEIP (329) locked");
	p->data[0] = 32; H.nuni = 0; g_fake_updates = 0;
	c[2] = 0;
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nuni == 0 && g_fake_updates == 0,
	       "circuit pack type 32: no walk");
	p->data[0] = 47;
	p->data[28] = 1;   /* stored admin 1, so the unlock below is a change */
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(g_fake_updates == 1 && g_fake_updated[0] == 0x0101, "circuit pack unlock: the UNI re-updated");
	set_be16(c, 0x0040); c[2] = 3;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 6, 0x0101, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR, "circuit pack card configuration 3 -> PARAM_ERR ([0,2])");
	resp_add(CAP_ONU, OMCID_IOC_GTC_SERIAL_NUMBER_GET, 0, sn, 8);
	set_be16(c, 0x2000);
	xfer(&ctx, &mib, 6, OMCI_ACT_GET, 6, 0x0101, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && memcmp(r.content + 3, sn, 8) == 0, "circuit pack get serial: the GTC serial");
	xfer(&ctx, &mib, 7, OMCI_ACT_REBOOT, 6, 0x0101, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && H.nreboot == 1, "circuit pack reboot: the generic reboot");

	h = mib_me_create(&mib, 5, 0x0180, NULL);
	h->data[0] = 248;   /* stock2's own template value — outside the code points, but attr 1 is never Set */
	set_be16(c, 0x4000); c[2] = 47;
	xfer(&ctx, &mib, 8, OMCI_ACT_SET, 5, 0x0180, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && h->data[1] == 47, "cardholder set expected type 47: OK, stored");
	c[2] = 99;
	xfer(&ctx, &mib, 9, OMCI_ACT_SET, 5, 0x0180, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && h->data[1] == 47, "cardholder set expected type 99 -> PARAM_ERR");
	eq_done();
}
OMCID_UTEST(t_eq_circuit_pack);

/* ================================================================================ 133, 336 */
static void t_eq_power(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[24], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct me *s, *d;
	u32 i;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	s = mib_me_create(&mib, 133, 0, NULL);
	set_be16(c, 0x4000); set_be16(c + 2, 7200);
	xfer(&ctx, &mib, 1, OMCI_ACT_SET, 133, 0, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(s->data + 2) == 7200 && cap.n == 0,
	       "power shedding set: stored, no driver call (7.5.1 has no shedding timer)");

	{
		u8 sd[OMCID_ME_DATA_MAX];
		u16 ex = 0;
		memcpy(sd, s->data, sizeof sd);
		set_be16(sd + 20, 0x0081);
		s->cls->validate(&mib, s, sd, &ex);
		expect(ex == 0x0020, "power shedding validate: shedding status bit outside 0xff80 -> attr 11");
	}
	d = mib_me_create(&mib, 336, 0, NULL);
	expect(d && d->data[0] == 3, "dyn pwr init: capability 3 (template)");
	/* the vendor's path: gpon.onu.power_saving olt hands the OLT's mode on (never, the default: t_eq_dyn_pwr_option) */
	omcid_power_saving_set(true);
	/* mode 1, max sleep 0x01020304, min aware 0x05060708, min active held 0x090a */
	set_be16(c, 0x4e00);
	c[2] = 1;
	set_be32(c + 3, 0x01020304); set_be32(c + 7, 0x05060708); set_be16(c + 11, 0x090a);
	xfer(&ctx, &mib, 2, OMCI_ACT_SET, 336, 0, c, 13, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && cap.n == 1 && cap.ev[0].cmd == 0x80280800u && cap.ev[0].size == 40 &&
	       cap.ev[0].dev == CAP_ONU, "dyn pwr set: FIO_PSM_CFG_SET 0x80280800, 40 B, onu0");
	expect(get_be32(cap.ev[0].buf) == 1 && get_be32(cap.ev[0].buf + 4) == 0x01020304 && get_be32(cap.ev[0].buf + 8) == 0 &&
	       get_be32(cap.ev[0].buf + 12) == 0x05060708 && get_be32(cap.ev[0].buf + 16) == 0x090a &&
	       get_be32(cap.ev[0].buf + 20) == 0 && get_be32(cap.ev[0].buf + 24) == 0, "dyn pwr: the 10-word PSM config");
	set_be16(c, 0x4000); c[2] = 3;
	xfer(&ctx, &mib, 3, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR, "dyn pwr mode 3 -> PARAM_ERR (cp {0,1,2})");
	/* the ext 8-byte interval split into two words */
	cap.n = 0;
	set_be16(c, 0x0100);
	for (i = 0; i < 8; i++)
		c[2 + i] = (u8)(0x11 * (i + 1));
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 336, 0, c, 10, rsp, &r);
	expect(get_be32(cap.ev[0].buf + 20) == 0x11223344 && get_be32(cap.ev[0].buf + 24) == 0x55667788,
	       "dyn pwr: max sleep interval ext -> words 5 / 6");
	/* the api's mode map: 1/2/4 kept, others 0 */
	cap.n = 0;
	omci_api_onu_dyn_pwr_mngmt_ctrl_update(&ctx, 0, 4, 0, 0, 0, 0, 0, 0);
	omci_api_onu_dyn_pwr_mngmt_ctrl_update(&ctx, 0, 3, 0, 0, 0, 0, 0, 0);
	expect(get_be32(cap.ev[0].buf) == 4 && get_be32(cap.ev[1].buf) == 0, "dyn pwr api: mode 4 kept, 3 -> 0");
	/* capability no longer covering the mode */
	d->data[0] = 0;
	set_be16(c, 0x4000); c[2] = 2;   /* mode 2: a change (the stored mode is 1 - a re-Set of it would be a no-op) */
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x4000,
	       "dyn pwr: mode outside the capability -> the update fails (-7) -> 3 + exec 0x4000");
	eq_done();
}
OMCID_UTEST(t_eq_power);

/*@ ======================================== 336 at the later OMCC versions + the capability bound (TASKS #629, 8.19.3) */
static u32 g_dp_logs;
static char g_dp_log[256];
static void dp_log(void *user, int prio, const char *line)
{
	(void)user; (void)prio;
	g_dp_logs++;
	snprintf(g_dp_log, sizeof g_dp_log, "%s", line);
}

static void t_eq_dyn_pwr_later(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 img[OMCID_ME_DATA_MAX], c[32], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct omcid_oltreq_hooks oh;
	const struct me_class *cls;
	struct me *d;
	int err = 0;

	memset(&oh, 0, sizeof oh);
	oh.log = dp_log;
	omcid_oltreq_hooks_set(&oh);
	/*@ 0xA0: stock2's 8-attribute layout; OMCID-FIX(dyn pwr cap clamp): a template capability 7 is masked to 3 and logged
	 * (stock2 refuses the ME, -7), 3 passes silently */
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	cls = mib_class_lookup(&mib, 336);
	expect(cls && cls->nattr == 8 && cls->data_size == 24 && omcid_model_find(336)->nattr == 8 &&
	       omcid_vd_class(336)->nattr == 8 && !omcid_omcc_a4(), "336 at 0xA0: stock2's 8 attributes (class, model, validate)");
	memset(img, 0, sizeof img);
	img[0] = 7;
	g_dp_logs = 0;
	d = mib_me_create_ex(&ctx, &mib, 336, 0, OMCID_MECREATE_ACTIVE, img, &err);
	expect(d && d->data[0] == 3 && g_dp_logs == 1 &&
	       strstr(g_dp_log, "Capability is set as 0x07, but selected OMCC version supports only 0x03") != NULL,
	       "336 cap bound at 0xA0: a template capability 7 -> 3, logged (8.19.3 0x7628c), the ME created");
	img[0] = 3;
	d = mib_me_create_ex(&ctx, &mib, 336, 1, OMCID_MECREATE_ACTIVE, img, &err);
	expect(d && d->data[0] == 3 && g_dp_logs == 1, "336 cap bound at 0xA0: capability 3 kept, nothing logged");
	eq_done();

	/*@ 0xA4: 8.19.3's 12-attribute layout (OMCID-FIX(dyn pwr a4 layout)); the capability may be 7 */
	eq_setup(&ctx, &mib, &cap, false, 0xa4);
	cls = mib_class_lookup(&mib, 336);
	expect(omcid_omcc_a4() && cls && cls->nattr == 12 && cls->data_size == 34 && omcid_model_find(336)->nattr == 12 &&
	       omcid_model_find(336)->data_size == 34 && omcid_vd_class(336)->nattr == 12 &&
	       omcid_model_attr(omcid_model_find(336), 6)->size == 4 && omcid_model_attr(omcid_model_find(336), 8)->size == 2,
	       "336 at 0xA4: 12 attributes, 34 B, max receiver-off interval inserted as attribute 6");
	expect(omcid_model_find(341) && omcid_model_find(341)->class_id == 341 && omcid_model_find(341)->nattr == 7,
	       "336 at 0xA4: other classes answer their own model");
	{   /* the variant class agrees with its model (t_fw_group_consistency's checks, at 0xA4): sizes, offsets, R/W */
		const struct omcid_model_class *mc = omcid_model_find(336);
		bool ok = cls && mc && cls->nattr == mc->nattr;
		u32 off = 0;
		for (u8 a = 0; ok && a < cls->nattr; a++) {
			const struct omcid_model_attr *ma = omcid_model_attr(mc, cls->attrs[a].number);
			ok = ma && ma->size == cls->attrs[a].size && cls->attrs[a].offset == off &&
			     (cls->attrs[a].readable != 0) == ((ma->prop & OMCID_AP_RD) != 0) &&
			     (cls->attrs[a].writable != 0) == ((ma->prop & OMCID_AP_WR) != 0);
			off += cls->attrs[a].size;
		}
		expect(ok && off == mc->data_size, "336 at 0xA4: the variant class = omcid_model_a4 (sizes, offsets, R/W)");
	}
	img[0] = 7;
	g_dp_logs = 0;
	d = mib_me_create_ex(&ctx, &mib, 336, 0, OMCID_MECREATE_ACTIVE, img, &err);
	expect(d && d->data[0] == 7 && g_dp_logs == 0, "336 cap bound at 0xA4: capability 7 (watchful sleep) allowed");
	if (!d) {   /* nothing below can run without the ME (a mutant that refuses it is caught above) */
		eq_done();
		omcid_oltreq_hooks_set(NULL);
		return;
	}
	/* Set mode 4 (watchful), max sleep, max receiver-off, min aware, min active held, the sleep extension (mask 0x4f80) -
	 * under gpon.onu.power_saving olt, so the driver sees the whole field map with the OLT's mode */
	omcid_power_saving_set(true);
	set_be16(c, 0x4f80);
	c[2] = 4;
	set_be32(c + 3, 0x01020304); set_be32(c + 7, 0x0a0b0c0d); set_be32(c + 11, 0x05060708);
	set_be16(c + 15, 0x090a);
	set_be32(c + 17, 0x11223344); set_be32(c + 21, 0x55667788);
	cap.n = 0;
	xfer(&ctx, &mib, 1, OMCI_ACT_SET, 336, 0, c, 25, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && cap.n == 1 && cap.ev[0].cmd == 0x80280800u && get_be32(cap.ev[0].buf) == 4 &&
	       get_be32(cap.ev[0].buf + 4) == 0x01020304 && get_be32(cap.ev[0].buf + 8) == 0x0a0b0c0d &&
	       get_be32(cap.ev[0].buf + 12) == 0x05060708 && get_be32(cap.ev[0].buf + 16) == 0x090a &&
	       get_be32(cap.ev[0].buf + 20) == 0x11223344 && get_be32(cap.ev[0].buf + 24) == 0x55667788,
	       "336 at 0xA4: PSM config = mode 4, max sleep, max_rx_off_interval (word 2 = attribute 6), min aware, held, ext");
	/* attribute 12 (bursts threshold): stored and read back, no driver field */
	set_be16(c, 0x0010);
	set_be32(c + 2, 0xcafe0001u);
	xfer(&ctx, &mib, 2, OMCI_ACT_SET, 336, 0, c, 6, rsp, &r);
	set_be16(c, 0x0010);
	xfer(&ctx, &mib, 3, OMCI_ACT_GET, 336, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0010 && get_be32(r.content + 3) == 0xcafe0001u,
	       "336 at 0xA4: attribute 12 Set and Get back");
	/* mode 8: outside the record's bit-field mask 0x7 -> 3 + exec 0x4000 (validate vd_at_336_a4) */
	set_be16(c, 0x4000);
	c[2] = 8;
	xfer(&ctx, &mib, 4, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x4000 && d->data[1] == 4,
	       "336 at 0xA4: mode 8 outside the bit-field 0x7 -> 3 + exec 0x4000");
	/* capability 3 at 0xA4: watchful sleep (mode 4) refused by the update's capability test, as stock2's */
	d->data[0] = 3;
	set_be16(c, 0x4000);
	c[2] = 2;
	xfer(&ctx, &mib, 5, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	set_be16(c, 0x4000);
	c[2] = 4;
	xfer(&ctx, &mib, 6, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x4000 && d->data[1] == 2,
	       "336 at 0xA4: mode 4 with capability 3 -> 3 + exec 0x4000 (the update's capability test)");
	eq_done();

	/* 0xB4 = 8.19.3's other bit-11 version; 0xA3 / 0xB3 keep stock2's layout */
	eq_setup(&ctx, &mib, &cap, false, 0xb4);
	expect(mib_class_lookup(&mib, 336)->nattr == 12, "336 at 0xB4: the 12-attribute layout");
	eq_done();
	eq_setup(&ctx, &mib, &cap, false, 0xa3);
	expect(mib_class_lookup(&mib, 336)->nattr == 8 && omcid_model_find(336)->nattr == 8, "336 at 0xA3: stock2's 8 attributes");
	eq_done();
	omcid_oltreq_hooks_set(NULL);
}
OMCID_UTEST(t_eq_dyn_pwr_later);

/* under the FGW6 (quirk dyn_pwr_later) ME 336 is the 12-attribute class at 0xA0, a template capability 0x04 is
 * kept, an OLT's watchful-sleep mode is stored and read back — and, under the default gpon.onu.power_saving never, the driver is
 * handed mode 0 (t_eq_dyn_pwr_option has both values under both layouts) */ /*@ TASKS #736, #884 */
static void t_persona_dyn_pwr(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 img[OMCID_ME_DATA_MAX], c[32], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	const struct me_class *cls;
	struct me *d;
	int err = 0;
	omcid_test_persona_set(omcid_persona_find("fgw6"));
	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	cls = mib_class_lookup(&mib, 336);
	expect(!omcid_omcc_a4() && cls && cls->nattr == 12 && omcid_model_find(336)->nattr == 12 && omcid_vd_class(336)->nattr == 12,
	       "336 under the FGW6 at 0xA0: the 12-attribute layout (class, model, validate)");
	memset(img, 0, sizeof img);
	img[0] = 0x04;
	d = mib_me_create_ex(&ctx, &mib, 336, 0, OMCID_MECREATE_ACTIVE, img, &err);
	expect(d && d->data[0] == 0x04, "336 under the FGW6: the template capability 0x04 (watchful sleep) kept");
	if (d) {
		set_be16(c, 0x4000);
		c[2] = 4;
		cap.n = 0;
		xfer(&ctx, &mib, 1, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
		expect(r.content[0] == OMCI_MR_OK && d->data[1] == 4 && cap.n == 1 && cap.ev[0].cmd == 0x80280800u &&
		       get_be32(cap.ev[0].buf) == 0, "336 under the FGW6: mode 4 stored, the driver handed mode 0");
		set_be16(c, 0x4000);
		xfer(&ctx, &mib, 2, OMCI_ACT_GET, 336, 0, c, 2, rsp, &r);
		expect(r.content[0] == OMCI_MR_OK && r.content[3] == 4, "336 under the FGW6: Get reads the OLT's mode 4 back");
	}
	eq_done();
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_persona_dyn_pwr);

/* gpon.onu.power_saving — ONE rule for both ME 336 layouts (omcid_me_equip.c dyn_pwr_hand): for each layout x each value, an
 * OLT's Set of a sleep mode is stored and read back as written, and the driver's PSM request (FIO_PSM_CFG_SET, the call log of
 * the faked ioctl) carries mode 0 under never and the OLT's mode under olt; the daemon's one line names the value in force. The
 * default (no option: omcid_equip_config_reset, as the daemon's start with the option absent) is never. A model stating the
 * later layout (the FGW6) follows the same rule. What ME 336 advertises (attribute 1) is the same under both values */
/*@ TASKS #884 */
#define PS "power saving: "
static void ps_cell(const char *tag, u8 omcc, const char *model, bool set_opt, bool olt, u8 cap1, u8 mode)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 img[OMCID_ME_DATA_MAX], c[8], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct omcid_oltreq_hooks oh;
	struct me *d;
	char t[300], want[160];
	int err = 0;
	u32 psm = 0, at = 0;
	memset(&oh, 0, sizeof oh);
	oh.log = dp_log;
	omcid_oltreq_hooks_set(&oh);
	if (model)
		omcid_test_persona_set(omcid_persona_find(model));
	eq_setup(&ctx, &mib, &cap, false, omcc);
	if (set_opt)
		omcid_power_saving_set(olt);
	memset(img, 0, sizeof img);
	img[0] = cap1;
	d = mib_me_create_ex(&ctx, &mib, 336, 0, OMCID_MECREATE_ACTIVE, img, &err);
	snprintf(t, sizeof t, PS "%s: ME 336 created, capability 0x%02x advertised as the model's", tag, (unsigned)cap1);
	expect(d && d->data[0] == cap1, t);
	if (d) {
		g_dp_logs = 0;
		g_dp_log[0] = 0;
		cap.n = 0;
		set_be16(c, 0x4000);
		c[2] = mode;
		xfer(&ctx, &mib, 1, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
		for (u32 i = 0; i < cap.n && i < ARRAY_LEN(cap.ev); i++)
			if (cap.ev[i].cmd == 0x80280800u) {
				psm++;
				at = i;
			}
		snprintf(t, sizeof t, PS "%s: the OLT's Set of mode %u answered 0 and stored", tag, (unsigned)mode);
		expect(r.content[0] == OMCI_MR_OK && d->data[1] == mode, t);
		snprintf(t, sizeof t, PS "%s: the driver's one PSM request carries mode %u", tag, olt ? (unsigned)mode : 0u);
		expect(psm == 1 && cap.ev[at].size == 40 && get_be32(cap.ev[at].buf) == (olt ? mode : 0u), t);
		snprintf(want, sizeof want, "[omcid] The OLT set power saving (mode %u): %s", (unsigned)mode,
			 olt ? "handed to the driver (gpon.onu.power_saving is 'olt')"
			     : "kept and answered, not used (gpon.onu.power_saving is 'never')");
		snprintf(t, sizeof t, PS "%s: one log line, naming the value in force", tag);
		expect(g_dp_logs == 1 && str_eq(g_dp_log, want), t);
		set_be16(c, 0xc000);
		xfer(&ctx, &mib, 2, OMCI_ACT_GET, 336, 0, c, 2, rsp, &r);
		snprintf(t, sizeof t, PS "%s: a Get reads the OLT's mode %u back and the capability unchanged", tag, (unsigned)mode);
		expect(r.content[0] == OMCI_MR_OK && r.content[3] == cap1 && r.content[4] == mode, t);
	}
	eq_done();
	if (model)
		omcid_test_persona_set(NULL);
	omcid_oltreq_hooks_set(NULL);
}
/* a switch of the option at a reload (omcid_power_saving_apply, as the daemon calls it with the configuration now in force): the
 * driver's call log at the switch, the line it says, and the stored ME 336 value unchanged */
static u32 ps_psm_calls(const struct cap *cap, u32 *word0)
{
	u32 n = 0;
	for (u32 i = 0; i < cap->n && i < ARRAY_LEN(cap->ev); i++)
		if (cap->ev[i].cmd == 0x80280800u) {
			n++;
			*word0 = get_be32(cap->ev[i].buf);
		}
	return n;
}
static void ps_switch(const char *tag, u8 omcc, u8 cap1, u8 mode)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 img[OMCID_ME_DATA_MAX], c[8], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct omcid_oltreq_hooks oh;
	struct me *d;
	char t[300], want[160];
	int err = 0;
	u32 w = 0xffffffffu, n;
	memset(&oh, 0, sizeof oh);
	oh.log = dp_log;
	omcid_oltreq_hooks_set(&oh);
	eq_setup(&ctx, &mib, &cap, false, omcc);
	memset(img, 0, sizeof img);
	img[0] = cap1;
	d = mib_me_create_ex(&ctx, &mib, 336, 0, OMCID_MECREATE_ACTIVE, img, &err);
	snprintf(t, sizeof t, PS "%s: ME 336 created", tag);
	expect(d != NULL, t);
	if (!d) {
		eq_done();
		omcid_oltreq_hooks_set(NULL);
		return;
	}
	/* never -> olt with no mode the OLT set: nothing handed, nothing said */
	cap.n = 0; g_dp_logs = 0;
	omcid_power_saving_apply(&ctx, &mib, true);
	snprintf(t, sizeof t, PS "%s: switch to olt before the OLT set a mode: no driver call, no line", tag);
	expect(omcid_power_saving_olt() && ps_psm_calls(&cap, &w) == 0 && g_dp_logs == 0, t);
	/* olt -> never: mode 0 now, once */
	cap.n = 0; g_dp_logs = 0;
	omcid_power_saving_apply(&ctx, &mib, false);
	n = ps_psm_calls(&cap, &w);
	snprintf(t, sizeof t, PS "%s: switch to never: the driver told mode 0 at once, one line", tag);
	expect(n == 1 && w == 0 && g_dp_logs == 1 &&
	       str_eq(g_dp_log, "[omcid] Power saving switched to 'never': the driver is told to stay awake now"), t);
	/* the OLT sets a mode under never (driver 0), then the owner switches to olt: the stored mode handed on now */
	set_be16(c, 0x4000);
	c[2] = mode;
	xfer(&ctx, &mib, 1, OMCI_ACT_SET, 336, 0, c, 3, rsp, &r);
	cap.n = 0; g_dp_logs = 0;
	omcid_power_saving_apply(&ctx, &mib, true);
	n = ps_psm_calls(&cap, &w);
	snprintf(want, sizeof want, "[omcid] Power saving switched to 'olt': the OLT's mode %u is handed to the driver now",
		 (unsigned)mode);
	snprintf(t, sizeof t, PS "%s: switch to olt after the OLT set mode %u: that mode handed at once, one line, stored "
		 "unchanged", tag, (unsigned)mode);
	expect(r.content[0] == OMCI_MR_OK && n == 1 && w == mode && g_dp_logs == 1 && str_eq(g_dp_log, want) &&
	       d->data[1] == mode, t);
	/* the same value again: nothing */
	cap.n = 0; g_dp_logs = 0;
	omcid_power_saving_apply(&ctx, &mib, true);
	snprintf(t, sizeof t, PS "%s: the same value again (a reload of something else): no driver call, no line", tag);
	expect(ps_psm_calls(&cap, &w) == 0 && g_dp_logs == 0, t);
	/* olt -> never (the option removed): mode 0 at once; the OLT still reads its mode back */
	cap.n = 0; g_dp_logs = 0;
	omcid_power_saving_apply(&ctx, &mib, false);
	n = ps_psm_calls(&cap, &w);
	set_be16(c, 0x4000);
	xfer(&ctx, &mib, 2, OMCI_ACT_GET, 336, 0, c, 2, rsp, &r);
	snprintf(t, sizeof t, PS "%s: switch back to never: mode 0 at once; a Get still reads the OLT's mode %u", tag, (unsigned)mode);
	expect(n == 1 && w == 0 && g_dp_logs == 1 && d->data[1] == mode && r.content[0] == OMCI_MR_OK && r.content[3] == mode, t);
	eq_done();
	omcid_oltreq_hooks_set(NULL);
}
static void t_eq_dyn_pwr_option(void)
{
	/* the classic layout (0xA0, the module's own capability 3): cyclic sleep (2) */
	ps_cell("classic layout, option absent (the default)", 0xa0, NULL, false, false, 0x3, 2);
	ps_cell("classic layout, never", 0xa0, NULL, true, false, 0x3, 2);
	ps_cell("classic layout, olt", 0xa0, NULL, true, true, 0x3, 2);
	/* the later layout (0xA4, capability 7): watchful sleep (4) */
	ps_cell("later layout, option absent (the default)", 0xa4, NULL, false, false, 0x7, 4);
	ps_cell("later layout, never", 0xa4, NULL, true, false, 0x7, 4);
	ps_cell("later layout, olt", 0xa4, NULL, true, true, 0x7, 4);
	/* a model stating the later layout at 0xA0 (the FGW6, capability 0x04): the same rule */ /*@ until TASKS #884 such a model
	 * was never handed a mode, whatever the owner chose */
	ps_cell("later layout stated by the FGW6, never", 0xa0, "fgw6", true, false, 0x4, 4);
	ps_cell("later layout stated by the FGW6, olt", 0xa0, "fgw6", true, true, 0x4, 4);
	/* a switch of the option tells the driver at once, in both layouts */
	ps_switch("classic layout, switches", 0xa0, 0x3, 2);
	ps_switch("later layout, switches", 0xa4, 0x7, 4);
	expect(!omcid_power_saving_olt(), PS "eq_done puts the default back (never)");
}
OMCID_UTEST(t_eq_dyn_pwr_option);

/* ================================================================================ 287 table contents */
static void t_eq_selfdesc(void)
{
	static struct mib mib;
	u8 b[256];
	u32 n, i, k;
	bool order;
	/* stock2's class-table order, filtered to what is registered here (groups base, datapath, bridge, equip) */
	static const u16 want[] = { 263, 5, 6, 272, 266, 268, 46, 47, 45, 130, 131, 2, 256, 133, 257, 262, 336 };
	mib_init(&mib);
	n = omcid_selfdesc_me_type_table(&mib, b, sizeof b);
	/* a SUBSEQUENCE check: classes other groups register later slot in between */
	for (i = 0, k = 0; k < ARRAY_LEN(want) && 2 * i < n; i++)
		if (get_be16(b + 2 * i) == want[k])
			k++;
	order = k == ARRAY_LEN(want);
	expect(n == 2 * mib.nclass, "selfdesc: one entry per registered class (no duplicate)");
	expect(order, "selfdesc: ME type table in stock2's class-table order (0x44f670)");
	{
		static const struct me_class fake157 = { .class_id = 157, .name = "fake large string" };
		u32 c157 = 0;
		add_fake_class(&mib, &fake157);
		n = omcid_selfdesc_me_type_table(&mib, b, sizeof b);
		for (i = 0; 2 * i < n; i++)
			if (get_be16(b + 2 * i) == 157)
				c157++;
		expect(c157 == 1 && n == 2 * mib.nclass, "selfdesc: 157 (twice in stock2's table) listed once");
	}
	n = omcid_selfdesc_msg_type_table(b, sizeof b);
	expect(n == 22 && b[0] == 4 && b[1] == 6 && b[2] == 8 && b[3] == 9 && b[4] == 11 && b[21] == 28,
	       "selfdesc: message type table {4,6,8,9,11..28} (stock2 0x41f9c4)");
}
OMCID_UTEST(t_eq_selfdesc);

/*@ ANI-G ARC wiring (stock2 update 0x410690, `li v1,384; and` @0x4106cc -> arc_interval_set 0x4291b4 @0x4106e4): a Set of
 * ARC 1 + interval 2 arms the ARC timer for 2 minutes; ARC 0 drops it; a Set without attrs 8/9 leaves it alone */
static void t_eq_ani_g_arc(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	u8 c[4], rsp[OMCI_FRAME_MAX], gtc[58], txs[24];
	struct omci_msg r;

	eq_setup(&ctx, &mib, &cap, false, 0xa0);
	ani_g_make(&mib);
	memset(gtc, 0, sizeof gtc);
	resp_add(CAP_ONU, OMCID_IOC_GTC_CFG_GET, 0, gtc, 58);
	memset(txs, 0, sizeof txs);
	set_be16(txs + 0x0e, 7680);
	resp_add(CAP_OPTIC, OMCID_IOC_BOSA_TX_STATUS_GET, 0, txs, 24);
	omcid_alarm_tick(&ctx, 1000);
	set_be16(c, 0x0180); c[2] = 1; c[3] = 2;
	xfer(&ctx, &mib, 0x40, OMCI_ACT_SET, 263, 0x8001, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && omcid_alarm_next_deadline() == 1000u + 120000u,
	       "ani-g ARC 1 interval 2 -> the ARC timer due in 2 min (arc_interval_set @0x4106e4)");
	set_be16(c, 0x0400); c[2] = 6;
	xfer(&ctx, &mib, 0x41, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && omcid_alarm_next_deadline() == 1000u + 120000u,
	       "ani-g: a Set without ARC / ARC interval keeps the timer (mask & 0x180 == 0)");
	set_be16(c, 0x0100); c[2] = 0;
	xfer(&ctx, &mib, 0x42, OMCI_ACT_SET, 263, 0x8001, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && omcid_alarm_next_deadline() == 0, "ani-g ARC 0 -> no ARC timer");
	eq_done();
}
OMCID_UTEST(t_eq_ani_g_arc);

/*@ ================================================================================ TASKS #621: the identity omcid sets
 * (omcid_config.h "the identity"): the inits take the configured vendor id / equipment id / version instead of the EEPROM's,
 * ME 6 follows cp_hw_ver_sync, the traffic management option is PRESENTED (Get, upload, the pipe) while the MIB keeps the
 * template's (omcid's QoS reads it). */
static bool zero(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i])
			return false;
	return true;
}

/* what the identity's LOID observer was told */ /*@ D37 */
static u32 H_seen_n;
static char H_seen_name[16], H_seen_value[32];
static void seen_note(const char *name, const char *value)
{
	H_seen_n++;
	strlcpy(H_seen_name, name, sizeof H_seen_name);
	strlcpy(H_seen_value, value, sizeof H_seen_value);
}

static void t_eq_ident(void)
{
	struct omci_ctx ctx;
	static struct mib mib;
	static struct cap cap;
	static struct omcid_ident id;
	u8 c[2], rsp[OMCI_FRAME_MAX], data[OMCID_ME_DATA_MAX], now[20];
	struct omci_msg r;
	struct me *g, *g2, *p;
	u8 tm_stored;

	eq_setup(&ctx, &mib, &cap, true, 0xa2);
	memcpy(H.eeprom[1] + 532, "EEPV", 4);
	memcpy(H.eeprom[1] + 512, "EEPROM-EQ", 9);
	H.env_name[0] = "omci_loid"; H.env_value[0] = "ENVLOID";
	H.env_name[1] = "omci_lpwd"; H.env_value[1] = "envpw";
	H.nenv = 2;
	/* no identity applied: stock2's sources */
	omcid_ident_set(NULL);
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	g2 = mib_me_find(&mib, 257, 0);
	expect(g && g2 && !memcmp(g->data, "EEPV", 4) && !memcmp(g2->data, "EEPROM-EQ", 9) &&
	       !memcmp(g->data + 32, "ENVLOID", 7), "ident: none applied -> the EEPROM ids and the env LOID (stock2's)");
	tm_stored = g->data[26];

	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = tm_stored == 1 ? 2 : 1;
	id.vendor_src = OMCID_ID_CONFIG;
	memcpy(id.vendor, "CFGV", 4);
	id.equip_src = OMCID_ID_CONFIG;
	memcpy(id.equip, "CFG-EQUIPMENT\0\0\0\0\0\0\0", 20);
	id.version_set = true;
	memcpy(id.version, "CFG-VER\0\0\0\0\0\0\0", 14);
	t_card_set(&id, 6, 4, "ME6-VER", 7);   /*@ (W1446 IDR: the derivation 6.4 <- ont_version, as laid) */
	omcid_ident_set(&id);
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	g2 = mib_me_find(&mib, 257, 0);
	expect(g && !memcmp(g->data, "CFGV", 4) && !memcmp(g->data + 4, "CFG-VER\0", 8),
	       "ident: ONU-G vendor id + version from the configuration, not the EEPROM");
	expect(g2 && !memcmp(g2->data, "CFG-EQUIPMENT\0", 14), "ident: ONU2-G equipment id from the configuration");
	expect(!memcmp(g->data + 32, "ENVLOID\0", 8) && !memcmp(g->data + 56, "envpw\0", 6),
	       "ident: no LOID option -> the env's pair (D37: an absent option keeps stock2's source)");
	/* a configured LOID is what the init reads; the password, absent, stays the env's */ /*@ D37 (W804) */
	id.cred_src[0] = OMCID_CRED_CONFIG;
	strlcpy(id.cred[0], "CFGLOID", sizeof id.cred[0]);
	H_seen_n = 0;
	omcid_ident_cred_observe(seen_note);
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	expect(g && !memcmp(g->data + 32, "CFGLOID\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 24) &&
	       !memcmp(g->data + 56, "envpw\0", 6), "ident: ONU-G attr 10 = the configured LOID (D37), attr 11 the env's");
	expect(H_seen_n == 1 && str_eq(H_seen_name, "omci_loid") && str_eq(H_seen_value, "CFGLOID"),
	       "ident: the configured read is told to the observer (the daemon's LOID re-registration record)");
	id.cred_src[1] = OMCID_CRED_REFUSED;
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	expect(g && !memcmp(g->data + 56, "envpw\0", 6), "ident: a refused password -> the env's (stock2's source)");
	omcid_ident_cred_observe(NULL);
	id.cred_src[0] = id.cred_src[1] = OMCID_CRED_ENV;
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	g2 = mib_me_find(&mib, 257, 0);
	expect(omcid_equip_id_now(0, now) && !memcmp(now, "CFGV", 4) && omcid_equip_id_now(1, now) &&
	       !memcmp(now, "CFG-EQUIPMENT", 13), "ident: id_now = what an init would write (the reload's drift check)");
	/* ME 6: 7b.3's version, the configured vendor id; 'all' without the rule's bytes leaves attr 9 */
	p = mib_me_create(&mib, 6, 0x0101, NULL);
	expect(p && !memcmp(p->data + 10, "ME6-VER\0", 8) && !memcmp(p->data + 24, "CFGV", 4) && zero(p->data + 31, 20),
	       "ident: ME 6 version (7b.3) and vendor id (with ONU-G's)");
	t_card_set(&id, 6, 4, "ALL-VER       ", 14);
	t_card_set(&id, 6, 5, "ALLV", 4);
	t_card_set(&id, 6, 9, "ALL-EQUIPMENT       ", 20);
	p = mib_me_create(&mib, 6, 0x0102, NULL);
	expect(p && !memcmp(p->data + 10, "ALL-VER       ", 14) && !memcmp(p->data + 24, "ALLV", 4) &&
	       !memcmp(p->data + 31, "ALL-EQUIPMENT       ", 20), "ident: ME 6 'all' = the rule me6-identity's attrs 4 / 5 / 9");
	/*@ the traffic management option: what the OLT reads (attribute 4) is the configured one; the option the module RUNS stays
	 * the template's (OMCID-FIX(tm mode own), W1164) */
	set_be16(c, 0x1000);
	xfer(&ctx, &mib, 0x50, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x1000 && r.content[3] == (u8)id.tm,
	       "ident: a Get of ONU-G attr 4 answers the configured traffic management option");
	expect(g->data[26] == (u8)id.tm && omcid_traffic_management_opt(&ctx) == tm_stored &&
	       omcid_onu_g_traff_mgmt_latched() == tm_stored,
	       "ident: ONU-G attr 4 holds the configured option; the module runs the template's (omcid's QoS handling reads it)");
	omcid_me_data_read(&ctx, &mib, g, data);
	expect(data[26] == (u8)id.tm, "ident: the pipe's whole-ME read presents it too");
	id.tm = -1;
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	xfer(&ctx, &mib, 0x51, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && r.content[3] == tm_stored && omcid_traffic_management_opt(&ctx) == tm_stored,
	       "ident: tm -1 -> the template's option (a MIB build: the re-registration a tm_option change makes)");
	/* refused / absent -> the EEPROM, as stock2 */
	id.vendor_src = OMCID_ID_REFUSED;
	id.equip_src = OMCID_ID_EEPROM;
	mib_init(&mib);
	g = mib_me_find(&mib, 256, 0);
	g2 = mib_me_find(&mib, 257, 0);
	expect(!memcmp(g->data, "EEPV", 4) && !memcmp(g2->data, "EEPROM-EQ", 9) && !memcmp(g->data + 32, "ENVLOID", 7),
	       "ident: a refused vendor id, an absent equipment id -> the EEPROM");
	/* the equipment id's ident_pad form wins over the EEPROM */
	id.equip_pad = true;
	memcpy(id.equip, "PAD                 ", 20);
	mib_init(&mib);
	expect(!memcmp(mib_me_find(&mib, 257, 0)->data, "PAD                 ", 20), "ident: equipment-id-space's bytes");
	omcid_ident_set(NULL);
	eq_done();
}
OMCID_UTEST(t_eq_ident);
