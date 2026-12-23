/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_validate.c — stock2's default_me_validate (PURE tier; TASKS #375, 2026-10-14).
 *
 * DATA (stock2 omcid md5 5a40144b, mips16_dis 0x42a980-0x42ab58; the per-attribute fields in omcid_validate_tbl.c, generated
 * by gen_validate.py from the class records): for attribute k = 1..16 —
 *   valid: the descriptor's prop is non-zero, prop & 0x100 (N, not supported) clear and the OMCC mask holds the session's
 *     version bit (the validity getter 0x40ac94 -> 0x4086a0); an invalid attribute is skipped;
 *   an attribute with a get handler that is not writable (prop & 2 clear) is skipped (@0x42a9b6-0x42a9c0);
 *   by format (@0x42a9cc-0x42a9e0):
 *     SINT / UINT: by size — 1, 2, 4: the big-endian value v fails when min's high word is non-zero, v < min's low word,
 *       or (max's high word is zero and) v > max's low word — UNSIGNED compares (`sltu`) for SINT too (@0x42aa34-0x42aa66);
 *       8: v (u64) outside [min, max] unsigned (@0x42aa68-0x42aa94); 5: no check; 3, 6, 7: logged, no check (@0x42aa96);
 *     BF: size 1, 2, 4: v & ~mask non-zero fails (@0x42aaa0-0x42aaec); another size: logged, no check;
 *     ENUM: size 1 or 2: v not among the code points fails — a NULL list fails every value (0x429580); another size:
 *       logged, no check (@0x42ab2c);
 *     PTR, STR, TBL: no check.
 *   A failure ORs the attribute's bit (0x8000 >> (k - 1)) into the execution mask (@0x42aabe-0x42aac2); the function returns 0.
 * The whole data image is checked, whatever the request named — the caller masks the result (the create worker with the
 * set-by-create mask @0x429cc0, the Set core with the Set mask).
 */
#include "omcid_validate.h"
#include "omcid_qos.h"   /* omcid_omcc_mask */
#include "omcid_persona.h"   /* a persona's circuit-pack types */ /*@ TASKS #687 */
#include "base/base.h"

const struct omcid_vd_class *omcid_vd_class(u16 class_id)
{
	u32 lo = 0, hi = omcid_vd_nclasses;
	/*@ OMCID-FIX(dyn pwr a4 layout): ME 336's 12-attribute record limits (8.19.3) wherever that layout is the one registered
	 * (W1334 part M4f, omcid_layout_now: the model's statement, else the OMCC version's) */
	if (omcid_layout_now(class_id) == 2u)
		for (u32 i = 0; i < omcid_vd_a4_n; i++)
			if (omcid_vd_a4[i].class_id == class_id)
				return &omcid_vd_a4[i];
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		if (omcid_vd_classes[mid].class_id == class_id)
			return &omcid_vd_classes[mid];
		if (omcid_vd_classes[mid].class_id < class_id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

static u64 be_val(const u8 *p, u8 size)
{
	u64 v = 0;
	for (u8 i = 0; i < size; i++)
		v = (v << 8) | p[i];
	return v;
}

static bool vd_fails(const struct omcid_vd_attr *a, const u8 *p)
{
	u64 v;
	switch (a->fmt) {
	case 3: case 4:                               /* SINT, UINT */
		if (a->size == 1 || a->size == 2 || a->size == 4) {
			u32 x = (u32)be_val(p, a->size);
			if ((u32)(a->min >> 32) != 0 || x < (u32)a->min)
				return true;
			return (u32)(a->max >> 32) == 0 && x > (u32)a->max;
		}
		if (a->size == 8) {
			v = be_val(p, 8);
			return v < a->min || v > a->max;
		}
		return false;                         /* 5: no check; 3, 6, 7: stock2 logs only */
	case 2:                                       /* BF */
		if (a->size == 1 || a->size == 2 || a->size == 4)
			return ((u32)be_val(p, a->size) & ~a->bfmask) != 0;
		return false;
	case 6:                                       /* ENUM */
		if (a->size != 1 && a->size != 2)
			return false;
		if (!a->cp)
			return true;
		v = be_val(p, a->size);
		for (u8 i = 0; i < a->ncp; i++)
			if (a->cp[i] == (u16)v)
				return false;
		return true;
	default:
		return false;
	}
}

enum omci_result omcid_default_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	const struct omcid_vd_class *vc = omcid_vd_class(me->class_id);
	u32 omcc = omcid_omcc_mask(mib ? mib->ctx : NULL);
	u16 exec = 0;
	if (!vc || !data)
		return OMCI_MR_OK;
	for (u8 i = 0; i < vc->nattr; i++) {
		const struct omcid_vd_attr *a = &vc->attrs[i];
		u32 off = a->offset;
		if ((a->prop & 0x100u) || !(a->omcc & omcc))
			continue;                         /* not valid at this OMCC version / not supported */
		if (a->getter && !(a->prop & 2u))
			continue;                         /* a read-only attribute with a get handler */
		if (me->cls) {                            /* OUR class's layout locates the value (stock2's is the same by
							   * construction - cumulative offsets; a group may keep its own) */
			const struct me_attr *ma = NULL;
			for (u8 j = 0; j < me->cls->nattr; j++)
				if (me->cls->attrs[j].number == a->n)
					ma = &me->cls->attrs[j];
			if (!ma || ma->size != a->size)
				continue;
			off = ma->offset;
		}
		if (off + a->size > OMCID_ME_DATA_MAX)
			continue;
		if (vd_fails(a, data + off))
			exec |= (u16)(0x8000u >> (a->n - 1));
	}
	/*@ TASKS #687 (W1064): the persona's OEM types its cardholders / circuit packs outside stock2's list (the FGW6: 0 at the ANI
	 * slot, 38 for video, W1062's upload) — the plug-in types: circuit pack attribute 1, cardholder attributes 1 / 2 */
	if ((me->class_id == 5 || me->class_id == 6) && omcid_persona_quirk(OMCID_PQ_CP_TYPE_ANY))
		exec &= (u16)~(me->class_id == 5 ? 0xC000u : 0x8000u);
	if (exec_mask)
		*exec_mask |= exec;
	return OMCI_MR_OK;
}

/*@ stock2's own validates that do NOT begin with default_me_validate: 45 @0x41b5d8, 47 @0x41a068, 329 @0x426c1c (trace in /
 * trace out / return 0 — DATA, 2026-10-14); the other 14 (53 78 84 130 171 256 263 266 268 278 281 298 310 347) call
 * 0x42a981 first and go on to their own checks when it returns 0, which it always does */
static bool own_skips_default(u16 class_id)
{
	return class_id == 45 || class_id == 47 || class_id == 329;
}

static enum omci_result vd_default_then_own(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	/* HN8145X6N's ME 78 (OMCI_ME_VlanTagCreate @0x22c7c) accepts every operation mode and association type: its stock2
	 * range table (attrs 1 <= 2, 3 <= 1, 4 <= 11) does not apply there */
	if (me && me->class_id == 78 && omcid_persona_quirk(OMCID_PQ_VLAN_TAG_ANY_MODE))
		return me->cls && me->cls->validate ? me->cls->validate(mib, me, data, exec_mask) : OMCI_MR_OK;
	(void)omcid_default_validate(mib, me, data, exec_mask);
	return me->cls && me->cls->validate ? me->cls->validate(mib, me, data, exec_mask) : OMCI_MR_OK;
}

/*@ the validate a class runs, by stock2's record slot +0x608 (kind): 1 = default_me_validate ALONE (stock2 checks nothing
 * else, so a hook of ours for such a class is not dispatched: the first groups' hand-transcribed limit tables for 5 6 83 133
 * 157 257 309 311 336 65528 65531 flag what the generated table flags — t_xp_validate_kind1, 44000 random images, 0
 * differ, 2026-10-14 — and stay as those groups' own record); 2 = the class's own, which (but for 45 / 47 / 329) runs the
 * default first; 0 / a class stock2 lacks = our hook, if any. The call sites (dp_create / dp_set, the VLAN and multicast
 * create helpers, the table Set, omcid_me_validate) take it from here (#375 2026-10-14: the differential fuzzer's F4 — Set
 * 277 attr 9 = 0x8029 answered 0 and programmed; Create 268 with direction 0x87 flagged attr 4 only, stock2 3 and 4) */
me_validate_fn omcid_class_validate(const struct me_class *cls)
{
	const struct omcid_vd_class *vc;
	if (!cls)
		return NULL;
	vc = omcid_vd_class(cls->class_id);
	if (!vc)
		return cls->validate;
	if (vc->kind == 1)
		return omcid_default_validate;
	if (vc->kind == 2)
		return own_skips_default(cls->class_id) ? cls->validate : vd_default_then_own;
	return cls->validate;
}
