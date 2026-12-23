/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_equip.c — the ONU / equipment handler group of OUR omcid (TASKS #375).
 *
 * Classes registered here: Cardholder(5), Circuit pack(6), OLT-G(131), ONU power shedding(133), ANI-G(263), ONU dynamic
 * power management control(336). ONU-G(256) and ONU2-G(257) keep their me_class tables in omcid_me_base.c and wire the
 * omcid_onu_g_* / omcid_onu2_g_* hooks defined here.
 *
 * D6 — every hook re-derived from stock2's shipped omcid (md5 5a40144b). Each class's record (the model JSON's `record`;
 * layout: attribute k at record+8+(k-1)*0x58 {offset, size@4, prop@8, omcc@0xc, get@0x10, format@0x14, lower u64@0x18,
 * upper u64@0x20, bitfield@0x28, code points@0x2c, n@0x30, name@0x34}; actions[30]@0x588; init@0x600 shutdown@0x604
 * validate@0x608 update@0x60c — calibrated on ME 46 record 0x462400 against group 2's decode) gives the hooks:
 *   class  record    init      shutdown  validate  update    get hooks                     actions
 *   5      0x454340  0x42ade0g 0x42ae68g 0x42a980g 0x4115bc  —                             Set Get
 *   6      0x454a28  0x41185c  0x42ae68g 0x42a980g 0x411788  3:0x4116b4                    Set Get Reboot(25 0x42a090)
 *   131    0x469678  0x41f618  —         —         0x41f6f0  —                             Set Get
 *   133    0x46b5e0  0x42ade0g 0x42ae68g 0x42a980g 0x42ab70g —                             Set Get
 *   256    0x46ac78  0x4207f8  0x4207ba  0x420754  0x4206a4  3:0x420444 13:0x42040c       Set Get Test(18 0x4209d4)
 *                                                                                        SyncTime(24 0x420924) Reboot(25)
 *   257    0x46c518  0x421850  0x4216e0  0x42a980g 0x4216b0  2:0x421748 10:0x421920       Set Get
 *   263    0x4534c8  0x410bc8  0x4106f4  0x410b5c  0x410690  1:0x410874 10:0x41081c        Set Get Test(18 0x410c94)
 *                                                  13:0x4107d0 14:0x410778
 *   336    0x47b8d8  0x427054  0x42ae68g 0x42a980g 0x4270f4  —                             Set Get
 *   336 at OMCC 0xA4 / 0xB4: MaxLinear omcid 8.19.3's 12-attribute record 0xf9440 instead (TASKS #629, me_dyn_pwr_a4 below).
 *   (g = the generic handler: 0x42ade0 init = copy template, 0x42ae68 shutdown = nothing, 0x42ab70 update = PM threshold
 *    work only for PM classes (class flags & 0x18, 0x40fe60) — none here, so a no-op; 0x42a980 = default validate below.)
 * ⇒ ME 133 has NO behaviour beyond the MIB store in 7.5.1: CORRECTED vs 4.5.0, whose omci_onu_power_shedding.c ran a
 *   shedding timer walking the PPTP UNIs. ⇒ ME 5's update is a debug print only.
 *
 * The default validate (stock2 0x42a980, decoded): for every defined attribute, skipping a READ-ONLY attribute that has a
 * get hook and every PTR/TBL/STR: UINT/SINT -> the record's [lower, upper] (UNSIGNED compare, sizes 1/2/4/8), ENUM -> the
 * code-point list, BF -> no bit outside the mask; a failing attribute sets its bit in *exec_mask. The limits below are
 * transcribed from the records (DATA). dp_set rejects a Set only for a failing REQUESTED attribute (group 1's rule).
 *
 * Update hooks see the Set's attribute mask (stock2 passes it as the 4th argument; several hooks branch on it): our
 * me_update_fn has no mask argument, so the group's Set wrapper stores it in g_set_mask around dp_set (0xffff otherwise —
 * stock2's me_init path passes ~inv_attr_mask, i.e. every attribute).
 *
 * NOT registered here: the self-description MEs 287 OMCI / 288 Managed entity / 289 Attribute — omcid_me_selfdesc.c owns
 * them (the dispatcher's transient instances, the table Get / Get-next, the record data the model lacks generated into
 * omcid_selfdesc_tbl.c by gen_selfdesc.py). The 287 table CONTENTS are built and tested here (omcid_selfdesc_*).
 */
#include "omcid_equip.h"
#include "omcid_alarm.h"   /* omcid_arc_interval_set (stock2 arc_interval_set 0x4291b4) */
#include "omcid_pm.h"   /* omcid_pm_sync_reset */
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_qos.h"     /* omcid_omcc_isset(ctx): the OMCC bit the MIB's valid mask reads (ONU-G attr 13's getter) */
#include "omcid_oltreq.h"  /* omcid_oltreq_log: the ME 336 capability bound's syslog line */
#include "omcid_config.h"  /* the identity omcid applies */ /*@ TASKS #621 */
#include "omcid_persona.h" /* the persona's ME type list and circuit-pack vendor */ /*@ TASKS #687 */
#include "omcid_olt.h"     /* the OLT-G row, the kept OLT */ /*@ W1344 */
#include "omcid_present.h" /* a test result names the shown id (omcid_present_rsp_out) */ /*@ W1440 part HV */
#include "../config_onu/co_pure.h"   /* co_omcc_known: the ONE list of OMCC versions */ /*@ TASKS #666 */
#include "base/base.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>

/* =============================================================================== group state (stock2 ctx fields) */
static u8  g_omcc_version = OMCID_OMCC_DEFAULT;
static u32 g_omcc_bit = 0x80u;          /* 0xA0 -> 1 << 7 */
/*@ ctx+2028: the traffic management option the module RUNS (its QoS handling: omcid_traffic_management_opt). stock2's ONU-G update
 * writes it from attribute 4 at every update (0x420724) — attribute 4 is read-only in its record, so that is the template's
 * value forever. OMCID-FIX(tm mode own): ours latches it at the ONU-G init, from the template (omcid_onu_g_init), and no later
 * write moves it: attribute 4 is what the OLT READS (the presented identity, gpon.onu.tm_option / the persona's tm; a value
 * the stock ONT's stack lets the OLT write — the Huawei ONU-G's RW attribute 4, personas.json — is stored and read back), never
 * how the module schedules (W1164) */
static u8  g_traff_mgmt_opt;
static u32 g_reboot_pending;            /* ctx+1876 */
static u16 g_set_mask = 0xffffu;

/*@ stock2 0x408318 (and its omci_api twin 0x4334a4): the one-hot OMCC bit.
 * ⛔ OMCID-FIX(omcc a3 and later): stock2 gives 0xA3/0xA4 and 0xB3/0xB4 bits 10/11 (`(v & 15) + 7`, 0x40834c-0x408354),
 * and NO attribute record carries either bit (every mask is 0x3ff, 0x3fc, 0x300 or 0x200 — the model, gen_model.py from
 * stock2's records). At those versions every attribute is "not supported": the template loader stops at attribute 1 of
 * every line (the MIB is built with empty data — ONU-G without vendor id, T-CONTs without Alloc-IDs), the MIB upload
 * carries no value, every Get answers 9 and every Set is refused — the OLT cannot provision the ONU (the tester report
 * "any OMCC version other than 160 breaks it", 2026-10-17; LuCI even suggested 163 and 176-180). G.988 is cumulative:
 * 0xA3/0xA4 are later editions than 0xA2, so they keep 0xA2's bit (0x200: every attribute stock2 knows, the 0x380 VLAN
 * forward-operation table, the 0x300 SCE IP handling) — likewise 0xB3/0xB4 = 0xB2. The VERSION stored (ONU2-G attribute
 * 2, what the OLT reads) stays the configured one.
 * ⛔ OMCID-FIX(omcc 80 and 81): stock2 gives 0x80 / 0x81 (128 / 129) bits 0x001 / 0x002, which lie outside 0x3fc — and every
 * shipped template with an ONU-G line (35 of 35) sets ONU-G attribute 4 (traffic management option) to 2, which ONU-G's
 * validate (omcid_onu_g_validate, stock2 0x42078a-0x4207a4) refuses outside 0x3fc: the MIB build fails at the ONU-G line
 * (-7) and omcid never starts (stock2 the same: no shipped configuration could run at 128 / 129). Yet the OEM ONT of several
 * operators reports 0x80 (Huawei HG8145V5 and others: 16 of our presets), and an OLT that resets the MIB on any other value
 * (TASKS #666, tester Micallan's Huawei OLT) needs that byte. G.984.4 is cumulative like G.988: 0x80 / 0x81 take the bit of
 * the latest G.984.4 baseline, 0x86's 0x040 (inside 0x3fc, outside 0x300 / 0x380 — the same internal behaviour as 130-134
 * and 150, G.984.4's ME 84 forward-operation table B included; 0xA0's bit 0x080 would switch ME 84 to the G.988 table A
 * under an OLT that reads a G.984.4 version). The VERSION stored (ONU2-G attribute 2) stays the configured 0x80 / 0x81.
 * Every other value maps as stock2 maps it.
 * The mapping is ONE TABLE (W1334 part M28): co_pure.c's OMCC rows (co_omcc_bit) — 0xA3/0xA4/0xB3/0xB4 at 0x200 (the first fix
 * above), 0x80/0x81 at 0x040 (the second), every other version stock2's one-hot bit —, which the library compiler also reads
 * (a table document's OMCC masks evaluated at the version its model presents). */
void omcid_omcc_version_set(u8 v)
{
	v = omcid_omcc_version_of(v);
	g_omcc_version = v;
	g_omcc_bit = co_omcc_bit(v);
}
/* the version the module RUNS when told v — the mapping above with no store (the resolve's THE RUN reads it: a
 * value past 255 is handed over as 0, omcid_omcc_set) */ /*@ W1334 part O6i */
u8 omcid_omcc_version_of(u32 v)
{
	u8 x = v > 0xffu ? 0u : (u8)v;
	return co_omcc_bit(x) ? x : 0x82u;   /* (default arm 0x408358: version 0x82, bit 4) */
}
bool omcid_omcc_known(u32 v)
{
	return co_omcc_known(v);   /* the ONE list (src/config_onu/co_pure.c): config_onu's coherence check reads it too */ /*@ #666 */
}
u8   omcid_omcc_version(void) { return g_omcc_version; }
u8   omcid_omcc_presented_of(int cell, u8 run) { return cell >= 0 ? (u8)cell : run; }
u8   omcid_omcc_presented(void)
{
	const struct omcid_ident *id = omcid_ident_get();
	return omcid_omcc_presented_of(id ? id->omcc : -1, g_omcc_version);
}
/*@ TASKS #629: 8.19.3's omci_supports(ctx, 0x800) (@0x1df68, `(ctx+0x284 & mask) != 0`; the ME 336 selector 0x76240 and
 * the capability bound 0x7628c pass 0x800) — bit 11 is (v & 15) + 7 for exactly 0xA4 and 0xB4 in both its mapping and
 * stock2's (0x40834c). Ours keeps the ctx bit at 0x200 for them (OMCID-FIX(omcc a3 and later)), so the version is asked. */
bool omcid_omcc_is_a4(u8 v) { return v == 0xA4u || v == 0xB4u; }
bool omcid_omcc_a4(void) { return omcid_omcc_is_a4(g_omcc_version); }
u32  omcid_omcc_bit(void) { return g_omcc_bit; }
bool omcid_omcc_supports(u32 mask) { return (g_omcc_bit & mask) != 0; }
u8   omcid_onu_g_traff_mgmt_latched(void) { return g_traff_mgmt_opt; }

void omcid_equip_state_reset(void)
{
	omcid_equip_api_reset();
	g_traff_mgmt_opt = 0;
	g_reboot_pending = 0;
	g_set_mask = 0xffffu;
}

void omcid_equip_config_reset(void)
{
	omcid_equip_hooks_set(NULL);
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
	omcid_onu_g_logical_set(OMCID_ONUG_LOGICAL_DEFAULT);
	omcid_power_saving_set(false);
}

/* =============================================================================== shared helpers */

/* the default validate's per-attribute rule (DATA: the record limits) */
enum { LIM_RANGE = 1, LIM_ENUM, LIM_BF };
struct lim {
	u8  attr;
	u8  kind;
	u32 lo, hi;          /* LIM_RANGE; LIM_BF: hi = the bit mask */
	const u16 *cp;       /* LIM_ENUM */
	u8  ncp;
};

static u32 rd_be(const u8 *p, u8 size)
{
	u32 v = 0;
	for (u8 i = 0; i < size && i < 4; i++)
		v = v << 8 | p[i];
	return v;
}

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void lim_check(const struct me_class *cls, const struct lim *l, u32 n, const u8 *data, u16 *exec)
{
	for (u32 i = 0; i < n; i++) {
		const struct me_attr *at = attr_of(cls, l[i].attr);
		u32 v;
		bool bad = false;
		if (!at || at->size > 4)
			continue;   /* 8-byte attributes here all have the full [0, 2^64-1] range */
		v = rd_be(data + at->offset, at->size);
		if (l[i].kind == LIM_RANGE)
			bad = v < l[i].lo || v > l[i].hi;
		else if (l[i].kind == LIM_BF)
			bad = (v & ~l[i].hi) != 0;
		else {
			bad = true;
			for (u8 k = 0; k < l[i].ncp; k++)
				if (l[i].cp[k] == v)
					bad = false;
		}
		if (bad)
			*exec |= (u16)(0x8000u >> (l[i].attr - 1));
	}
}

/* the Set wrapper: hand the attribute mask to the update hook (see the file header) */
static enum omci_result equip_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	g_set_mask = req->content_len >= 2 ? get_be16(req->content) : 0;
	r = dp_set(ctx, mib, me, req, rsp);
	g_set_mask = 0xffffu;
	return r;
}

/*@ Get with the volatile attributes read fresh into a COPY (stock2 never stores a getter's value). A getter failing ->
 * result PROC_ERR, the mask echoed, no values (INFERENCE: stock2's generic Get 0x42a44c error path not decoded byte for
 * byte). EVERY getter runs, once per requested attribute (DATA: get_handle_helper 0x429aec -> 0x40acc0 -> me_data_read
 * 0x40ab28 per attribute; framework merge 2026-10-14 — this ran only the requested attributes' getters, once).
 * ONU-G only: the logical ONU ID / password of a Get below OMCC 0xA1 are read from the env HERE (onu_g_logical_get, ours —
 * OMCID-FIX(onu-g logical at any omcc)); an env read that FAILS answers that attribute 9 (generic_get_failed). */
static u16 onu_g_logical_get(u8 *data, u16 mask);
static enum omci_result equip_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = get_be16(req->content);
	tmp = *me;
	for (u32 i = omcid_get_read_count(me, mask, req->extended); i > 0; i--)
		if (omcid_equip_volatile_read(ctx, me, tmp.data, 0xFFFFu, false) != OMCI_MR_OK) {
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
			omci_rsp_put_be16(rsp, mask);
			return OMCI_MR_PROC_ERR;
		}
	if (me->class_id == 256)
		failed = onu_g_logical_get(tmp.data, mask);
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

/* a stock2 handler-local result written at content[0] (baseline rsp[8] / extended rsp[10] + length 1) */
static void put_result(struct omci_rsp *rsp, u8 result) { omci_rsp_put_u8(rsp, result); }

/*@ =============================================================================== the UNI admin walk (ONU-G / circuit pack)
 * stock2 ONU-G walker 0x4204e8 / circuit-pack walker 0x411600 (mib_walk_by_class 0x40c5b8, shared = {u8 admin}):
 *   admin == 1 (lock)   -> 0x43f1a8(api, uni_me_id) (the PPTP group's lock); nonzero -> -13, which ends the walk
 *                          (INFERENCE: mib_walk_by_class stops at the first nonzero walker result — not decoded here).
 *                          The circuit-pack walker locks only class 98, 329 or 11 instances (0x41160c-0x41161c).
 *   admin != 1 (unlock) -> me_refresh 0x40b6a0: the UNI's own update re-run with its full mask (the framework's
 *                          omcid_me_refresh — it reaches a UNI class's ctx-carrying update, merge 2026-10-14). */
static enum omci_result uni_walk(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u8 admin, bool cp_filter)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	for (struct me *u = mib_me_next(mib, class_id, NULL); u; u = mib_me_next(mib, class_id, u)) {
		if (admin == 1) {
			if (cp_filter && u->class_id != 98 && u->class_id != 329 && u->class_id != 11)
				continue;
			if (h->uni_lock && h->uni_lock(ctx, u->instance) != 0)
				return OMCI_MR_PROC_ERR;
		} else {
			enum omci_result r = omcid_me_refresh(ctx, mib, u);
			if (r != OMCI_MR_OK)
				return r;
		}
	}
	return OMCI_MR_OK;
}

/* =============================================================================== volatile attributes */
enum omci_result omcid_equip_volatile_read(struct omci_ctx *ctx, const struct me *me, u8 *data, u16 mask, bool upload)
{
	u16 v;
	switch (me->class_id) {
	case 256:   /* ONU-G */
		if ((mask & 0x2000u) && omci_api_onu_g_serial_number_get(ctx, me->instance, data + 18) != 0)
			return OMCI_MR_PROC_ERR;               /* 0x420444: -13 */
		/*@ 0x42040c: Ext TC options always 0x0003 — run only where the OMCC version has the attribute (mask 0x200, 0xA2):
		 * DATA (omcid_exec_diff --hand-file hand_onug_logical.txt, 2026-10-17): at -o 160 stock2's Get of attr 13
		 * answers 1 with ZERO value bytes, ours put 0x0003 into the error reply's value area until this test */
		if ((mask & 0x0008u) && omcid_omcc_isset(ctx, 0x200u))
			set_be16(data + 69, 3);
		break;
	case 257:   /* ONU2-G */
		/*@ 0x421748: ctx+4412 — TASKS #687 (W1064): a persona PRESENTS its OEM's OMCC version; omcid runs the -o one (its
		 * attribute sets, its ME 84 operation table: stock2's table for 0x86 programs a positive VID filter ONE way where 0xA0's
		 * programs both). W1462 AO4: the one statement of what is presented */
		if (mask & 0x4000u)
			data[20] = omcid_omcc_presented();
		if (mask & 0x0040u) {
			/*@ 0x421920: gettimeofday() minus ctx's start, in 10 ms: (sec - s0) * 100 + (usec - u0) / 10000, with sec-1
			 * on a usec borrow — while the negative usec difference is still added (signed div) — so stock2 reads
			 * 1 s SHORT whenever usec < u0, and jumps with every wall-clock step (NTP / settimeofday).
			 * ⛔ OMCID-FIX(sysuptime): ours is (monotonic now - start) / 10 ms, no borrow error, no clock steps. */
			u64 us = 0;
			u32 cs = omcid_equip_uptime_us(&us) ? (u32)(us / 10000u) : 0u;
			set_be32(data + 31, cs);
		}
		break;
	case 263:   /* ANI-G */
		if (mask & 0x8000u) {
			u8 sr;
			if (omci_api_ani_g_sr_indication_get(ctx, me->instance, &sr) != 0)
				return OMCI_MR_PROC_ERR;
			data[0] = sr;                          /* 0x410874 */
		}
		if (mask & 0x0040u) {                      /* 0x41081c: upload -> 0 without a driver read (unless upload_levels) */
			v = 0;
			if ((!upload || omcid_equip_upload_levels()) &&
			    omci_api_ani_g_optical_signal_level_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 11, v);
		}
		if (mask & 0x0008u) {                      /* 0x4107d0 */
			v = 0;
			if (omci_api_ani_g_response_time_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 15, v);
		}
		if (mask & 0x0004u) {                      /* 0x410778: upload -> 0 (unless upload_levels) */
			v = 0;
			if ((!upload || omcid_equip_upload_levels()) &&
			    omci_api_ani_g_tx_optical_level_get(ctx, me->instance, &v) != 0)
				return OMCI_MR_PROC_ERR;
			set_be16(data + 17, v);
		}
		break;
	case 6:     /*@ Circuit pack: 0x4116b4 = the GTC serial number, as ONU-G's — W1446 IDR: unless the card-identity derivation lays
		     * 6.3 from another source (its `serial` IS this read) */
		if ((mask & 0x2000u) && omcid_ident_get() && (omcid_ident_get()->card_laid & (1u << gk_ucell_kind_of(6, 3)))) {
			memcpy(data + 2, omcid_ident_get()->card_val[gk_ucell_kind_of(6, 3)], 8);
			break;
		}
		if ((mask & 0x2000u) && omci_api_onu_g_serial_number_get(ctx, me->instance, data + 2) != 0)
			return OMCI_MR_PROC_ERR;
		break;
	default:
		break;
	}
	return OMCI_MR_OK;
}

/* =============================================================================== the EEPROM-sourced vendor / equipment id
 * stock2 ONU-G init 0x420884 / circuit-pack init 0x4118b2: 0x406aac(1, 532, vendor, 4); nonzero -> the 4 bytes zeroed;
 * then vendor[0] == 0 -> the default "SPGA" (0x4549f8). ONU2-G init 0x4218aa: (1, 512, equipment id, 20); nonzero -> 20
 * zero bytes; equipment[0] == 0 -> "SPGMAC\0" (7 B, 0x46c4d4) + 13 zero bytes.
 * ⚠ NO HOOK (no EEPROM device in this build — the unit test) keeps the template value; stock2 always has the device. */
static void eeprom_id(u8 *dst, u16 offset, u16 len, const char *dflt, u16 dlen)
{
	if (!omcid_equip_hooks_get()->sfp_ioctl)
		return;
	if (omci_api_sfp_eeprom_get(1, offset, dst, len) != 0)
		memset(dst, 0, len);
	if (dst[0] == 0) {
		memcpy(dst, dflt, dlen);
		memset(dst + dlen, 0, (u32)(len - dlen));
	}
}

/*@ TASKS #621 (omcid_config.h "the identity"): the vendor id / equipment id an init writes — the configured bytes when the
 * configuration names writable ones (equipment id: also its ident_pad 'space' form), else stock2's EEPROM read above.
 * OMCID-FIX(identity from uci): stock2 reads both from the EEPROM only (config_onu wrote the EEPROM for it until r657) */
static void ident_vendor(u8 *dst)
{
	const struct omcid_ident *id = omcid_ident_get();
	if (id && id->vendor_src == OMCID_ID_CONFIG)
		memcpy(dst, id->vendor, 4);
	else
		eeprom_id(dst, 532, 4, "SPGA", 4);
}

static void ident_equip(u8 *dst)
{
	const struct omcid_ident *id = omcid_ident_get();
	if (id && (id->equip_src == OMCID_ID_CONFIG || id->equip_pad))
		memcpy(dst, id->equip, 20);
	else
		eeprom_id(dst, 512, 20, "SPGMAC", 7);
}

bool omcid_equip_id_now(u32 which, u8 *out)
{
	const struct omcid_ident *id = omcid_ident_get();
	bool cfg = id && (which == 0 ? id->vendor_src == OMCID_ID_CONFIG : (id->equip_src == OMCID_ID_CONFIG || id->equip_pad));
	if (!cfg && !omcid_equip_hooks_get()->sfp_ioctl)
		return false;
	if (which == 0)
		ident_vendor(out);
	else
		ident_equip(out);
	return true;
}

/*@ the U-Boot env reads (stock2 0x40a4ac omci_loid / 0x40a504 omci_lpwd): r == 0 -> strncpy(dst, value, n); r ==
 * OMCID_ENV_ABSENT -> keep; other r -> stock2's ONU-G init FAILS (ONU-G not created). Ours cannot fail an init: kept.
 * ⛔ OMCID-FIX(loid from uci): stock2 reads the pair from the env only, which config_onu + `sfp_i2c -g` fill — and empty
 * whenever a PLOAM password is configured too. Ours takes the configured text first (DECISIONS D37, omcid_config.h "the
 * identity" omci_loid / omci_lpwd); an absent option reads the env as stock2. */
static int env_strncpy(const char *name, u8 *dst, u32 n)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	char buf[256];
	int r;
	u32 i;
	memset(buf, 0, sizeof buf);
	if (omcid_ident_cred_read(name, buf, sizeof buf)) {
		r = 0;
	} else {
		if (!h->env_get)
			return OMCID_ENV_ABSENT;
		r = h->env_get(h->user, name, buf, sizeof buf);
	}
	if (r != 0)
		return r;
	buf[sizeof buf - 1] = 0;
	for (i = 0; i < n && buf[i]; i++)
		dst[i] = (u8)buf[i];
	for (; i < n; i++)
		dst[i] = 0;
	return 0;
}

/* =============================================================================== ONU-G (256) */
/*@ stock2 me_init 0x4207f8 (after the template copy, which omcid_me_base.c's init stands in for): vendor id from the EEPROM;
 * if OMCC supports 0x300 (0xA1/0xA2): logical ONU ID (attr 10, @32, 24 B) <- env omci_loid, logical password (attr 11,
 * @56, 12 B) <- env omci_lpwd (0x40a55c checks both first). The 52-B internal_data is the self-test thread control.
 * Ours: the configured pair first (env_strncpy, OMCID-FIX(loid from uci), DECISIONS D37). */
void omcid_onu_g_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	ident_vendor(me->data + 0);
	/*@ the traffic management option the module runs: the template's (OMCID-FIX(tm mode own), g_traff_mgmt_opt above); attribute 4
	 * then holds what the OLT reads — TASKS #621: gpon.onu.tm_option (or the persona's tm) when set.
	 * OMCID-FIX(identity from uci): stock2 presents the template's value */
	g_traff_mgmt_opt = me->data[26];
	if (id && id->tm >= 0)
		me->data[26] = (u8)id->tm;
	/*@ W1444 TM: the model's value for the mode in force (cell 256.4's `modes`: the Huawei firmwares force 0 under a third-party
	 * OLT) — what the OLT reads in that mode, never what the module runs (the latch above); the owner's own value wins */
	if (!(id && id->tm_owner) && omcid_persona_tm_presented() >= 0)
		me->data[26] = (u8)omcid_persona_tm_presented();
	if (id && id->version_set)                 /* the configured version (the transform stage's bytes) */ /*@ TASKS #621 */
		memcpy(me->data + 4, id->version, 14);
	if (omcid_omcc_supports(0x300u)) {
		(void)env_strncpy("omci_loid", me->data + 32, 24);
		(void)env_strncpy("omci_lpwd", me->data + 56, 12);
	}
}

/*@ ⛔ OMCID-FIX(onu-g logical at any omcc): stock2 gates ONU-G attributes 10 Logical ONU ID, 11 Logical password and 12
 * Credentials status to OMCC 0xA1/0xA2 (record 0x46ac78: OMCC mask 0x300; attribute 13 Extended TC-layer options 0x200) —
 * below that (our default -o 160 = 0xA0) a Get of any of them answers 1 with every mask 0 and a Set of attribute 12 answers
 * 9 (DATA: omcid_exec_diff --hand-file hand_onug_logical.txt, 2026-10-17; the same table in the live unit's omcid e77b3dc4
 * and Huawei's own MA5671A omcid 846f202e, both run at -o 160). A Huawei-plant OLT Gets attribute 10, then 11, right after
 * ranging and then falls back to the CTC LOID ME 65530 (tester logs 2026-10-02_r604_tester2_* and 2026-10-15_daniil_run1
 * #10-#17), which stock2 answers from the SAME env pair (omci_loid / omci_lpwd). Ours answers attributes 10-12 at every
 * OMCC version (G.988 9.1.1; Nokia's own G-010S-A omciMgr answers 10-12 from its LOID store, ONTGpon::get_attributes
 * 0x41503c): the Get answers what ME 65530 answers one frame later, read at the Get (the configured pair, else the env — D37; never stored in the
 * ME, never in the MIB upload — the upload keeps stock2's OMCC gate, so no OLT that does not ask sees a changed byte);
 * a Set of attribute 12 is stored (validated against its code points 0..4, as at 0xA2). Attribute 13 keeps stock2's gate.
 * At 0xA1 / 0xA2 nothing changes: stock2's init reads the pair into the ME (above) and uploads it. Off
 * (omcid_onu_g_logical_set(false)) = stock2's answers at every version. */
static bool g_onug_logical = OMCID_ONUG_LOGICAL_DEFAULT;
void omcid_onu_g_logical_set(bool on) { g_onug_logical = on; }
bool omcid_onu_g_logical_any_omcc(void) { return g_onug_logical; }

/* the Get-time read (equip_get): below OMCC 0xA1 only (at 0xA1/0xA2 the init above holds the pair, as stock2's), the
 * requested ones of attributes 10 / 11 into the Get's COPY. The env read's own rules (env_strncpy): absent -> the ME's
 * value (the template's, zeros); another error -> that attribute's bit returned (the Get answers it 9). */
static u16 onu_g_logical_get(u8 *data, u16 mask)
{
	static const struct { u16 bit; u8 off, len; const char *name; } A[2] = {
		{ 0x0040u, 32, 24, "omci_loid" }, { 0x0020u, 56, 12, "omci_lpwd" } };
	u16 failed = 0;
	if (!g_onug_logical || omcid_omcc_supports(0x300u))
		return 0;
	for (u32 i = 0; i < 2; i++)
		if (mask & A[i].bit) {
			int r = env_strncpy(A[i].name, data + A[i].off, A[i].len);
			if (r != 0 && r != OMCID_ENV_ABSENT)
				failed |= A[i].bit;
		}
	return failed;
}

void omcid_onu_g_logical_readout(const struct me *me, u8 *data)
{
	if (me && me->class_id == 256)
		(void)onu_g_logical_get(data, 0x0060u);   /* a failed read leaves the ME's bytes (the OLT's Get answers it 9) */
}

static const u16 cp_onu_g_tm[] = { 0, 1, 2 };           /* 0x46b2f0 */
static const u16 cp_onu_g_cred[] = { 0, 1, 2, 3, 4 };   /* 0x46b2e4 */
static const struct lim lim_onu_g[] = {
	{ 4, LIM_ENUM, 0, 0, cp_onu_g_tm, 3 },
	{ 5, LIM_RANGE, 0, 0, NULL, 0 },
	{ 6, LIM_RANGE, 0, 1, NULL, 0 },
	{ 7, LIM_RANGE, 0, 1, NULL, 0 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_ENUM, 0, 0, cp_onu_g_cred, 5 },
};

/* stock2 0x420754: the default validate, then traffic management option (attr 4, @26) >= 2 is invalid unless the OMCC
 * version is in 0x3fc (0x42078a-0x4207a4: G.984.4's original OMCC knew only 0/1). */
enum omci_result omcid_onu_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	lim_check(me->cls, lim_onu_g, ARRAY_LEN(lim_onu_g), data, exec_mask);
	if (data[26] >= 2 && !omcid_omcc_supports(0x3fcu))
		*exec_mask |= 0x1000u;
	return OMCI_MR_OK;
}

/*@ stock2 me_update 0x4206a4: attr 7 (admin, mask 0x0200) in the Set -> the ME's lock flag (me+56 bit 16, 0x4206d2: nothing of
 * ours reads it, not kept — W1433 AU6), then the PPTP Ethernet UNI walk
 * (class 11) with the new admin state; a walk error returns it (no omci_api call). Then omci_api_onu_g_update(battery
 * @28, traffic mgmt @26) (0x420716; it never fails), and ctx+2028 = traffic mgmt (0x420724). Ours hands the api the option
 * the module runs and leaves it as the init latched it (OMCID-FIX(tm mode own)): an OLT write of attribute 4 is stored only */
enum omci_result omcid_onu_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (g_set_mask & 0x0200u) {
		u8 admin = me->data[29];
		enum omci_result r;
		if (omcid_me_hold(mib, me, admin == 1 ? 0x0200u : 0) & 0x0200u)
			admin = 0;   /* the template's lock: stored, not driven */
		r = uni_walk(ctx, mib, 11, admin, false);
		if (r != OMCI_MR_OK)
			return r;
	}
	if (omci_api_onu_g_update(ctx, me->instance, me->data[28], g_traff_mgmt_opt) != 0)
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

enum omci_result omcid_onu_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_set(ctx, mib, me, req, rsp);
}

enum omci_result omcid_onu_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}

/*@ the Test action shared by ONU-G (0x4209d4) and ANI-G (0x410c94): content[0] (baseline msg[8] / extended msg[10]) == 7
 * -> (re)start the result thread with (tci << 8 | dev_id) and answer result 0; any other test -> result 3 (PARAM_ERR),
 * handler -1. The thread sleeps 1 s, then sends the Test result (MT 27) — our test_defer hook. No hook: result 1.
 * OMCID-FIX(test result kept): stock2 keeps ONE result thread per ME and a Test arriving while it still sleeps DELETES it
 * (`lw v0,48(s1)` state 1 -> 0x448790 @0x410cc8-0x410cd0 / @0x420a06-0x420a0e) before starting the new one, so the earlier
 * accepted Test never gets its Test result; ours queues every accepted Test's result (G.988: an accepted Test is answered by
 * a Test result). Only two Tests on one ME within 1 s differ (the harness's fast feed, r604 k240/k242). */
static enum omci_result equip_test(struct me *me, const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	/* the stock ONT's quirk `ani_g_test_any_select` (personas.json; the Huawei stack: its OMCI_ME_AniGTest reads
	 * no content byte — R020 0x69718, V1R006 0x45dd0 — so an ANI-G Test of any select is answered 0 and followed by the self
	 * test's result; a Huawei OLT sends select 0x00 as well as 0x07, odi-oss live-bundle 231) */ /*@ TASKS #735 */
	bool any = me->class_id == 263 && omcid_persona_quirk(OMCID_PQ_ANIG_TEST_ANY);
	if (req->content_len < 1 || (req->content[0] != OMCID_TEST_SELF && !any)) {
		put_result(rsp, (u8)OMCI_MR_PARAM_ERR);
		return OMCI_MR_PARAM_ERR;
	}
	if (!h->test_defer || h->test_defer(h->user, 1000u, me->class_id, me->instance, req->tci, req->dev_id) != 0) {
		put_result(rsp, (u8)OMCI_MR_PROC_ERR);   /* stock2: IFXOS_ThreadInit failing returns its error (no result set) */
		return OMCI_MR_PROC_ERR;
	}
	/*@ OMCID-FIX(test ext len): an accepted Test is answered with result 0 and, extended, content length 1. stock2 writes
	 * NOTHING into the response on this path (0x410cf8-0x410d2c / its ONU-G twin), so the result byte and the extended
	 * length are whatever the response buffer held: 0x0000 (no result byte) in the 2026-10-14 replay of
	 * Test_263_0x8001_ext, 0x2158 (a previous response's residue) in the differential fuzzer's own run — a Test response
	 * without a defined result (G.988 A.3.18: 1 byte, the result). Ours `0001 00`. */
	put_result(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

enum omci_result omcid_onu_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib;
	return equip_test(me, req, rsp);
}

/*@ stock2 sync_time 0x420924: PM interval-end time zeroed (ctx+1932/1936), every PM ME's TCA alarm bitmap cleared
 * (mib_walk 0x4203c0 — the PM group: nothing to walk yet), then omci_api 0x433464 (FIO_ONU_SYNC_TIME_SET {1,0}); result =
 * api failed ? 1 : 0 (0x420982-0x4209aa). The OLT's date/time bytes are NOT used — stock2 sets no clock (CONFIRMED: no
 * settimeofday on this path; the "8311 mod" settimeofday in the 4.5.0-mod source is not stock2's behaviour).
 * ⚠ stock2's file holds "/opt/lantiq/bin/omci_sync_time.sh" (VA 0x452d34; the script itself says "Called by omcid
 * sync_time_action_handle (binary patch)"). DATA (2026-10-14, a scan of the whole file for the word 0x00452d34 + every
 * MIPS32 lui/addiu|ori|lw immediate 0x2d34): its ONLY references are the literal-pool words @0x4209cc (here: the FORMAT of
 * the level-gated error printer when the TCA mib_walk fails, `lw a0,0x4209cc` @0x420964) and
 * @0x40f898 (the same in pm_interval_end @0x40f810, its module's error printer). The printers reach only stdio;
 * nothing passes the string to system / popen, so stock2 NEVER runs the script — it prints its path on a walk failure. Nothing to port (COVERAGE_LEDGER.md §0, side findings); our walk failure prints nothing (UTILITY). */
enum omci_result omcid_onu_g_sync_time(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp)
{
	int rc;
	(void)me; (void)req;
	omcid_pm_sync_reset(ctx, mib);   /* stock2 0x420944-0x420966: PM interval end time 0, every PM ME's TCA bitmap cleared */
	rc = omci_api_sync_time(ctx);
	put_result(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/* stock2 generic reboot 0x42a090 (ONU-G and circuit pack actions[25]): a reboot already pending (ctx+1876 != 0) -> result
 * 6 (DEVICE_BUSY); else pending++ and omci_api 0x432af0(10000) (a thread: sleep 10 s, reboot); result = failed ? 1 : 0.
 * The request's reboot type byte is ignored. Pending is never cleared (the unit reboots). */
enum omci_result omcid_reboot(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	int rc;
	(void)ctx; (void)mib; (void)me; (void)req;
	if (g_reboot_pending) {
		put_result(rsp, (u8)OMCI_MR_DEVICE_BUSY);
		return OMCI_MR_OK;
	}
	g_reboot_pending++;
	rc = h->reboot ? h->reboot(h->user, 10000u) : OMCI_API_ERROR;
	put_result(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/* =============================================================================== ONU2-G (257) */
void omcid_onu2_g_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	ident_equip(me->data + 0);
	/* the cells in force over the text's filler — attribute 2 the OMCC version presented (a Get rewrites it the same
	 * way: below), attribute 3 the vendor product code; none in force = what the MIB holds */ /*@ W1334 §5.5 */
	if (id && id->omcc >= 0)
		me->data[20] = omcid_omcc_presented();
	if (id && id->product >= 0)
		set_be16(me->data + 21, (u16)id->product);
}

/* stock2 0x4216e0: omci_api_onu2_g_destroy (the GEM block override back to 0) */
void omcid_onu2_g_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_onu2_g_destroy(NULL, me->instance);
}

static const u16 cp_one[] = { 1 };    /* 0x46cb80 / 0x46cb7c / 0x46cb78 */
static const struct lim lim_onu2_g[] = {
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 5, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 6, LIM_RANGE, 0, 0xfff, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 8, LIM_ENUM, 0, 0, cp_one, 1 },
	{ 9, LIM_RANGE, 0, 0xfff, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 13, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 14, LIM_RANGE, 0, 0xffff, NULL, 0 },
};

enum omci_result omcid_onu2_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	lim_check(me->cls, lim_onu2_g, ARRAY_LEN(lim_onu2_g), data, exec_mask);
	return OMCI_MR_OK;
}

/*@ stock2 me_update 0x4216b0: omci_api_onu2_g_update(security mode @24, current connectivity mode @37, prio queue scale
 * factor BE16 @40); nonzero -> -13.
 * ⛔ OMCID-FIX(pq scale own): stock2 runs attribute 14 — the template's value, or an OLT's write (RW in its record) — as
 * the driver's GEM block length and the unit of every queue threshold (omci_api_priority_scale_get). Ours hands the scale
 * the MODULE runs, OMCID_PQ_SCALE_OWN (omcid_equip.h), whatever attribute 14 holds: under a model the template is the stock
 * ONT's (its text, or its rows) and its 257 line states the stock ONT's scale (1 in two shipped texts and a row) while the
 * engine's queues are the module's own, written for 48 — run at 1 they were 48 times shallower (W1427 V4). Attribute 14 is
 * what the OLT reads: a Get and the MIB upload answer it, and an OLT's Set is answered by the class's rule (stored where
 * the stack lets the OLT write it) and changes nothing the module runs — ONU-G attribute 4's rule (OMCID-FIX(tm mode own)),
 * the owner's decision of 2026-11-20. Identical to stock2 wherever attribute 14 is 48 and no OLT writes it (every one of
 * the module's own templates) */
enum omci_result omcid_onu2_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_onu2_g_update(ctx, me->instance, me->data[24], me->data[37], OMCID_PQ_SCALE_OWN) ?
	       OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

enum omci_result omcid_onu2_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_set(ctx, mib, me, req, rsp);
}

enum omci_result omcid_onu2_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}

/* =============================================================================== 5 Cardholder */
static const struct me_attr cardholder_attrs[] = {   /* DATA: model class 5 / record 0x454340 */
	{ 1, 1, 0, 1, 0, "Actual plug-in unit type" },
	{ 2, 1, 1, 1, 1, "Expected plug-in unit typ" },
	{ 3, 1, 2, 1, 0, "Expected port count" },
	{ 4, 20, 3, 1, 0, "Expected equipment id" },
	{ 5, 20, 23, 1, 0, "Actual equipment id" },
	{ 6, 1, 43, 1, 0, "Protection profile ptr" },
	{ 7, 1, 44, 1, 1, "Invoke protection switch" },
	{ 8, 1, 45, 1, 1, "ARC" },
	{ 9, 1, 46, 1, 1, "ARC interval" },
};
static const u16 cp_plugin[] = { 0, 22, 23, 24, 47, 48, 49, 237, 238, 239, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };   /* 0x4549b0 + G.988 10G/XG(S)-PON */
static const u16 cp_protsw[] = { 0, 1, 2, 3 };                                                               /* 0x4549a8 */
static const struct lim lim_cardholder[] = {
	{ 1, LIM_ENUM, 0, 0, cp_plugin, ARRAY_LEN(cp_plugin) },
	{ 2, LIM_ENUM, 0, 0, cp_plugin, ARRAY_LEN(cp_plugin) },
	{ 3, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 7, LIM_ENUM, 0, 0, cp_protsw, 4 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
};
static enum omci_result cardholder_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_cardholder, ARRAY_LEN(lim_cardholder), data, exec);
	return OMCI_MR_OK;
}
/*@ update 0x4115bc: two trace calls, return 0 (DATA @0x4115bc-0x4115ea) -> no update hook. Attrs 8/9 (ARC) are only
 * stored: stock2 gives class 5 no ARC context (its record's prop lacks HAS_ARC — the alarm group's class table, omcid_alarm.c)
 * and this update never calls arc_interval_set, so no ARC timer exists for a cardholder in 7.5.1. */
static const struct me_class me_cardholder = {
	.class_id = 5, .name = "Cardholder",
	.attrs = cardholder_attrs, .nattr = (u8)ARRAY_LEN(cardholder_attrs), .data_size = 47,
	.validate = cardholder_validate,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dp_set },
};

/* =============================================================================== 6 Circuit pack */
static const struct me_attr circuit_pack_attrs[] = {   /* DATA: model class 6 / record 0x454a28 */
	{ 1, 1, 0, 1, 0, "Type" },
	{ 2, 1, 1, 1, 0, "Number of ports" },
	{ 3, 8, 2, 1, 0, "Serial number" },
	{ 4, 14, 10, 1, 0, "Version" },
	{ 5, 4, 24, 1, 0, "Vendor id" },
	{ 6, 1, 28, 1, 1, "Administrative state" },
	{ 7, 1, 29, 1, 0, "Operational state" },
	{ 8, 1, 30, 1, 1, "Bridged or IP ind" },
	{ 9, 20, 31, 1, 0, "Equipment id" },
	{ 10, 1, 51, 1, 1, "Card configuration" },
	{ 11, 1, 52, 1, 0, "Total T-CONT buffer num" },
	{ 12, 1, 53, 1, 0, "Total priority queue num" },
	{ 13, 1, 54, 1, 0, "Total traffic sched num" },
	{ 14, 4, 55, 1, 1, "Power shed override" },
};
static const u16 cp_cp_type[] = { 22, 23, 24, 47, 48, 49, 237, 238, 239, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };   /* 0x455098 + G.988 10G/XG(S)-PON */
static const u16 cp_cp_bip[] = { 0, 1, 2 };                                                               /* 0x455090 */
static const struct lim lim_circuit_pack[] = {
	{ 1, LIM_ENUM, 0, 0, cp_cp_type, ARRAY_LEN(cp_cp_type) },
	{ 2, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 6, LIM_RANGE, 0, 1, NULL, 0 },
	{ 7, LIM_RANGE, 0, 2, NULL, 0 },
	{ 8, LIM_ENUM, 0, 0, cp_cp_bip, 3 },
	{ 10, LIM_RANGE, 0, 2, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 13, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 14, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
};
static enum omci_result circuit_pack_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_circuit_pack, ARRAY_LEN(lim_circuit_pack), data, exec);
	return OMCI_MR_OK;
}
/* init 0x41185c: the vendor id (attr 5, @24) from the EEPROM, as ONU-G's */
static void circuit_pack_init(struct mib *mib, struct me *me)
{
	const struct omcid_ident *id = omcid_ident_get();
	(void)mib;
	if (!omcid_persona_quirk(OMCID_PQ_CP_VENDOR_FROM_MIB))   /* the persona's OEM keeps the template's */ /*@ TASKS #687 */
		ident_vendor(me->data + 24);
	/*@ TASKS #621: cp_hw_ver_sync — 7b.3's version (attr 4 @10), then 'all' = the rule me6-identity over attrs 4 / 5 / 9.
	 * TASKS #748 (W1171): the G-010G-R's circuit packs carry the ONU-G version (MecMgr @0x43abe8-0x43ac20) — its library
	 * entry states cp_hw_ver_sync "1" (W1189 R3: the owner's option, else the base's), the same rule */
	(void)omcid_card_lay(id, 6, me->cls, me->data);   /*@ W1446 IDR: THE CARD-IDENTITY DERIVATION (its presets: the rules above) */
}
/* update 0x411788: attr 6 (admin, mask 0x0400) in the Set -> (stock2: the lock flag, 0x4117ba — not kept, nothing reads it)
 * then by Type (@0): 22/23/47 -> walk class 11,
 * 48 -> walk class 329 (VEIP), any other type -> no walk (0x4117d2-0x4117ea). Walk error -> returned. */
static enum omci_result circuit_pack_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 admin, type;
	u16 cls;
	if (!(g_set_mask & 0x0400u))
		return OMCI_MR_OK;
	admin = me->data[28];
	if (omcid_me_hold(mib, me, admin == 1 ? 0x0400u : 0) & 0x0400u)
		admin = 0;   /* the template's lock: stored, not driven */
	type = me->data[0];
	if (type == 22 || type == 23 || type == 47)
		cls = 11;
	else if (type == 48)
		cls = 329;
	else
		return OMCI_MR_OK;
	return uni_walk(ctx, mib, cls, admin, true);
}
static enum omci_result circuit_pack_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}
/* the template path: stock2 0x41185c patches the template image's vendor id (@24) from the EEPROM, then writes it */
static enum omci_result circuit_pack_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, circuit_pack_init);
}
static const struct me_class me_circuit_pack = {
	.class_id = 6, .name = "Circuit pack",
	.attrs = circuit_pack_attrs, .nattr = (u8)ARRAY_LEN(circuit_pack_attrs), .data_size = 59,
	.init = circuit_pack_init, .validate = circuit_pack_validate, .update = circuit_pack_update,
	.init_ex = circuit_pack_init_ex,
	.actions = { [OMCI_ACT_GET] = circuit_pack_get, [OMCI_ACT_SET] = equip_set, [OMCI_ACT_REBOOT] = omcid_reboot },
};

/* =============================================================================== 131 OLT-G */
static const struct me_attr olt_g_attrs[] = {   /* DATA: model class 131 / record 0x469678 */
	{ 1, 4, 0, 1, 1, "OLT vendor id" },
	{ 2, 20, 4, 1, 1, "Equipment id" },
	{ 3, 14, 24, 1, 1, "Version" },
	{ 4, 14, 38, 1, 1, "Time of day information" },
};
/* init 0x41f618: the template, or (no template) vendor/equipment/version filled with ' ' (0x41f642-0x41f65c); stock2 leaves
 * ToD as stack bytes in that case — ours 0 (we always take this arm: our init has no template). */
static void olt_g_init(struct mib *mib, struct me *me)
{
	(void)mib;
	memset(me->data + 0, ' ', 4);
	memset(me->data + 4, ' ', 20);
	memset(me->data + 24, ' ', 14);
}

/*@ 0x41f6a0: fw_getenv olt_type -> absent or different -> fw_setenv olt_type <value>; the result is only logged.
 * OMCID-FIX(olt type not in the env) (TASKS #632 N2.0 (d), DECIDED 2026-10-18): the same read-compare-write, on OUR store
 * (the olt_type_get / olt_type_set hooks: OMCID_OLT_TYPE_PATH) — an OLT session never writes the U-Boot env (mtd1, the
 * partition holding the unit's only goi_config). The value and when it is stored are stock2's (olt_g_update below). */
static int olt_type_store(const char *value)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	char buf[256];
	int r = OMCID_ENV_ABSENT;
	memset(buf, 0, sizeof buf);
	if (h->olt_type_get)
		r = h->olt_type_get(h->user, buf, sizeof buf);
	if (r != 0 && r != OMCID_ENV_ABSENT)
		return r;
	buf[sizeof buf - 1] = 0;
	if (r == 0 && strcmp(buf, value) == 0)
		return 0;
	return h->olt_type_set ? h->olt_type_set(h->user, value) : 0;
}

/*@ update 0x41f6f0:
 *  1 attr 1 in the Set (0x8000) -> cache the OLT vendor id (ctx+2, under the context lock).
 *  2 the cached vendor (strncmp, 4): ALCL -> if Version (@24, 14 B) is not 14 spaces: t = BE16 Version[4..5], t >= 3 ->
 *    0 ("Wrong ALU OLT type(%u), forced to be %u"); olt_type <- "0"/"1"/"2" (table 0x469cd8). Not ALCL and not "    " ->
 *    olt_type <- "0". All-space vendor -> nothing. (The store's result is only printed. stock2's store is the U-Boot env;
 *    ours is OMCID_OLT_TYPE_PATH — olt_type_store above.)
 *  3 OMCC supports 0x3fc -> ToD (attr 4, @38): multiframe = BE32 [0..3], extended seconds = BE16 [4..5], seconds = BE32
 *    [6..9], nanoseconds = BE32 [10..13] -> omci_api_olt_g_update; failure -> -13.
 * W1344 (W1334 step 4): the ctx+2 cache is not kept — its value is the OLT's identity as the engine knows it (W1334 part M23,
 * omcid_olt_named: attribute 1 of the row where the class in force takes the write — the bytes a Set naming attribute 1
 * stored, the init's four spaces until one did —, else the engine's note of the OLT's Set). stock2's cache starts all zero,
 * which its rule writes olt_type "0" for: the init's spaces read as that zero until the OLT names a vendor (the one case the
 * cache told apart: a Set without attribute 1 after one that named four spaces — stock2 writes nothing, ours "0"). Steps 1-2
 * are omcid_equip_olt_type below — the OLT's request a class in force does not take reaches it too (omcid_olt.c); then the
 * OLT's identity goes to its one owner (omcid_olt_set: the kept record of a persona stating modes, and the change of OLT).
 * CORRECTED vs 4.5.0: 4.5.0 has no olt_type env and no OMCC gate on the ToD; its 8311 "context->olt_vendor_id" cache at
 * me_init is not in stock2's init (0x41f618 caches nothing). */
void omcid_equip_olt_type(const struct omcid_olt_id *id, bool vendor_in_write)
{
	static const char *const olt_types[3] = { "0", "1", "2" };
	const u8 *v = vendor_in_write || id->known ? id->vendor : (const u8 *)"\0\0\0\0";   /* stock2's ctx+2 */
	if (strncmp((const char *)v, KB_VENDOR_ALCL, 4) == 0) {
		if (strncmp((const char *)id->version, "              ", 14) != 0) {
			u16 t = get_be16(id->version + 4);
			if (t >= 3)
				t = 0;
			(void)olt_type_store(olt_types[t]);
		}
	} else if (strncmp((const char *)v, "    ", 4) != 0) {
		(void)olt_type_store("0");
	}
}

static enum omci_result olt_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	struct omcid_olt_id id;
	omcid_olt_named(mib, &id, NULL);
	omcid_equip_olt_type(&id, (g_set_mask & 0x8000u) != 0);
	omcid_olt_set(mib);   /* the kept OLT and its mode (nothing without a persona stating modes) */ /*@ W1344 */
	if (omcid_omcc_supports(0x3fcu)) {
		const u8 *t = d + 38;
		if (omci_api_olt_g_update(ctx, me->instance, get_be32(t), get_be16(t + 4), get_be32(t + 6),
					  get_be32(t + 10)) != 0)
			return OMCI_MR_PROC_ERR;
	}
	return OMCI_MR_OK;
}
static const struct me_class me_olt_g = {
	.class_id = 131, .name = "OLT-G",
	.attrs = olt_g_attrs, .nattr = (u8)ARRAY_LEN(olt_g_attrs), .data_size = 52,
	.init = olt_g_init, .update = olt_g_update,     /* record: validate 0 (none) */
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = equip_set },
};

/* =============================================================================== 133 ONU power shedding */
static const struct me_attr power_shedding_attrs[] = {   /* DATA: model class 133 / record 0x46b5e0 */
	{ 1, 2, 0, 1, 1, "Restore power timer reset" },
	{ 2, 2, 2, 1, 1, "Data shedding interval" },
	{ 3, 2, 4, 1, 1, "Voice shedding interval" },
	{ 4, 2, 6, 1, 1, "Video overlay shedding" },
	{ 5, 2, 8, 1, 1, "Video return shedding" },
	{ 6, 2, 10, 1, 1, "DSL shedding interval" },
	{ 7, 2, 12, 1, 1, "ATM shedding interval" },
	{ 8, 2, 14, 1, 1, "CES shedding interval" },
	{ 9, 2, 16, 1, 1, "Frame shedding interval" },
	{ 10, 2, 18, 1, 1, "Sonet shedding interval" },
	{ 11, 2, 20, 1, 0, "Shedding status" },
};
static const struct lim lim_power_shedding[] = {
	{ 1, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 2, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 5, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 6, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 8, LIM_RANGE, 0, 0xffff, NULL, 0 }, { 9, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 10, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 11, LIM_BF, 0, 0xff80u, NULL, 0 },
};
static enum omci_result power_shedding_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_power_shedding, ARRAY_LEN(lim_power_shedding), data, exec);
	return OMCI_MR_OK;
}
static const struct me_class me_power_shedding = {
	.class_id = 133, .name = "ONU power shedding",
	.attrs = power_shedding_attrs, .nattr = (u8)ARRAY_LEN(power_shedding_attrs), .data_size = 22,
	.validate = power_shedding_validate,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dp_set },
};

/* =============================================================================== 263 ANI-G */
static const struct me_attr ani_g_attrs[] = {   /* DATA: model class 263 / record 0x4534c8 */
	{ 1, 1, 0, 1, 0, "SR indication" },
	{ 2, 2, 1, 1, 0, "Total T-CONT number" },
	{ 3, 2, 3, 1, 1, "GEM block length" },
	{ 4, 1, 5, 1, 0, "Piggyback DBA reporting" },
	{ 5, 1, 6, 1, 0, "Whole ONT DBA reporting" },
	{ 6, 1, 7, 1, 1, "SF threshold" },
	{ 7, 1, 8, 1, 1, "SD threshold" },
	{ 8, 1, 9, 1, 1, "ARC" },
	{ 9, 1, 10, 1, 1, "ARC interval" },
	{ 10, 2, 11, 1, 0, "Optical signal level" },
	{ 11, 1, 13, 1, 1, "Lower optical threshold" },
	{ 12, 1, 14, 1, 1, "Upper optical threshold" },
	{ 13, 2, 15, 1, 0, "ONT response time" },
	{ 14, 2, 17, 1, 0, "Transmit optical level" },
	{ 15, 1, 19, 1, 1, "Lower transmit power thr" },
	{ 16, 1, 20, 1, 1, "Upper transmit power thr" },
};
static const u16 cp_piggyback[] = { 0, 1, 2, 3, 4 };   /* 0x453b2c */
static const struct lim lim_ani_g[] = {
	{ 2, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_ENUM, 0, 0, cp_piggyback, 5 },
	{ 5, LIM_RANGE, 0, 0, NULL, 0 },
	{ 6, LIM_RANGE, 3, 8, NULL, 0 },
	{ 7, LIM_RANGE, 4, 10, NULL, 0 },
	{ 8, LIM_RANGE, 0, 1, NULL, 0 },
	{ 9, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 11, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 12, LIM_RANGE, 0, 0xff, NULL, 0 },
	{ 15, LIM_RANGE, 0, 0xff, NULL, 0 },   /* SINT, compared unsigned by stock2 (0x42aa3a sltu) */
	{ 16, LIM_RANGE, 0, 0xff, NULL, 0 },
};
/* validate 0x410b5c: the default validate, then piggyback DBA reporting (attr 4, @5) of 2 or 3 is invalid WHEN the OMCC
 * version is in 0x3fc (0x410b90-0x410bb0; the opposite sense of ONU-G's traffic-option rule — both as decoded). */
static enum omci_result ani_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_ani_g, ARRAY_LEN(lim_ani_g), data, exec);
	if ((u8)(data[5] - 2u) <= 1u && omcid_omcc_supports(0x3fcu))
		*exec |= 0x1000u;
	return OMCI_MR_OK;
}
/*@ update 0x410690: omci_api_ani_g_update(GEM block length BE16 @3, SF @7, SD @8, lower optical @13, upper optical @14,
 * lower tx @19, upper tx @20) — failure -> -13. Then ARC / ARC interval in the mask (`li v1,384; and` @0x4106cc): the ME's
 * ARC := the data's (`sb v0,9(v1)` @0x4106de) and the result is arc_interval_set(ctx, me, &data[10], 1) (@0x4106e4, the
 * alarm group's omcid_arc_interval_set: the ARC timer re-armed for interval minutes when ARC is 1). The mask is the Set's
 * (g_set_mask), every attribute on the template / refresh path. ⚠ ours runs AFTER the commit (the legacy update hook), so
 * me->data already holds both bytes. */
static enum omci_result ani_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	(void)mib;
	if (omci_api_ani_g_update(ctx, me->instance, get_be16(d + 3), d[7], d[8], d[13], d[14], d[19], d[20]) != 0)
		return OMCI_MR_PROC_ERR;
	if (g_set_mask & 0x0180u)
		return omcid_arc_interval_set(ctx, me, d[10]) < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
	return OMCI_MR_OK;
}
static enum omci_result ani_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return equip_get(ctx, mib, me, req, rsp);
}
static enum omci_result ani_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib;
	return equip_test(me, req, rsp);
}
/* init 0x410bc8: template + the 60-B internal data (test thread, ARC context attrs 8/9); shutdown 0x4106f4: ani_g_destroy
 * (debug only, 0x435b30) + thread stop — no driver call: no hooks needed. */
static const struct me_class me_ani_g = {
	.class_id = 263, .name = "ANI-G",
	.attrs = ani_g_attrs, .nattr = (u8)ARRAY_LEN(ani_g_attrs), .data_size = 21,
	.validate = ani_g_validate, .update = ani_g_update,
	.actions = { [OMCI_ACT_GET] = ani_g_get, [OMCI_ACT_SET] = equip_set, [OMCID_MT_TEST] = ani_g_test },
};

/* =============================================================================== 336 ONU dynamic power management control */
static const struct me_attr dyn_pwr_attrs[] = {   /* DATA: model class 336 / record 0x47b8d8 */
	{ 1, 1, 0, 1, 0, "Pwr reduction mngmt cap" },
	{ 2, 1, 1, 1, 1, "Pwr reduction mngmt mode" },
	{ 3, 2, 2, 1, 0, "Itransinit" },
	{ 4, 2, 4, 1, 0, "Itxinit" },
	{ 5, 4, 6, 1, 1, "Max sleep interval" },
	{ 6, 4, 10, 1, 1, "Min aware interval" },
	{ 7, 2, 14, 1, 1, "Min active held interval" },
	{ 8, 8, 16, 1, 1, "Max sleep interval ext" },
};
static const u16 cp_pwr_mode[] = { 0, 1, 2 };   /* 0x47bf38 */
static const struct lim lim_dyn_pwr[] = {
	{ 1, LIM_BF, 0, 0x3, NULL, 0 },
	{ 2, LIM_ENUM, 0, 0, cp_pwr_mode, 3 },
	{ 3, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 4, LIM_RANGE, 0, 0xffff, NULL, 0 },
	{ 5, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
	{ 6, LIM_RANGE, 0, 0xffffffffu, NULL, 0 },
	{ 7, LIM_RANGE, 0, 0xffff, NULL, 0 },
};
static enum omci_result dyn_pwr_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib;
	lim_check(me->cls, lim_dyn_pwr, ARRAY_LEN(lim_dyn_pwr), data, exec);
	return OMCI_MR_OK;
}
/*@ init 0x427054 (stock2, DATA): no template image -> -3; a capability (attribute 1) with a bit outside 0x3 -> -7, the ME not
 * created; else me_data_write of the image. data_1g_8q.ini: "336 0 0x3 0x0 0 0 0 0 0". `init` stands in for the template on
 * a create without one (capability 3 = doze + cyclic sleep); `init_ex` is the template path.
 * OMCID-FIX(dyn pwr cap clamp) — MaxLinear omcid 8.19.3's init (0x77768 @0x778f4-0x7793c, DATA) bounds the capability to
 *   what the OMCC version allows (0x7628c: 7 = + watchful sleep when omci_supports(0x800), i.e. 0xA4 / 0xB4, else 3 — ANDed
 *   with a capability the PON adapter reports, which 7.5.1's driver has none of) and, on a bit outside it, logs "Power
 *   Reduction Management Capability is set as 0x%02X, but selected OMCC version supports only 0x%02X" and MASKS it; stock2
 *   refuses the ME instead (its template-path validate: the record's bit-field mask 0x3 -> -7), so a template with 0x7 (8.19.3's
 *   own templates carry 0x7) leaves the OLT no ME 336 at all. Ours masks and logs, as 8.19.3, at every OMCC version. */
static void dyn_pwr_init(struct mib *mib, struct me *me)
{
	(void)mib;
	me->data[0] = 0x3;
}
/*@ TASKS #736: ME 336 in G.988's later (12-attribute) layout — at OMCC 0xA4 / 0xB4 (8.19.3's selector), or where the model
 * presents it so at any version (W1334 part M4f, omcid_layout_now: its class table's entry names that layout, or — no table
 * stating the class — the behaviour dyn_pwr_later: the FGW6 uploads attributes 9-12 at 0x86, W1062 #485-#487); a model's entry
 * naming the FIRST layout keeps it at 0xA4 / 0xB4 too */
bool omcid_dyn_pwr_later(void) { return omcid_layout_now(336) == 2u; }
static void dyn_pwr_cap_bound(struct mib *mib, struct me *me)
{
	u8 allowed = omcid_dyn_pwr_later() ? 0x7u : 0x3u;
	(void)mib;
	if (me->data[0] & (u8)~allowed) {
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] ME 336: Power Reduction Management Capability is set as 0x%02X, but "
				 "selected OMCC version supports only 0x%02X", me->data[0], allowed);
		me->data[0] &= allowed;
	}
}
static enum omci_result dyn_pwr_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, dyn_pwr_cap_bound);
}
/*@ =========================================================================== power saving: one rule for both layouts
 * gpon.onu.power_saving (omcid_config.c reads it; the daemon hands it here whenever a configuration comes into force, at the
 * start and at every reload: omcid_power_saving_apply, which also tells the driver at once when the value changes - below).
 *   never (the default; also when absent or refused) - whatever the OLT writes to ME 336 is stored and read back as written,
 *     so the OLT sees its own setting, and the driver is handed mode 0 (power saving off): the module stays awake under every
 *     identity, in both layouts. The OLT's intervals go with it as written; under mode 0 the driver's power-saving machine
 *     never leaves its active state, whatever they say.
 *   olt - the OLT's mode is handed to the driver as the vendor's daemons hand it, each layout with its own field map (the
 *     later layout's carries the receiver-off interval too).
 * What ME 336 ADVERTISES (attribute 1, the capability: the model's, bounded by dyn_pwr_cap_bound) is the same under both, and a
 * mode outside it is refused under both (the vendor's test, below): the OLT reads no difference between the two values.
 * OMCID-FIX(power saving never) */
static bool g_ps_olt;   /* false = never */
void omcid_power_saving_set(bool follow_olt) { g_ps_olt = follow_olt; }
bool omcid_power_saving_olt(void) { return g_ps_olt; }

/* true while an OLT's Set of ME 336 runs (dyn_pwr_set): the update says its one line only then - the MIB build's template
 * image goes through the same update and is no Set of the OLT's */
static bool g_dp_in_set;
/* me->flags of an ME 336 whose mode an OLT's Set has stored (a Set that reached the driver): what a switch to `olt` hands on.
 * A new ME (a MIB build or reset) starts without it */
#define DYN_PWR_F_OLT_SET 0x00400000u

/*@ The classic layout's update is stock2's 0x4270f4: mode (@1) with a bit outside the capability (@0) -> -7 (INVALID_ME_ATTR ->
 * ours PARAM_ERR); else omci_api_onu_dyn_pwr_mngmt_ctrl_update(mode, max sleep BE32 @6, 0, min aware BE32 @10, min active held
 * BE16 @14, ext BE32 @16, ext BE32 @20) - failure -> -13. Stock2 issues no GTC power-saving ioctl (SPEC_ioctl_abi §4, D3).
 * The later layout's field map is 8.19.3's (the evidence: the dyn pwr a4 layout fix's note, below).
 * Both vendors hand the OLT's mode on; ours does only under `olt` (DEVIATIONS §G, TASKS #884, the owner 2026-12-07: "I think we
 * make your suggestion the default one and let the user override it (follow the OLT, never sleep)").
 * Until TASKS #884 the later layout handed mode 0 where the MODEL stated that layout (TASKS #736, the user: "store and report the
 * OLT's power mode, never hand a sleep mode to the driver") and the OLT's mode everywhere else; that wish is the default `never`
 * now, for every identity and both layouts, and `olt` is the owner's choice to follow the OLT, under such a model too. */
static enum omci_result dyn_pwr_hand(struct omci_ctx *ctx, struct me *me, bool later)
{
	const u8 *d = me->data;
	u8 mode = g_ps_olt ? d[1] : 0u;   /* power-saving:the rule */
	int rc;
	if ((u8)(~d[0] & d[1]))
		return OMCI_MR_PARAM_ERR;
	if (later)
		rc = omci_api_onu_dyn_pwr_mngmt_ctrl_update(ctx, me->instance, mode, get_be32(d + 6), get_be32(d + 10),
							    get_be32(d + 14), get_be16(d + 18), get_be32(d + 20), get_be32(d + 24));
	else
		rc = omci_api_onu_dyn_pwr_mngmt_ctrl_update(ctx, me->instance, mode, get_be32(d + 6), 0, get_be32(d + 10),
							    get_be16(d + 14), get_be32(d + 16), get_be32(d + 20));
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	if (g_dp_in_set) {
		me->flags |= DYN_PWR_F_OLT_SET;
		if (g_ps_olt)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The OLT set power saving (mode %u): handed to the driver "
					 "(gpon.onu.power_saving is 'olt')", (unsigned)d[1]);
		else
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The OLT set power saving (mode %u): kept and answered, not used "
					 "(gpon.onu.power_saving is 'never')", (unsigned)d[1]);
	}
	return OMCI_MR_OK;
}
static enum omci_result dyn_pwr_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return dyn_pwr_hand(ctx, me, false);
}
static enum omci_result dyn_pwr_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				    struct omci_rsp *rsp)
{
	enum omci_result r;
	g_dp_in_set = true;
	r = dp_set(ctx, mib, me, req, rsp);
	g_dp_in_set = false;
	return r;
}
static const struct me_class me_dyn_pwr = {
	.class_id = 336, .name = "ONU dyn pwr mngmt ctrl",
	.attrs = dyn_pwr_attrs, .nattr = (u8)ARRAY_LEN(dyn_pwr_attrs), .data_size = 24,
	.init = dyn_pwr_init, .init_ex = dyn_pwr_init_ex, .validate = dyn_pwr_validate, .update = dyn_pwr_update,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dyn_pwr_set },
};

/*@ OMCID-FIX(dyn pwr a4 layout) — ME 336 at OMCC 0xA4 / 0xB4 (TASKS #629). Stock2 has ONE record (0x47b8d8, 8 attributes)
 * and, at those versions, no valid attribute at all (OMCID-FIX(omcc a3 and later)). MaxLinear omcid 8.19.3 keeps two and its
 * selector 0x76240 returns the 12-attribute one (record 0xf9440, DATA: omcid819_later.json) when omci_supports(ctx, 0x800):
 * G.988's later layout, with "Maximum receiver-off interval" INSERTED as attribute 6 (so 6-8 renumber to 7-9) and
 * attributes 10-12 (EPON capability extension, EPON setup extension, missing consecutive bursts threshold) appended — the
 * attribute NUMBERS differ, so it is a second class, not extra rows. The MIB registers this one instead (omcid_class_variant,
 * at the MIB build — the OMCC version is set before it, stock2 omci_init 0x408464 < 0x408524) and the model answers with
 * omcid_model_a4[]; validation is 8.19.3's record limits (omcid_validate_tbl.c vd_at_336_a4: bit-field 0x7 for attributes
 * 1 and 2, so mode 4 = watchful sleep passes the validate and then meets the capability test below).
 * The update is 8.19.3's field map at A4 (0x7719c @0x772c4-0x7732c, DATA): mode, max sleep @6, max receiver-off @10,
 * min aware @14, min active held @18, the sleep extension @20 — into stock2's api (0x443400): its 5th argument, which stock2
 * passes as 0, is the struct word @8 = 7.5.1's PSM max_rx_off_interval (DATA: mod_onu.ko psm_cfg_set's help text, the
 * second field after the mode: max_sleep_interval, max_rx_off_interval, min_aware_interval, min_active_held_interval,
 * max_sleep_interval_doze_ext, max_sleep_interval_cyclic_sleep_ext). Attributes 10-12 are stored only: the driver has no
 * field for them (8.19.3 hands EPON setup / the bursts threshold to its PON adapter). */
static const struct me_attr dyn_pwr_a4_attrs[] = {   /* DATA: 8.19.3 record 0xf9440 (omcid819_later.json "a4") */
	{ 1, 1, 0, 1, 0, "Pwr reduction mngmt cap" },
	{ 2, 1, 1, 1, 1, "Pwr reduction mngmt mode" },
	{ 3, 2, 2, 1, 0, "Itransinit" },
	{ 4, 2, 4, 1, 0, "Itxinit" },
	{ 5, 4, 6, 1, 1, "Max sleep interval" },
	{ 6, 4, 10, 1, 1, "Max recv off interval" },
	{ 7, 4, 14, 1, 1, "Min aware interval" },
	{ 8, 2, 18, 1, 1, "Min active held interval" },
	{ 9, 8, 20, 1, 1, "Max sleep interval ext" },
	{ 10, 1, 28, 1, 0, "EPON cap ext" },
	{ 11, 1, 29, 1, 1, "EPON setup ext" },
	{ 12, 4, 30, 1, 1, "Bursts threshold" },
};
static enum omci_result dyn_pwr_a4_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return dyn_pwr_hand(ctx, me, true);
}
static const struct me_class me_dyn_pwr_a4 = {
	.class_id = 336, .name = "ONU dyn pwr mngmt ctrl",
	.attrs = dyn_pwr_a4_attrs, .nattr = (u8)ARRAY_LEN(dyn_pwr_a4_attrs), .data_size = 34,
	.init = dyn_pwr_init, .init_ex = dyn_pwr_init_ex, .update = dyn_pwr_a4_update,
	.actions = { [OMCI_ACT_GET] = omci_generic_get, [OMCI_ACT_SET] = dyn_pwr_set },
};

/* A SWITCH OF THE OPTION APPLIES WHEN IT IS SAVED, not at the OLT's next Set. The daemon calls this whenever a configuration comes
 * into force; it does something only when the value changes:
 *   to never (from olt, or the option removed) - every ME 336 hands the driver mode 0 now, once, with the intervals it holds;
 *   to olt - every ME 336 whose mode an OLT's Set stored hands that mode on now; one the OLT never set hands nothing.
 * The stored ME 336 values are never changed: the OLT still reads back what it wrote. One line per ME told. Each ME goes
 * through its own layout's update (a model's class built on a layout keeps that layout's update); an ME of a class of the
 * model's own, or one a template keeps inactive, is left alone */
void omcid_power_saving_apply(struct omci_ctx *ctx, struct mib *mib, bool follow_olt)
{
	bool was = g_ps_olt;
	g_ps_olt = follow_olt;
	if (was == follow_olt || !mib)
		return;
	for (struct me *me = mib_me_next(mib, 336, NULL); me; me = mib_me_next(mib, 336, me)) {
		bool later;
		if (!me->cls || (me->flags & OMCI_ME_F_INACTIVE) || (follow_olt && !(me->flags & DYN_PWR_F_OLT_SET)))
			continue;
		if (me->cls->update == dyn_pwr_a4_update)
			later = true;
		else if (me->cls->update == dyn_pwr_update)
			later = false;
		else
			continue;
		if (dyn_pwr_hand(ctx, me, later) != OMCI_MR_OK)
			continue;
		if (follow_olt)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] Power saving switched to 'olt': the OLT's mode %u is handed to the "
					 "driver now", (unsigned)me->data[1]);
		else
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] Power saving switched to 'never': the driver is told to stay awake now");
	}
}

const struct me_class *omcid_class_variant_at(const struct me_class *cls, u8 n)
{
	if (n == 2u)
		return cls == &me_dyn_pwr ? &me_dyn_pwr_a4 : NULL;
	return n == 1u ? cls : NULL;
}

const struct me_class *omcid_class_variant(const struct me_class *cls)
{
	return (cls == &me_dyn_pwr && omcid_dyn_pwr_later()) ? &me_dyn_pwr_a4 : cls;
}

/* =============================================================================== Test result frames */
int omcid_equip_test_result(struct omci_ctx *ctx, u16 class_id, u16 instance, u16 tci, u8 dev_id, u8 *buf, u32 cap)
{
	struct omci_rsp r;
	u32 len = 0;
	memset(&r, 0, sizeof r);
	r.tci = tci;
	r.mt = (u8)OMCID_MT_TEST_RESULT;   /* 0x420602 / 0x4109c4: 27, no AR/AK */
	r.dev_id = dev_id;
	r.class_id = class_id;
	r.instance = instance;
	r.extended = dev_id == OMCI_DEV_EXTENDED;
	if (class_id == 256) {
		/* 0x4205a4: instance forced 0; content {0, 2} ("not completed" — as 4.5.0) */
		r.instance = 0;
		omci_rsp_put_u8(&r, 0);
		omci_rsp_put_u8(&r, 2);
	} else if (class_id == 263) {
		/* 0x410964: {1, voltage} {3, rx} {5, tx} {9, bias} {12, temperature}, each value BE16, 0 when its read fails */
		static const u8 type[5] = { 1, 3, 5, 9, 12 };
		int (*const get[5])(struct omci_ctx *, u16, u16 *) = {
			omci_api_ani_g_test_voltage_get, omci_api_ani_g_test_rx_power_get, omci_api_ani_g_test_tx_power_get,
			omci_api_ani_g_test_bias_get, omci_api_ani_g_test_temperature_get,
		};
		const struct omcid_persona_reading *xr;
		u32 nx = omcid_persona_readings(&xr);
		for (u32 i = 0; i < 5; i++) {
			u16 v = 0;
			if (get[i](ctx, instance, &v) != 0)
				v = 0;
			omci_rsp_put_u8(&r, type[i]);
			omci_rsp_put_be16(&r, v);
		}
		/*@ TASKS #736: the readings a template device's OEM appends (the FGW6: a sixth, type 7, after the five — W1062
		 * #6861; INFERENCE its RF video receiver's level: Huawei's R020 OMCI_ME_AniGTest @0x69afc writes type 7 only when its
		 * RF receive-power read succeeds). PRESENTED: this module has no such receiver, the value is the OEM's recorded one */
		for (u32 i = 0; i < nx; i++) {
			omci_rsp_put_u8(&r, xr[i].type);
			omci_rsp_put_be16(&r, xr[i].value);
		}
	} else {
		return -EINVAL;
	}
	omcid_present_rsp_out(ctx ? ctx->mib : NULL, &r);   /*@ W1440 §2.2 EGRESS (part HV): as alarms and AVCs — a bound entity's id */
	if (omci_rsp_finalize(&r, buf, cap, &len) != 0)
		return -ENOBUFS;
	return (int)len;
}

/* =============================================================================== 287 table contents (not registered) */
/*@ stock2 class table 0x44f670, in order (100 pointers -> class ids; 157 appears twice): the generated, binary-verified
 * omcid_vendor_class_order[] (omcid_model.c, gen_model.py --binary) — framework merge 2026-10-13 (was a copy here) */

u32 omcid_selfdesc_me_type_table(struct mib *mib, u8 *buf, u32 cap)
{
	u32 n = omcid_persona_me_types(buf, cap);   /* the persona's OEM list (omcid_persona.h), else ours */ /*@ TASKS #687 */
	if (n)
		return n;
	for (u32 i = 0; i < omcid_vendor_class_order_n; i++) {
		u16 id = omcid_vendor_class_order[i];
		bool dup = false;
		for (u32 j = 0; j < i; j++)
			if (omcid_vendor_class_order[j] == id)
				dup = true;   /*@ OMCID-FIX(me type table dup): stock2 lists 157 twice */
		if (dup || !mib_class_lookup(mib, id) || n + 2 > cap)
			continue;
		set_be16(buf + n, id);
		n += 2;
	}
	for (u32 c = 0; c < mib->nclass; c++) {   /* classes stock2 does not have, in class-id order */
		bool known = false;
		for (u32 i = 0; i < omcid_vendor_class_order_n; i++)
			if (omcid_vendor_class_order[i] == mib->classes[c].class_id)
				known = true;
		if (!known && n + 2 <= cap) {
			set_be16(buf + n, mib->classes[c].class_id);
			n += 2;
		}
	}
	return n;
}

u32 omcid_selfdesc_msg_type_table(u8 *buf, u32 cap)
{
	static const u8 mt[22] = { 4, 6, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 };
	u32 n = cap < sizeof mt ? cap : (u32)sizeof mt;
	memcpy(buf, mt, n);
	return n;
}

/* =============================================================================== registration */
static const struct me_class *const equip_classes[] = {
	&me_cardholder, &me_circuit_pack, &me_olt_g, &me_power_shedding, &me_ani_g, &me_dyn_pwr,
};

/* MIB build (ctx NULL): the group's ME-derived state to defaults — NOT the hooks, NOT the OMCC version, NOT the SysUpTime
 * origin: those are configuration the daemon sets BEFORE building the MIB (stock2 omci_init sets the OMCC version at
 * 0x408464 before the MIB create at 0x408524), and the ONU-G/ONU2-G inits that mib_init runs need them.
 * MIB-Reset (ctx set): the effect of the ME shutdowns stock2 runs (ONU2-G's clears the GEM block override); the cached
 * OLT vendor and the reboot-pending count are daemon-lifetime context fields in stock2, not ME data — kept. */
static void equip_reset(struct omci_ctx *ctx)
{
	if (!ctx) {
		omcid_equip_state_reset();
		return;
	}
	/*@ OUR mib_reset drops the instances without running their shutdown hooks (the framework's open item, DESIGN §11):
	 * do here what ONU2-G's shutdown (0x4216e0) does at stock2's MIB reset. */
	(void)omci_api_onu2_g_destroy(ctx, 0);
}

static const struct omcid_group equip_group = {
	"equip", equip_classes, (u32)ARRAY_LEN(equip_classes), NULL, 0, equip_reset
};
OMCID_GROUP(equip_group);
