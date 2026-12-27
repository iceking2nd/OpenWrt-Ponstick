/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_base.c — the per-ME layer for the skeleton: the static me_class tables + attribute metadata for the
 * THREE stub classes (ONU-Data 2, ONU-G 256, ONU2-G 257 — enough for MIB-Reset + a Get round-trip) and the
 * shared generic Create/Set/Delete/Get handlers. Every OTHER class is "unsupported" — dispatch answers it with
 * OMCI_MR_UNKNOWN_ME (omcid_dispatch.c), so there is no catch-all class here.
 *
 * 🔴 The attribute tables below are DATA from the ME model authority omci-utils-ng/src/omcid/me_desc/omcid751_me.json
 * (md5 5a40144b = stock2's omcid) — class/attr {number, size} and the R/W property; offsets are the cumulative
 * sums of the sizes. They are NOT invented (brief: "do NOT invent attribute layouts").
 *
 * The provisioning HANDLERS proper (me_init/me_update -> omci_api_* driver calls per SPEC_me_handlers) are a LATER
 * subsystem (DESIGN §3). Here init only sets reported defaults; update/shutdown/validate are NULL.
 */
#include "omcid.h"
#include "omcid_alarm.h"   /* the ONU-data Get-all-alarms handlers */
#include "omcid_equip.h"   /* the ONU-G / ONU2-G hooks (handler group "equip", omcid_me_equip.c) */
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_persona.h"   /* the stock ONT's attribute access (ME 278 Policy) */ /*@ TASKS #735 */
#include "omcid_present.h"   /*@ W1443 EA2: the MIB upload request reaches the default allocation's T-CONT */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ---- ONU-Data (class 2) — attr 1 MIB-data-sync (DATA: model class 2) --------------------------------------- */
static const struct me_attr onu_data_attrs[] = {
	{ 1, 1, 0, 1, 1, "MIB data sync" },   /* prop RW: readable + writable */
};

/* ---- ONU-G (class 256) — 13 attrs (DATA: model class 256; sizes 4,14,8,1,1,1,1,1,1,24,12,1,2) --------------- */
static const struct me_attr onu_g_attrs[] = {
	{  1,  4,  0, 1, 0, "Vendor id" },
	{  2, 14,  4, 1, 0, "Version" },
	{  3,  8, 18, 1, 0, "Serial number" },
	{  4,  1, 26, 1, 0, "Traffic management opt" },
	{  5,  1, 27, 1, 0, "VP/VC cc function option" },
	{  6,  1, 28, 1, 1, "Battery backup" },
	{  7,  1, 29, 1, 1, "Administrative state" },
	{  8,  1, 30, 1, 0, "Operational state" },
	{  9,  1, 31, 1, 0, "ONU survival time" },
	{ 10, 24, 32, 1, 0, "Logical ONU ID" },
	{ 11, 12, 56, 1, 0, "Logical password" },
	{ 12,  1, 68, 1, 1, "Credentials status" },
	{ 13,  2, 69, 1, 0, "Ext TC options" },
};

/* ---- ONU2-G (class 257) — 14 attrs (DATA: model class 257; sizes 20,1,2,1,1,2,1,1,2,4,2,1,2,2) --------------- */
static const struct me_attr onu2_g_attrs[] = {
	{  1, 20,  0, 1, 0, "Equipment id" },
	{  2,  1, 20, 1, 0, "OMCC version" },
	{  3,  2, 21, 1, 0, "Vendor product code" },
	{  4,  1, 23, 1, 0, "Security capability" },
	{  5,  1, 24, 1, 1, "Security mode" },
	{  6,  2, 25, 1, 0, "Total priority queue num" },
	{  7,  1, 27, 1, 0, "Total traffic scheduler" },
	{  8,  1, 28, 1, 0, "Mode" },
	{  9,  2, 29, 1, 0, "Total GEM port-ID number" },
	{ 10,  4, 31, 1, 0, "SysUpTime" },
	{ 11,  2, 35, 1, 0, "Connectivity capability" },
	{ 12,  1, 37, 1, 1, "Current connect. mode" },
	{ 13,  2, 38, 1, 0, "QoS configuration flex" },
	{ 14,  2, 40, 1, 1, "Prio queue scale factor" },
};

/* ---- init hooks: reported defaults only (the real me_update -> omci_api_* is a later subsystem) ------------- */
static void onu_g_init(struct mib *mib, struct me *me)
{
	memcpy(me->data + 0, KB_VENDOR_HWTC, 4);     /* Vendor id (INFERENCE default: the unit's vendor) */
	memcpy(me->data + 4, "MA5671A", 7);  /* Version (rest zero-filled) */
	me->data[26] = 1;                        /* Traffic management opt = 1 (rate-controlled) */
	me->data[30] = 1;                        /* Operational state = enabled */
	/* the defaults above stand in for the MIB template; stock2's me_init (0x4207f8) then overrides the vendor id from the
	 * SFP EEPROM and (OMCC 0xA1/0xA2) the logical ONU ID / password from the U-Boot env — omcid_me_equip.c */
	omcid_onu_g_init(mib, me);
}

/*@ the TEMPLATE path (framework merge, 2026-10-13): stock2's ONU-G / ONU2-G me_init copy the template image and patch it
 * (vendor id / equipment id from the SFP EEPROM, LOID / password from the env — the equipment group's patch functions);
 * the defaults above are the no-template stand-in only (OLT path / ctx-less MIB). DATA: stock2's MIB upload under the
 * harness reports "SPGA" / "SPGMAC" (the EEPROM read failing -> the defaults) where the template says HWTC / MA5671A-G1. */
static enum omci_result onu_g_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, omcid_onu_g_init);
}

static enum omci_result onu2_g_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, omcid_onu2_g_init);
}

static void onu2_g_init(struct mib *mib, struct me *me)
{
	me->data[25] = 0x00; me->data[26] = 0x08; /* Total priority queue num = 8 (attr 6, offset 25) */
	me->data[27] = 0x04;                      /* Total traffic scheduler = 4 (attr 7) */
	me->data[40] = 0x00; me->data[41] = 0x01; /* Prio queue scale factor = 1 (attr 14) */
	/* attrs 4 security capability, 5 security mode, 8 mode: the only code point stock2 accepts for each is 1 (cp tables
	 * 0x46cb80 / 0x46cb7c / 0x46cb78) and data_1g_8q.ini sets 1 */
	me->data[23] = 1;
	me->data[24] = 1;
	me->data[28] = 1;
	/* stock2 me_init (0x421850): the equipment id from the SFP EEPROM — omcid_me_equip.c */
	omcid_onu2_g_init(mib, me);
}

/* ========================================================================= generic action handlers (shared) */
static const struct me_attr *attr_by_number(const struct me_class *cls, u8 number)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == number)
			return &cls->attrs[i];
	return NULL;
}

/*@ Get (action 9), the non-table core. DATA (stock2, 2026-10-14): the Get action 0x42a44c runs the pre-check 0x429630
 * (per requested attribute: one the class lacks, one not readable, or an OMCC-gated one -> its bit in the EXECUTION mask)
 * and then get_handle_helper 0x429aec over the REQUESTED mask with a value budget of 25 (baseline) / 1959 (extended): in
 * number order, an attribute whose size would pass the budget ENDS the walk unreported (`sltu` @0x429b50 -> 0x429b90 -
 * neither failed nor answered: the OLT reads the response's attribute mask and asks again); every other one is read (its
 * value lands even when the pre-check flagged it) and joins the RESPONSE attribute mask. Then (0x429b96-0x429be8): no
 * execution / optional bit -> result 0 with the mask of the attributes read; else result 9 with attribute mask 0 and the
 * execution mask - or result 1 with every mask 0 when a flagged attribute is one the class lacks (the class's invalid
 * mask, record+1624 word 0: ours answers that one by the stock ONT's rule, omcid_get_result below). Layout: baseline result @8, mask @9, 25 value bytes @11, optional mask @36, execution @38
 * (0x42a584-0x42a5b2); extended result, mask, optional, execution, values (0x42a6a6-0x42a6c8). The OMCC-version gate: an
 * attribute the session's OMCC version does not support is in the class's invalid mask (omcid_me_valid_mask). Until 2026-10-14 ours echoed the
 * requested mask and answered 9 for an attribute past the budget (#375, the coverage-gaps agent's finding). */
/*@ TASKS #686 (W1289): THE answer to a Get / Get current data naming an attribute the class does not define, or one the
 * session's OMCC version does not support (undef), beside the attributes it defines and flagged (failed: not supported, not
 * readable, a getter's error - stock2's 9 with the execution mask, kept). An undefined one is answered as the stock ONT
 * answers it, by the policy slot get_undefined in force (W1334 §5.5; r683's quirk words beside each):
 *   1 (get_undefined_attr_1)   1 with every mask 0: stock2's (the pre-check 0x429630, then 0x429b96-0x429be8 on the class's
 *                              invalid mask) - the Lantiq omcid is the MA5671A's own firmware (device ma5671a_own)
 *   9_bare (_9_bare)           9 with every mask 0: a Huawei HGU's recorded answer (HG8244H on a Nokia ISAM, a Get of ME 310
 *                              attribute 6; Huawei's dispatcher flags only an attribute inside the class's own count)
 *   9_masks (_9_masks)         9 with the ATTRIBUTE mask = the attributes returned (their values beside it), the OPTIONAL mask
 *                              = the undefined ones and the EXECUTION mask = the defined ones requested and not returned (past
 *                              the 25 value bytes, or flagged): CIG's MecMgr, its SingleGet @0x4ce6f8 (W1296 §1: the mask is
 *                              `succ` @0x4ce9e8-0x4cea0c, written before the result; result 9, optional = requested & ~valid
 *                              @content+28, execution = validSet & ~succ @content+30, @0x4cea1c-0x4cea78) — the G-010G-R
 *                              device; executed offline: Get 65528 attributes 1-6 -> 9, mask 0xe000 + its three values,
 *                              optional 0x1c00 (W1293 §1.2). The walk takes no value of an undefined or flagged attribute here
 *                              (the mask names exactly what is returned); with no undefined attribute the stock rule stays
 *                              (MecMgr has no "defined but not supported" attribute to compare with)
 *   3 (_3)                     3 with every mask 0: Nokia's own stack (the G-010G-D's parser, W1303 §4: a Get mask bit past the
 *                              class's attribute count -> "Get mask doesn't match entity mask" -> 3, @0x40dd68-0x40ddc8 ->
 *                              0x40db74; its records define every attribute up to the count, so "undefined" = past it)
 *   default                    9 with the attribute in the OPTIONAL-attribute mask (unsupported) and the failed ones in the
 *                              execution mask: G.988's result 1001 "attribute(s) failed or unknown" - and the answer of both
 *                              ALCL ONTs on record to a single undefined attribute (the G-010G-R's MecMgr run offline: ONU-G
 *                              attribute 16; an I-240G-R recorded: ONU-G attributes 10 / 11)
 * OMCID-FIX(get undefined attr): stock2 answers every session 1 with every mask 0. Outside 9_masks the
 * attribute mask is 0 whenever the result is not 0 (stock2's 9, kept: the values read stay where the walk put them). mask = the
 * request's attribute mask. Returns the result; *amask / *opt / *exec as answered. */
u8 omcid_get_result(u16 mask, u16 undef, u16 failed, u16 *amask, u16 *opt, u16 *exec)
{
	*opt = 0;
	*exec = failed;
	if (!undef && !failed)
		return (u8)OMCI_MR_OK;
	u8 gu = omcid_persona_slot(OMCID_POL_GET_UNDEFINED);   /* ONE slot, one word */
	if (gu == OMCID_GU_0) {
		*exec = 0;
		return (u8)OMCI_MR_OK;
	}
	if (undef && gu == OMCID_GU_9_MASKS) {
		*amask = (u16)(*amask & ~failed);
		*opt = undef;
		*exec = (u16)(mask & ~undef & ~*amask);
		return (u8)OMCI_MR_ATTR_FAILED;
	}
	*amask = 0;
	if (!undef)
		return (u8)OMCI_MR_ATTR_FAILED;
	switch (gu) {
	case OMCID_GU_1:
		*exec = 0;
		return (u8)OMCI_MR_PROC_ERR;
	case OMCID_GU_9_BARE:
		*exec = 0;
		return (u8)OMCI_MR_ATTR_FAILED;
	case OMCID_GU_3:   /* profile-mutant:undef_3 */
		*exec = 0;
		return (u8)OMCI_MR_PARAM_ERR;
	default:
		break;
	}
	*opt = undef;
	return (u8)OMCI_MR_ATTR_FAILED;
}

enum omci_result omci_generic_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return omci_generic_get_failed(ctx, mib, me, req, rsp, 0);
}

/*@ the same with the attributes whose read FAILED (a class getter's error: me_attr_read_with_interval 0x40acc0 returns
 * me_data_read's error, get_handle_helper @0x429b6a-0x429b74 ORs the attribute into the execution mask and does not advance
 * the value offset) */
enum omci_result omci_generic_get_failed(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp, u16 failed)
{
	u16 mask, amask = 0, exec = 0, undef = 0, opt;
	u8 vals[OMCI_EXT_CONTENT_MAX];
	u32 nv = 0, max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	u8 result;
	/*@ the class's valid mask at this OMCC version (stock2 record+1624 = ~that, filled by mib_create @0x40c91a): an attribute
	 * the version does not support is INVALID like one the class lacks (#375 2026-10-14: tester2's Gets of ONU-G attrs 10 /
	 * 11 - OMCC mask 0x300 - stock2 1 with every mask 0, ours 0 with the value) */
	u16 valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	const u8 gu = omcid_persona_slot(OMCID_POL_GET_UNDEFINED);
	bool masked = gu == OMCID_GU_9_MASKS || gu == OMCID_GU_0;   /* the answer holds what the class has alone */
	(void)ctx;
	if (req->content_len < 2) {
		/*@ stock2 @0x42a5bc-0x42a5d4: an extended Get under 2 content bytes -> result 1, content length 1 (a baseline
		 * frame always carries its 32) */
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	/* the pre-check 0x429630 runs over EVERY requested attribute before the helper reads any (an invalid attribute past the
	 * value budget still makes the answer 1 — the differential fuzzer's Get_297 mask 0xffff: stock2 1, ours 0 + 0xc000) */
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at;
		if (!(mask & bit))
			continue;
		at = attr_by_number(me->cls, n);
		if (!at || !(valid & bit)) {        /* undefined: the class lacks it, or the OMCC version gates it */
			undef |= bit;
		} else {
			/*@ not supported (prop 0x100 — the validity getter 0x40ac94 refuses it, @0x40acae) or not readable
			 * (0x429680-0x42968e): flagged, but not in the class's invalid mask, so the answer is 9 — and the helper
			 * still reads its value (#375 2026-10-14: the live MIB's Get 268 attrs 1-9, stock2 9 + exec 0x0500 for
			 * the N attributes 6 and 8, ours 0). W1342 (TASKS #782): what the OLT is SHOWN — the stock ONT's class where
			 * the profile states it (the G-010G-R's 268 attributes 6 / 8 are defined and readable: MecMgr answers 0) */
			struct omcid_attr_shown sh;
			omcid_attr_shown(mib, me->cls, n, &sh);
			if (!sh.defined || !sh.readable)
				exec |= bit;
		}
	}
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at;
		if (!(mask & bit))
			continue;
		at = attr_by_number(me->cls, n);
		if (!at)
			continue;                       /* its zero-size read fails: flagged above */
		if (masked && ((undef | exec) & bit))
			continue;                       /* MecMgr's walk takes only the valid attributes (validSet) */ /*@ W1293 */
		if (nv + at->size > max)
			break;                          /* 0x429b50: the rest is not read, not reported */
		if (failed & bit) {
			exec |= bit;                    /* its read failed: no value, no offset */
			continue;
		}
		{
			/* an attribute the stock ONT's record holds unsupported — no byte of it in the answer (the
			 * stock sends no value of an attribute it does not serve): zeros where an absent one's bytes would stand */ /*@ W1334 part M31 (1b) */
			struct omcid_attr_shown hs;
			omcid_attr_shown(mib, me->cls, n, &hs);
			if (hs.held)   /* request-mutant:get_held_zeroed */
				memset(vals + nv, 0, at->size);
			else
				memcpy(vals + nv, me->data + at->offset, at->size);
		}
		nv += at->size;
		amask |= bit;
	}
	result = omcid_get_result(mask, undef, exec, &amask, &opt, &exec);
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, amask);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		omci_rsp_put_bytes(rsp, vals, nv);
	} else {
		static const u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
		omci_rsp_put_bytes(rsp, vals, nv);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - nv);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

/*@ stock2's ONE Set action 0x42a154 (record slot +0x5a8 of all 93 classes that have a Set — DATA, 2026-10-14) and the
 * front of its core 0x429e24, which every Set handler of ours runs first:
 *   an extended request with content < 2 bytes -> result 1, response length 1 (@0x42a1ea-0x42a208);
 *   the class's runtime masks (record+0x658 -> u16[], built by mib_create @0x40c8d8-0x40c9aa from each attribute's
 *   descriptor): a requested attribute that is INVALID (no descriptor, or not at the session's OMCC version: word 0),
 *   NOT SUPPORTED (prop 0x100: word 1) or NOT WRITABLE (prop 2 clear: word 4) -> result 9 with the execution mask = the
 *   whole request mask and the optional-attribute mask = ~mask & word 1 (@0x429e5a-0x429efe, three checks in that order,
 *   the same answer);
 *   the fetch 0x40a9d4 of the values over a copy of the ME's data failing — the content shorter than the mask needs ->
 *   result 1, both masks 0 (@0x429f1c-0x429f2e).
 * Until 2026-10-14 each handler of ours had its own front: a mask naming attributes the class lacks answered 3 (dp_set, the
 * differential fuzzer's Set_131 0xd758: stock2 9 + exec 0xd758) and a short extended Set 3 (Set_277 ext: stock2 1).
 * omcid_set_perm: the length + permission part (true with *mask_out = go on); omcid_set_front: that and the fetch (true
 * with *mask_out and stage = the ME's data with the requested values over it). false = the answer is written, *res its
 * result. */
void omcid_set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 opt, u16 exec)
{
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, opt);
	omci_rsp_put_be16(rsp, exec);
}

/*@ the class's not-supported mask (stock2 record+0x658 word 1: prop 0x100, @0x40c936-0x40c94e) — W1342 (TASKS #782): as the OLT
 * is SHOWN it (omcid_attr_shown): an attribute valid and not defined, i.e. stock2's prop 0x100 unless the stock ONT's class has
 * it */
u16 omcid_me_nsup_mask(const struct mib *mib, const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; cls && i < cls->nattr; i++) {
		struct omcid_attr_shown sh;
		u8 n = cls->attrs[i].number;
		omcid_attr_shown(NULL, cls, n, &sh);   /* (stock2's word 1 has no OMCC version: no gate) */
		if (!sh.defined)
			m |= (u16)(0x8000u >> (n - 1));
	}
	(void)mib;
	return m;
}

bool omcid_set_perm(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		    u16 *mask_out, enum omci_result *res)
{
	u16 mask, valid, nsup = omcid_me_nsup_mask(mib, me->cls), wr = 0;
	if (req->content_len < 2) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		*res = OMCI_MR_PROC_ERR;
		return false;
	}
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at = attr_by_number(me->cls, n);
		struct omcid_attr_shown sh;
		if (!at) {
			valid &= (u16)~bit;
			continue;
		}
		/*@ W1342 (TASKS #782): what the OLT is SHOWN — the stock ONT's own access where the profile states the class (TASKS
		 * #735: the Huawei stack's ME 278 Policy is RW - W1081 §3 - where stock2's model has it read-only and answers its Set 9;
		 * the G-010G-R's cardholder 3 / 4, circuit pack 1, ONU-G 4 writable, W1306 A1). What a write then DOES is the class's:
		 * ME 278's update hands the driver the weight only (omci_api_traffic_scheduler_update ignores the policy, as stock2's
		 * does), so the Policy is stored and read back */
		omcid_attr_shown(mib, me->cls, n, &sh);
		if (sh.writable)
			wr |= bit;
	}
	if ((mask & (u16)~valid) || (mask & nsup)) {
		omcid_set_rsp(rsp, OMCI_MR_ATTR_FAILED, (u16)(~mask & nsup), mask);
		*res = OMCI_MR_ATTR_FAILED;
		return false;
	}
	/*@ W1164: a value the stock ONT's Set refuses (personas.json classes `refuse`: the Huawei ONU-G's battery backup 1 on its
	 * own maker's OLT, R020 OMCI_ME_OntSet @0x56924) — its result, every other byte 0 (the OEM's OMCI_PRO_SET_MSG_RESULT
	 * alone), nothing carried out. An OLT frame's answer only: the CLI / API keep omcid's own. W1440 part HV: asked BEFORE the
	 * attribute's write access — the stock ONT's own refusal of that very Set is its answer where the attribute it names is one
	 * the model shows read-only (the household ONT7's ONU-G battery backup: its Set handler takes no byte of it and answers 1,
	 * W1417 §2.0 row 13); the module's own "not writable" (9) answers only a Set no rule of the model names */
	if (mib && mib->origin == OMCID_ORIGIN_OLT) {
		s16 vr = omcid_persona_value_refusal(me, req);
		if (vr >= 0) {
			omcid_set_rsp(rsp, (enum omci_result)vr, 0, 0);
			*res = (enum omci_result)vr;
			return false;
		}
	}
	if (mask & (u16)~wr) {
		omcid_set_rsp(rsp, OMCI_MR_ATTR_FAILED, (u16)(~mask & nsup), mask);
		*res = OMCI_MR_ATTR_FAILED;
		return false;
	}
	*mask_out = mask;
	return true;
}

bool omcid_set_front(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		     u16 *mask_out, u8 *stage, enum omci_result *res)
{
	u16 mask;
	u32 cur = 2;
	if (!omcid_set_perm(mib, me, req, rsp, &mask, res))
		return false;
	memcpy(stage, me->data, OMCID_ME_DATA_MAX);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at;
		if (!(mask & (0x8000u >> (n - 1))))
			continue;
		at = attr_by_number(me->cls, n);
		if (cur + at->size > req->content_len) {
			omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
			*res = OMCI_MR_PROC_ERR;
			return false;
		}
		memcpy(stage + at->offset, req->content + cur, at->size);
		cur += at->size;
	}
	*mask_out = mask;
	return true;
}

/* ========================================================================= ONU-Data (2) specific handlers */
/* The MIB-data-sync lives in struct mib (one source of truth across a reset); ONU-Data's Get/Set read/write it. */
static enum omci_result onu_data_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	/*@ stock2's generic Get (0x42a44c) on the ME's data — the data sync IS attribute 1: the generic core's layout (extended:
	 * result, mask, optional mask, execution mask, values — #375 2026-10-14, the differential fuzzer: ours sent result, mask,
	 * value), budget and invalid-attribute answers */
	struct me tmp = *me;
	tmp.data[0] = mib_data_sync_shown(ctx, mib);
	return omci_generic_get(ctx, mib, &tmp, req, rsp);
}

static enum omci_result onu_data_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask;
	u8 stage[OMCID_ME_DATA_MAX];
	enum omci_result r;
	(void)ctx;
	/* the shared front of stock2's Set (length, permissions -> 9, the fetch -> 1) */
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	/*@ a Set of the data sync is STORED and then COUNTED like any other successful Set: stock2's action thread increments
	 * the data sync after every successful Create / Delete / Set (DATA: 0x409a72-0x409a7e -> seq inc 0x40c3c8, `cmpi a0,8`
	 * — the ME 2 Set included), so Set 5 reads back 6, Set 255 reads 1, Set 0 reads 1 (#375 2026-10-14, the differential
	 * fuzzer's datasync_set_get / datasync_set0_then_mibreset: ours used to keep the OLT's value) */
	if (mask & 0x8000u)
		mib_data_sync_set(mib, stage[0]);
	omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);   /* the generic Set's answer: result, optional mask, execution mask */
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ ---- (framework, 2026-10-13) ONU data's MIB actions, as stock2's (DATA, md5-5a40144b omcid) ----
 * MIB reset 0x41fb70: mib_reset(ctx, force 0) (omcid_mib.c mib_reset_ex: rebuilt only when the data sync is non-zero or
 * no snapshot exists — an OLT reset of an unprovisioned MIB is a no-op, "time spent 0 ms" in the harness); the result
 * byte is 1 when it failed, else 0; extended: content length 1. The rebuild's teardown (every ME, then the groups' reset
 * hooks and the api tail) is mib_destroy_ex. */
static enum omci_result onu_data_mib_reset(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					   const struct omci_msg *req, struct omci_rsp *rsp)
{
	int rc;
	(void)me; (void)req;
	rc = mib_reset_ex(ctx, mib, false);
	omci_rsp_put_u8(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* a snapshot whose copy failed (at the MIB reset or at the last upload) is taken again, whatever the data sync */
static enum omci_result onu_data_mib_upload(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					    const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)me;
	if ((mib->mib_data_sync != 0 || mib->copy_failed) && mib_copy_ex(ctx, mib) != 0)
		rsp->mt = (u8)(rsp->mt & ~OMCI_MT_AK);   /* no reply (main sends only AK responses) */
	omcid_present_upload_seen();   /*@ W1443 EA2: the default allocation's T-CONT's Alloc-ID reaches its image (a Get) now */
	omci_rsp_put_be16(rsp, req->extended ? mib->copy_num_ext : (u16)mib->copy_num);
	if (mib->copy_num == 0)
		return OMCI_MR_PROC_ERR;
	mib_copy_arm(ctx, mib);
	return OMCI_MR_OK;
}

/* MIB upload next 0x420100: an empty snapshot (never taken, or cleared by the timeout) -> "MIB upload next timeout",
 * nothing written (baseline: an all-zero content). Baseline: entry seq = class, instance, mask, its 26 value bytes
 * (zero-padded); past the end: all zero. Extended: mib_upload_next_ext. Both re-arm the timeout. */
static enum omci_result onu_data_mib_upload_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						 const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 seq;
	(void)me;
	if (mib->copy_num == 0)
		return OMCI_MR_OK;
	if (req->content_len < 2)
		return OMCI_MR_PARAM_ERR;
	seq = (u16)((u32)req->content[0] << 8 | req->content[1]);
	if (req->extended) {
		static u8 buf[OMCID_EXT_UPLOAD_BUDGET];
		u32 n = mib_upload_next_ext(mib, seq, buf, sizeof buf);
		omci_rsp_put_bytes(rsp, buf, n);
	} else {
		const struct mib_copy_entry *e = mib_copy_at(mib, seq);
		if (e) {
			omci_rsp_put_be16(rsp, e->class_id);
			omci_rsp_put_be16(rsp, e->instance);
			omci_rsp_put_be16(rsp, e->attr_mask);
			omci_rsp_put_bytes(rsp, e->values, OMCID_MIB_COPY_VALUES);
		}
	}
	mib_copy_arm(ctx, mib);
	return OMCI_MR_OK;
}

/* ========================================================================= the static me_class table ------- */
static const struct me_class me_onu_data = {
	.class_id = 2, .name = "ONU-Data",
	.attrs = onu_data_attrs, .nattr = (u8)ARRAY_LEN(onu_data_attrs), .data_size = 1,
	.init = NULL, .shutdown = NULL, .validate = NULL, .update = NULL,
	.actions = {
		[OMCI_ACT_GET]             = onu_data_get,
		[OMCI_ACT_SET]             = onu_data_set,
		[OMCI_ACT_MIB_RESET]       = onu_data_mib_reset,
		[OMCI_ACT_MIB_UPLOAD]      = onu_data_mib_upload,
		[OMCI_ACT_MIB_UPLOAD_NEXT] = onu_data_mib_upload_next,
		[OMCI_ACT_GET_ALL_ALARMS]  = omcid_alarm_action_get_all_alarms,        /* the alarm group (0x41ff2c) */
		[OMCI_ACT_GET_ALL_ALARMS_NEXT] = omcid_alarm_action_get_all_alarms_next, /* (0x41fe94) */
	},
};

/*@ ONU-G hooks (stock2 record 0x46ac78; D6 + every getter in omcid_me_equip.c). Permanent: no Create/Delete. shutdown
 * 0x4207ba only stops the self-test thread -> none here. */
static const struct me_class me_onu_g = {
	.class_id = 256, .name = "ONU-G",
	.attrs = onu_g_attrs, .nattr = (u8)ARRAY_LEN(onu_g_attrs), .data_size = 71,
	.init = onu_g_init, .shutdown = NULL, .validate = omcid_onu_g_validate, .update = omcid_onu_g_update,
	.init_ex = onu_g_init_ex,
	.actions = {
		[OMCI_ACT_GET]       = omcid_onu_g_get,         /* serial (3) and Ext TC options (13) read live */
		[OMCI_ACT_SET]       = omcid_onu_g_set,
		[OMCID_MT_TEST]      = omcid_onu_g_test,        /* actions[18] 0x4209d4 (G.988 Test = 18) */
		[OMCI_ACT_SYNC_TIME] = omcid_onu_g_sync_time,   /* actions[24] 0x420924 */
		[OMCI_ACT_REBOOT]    = omcid_reboot,            /* actions[25] 0x42a090 (generic) */
	},
};

/*@ ONU2-G hooks (stock2 record 0x46c518). NOT a pure store in 7.5.1: its update writes the priority-queue scale factor into
 * the GPE GEM block length (omci_api_onu2_g_update 0x43e7b0) — CORRECTED vs SPEC_me_handlers §257. */
static const struct me_class me_onu2_g = {
	.class_id = 257, .name = "ONU2-G",
	.attrs = onu2_g_attrs, .nattr = (u8)ARRAY_LEN(onu2_g_attrs), .data_size = 42,
	.init = onu2_g_init, .shutdown = omcid_onu2_g_shutdown, .validate = omcid_onu2_g_validate,
	.update = omcid_onu2_g_update,
	.init_ex = onu2_g_init_ex,
	.actions = {
		[OMCI_ACT_GET] = omcid_onu2_g_get,              /* OMCC version (2) and SysUpTime (10) read live */
		[OMCI_ACT_SET] = omcid_onu2_g_set,
	},
};

static const struct me_class *const supported[] = { &me_onu_data, &me_onu_g, &me_onu2_g };
static const u16 default_classes[] = { 2, 256, 257 };   /*@ instantiated at MIB build (DATA: SPEC §3.3) */

/* The omci_api id<->index maps + the bridge/DSCP state (ctx->api, used by the datapath and bridge groups) belong to
 * the MEs a MIB-Reset drops (4.5.0 omci_api_mapper_reset = mapper_shutdown + mapper_init). At MIB build ctx is NULL
 * and ctx->api is already empty (omci_ctx_open / the test's memset). */
static void base_reset(struct omci_ctx *ctx)
{
	if (ctx)
		omci_api_mapper_reset(ctx);
}

static const struct omcid_group base_group = {
	"base", supported, (u32)ARRAY_LEN(supported), default_classes, (u32)ARRAY_LEN(default_classes), base_reset
};
OMCID_GROUP(base_group);
