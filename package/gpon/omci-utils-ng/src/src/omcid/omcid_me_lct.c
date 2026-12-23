/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_lct.c — the "lct" handler group of OUR omcid (TASKS #375, the framework branch): ME 83 PPTP LCT UNI, the ME
 * stock2 creates at MIB build for `-g N` (mib_lct_create, omcid_mib.c), and its omci_api layer.
 *
 * Every body below is DATA from stock2's shipped omcid (md5 5a40144b, MIPS16e — port_scoping/scripts/mips16_dis.py), each
 * function's VA at its definition; the same VAs the misc group's triage lists (port_scoping/omcid_build/SPEC_misc_classes.md
 * row 83, "DEFERRED (cross-group deps)"). Class record 0x46da28: init 0x422270 · shutdown 0x422208 · validate = the default
 * 0x42a980 · update 0x4220d8 · actions Set / Get (generic) · data size 1 · attribute 1 Administrative state, UINT, max 1
 * (descriptor word 9 — DATA, read at record + 0x3c - 0x34 .. ), R/W, OMCC mask 0x3ff; the class is NOT uploaded (record flags
 * +0x628 bit 0, the generated model's NO_UPLOAD).
 *
 * The startup stream this reproduces (DATA: test/fixtures/stock2_startup_pptp.txt rows 398-405, -g1 on the PPTP template):
 * METER_CREATE, METER_CFG_SET {meter, 8e6, 8e6, 240000, 240000, 0, 2}, LAN_EXCEPTION_CFG GET/SET {lport, profile, meter,
 * enable 1} (create), then the init's me_data_write -> update (admin 0 = unlocked): EXCEPTION_PROFILE GET/SET (ingress |=
 * 0x10488000), LAN_EXCEPTION_CFG GET/SET {lport, profile 1, meter, enable} (exception setup).
 */
#include "omcid.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_table.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

/* ========================================================================================== omci_api (PURE) == */
int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr)
{
	struct gpe_exception_profile_cfg p;
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	/*@ @0x4331c4-0x4331d6: {profile} -> FIO_GPE_EXCEPTION_PROFILE_CFG_GET (12 B; stock2's other two words are stack) */
	memset(&p, 0, sizeof p);
	p.exception_profile = profile;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, &p, sizeof p);
	if (rc != 0)
		return rc;
	/*@ @0x4331e0-0x43320c: ingress = (ingress | ing_set) & ~ing_clr, egress = (egress | eg_set) & ~eg_clr; the profile word
	 * is the one the GET handed back */
	p.ingress_exception_mask = (p.ingress_exception_mask | ing_set) & ~ing_clr;
	p.egress_exception_mask = (p.egress_exception_mask | eg_set) & ~eg_clr;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, &p, sizeof p);
	if (rc != 0 || lport == OMCID_LAN_EXC_NO_PORT)
		return rc;
	/*@ @0x433214-0x433240: {lport} -> LAN_EXCEPTION_CFG_GET (16 B), then SET {lport, profile, meter, enable as read} */
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.exception_profile = profile;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable)
{
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	/*@ @0x433260-0x433292: {lport} -> GET; SET {lport, profile as read, meter, enable} */
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.uni_except_meter_id = meter;
	l.uni_except_meter_enable = enable;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

/* 0x43fb20: uni2lan (error -> returned); explicit_map 28 (me_id -> lport; error -> returned); a meter already mapped (29)
 * -> 0; else METER_CREATE ("lan lct meter create failed"), explicit_map 29, METER_CFG_SET ("... config failed"), then the
 * LAN port's exception meter enabled ("... setup failed"). Each failure is returned as the call gave it. */
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_meter_cfg m;
	u32 meter = 0;
	u8 lport = 0;
	int rc;
	rc = omci_api_uni2lan(ctx, me_id, &lport);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, me_id, lport);
	if (rc != 0)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS)
		return 0;                                     /*@ @0x43fb9e: `li s0,0` -> return 0 */
	rc = omci_api_meter_create(ctx, &meter);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT_METER, me_id, meter);
	if (rc != 0)
		return rc;
	memset(&m, 0, sizeof m);
	m.index = meter;
	m.cir = m.pir = OMCID_LCT_METER_RATE;
	m.cbs = m.pbs = OMCID_LCT_METER_BURST;
	m.color_aware = 0;
	m.mode = OMCID_LCT_METER_MODE;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, sizeof m);
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_meter_setup(ctx, lport, meter, 1);
}

/* 0x43fcb8: uni2lan; exception setup on profile 1.
 * OMCID-FIX(lct decoupled): LCT is the module's local management port, decoupled from OLT ME 83 lock state.
 * Always keep OMCID_LCT_EXC_MASK set even when the OLT sets Administrative state = 1 (LOCK) so the OLT cannot
 * sever local SSH/LuCI management. */
int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state)
{
	u8 lport = 0;
	int rc = omci_api_uni2lan(ctx, me_id, &lport);
	(void)admin_state;
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_setup(ctx, lport, OMCID_LCT_EXC_PROFILE,
					    OMCID_LCT_EXC_MASK, 0u, 0, 0);
}

/*@ 0x43fd84: map 28 (miss -> returned); map 29 hit: the exception meter disabled ("... setup failed" -> returned), the meter
 * deleted, id_remove 29 (each failure returned); then (hit or miss) update(me_id, 1) — the exception bits cleared — and
 * id_remove 28, whose result is returned.
 * OMCID-FIX(lct punt kept) — W1035 (W1028 F1, measured on the spare: profile 1's ingress mask 0x10488000 with omcid up, 0 with
 * it down; ICMP / SSH to lct0 dead until omcid started again): stock2's update(me_id, 1) here clears the bits that punt the
 * module's own management frames to the CPU, so every teardown — a stop, each exit of a crash loop, EVERY in-process MIB
 * rebuild (an OLT MIB reset, a re-registration) — cut local management, as ME 11's teardown did the host link until W1023.
 * The LCT is the module's own management path, not an OLT service: the punt bits are left set; the exception
 * meter goes with the ME as stock2's (disabled, deleted, its map removed) — the next LCT create makes a new one and binds it,
 * and its init's update sets bits already set. While no LCT ME exists the punted frames are not metered. An admin LOCK
 * (attribute 1 = 1, lct_update_ex) still clears them. */
int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 lport = 0, meter = 0;
	int rc = omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, me_id, &lport);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS) {
		rc = omci_api_lan_exception_meter_setup(ctx, (u8)lport, meter, 0);   /* `lbu a1,39(v0)`: the low byte */
		if (rc != 0)
			return rc;
		rc = omci_api_meter_delete(ctx, (u8)meter);                       /*@ `and a1,v0` with 255 @0x43fe50 */
		if (rc != 0)
			return rc;
		rc = omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT_METER, me_id);
		if (rc != 0)
			return rc;
	}
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id);   /*@ OMCID-FIX(lct punt kept): no update(me_id, 1) */
}

/* ================================================================================================ ME 83 == */
/*@ me_related_prop_set 0x422154(ctx, me, set, clear): the LCT port's own UNI — the VEIP (329) of this instance, else the
 * PPTP (11; neither -> error) — then its UNI-G (264, if any) and its 802.1X extension (290) get flags = (flags | set) &
 * ~clear. Stock2's bit 0 is "not uploaded" (= OMCID_ME_F_HIDDEN here).
 * OMCID-FIX(lct related 290 optional) — a stock2 defect NOT copied: stock2 returns an error when no ME 290 of this
 * instance exists (@0x4221d4: the find's result returned) AFTER it has already changed the 11/329 and 264 flags, so the
 * LCT init that called it fails and leaves the LCT port's PPTP hidden with no ME 83 — on EVERY shipped template, none of
 * which has a 290 line (DATA: census of stock2's etc/mibs, 0 of 37). The 264 just before it is skipped when absent
 * (@0x4221b4); ours skips the 290 the same way. Reached only with two or more visible UNIs (lct_init below) — no
 * single-UNI template, so not on this product's shipped configurations. */
static int lct_related_prop_set(struct mib *mib, const struct me *me, u32 set, u32 clear)
{
	static const u16 opt_class[] = { 264, 290 };
	struct me *x = mib_me_find(mib, 329, me->instance);
	if (!x)
		x = mib_me_find(mib, 11, me->instance);
	if (!x)
		return -1;
	x->flags = (x->flags | set) & ~clear;
	for (u32 i = 0; i < ARRAY_LEN(opt_class); i++) {
		x = mib_me_find(mib, opt_class[i], me->instance);
		if (x)
			x->flags = (x->flags | set) & ~clear;
	}
	return 0;
}

/* default_me_validate 0x42a980 on this class: attribute 1 is a UINT with max 1 (DATA: descriptor word 9 of record
 * 0x46da28) — 0 unlocked / 1 locked; anything else fails attribute 1. */
static enum omci_result lct_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib; (void)me;
	if (data[0] > 1)
		*exec_mask |= 0x8000u;
	return OMCI_MR_OK;
}

/* me_init 0x422270: the PPTP of this instance must exist (find error -> returned); when it is hidden the VEIP of this
 * instance must exist instead (-16) and the VEIPs are counted, else the PPTPs — the VISIBLE ones (walk callback 0x421fa0:
 * flags bit 0 clear); two or more -> this port's UNI is hidden from the OLT (related_prop_set(set = hidden)); then the
 * driver legs (create; "API ERR(%d) LCT UNI create failed" -> -13) and me_data_write of the one-byte image (the template's
 * first byte, else 0) with every attribute: validate + update (unlocked -> the exception bits set). */
static enum omci_result lct_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	u16 walk_class = 11;
	u32 visible = 0;
	struct me *p = mib_me_find(mib, 11, me->instance);
	if (!p)
		return OMCI_MR_PROC_ERR;
	if (p->flags & OMCID_ME_F_HIDDEN) {
		if (!mib_me_find(mib, 329, me->instance))
			return OMCI_MR_PROC_ERR;              /*@ -16 @0x4222c6 */
		walk_class = 329;
	}
	for (p = mib_me_next(mib, walk_class, NULL); p; p = mib_me_next(mib, walk_class, p))
		if (!(p->flags & OMCID_ME_F_HIDDEN))
			visible++;
	if (visible >= 2 && lct_related_prop_set(mib, me, OMCID_ME_F_HIDDEN, 0) != 0)
		return OMCI_MR_PROC_ERR;
	memset(img, 0, sizeof img);
	img[0] = init_data ? init_data[0] : 0;           /*@ @0x4222f4-0x422306 */
	if (omci_api_pptp_lct_uni_create(ctx, me->instance) != 0)
		return OMCI_MR_PROC_ERR;                      /*@ -13 @0x42232c */
	return mib_me_default_init(ctx, mib, me, img);
}

/*@ me_update 0x4220d8: attribute 1 in the mask -> (stock2: me flags locked bit = (admin == 1), @0x4220fe-0x42210e — nothing
 * reads it, not kept, W1433 AU6) omci_api_pptp_lct_uni_update(me_id, admin) — "DRV ERR(%d) Can't update Managed
 * Entity" -> -13. Nothing else in the mask does anything. */
static enum omci_result lct_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	u16 held;
	if (!(mask & 0x8000u))
		return OMCI_MR_OK;
	held = omcid_me_hold(mib, me, nd[0] == 1 ? 0x8000u : 0);
	return omci_api_pptp_lct_uni_update(ctx, me->instance, held ? 0 : nd[0]) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/*@ me_shutdown 0x422208: destroy ("DRV ERR(%d) Can't delete Managed Entity" -> -13, nothing more; the management punt is kept:
 * OMCID-FIX(lct punt kept) above); an ME that finished its init (me+28, our OMCI_ME_F_INITIALIZED) then un-hides its UNI
 * (related_prop_set(clear = hidden)). */
static void lct_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (omci_api_pptp_lct_uni_destroy(ctx, me->instance) != 0)
		return;
	if (me->flags & OMCI_ME_F_INITIALIZED)
		(void)lct_related_prop_set(mib, me, 0, OMCID_ME_F_HIDDEN);
}

static const struct me_attr lct_attrs[] = {
	{ 1, 1, 0, 1, 1, "Administrative state" },
};

static const struct me_class me_pptp_lct = {
	.class_id = 83, .name = "PPTP LCT UNI",
	.attrs = lct_attrs, .nattr = (u8)ARRAY_LEN(lct_attrs), .data_size = 1,
	.validate = lct_validate,
	/* stock2's generic Set (set_action_handle: is_data_updated, validate, me_update, commit) = the table framework's
	 * omci_tbl_set, whose commit step runs update_ex; the generic Get */
	.actions = { [OMCI_ACT_SET] = omci_tbl_set, [OMCI_ACT_GET] = omci_generic_get },
	.init_ex = lct_init_ex, .update_ex = lct_update_ex, .shutdown_ex = lct_shutdown_ex,
};

static const struct me_class *const lct_classes[] = { &me_pptp_lct };

/* the group's maps (28 / 29) live with the UNI group's and are emptied by its reset hook */
static const struct omcid_group lct_group = { "lct", lct_classes, (u32)ARRAY_LEN(lct_classes), NULL, 0, NULL };
OMCID_GROUP(lct_group);
