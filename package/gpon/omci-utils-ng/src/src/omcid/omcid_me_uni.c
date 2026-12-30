/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_uni.c — the UNI / VEIP / IP-host handler group (TASKS #375).
 *
 * Classes (attribute tables = DATA from src/omcid/me_desc/omcid751_me.json; the stock2 me_class record VA is the model's
 * "record"; actions[] at +0x588, me_init +0x600, me_shutdown +0x604, me_validate +0x608, me_update +0x60c, an attribute's
 * get hook at its name - 0x24, its size/prop/format/min/max/code-point words around it — layout as group 2 documented):
 *   11  PPTP Ethernet UNI     record 0x46d2f8: init 0x421e98 · shutdown 0x421d6c · validate default 0x42a980 · update 0x421bbc;
 *                             actions Set/Get; get hooks attr 2 @0x421df0, attr 6 @0x421d94 (attr 7 has NONE)
 *   264 UNI-G                 record 0x471bc0: init default 0x42ade0 · shutdown default 0x42ae68 · update 0x42483c; Set/Get
 *   329 VEIP                  record 0x4798c0: init 0x426d48 · shutdown 0x426bb4 · validate 0x426c1c (a no-op) · update 0x426c48
 *   134 IP host config data   record 0x4606c0: init 0x418574 · shutdown 0x418308 · update 0x4183d0; Set/Get/Test(0x418110);
 *                             get hooks attr 2 @0x4189b0, 9 @0x41890c, 10 @0x418868, 11 @0x4187a4, 12 @0x418748,
 *                             13 @0x4186ec, 14 @0x418648, 15 @0x418228
 *   136 TCP/UDP config data   record 0x47b260: generic create 0x42a850 / delete 0x42a928, all hooks default
 *   137 Network address       record 0x47ac00: the same
 *   157 Large string          record 0x461d20: the same, shutdown 0x4194cc (a log only)
 *   347 IPv6 host config data record 0x460e70: init 0x418a00 · shutdown 0x419010 · validate 0x4189f4 (= default) · update
 *                             0x418d58 · table hook 0x418cfc; Set/Get/Test(0x4189f0); get hooks attr 2 @0x418b74,
 *                             4 @0x418b44, 12 @0x418bf8
 * The ONU-created classes (11/264/329/134/347) are made by the MIB template through mib_me_create_ex and the class's init_ex
 * (stock2's me_init needs the driver; the framework's legacy me_init_fn has no ctx). Their Set runs stock2's me_data_write @0x40afd8 (uni_data_write
 * below): is_data_updated (@0x40af44: ALWAYS true while the ME is being initialised, else a memcmp of each requested
 * attribute), the class validate, the class update(new data, attribute mask), and only then the store. */
#include "omcid_uni.h"
#include "omcid_alarm.h"   /* omcid_arc_interval_set (stock2 arc_interval_set 0x4291b4) */
#include "omcid_equip.h"   /* the ONE OMCC store (omcid_omcc_supports) */
#include "omcid_place.h"   /* whose services the router's port carries (lane_away) */
#include "omcid_present.h" /* the ports the model shows beyond the module's own */
#include "omcid_persona.h" /* a model's rows decide ME 347's */
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <sys/socket.h>
#if defined(__mips__)
#include "gpon/pon_hal.h"
#endif

static inline const char *iph_dev(void)
{
#if defined(__mips__)
	if (pon_hal_is_active())
		return PON_HAL_MGMT_IFNAME;
#endif
	return "host";
}

/* ================================================================================= attribute tables (DATA) */
static const struct me_attr pptp_attrs[] = {
	{  1, 1,  0, 1, 1, "Expected type" },
	{  2, 1,  1, 1, 0, "Sensed type" },
	{  3, 1,  2, 1, 1, "Auto detection config" },
	{  4, 1,  3, 1, 1, "Ethernet loopback config" },
	{  5, 1,  4, 1, 1, "Administrative state" },
	{  6, 1,  5, 1, 0, "Operational state" },
	{  7, 1,  6, 1, 0, "Configuration ind" },
	{  8, 2,  7, 1, 1, "Max frame size" },
	{  9, 1,  9, 1, 1, "DTE or DCE ind" },
	{ 10, 2, 10, 1, 1, "Pause time" },
	{ 11, 1, 12, 1, 1, "Bridged or IP ind" },
	{ 12, 1, 13, 1, 1, "ARC" },
	{ 13, 1, 14, 1, 1, "ARC interval" },
	{ 14, 1, 15, 1, 1, "PPPoE filter" },
	{ 15, 1, 16, 1, 1, "Power control" },
};
static const struct me_attr unig_attrs[] = {
	{ 1, 2, 0, 1, 1, "Config option status" },
	{ 2, 1, 2, 1, 1, "Administrative state" },
	{ 3, 1, 3, 1, 0, "Management capability" },
	{ 4, 2, 4, 1, 1, "Non-OMCI management id" },
};
static const struct me_attr veip_attrs[] = {
	{ 1,  1,  0, 1, 1, "Administrative state" },
	{ 2,  1,  1, 1, 0, "Operational state" },
	{ 3, 25,  2, 1, 1, "Interdomain name" },
	{ 4,  2, 27, 1, 1, "TCP/UDP pointer" },
	{ 5,  2, 29, 1, 0, "IANA assigned port" },
};
static const struct me_attr iph_attrs[] = {
	{  1,  1,   0, 1, 1, "IP options" },
	{  2,  6,   1, 1, 1, "MAC address" },
	{  3, 25,   7, 1, 1, "ONT identifier" },
	{  4,  4,  32, 1, 1, "IP address" },
	{  5,  4,  36, 1, 1, "Mask" },
	{  6,  4,  40, 1, 1, "Gateway" },
	{  7,  4,  44, 1, 1, "Primary DNS" },
	{  8,  4,  48, 1, 1, "Secondary DNS" },
	{  9,  4,  52, 1, 0, "Current address" },
	{ 10,  4,  56, 1, 0, "Current mask" },
	{ 11,  4,  60, 1, 0, "Current gateway" },
	{ 12,  4,  64, 1, 0, "Current primary DNS" },
	{ 13,  4,  68, 1, 0, "Current secondary DNS" },
	{ 14, 25,  72, 1, 0, "Domain name" },
	{ 15, 25,  97, 1, 0, "Host name" },
};
static const struct me_attr tcpudp_attrs[] = {
	{ 1, 2, 0, 1, 1, "Port id" },
	{ 2, 1, 2, 1, 1, "Protocol" },
	{ 3, 1, 3, 1, 1, "TOS/diffserv" },
	{ 4, 2, 4, 1, 1, "IP host pointer" },
};
static const struct me_attr netaddr_attrs[] = {
	{ 1, 2, 0, 1, 1, "Security pointer" },
	{ 2, 2, 2, 1, 1, "Address pointer" },
};
static const struct me_attr ip6h_attrs[] = {
	{  1,  1,   0, 1, 1, "IP options" },
	{  2,  6,   1, 1, 0, "MAC address" },
	{  3, 25,   7, 1, 1, "ONU identifier" },
	{  4, 16,  32, 1, 0, "IPv6 link local address" },
	{  5, 16,  48, 1, 1, "IPv6 address" },
	{  6, 16,  64, 1, 1, "Default router" },
	{  7, 16,  80, 1, 1, "Primary DNS" },
	{  8, 16,  96, 1, 1, "Secondary DNS" },
	{  9, 24, 112, 1, 0, "Current address table" },
	{ 10, 16, 136, 1, 0, "Current def router table" },
	{ 11, 16, 152, 1, 0, "Current DNS table" },
	{ 12, 25, 168, 1, 0, "DUID" },
	{ 13, 17, 193, 1, 1, "On-link prefix" },
	{ 14, 26, 210, 1, 0, "Curr on-link prfx tbl" },
	{ 15,  2, 236, 1, 1, "Relay agent options" },   /*@ OMCID-FIX(ipv6 host relay options): G.988's attribute 15 */
};

/*@ ======================================================================== default_me_validate (DATA/INFERENCE)
 * stock2 default_me_validate @0x42a980 checks each requested attribute by its descriptor's format: UINT (fmt 4) against
 * [min, max] (descriptor words 7/8), ENUM (fmt 6) against its code-point table, BF (fmt 2) against its valid-bit mask (word 9).
 * The limits/tables below are DATA (the descriptors of each record); the per-format rule is INFERENCE (the arms of the
 * jump table @0x42a9e4 were not decoded instruction by instruction — 4.5.0 num/enum/bf_validate's semantics assumed). */
enum { VR_UINT = 1, VR_ENUM, VR_BF };
struct vrule { u8 attr, kind; u16 max; const u16 *cp; u8 ncp; };
static const u16 cp_type[]   = { 0, 22, 23, 24, 47, 49, 243, 244, 245, 246, 247, 248, 249 };  /*@ @0x46d994 + G.988 10G */
static const u16 cp_auto[]   = { 0, 1, 2, 3, 4, 16, 17, 18, 19, 20, 32, 48 };              /*@ @0x46d97c */
static const u16 cp_loop[]   = { 0, 3 };                                                   /*@ @0x46d978 */
static const u16 cp_cfgind[] = { 0, 1, 2, 3, 4, 17, 18, 19 };                              /*@ @0x46d968 + G.988 10G */
static const u16 cp_dte[]    = { 0, 1 };                                                   /*@ @0x46d964 */
static const u16 cp_brip[]   = { 0, 1, 2 };                                                /*@ @0x46d95c */
#define CP(t) t, (u8)ARRAY_LEN(t)
static const struct vrule pptp_rules[] = {
	{ 1, VR_ENUM, 0, CP(cp_type) }, { 2, VR_ENUM, 0, CP(cp_type) }, { 3, VR_ENUM, 0, CP(cp_auto) },
	{ 4, VR_ENUM, 0, CP(cp_loop) }, { 5, VR_UINT, 1, NULL, 0 }, { 6, VR_UINT, 1, NULL, 0 },
	{ 7, VR_ENUM, 0, CP(cp_cfgind) }, { 9, VR_ENUM, 0, CP(cp_dte) }, { 11, VR_ENUM, 0, CP(cp_brip) },
	{ 12, VR_UINT, 1, NULL, 0 }, { 13, VR_UINT, 0xff, NULL, 0 }, { 14, VR_UINT, 1, NULL, 0 },
	{ 15, VR_UINT, 1, NULL, 0 },
};
static const struct vrule unig_rules[] = {
	{ 1, VR_BF, 0x7000, NULL, 0 }, { 2, VR_UINT, 1, NULL, 0 }, { 3, VR_UINT, 2, NULL, 0 },
};
static const struct vrule iph_rules[] = { { 1, VR_BF, 0x0f, NULL, 0 } };
static const struct vrule ip6h_rules[] = { { 1, VR_UINT, 0x0f, NULL, 0 } };

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static u16 vrules_check(const struct me_class *cls, const struct vrule *r, u32 nr, const u8 *d)
{
	u16 bad = 0;
	for (u32 i = 0; i < nr; i++) {
		const struct me_attr *at = attr_of(cls, r[i].attr);
		u32 v;
		bool ok = true;
		if (!at)
			continue;
		v = at->size == 2 ? get_be16(d + at->offset) : d[at->offset];
		if (r[i].kind == VR_UINT) {
			ok = v <= r[i].max;
		} else if (r[i].kind == VR_BF) {
			ok = (v & ~(u32)r[i].max) == 0;
		} else {
			ok = false;
			for (u8 k = 0; k < r[i].ncp; k++)
				if (r[i].cp[k] == v)
					ok = true;
		}
		if (!ok)
			bad |= (u16)(0x8000u >> (r[i].attr - 1));
	}
	return bad;
}

/* ================================================================================ the group's per-class ops */
struct uni_ops {
	u16 class_id;
	int  (*init)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init);
	int  (*update)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing);
	void (*shutdown)(struct omci_ctx *ctx, struct mib *mib, struct me *me);
	void (*refresh)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask);   /* the get hooks */
	const struct vrule *rules;
	u32 nrules;
	bool no_validate;   /*@ VEIP: its validate @0x426c1c is a no-op */
};
static const struct uni_ops *ops_of(u16 class_id);
/*@ the framework's hooks (merge 2026-10-13): the MIB template path (init_ex) and every teardown — Delete, a failed create,
 * the MIB rebuild (shutdown_ex) — reach the ops below, so the framework needs no knowledge of this group */
static enum omci_result uni_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
static void uni_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me);
/* and the update another class's walk re-runs (stock2 me_refresh 0x40b6a0 -> me_update with every valid attribute) */
static enum omci_result uni_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask);

static u16 all_attrs_mask(const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; i < cls->nattr; i++)
		m |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return m;
}

/*@ stock2 me_data_write @0x40afd8 for this group's classes. Returns 0, or -7 (OMCI_ERROR_INVALID_ME_ATTR — a validate
 * failure; *exec gets the failing requested attributes), or the update's error. */
static int uni_data_write(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing,
			  u16 *exec)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	const struct me_class *cls = me->cls;
	u16 held = me->held;
	int rc = 0;
	*exec = 0;
	if (!ops || !cls)
		return -1;
	if (!initializing && omcid_me_changed(me, nd, mask) == 0)
		return 0;   /* is_data_updated false: no update, nothing stored */
	if (!ops->no_validate) {
		u16 bad = vrules_check(cls, ops->rules, ops->nrules, nd) & mask;
		if (bad) {
			*exec = bad;
			return -7;
		}
	}
	me->held &= (u16)~mask;
	if (ops->update)
		rc = ops->update(ctx, mib, me, nd, mask, initializing);
	if (rc != 0) {
		me->held = held;
		return rc;
	}
	memcpy(me->data, nd, cls->data_size);
	return 0;
}

/*@ stock2 me_validate for the group's classes (record +0x608: PPTP / UNI-G / IP host / IPv6 host = default_me_validate
 * @0x42a980 over the record's limits, the vrules above; VEIP's @0x426c1c is a no-op): EVERY attribute of the candidate
 * image is checked and *exec_mask gets the failures. uni_set runs the same check inside uni_data_write; this hook is what
 * the framework's generic writers call — the command pipe's meads (stock2 me_attr_write -> me_data_write, whose validate
 * answers "Can't set" -> -7) and the ubus listener's me_attr_update. DATA (test/cli_xdiff.py, 2026-10-14): stock2 answered
 * -7 to `meads 11 257 12 02` (ARC max 1), `meads 11 257 3 05` (not an auto-detect code point) and `meads 134 0 1 10`
 * (IP options outside 0x0f); without this hook ours stored the first and third and failed the second in the update. */
static enum omci_result uni_validate_ex(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
					u16 *exec_mask)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	u16 bad;
	(void)ctx;
	(void)mib;
	if (!ops || ops->no_validate || !me->cls)
		return OMCI_MR_OK;
	bad = vrules_check(me->cls, ops->rules, ops->nrules, data);
	*exec_mask |= bad;
	return bad ? OMCI_MR_PARAM_ERR : OMCI_MR_OK;
}

/*@ the Set response body (DATA: stock2 set_action_handle @0x42a154 — result, optional-attribute mask, attribute execution
 * mask; the same layout omcid_me_datapath.c's dp_set emits) */
static void set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec);
}

/* Set for the ONU-created classes: the shared Set front (an invalid / not-supported / read-only attribute -> ATTR_FAILED with
 * the requested mask, a short message -> PROC_ERR), then uni_data_write; a validate failure -> PARAM_ERR + the failing attributes, an
 * update failure -> PROC_ERR (4.5.0 set_action_handle: OMCI_MR_CMD_ERROR); success bumps the MIB data sync. */
static enum omci_result uni_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0;
	enum omci_result r;
	int rc;
	/*@ the shared front of stock2's Set (omcid_me_base.c omcid_set_front, 2026-10-14): length, every requested attribute's
	 * permission first (invalid / not supported / not writable -> 9), then the unpack @0x40a9d4 of the content into the image,
	 * which refuses a content shorter than the mask claims (@0x40aa74 -> -2) and the handler answers 1, PROCESSING ERROR
	 * (@0x429f1e). Measured in cli_xdiff 2026-10-14: a Set 134 with mask 0xb400 (the attributes need 34 bytes, a baseline
	 * frame carries 30) -> stock2 1; ours answered 3 (the difffuzz finding Set_134_0x0_s1_o3) */
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	rc = uni_data_write(ctx, mib, me, stage, mask, false, &exec);
	if (rc == -7) {
		set_rsp(rsp, OMCI_MR_PARAM_ERR, exec);
		return OMCI_MR_PARAM_ERR;
	}
	if (rc != 0) {
		/*@ the class's me_update failed: result 3 with the WHOLE Set mask as the execution mask, the MIB unchanged (DATA:
		 * stock2's one Set core 0x429e24 — actions[8] = 0x42a155 in all 94 records with a Set, 11/134/264/329/347 included —
		 * `lw v1,432(sp)` / `li v0,3; sb` / `sh s1` @0x42a032-0x42a03e). TASKS #630: this answered 1 + exec 0 */
		set_rsp(rsp, OMCI_MR_PARAM_ERR, mask);
		return OMCI_MR_PARAM_ERR;
	}
	set_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* Get: run the class's get hooks for the requested attributes (into me.data), then the generic Get. A failed hook keeps
 * the stored value (INFERENCE: stock answers the attribute as failed; the value it would carry is not decoded). */
static enum omci_result uni_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	/*@ every getter, once per requested attribute (stock2 get_handle_helper 0x429aec -> me_data_read per attribute;
	 * framework merge 2026-10-14 — this ran the requested attributes' getters once) */
	if (ops && ops->refresh && req->content_len >= 2)
		for (u32 i = omcid_get_read_count(me, get_be16(req->content), req->extended); i > 0; i--)
			ops->refresh(ctx, mib, me, 0xffffu);
	return omci_generic_get(ctx, mib, me, req, rsp);
}

/*@ Test (G.988 action 18) on 134 / 347: stock2's handlers @0x418110 / @0x4189f0 are `jr ra; li v0,0` — nothing is done
 * and the response content stays as built (result byte 0). INFERENCE: the dispatcher sends that zero response. */
static enum omci_result uni_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib; (void)me; (void)req;
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/*@ stock2's circuit-pack lookup (@0x40cb90 with class 6, attribute 1, the type byte): a walk over EVERY circuit pack whose
 * callback (0x40b7ec) reads attribute 1 through me_attr_get — the whole ME through its get handlers, so each circuit pack
 * read costs its GTC serial-number getter (DATA: the startup stream's 0x40080314 rows) — the first match kept; then its
 * Administrative state (attr 6) through me_attr_get again (@0x421cec). Returns true when found. */
static bool circuit_pack_admin(struct omci_ctx *ctx, struct mib *mib, u8 type, u8 *admin)
{
	struct me *hit = NULL;
	for (struct me *p = mib_me_next(mib, 6, NULL); p; p = mib_me_next(mib, 6, p)) {
		u8 t = 0;
		if (omcid_me_attr_get(ctx, mib, p, 1, &t, 1) == 0 && t == type && !hit)
			hit = p;
	}
	if (!hit)
		return false;
	if (omcid_me_attr_get(ctx, mib, hit, 6, admin, 1) != 0)
		return false;
	if (hit->held & 0x0400u)
		*admin = 0;
	return true;
}

static struct { u32 gen; bool off; } g_lane;   /* the router's port as a lock left it, in this MIB */

/* the ME of the module's own UNI-side point */
static struct me *lane_own(struct mib *mib)
{
	struct me *p = mib_me_next(mib, 11, NULL);
	return p ? p : mib_me_next(mib, 329, NULL);
}

/* are the services elsewhere than on the module's own port `inst`? */
static bool lane_away(struct mib *mib, u16 inst)
{
	const struct me *own = lane_own(mib);
	u16 c, i;
	return own && own->instance == inst && omcid_place_routed_from(mib, &c, &i);
}

/* the lock (or its end) of LAN port ME `inst`: the driver's requests, and what the router's port was left in */
static int lane_lock(struct omci_ctx *ctx, struct mib *mib, u16 inst, bool lock)
{
	const struct me *own = lane_own(mib);
	int rc;
	if (lane_away(mib, inst))
		return 0;
	rc = lock ? omci_api_pptp_ethernet_uni_disabled(ctx, inst) : omci_api_pptp_ethernet_uni_enabled(ctx, inst);
	if (rc == 0 && own && own->instance == inst) {
		g_lane.gen = mib->gen;
		g_lane.off = lock;
	}
	return rc;
}

/* does the OLT hold the module's own port locked (its ME 11, the UNI-G beside it, its VEIP)? */
static bool lane_own_locked(struct mib *mib, u16 inst)
{
	const struct me *p = mib_me_find(mib, 11, inst), *g = mib_me_find(mib, 264, inst), *v = mib_me_find(mib, 329, inst);
	return (p && p->data[4] == 1 && !(p->held & 0x0800u)) || (g && g->data[2] == 1 && !(g->held & 0x4000u)) ||
	       (v && v->data[0] == 1 && !(v->held & 0x8000u));
}

/* did the OLT lock the port the model shows? A model may state that the port STARTS locked: the OLT reads that, and it closes nothing (as
 * a template's lock of the module's own port: omcid_me_hold) */
static bool shown_locked(u16 cls, u16 inst)
{
	const struct omcid_present_ent *e = omcid_present_find(cls, inst);
	const struct me_class *k = e ? e->me.cls : NULL;
	const u8 n = cls == 11 ? 5 : 1;
	for (u8 i = 0; k && (e->wrote & omci_attr_bit(n)) && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return e->me.data[k->attrs[i].offset] == 1;
	return false;
}

void omcid_uni_lane_follow(struct omci_ctx *ctx, struct mib *mib)
{
	const struct me *own = mib ? lane_own(mib) : NULL;
	u16 cls = 0, inst = 0;
	bool off;
	int rc;
	if (!ctx || !own)
		return;
	if (g_lane.gen != mib->gen) {
		g_lane.gen = mib->gen;
		g_lane.off = false;
	}
	off = omcid_place_routed_from(mib, &cls, &inst) ? shown_locked(cls, inst) : lane_own_locked(mib, own->instance);
	if (off == g_lane.off)
		return;
	rc = off ? omci_api_pptp_ethernet_uni_disabled(ctx, own->instance) : omci_api_pptp_ethernet_uni_enabled(ctx, own->instance);
	if (rc == 0)
		g_lane.off = off;
}

/* ============================================================================ 11 PPTP Ethernet UNI ========= */
#define PPTP_FRAME_FULL 1518u
static int pptp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	u16 frame = get_be16(nd + 7), held;
	(void)initializing;
	if ((mask & 0xb9ffu) == 0)
		return 0;
	held = omcid_me_hold(mib, me, (u16)((nd[3] ? 0x1000u : 0) | (nd[4] == 1 ? 0x0800u : 0) | (frame < PPTP_FRAME_FULL ? 0x0100u : 0) |
					    (nd[15] ? 0x0004u : 0)));
	if (omci_api_pptp_ethernet_uni_update(ctx, me->instance, nd[0], nd[2], held & 0x1000u ? 0 : nd[3],
					      held & 0x0100u ? PPTP_FRAME_FULL : frame, nd[9], get_be16(nd + 10), nd[12],
					      held & 0x0004u ? 0 : nd[15], nd[16]) != 0)
		return -13;
	if (mask & 0x0800u) {
		if (nd[4] == 1 && !(held & 0x0800u)) {
			if (lane_lock(ctx, mib, me->instance, true) != 0)
				return -13;   /* "Can't lock port" */
		} else {
			u8 unig_admin = 0, cp_admin = 0;
			struct me *g = mib_me_find(mib, 264, me->instance);
			if (g)
				(void)omcid_me_attr_get(ctx, mib, g, 2, &unig_admin, 1);
			if (g && (g->held & 0x4000u))
				unig_admin = 0;
			(void)circuit_pack_admin(ctx, mib, 47, &cp_admin);
			if (unig_admin == 0 && cp_admin == 0 &&
			    lane_lock(ctx, mib, me->instance, false) != 0)
				return -13;   /* "Can't unlock port" */
		}
	}
	if (mask & 0x0018u) {
		me->data[13] = nd[13];
		return omcid_arc_interval_set(ctx, me, nd[14]);
	}
	return 0;
}

/*@ me_init (DATA: stock2 @0x421e98): no init data -> -3; LAN not available -> the ME is HIDDEN (flags bit 0 @0x421eec);
 * the ARC context (attrs 12/13: the alarm group's class table, omcid_alarm.c); omci_api_pptp_ethernet_uni_create (failure -> -13: CORRECTED,
 * MrLenin returned success); me_data_write with every attribute (an error returned); then the 802.1x port to OPEN
 * (omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(me_id, 0, 3), failure -> -13: CORRECTED, MrLenin only logged). */
static int pptp_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	u16 exec;
	int rc;
	if (!init)
		return -3;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me->instance))
		me->flags |= OMCID_ME_F_HIDDEN;
	if (omci_api_pptp_ethernet_uni_create(ctx, me->instance) != 0)
		return -13;
	rc = uni_data_write(ctx, mib, me, init, all_attrs_mask(me->cls), true, &exec);
	if (rc != 0)
		return rc;
	if (omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(ctx, me->instance, 0, 3, 0, 0, 0) != 0)
		return -13;
	return 0;
}

/*@ me_shutdown (DATA: stock2 @0x421d6c): omci_api_pptp_ethernet_uni_destroy; an error is logged (-13). */
static void pptp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_pptp_ethernet_uni_destroy(ctx, me->instance);
}

/*@ the get hooks (DATA): attr 2 Sensed type @0x421df0 = the Expected type when that is non-zero, else the driver's
 * (omci_api_pptp_ethernet_uni_sensed_type_get); attr 6 Operational state @0x421d94 = omci_api_..._oper_state_get. */
static void pptp_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	u8 v;
	(void)mib;
	if (mask & 0x4000u) {
		if (me->data[0] != 0)
			me->data[1] = me->data[0];
		else if (omci_api_pptp_ethernet_uni_sensed_type_get(ctx, me->instance, &v) == 0)
			me->data[1] = v;
	}
	if ((mask & 0x0400u) && omci_api_pptp_ethernet_uni_oper_state_get(ctx, me->instance, &v) == 0)
		me->data[5] = v;
}

/* ===================================================================================== 264 UNI-G ============ */
/*@ me_update (DATA: stock2 @0x42483c): only an Administrative-state change (mask 0x4000) acts. (stock2's lock bit in the flags
 * has no reader: not kept, W1433 AU6.) The NEW admin state is written into this ME's data FIRST (`sb v0,2(a0)` @0x424892, so the PPTP's own unlock check sees
 * it); then the PPTP Ethernet UNI of the same instance: lock -> _disabled (failure -13), unlock -> that ME re-runs its whole
 * update on its current data (me_refresh @0x40b6a0: me_update with every valid attribute); then a PPTP POTS UNI (53) of the
 * same instance (mib_me_find @0x4248ee; the voice templates pair UNI-G 0x0601 / 0x0602 with ME 53 0x0601 / 0x0602): lock ->
 * only the warning "Can't lock port, VoIP disabled" (0x4247f4 @0x424904, no action); unlock -> me_refresh under its ME lock
 * (@0x424918; a non-zero result returned, @0x42492c -> 0x424976); then the same for a PPTP xDSL UNI part 1 (98, @0x424936;
 * a lock warns "Can't lock port, xDSL disabled") — no model class, so that lookup misses as on every stock2 MIB here. */
static int unig_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	struct me *p;
	u16 held;
	(void)initializing;
	if (!(mask & 0x4000u))
		return 0;
	held = omcid_me_hold(mib, me, nd[2] == 1 ? 0x4000u : 0);
	me->data[2] = nd[2];
	p = mib_me_find(mib, 11, me->instance);
	if (p) {
		if (nd[2] == 1 && !held) {
			if (lane_lock(ctx, mib, p->instance, true) != 0)
				return -13;
		} else {
			int rc = pptp_update(ctx, mib, p, p->data, all_attrs_mask(p->cls), false);
			if (rc != 0)
				return rc;
		}
	}
	/*@ 53 PPTP POTS UNI (stock2 @0x4248ee-0x42492c; omcid_me_pots.c): unlock -> its refresh; lock -> a warning only */
	p = mib_me_find(mib, 53, me->instance);
	if (p && nd[2] != 1 && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)
		return -13;
	/*@ 98 PPTP xDSL UNI part 1 (@0x424936): not a model class -> the lookup misses */
	return 0;
}

/*@ default me_init (DATA: stock2 @0x42ade0): me_data_write(init data or zeros, every attribute). */
static int default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	u8 buf[OMCID_ME_DATA_MAX];
	u16 exec;
	memset(buf, 0, sizeof buf);
	if (init)
		memcpy(buf, init, me->cls->data_size);
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

/* ======================================================================================= 329 VEIP ========== */
/*@ me_update (DATA: stock2 @0x426c48): only an Administrative-state change (mask bit 15) acts (stock2 also sets / clears flags bit 16, which
 * nothing reads: not kept, W1433 AU6). 1 (lock): omci_api_pptp_ethernet_uni_DISABLED(me_id) (failure -> -13 "Can't lock
 * port"). Otherwise: the first
 * circuit pack of type 48 (the VEIP circuit pack, data_1v_8q.ini l.62) read for its admin state; unlocked (or absent) ->
 * omci_api_pptp_ethernet_uni_ENABLED(me_id) (failure -> -13 "Can't unlock port").
 * ⚠ REFUTED: SPEC_me_handlers §329 / MrLenin's 8311 tree "always force-UNLOCK" — stock2 honours the lock.
 * ⚠ The VEIP drives the PPTP Ethernet UNI functions with ITS OWN id: they resolve through the PPTP map (27), which holds
 * that id only because stock2's VEIP templates also create a HIDDEN PPTP Ethernet UNI of the same instance ("? 11 0x0101",
 * data_1v_8q.ini l.53). Without it _enabled misses (OMCI_API_NOT_FOUND) and the VEIP's init fails — as stock2's would. */
static int veip_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	(void)initializing;
	if (!(mask & 0x8000u))
		return 0;
	if (!omcid_me_hold(mib, me, nd[0] == 1 ? 0x8000u : 0) && nd[0] == 1)   /* (a template's lock: not driven) */
		return lane_lock(ctx, mib, me->instance, true) != 0 ? -13 : 0;
	{
		u8 cp_admin = 0;
		(void)circuit_pack_admin(ctx, mib, 48, &cp_admin);
		if (cp_admin != 0)
			return 0;
	}
	return lane_lock(ctx, mib, me->instance, false) != 0 ? -13 : 0;
}

/*@ me_init (DATA: stock2 @0x426d48): me_data_write FIRST (the update runs with every attribute), THEN
 * omci_api_veip_create (failure -> -13). */
static int veip_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	int rc = default_init(ctx, mib, me, init);
	if (rc != 0)
		return rc;
	return omci_api_veip_create(ctx, me->instance) != 0 ? -13 : 0;
}

/*@ me_shutdown (DATA: stock2 @0x426bb4): omci_api_veip_destroy; failure logged (-13). */
static void veip_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_veip_destroy(ctx, me->instance);
}

/* =================================================================== the UCI read and netifd helpers (134 and 347) == */
/*@ ================================================================================================ THE IP HOST ====
 * stock2 binds an IP host by its NUMBER — ip_host_ifname_get @0x4183a0: instance 0 -> "host", 1 -> "lan" (table @0x4606a0), any
 * other trips assert("instance_id < 2") (0x460570), an ABORT of the daemon (OMCID-FIX(ip host ifname assert): ours never asserts).
 * OMCID-FIX(one ip host) (r684 part IH1, TASKS #825): ONE ME 134 instance is THE IP HOST of the module, bound to the `host`
 * interface — its UCI section (the init reads the owner's values) and its DEVICE (the Get hooks read the kernel's view: the MAC,
 * the current addresses); the OLT's addressing of it goes to netifd's dynamic interface OMCID_NET_IPHOST on that device
 * (omcid_net_ops.h, OMCID-FIX(ip host via netifd)). THE RULE, one for every MIB: the lowest-numbered instance the OLT is SHOWN
 * (in the MIB upload: omcid_me_uploaded, the snapshot's own test) that can have an interface, else the lowest one that can have
 * one. It cannot when gpon.onu.ip_hosts added it (OMCI_ME_F_NO_IF, OMCID-FIX(ip hosts option)) or its template line is
 * inactive ('*': no hook runs). Under the module templates and almost every model that is instance 0; under the PTIN-family
 * models the operator's gateway uploads ONE IP host, instance 1, carrying its own MAC (W1062 FGW6, W1235 GR141DG) — bound by the
 * same rule. Every other instance is answered and stores what the OLT sets, bound to nothing: stock2's "lan" binding would let
 * an OLT's Set rewrite and restart the LAN side (our image has no network.lan; the logical LAN is lct, board.d 02_network), and
 * the stick carries no IP stack for a provider's extra connection (its router does) — the OEMs' several IP hosts are several
 * hosts, each its own MAC and addressing (W1334_parts/IH1.md §0), which one netdev cannot be. ME 347 binds every instance (ip6h_*).
 * WHO DECIDES (stored in struct mib: iphost / iphost_bound): a 134's init claims it when it ranks first among the instances made
 * so far (a build's inits read network.host into the instance they always did); every MIB build settles it over the whole MIB
 * (omcid_iphost_settle, mib_reset_ex — an instance the rest of the build ranked first takes it there, with the init's read);
 * an instance it leaves holds what an unbound one holds (iph_move: its image as built with no interface, the OLT's interface
 * removed if its addressing was in force — struct mib `iphost_handed`, the one fact the host's carrier back reads);
 * the bound instance's shutdown drops it, and at a single Delete — never in a teardown of the MIB (struct mib `teardown`,
 * mib_destroy_ex) — the next one by the rule is bound, and what the OLT wrote into it is handed to netifd at once (iph_shutdown).
 * WHO READS IT: iph_ifname (every 134 hook below), omcid_iphost_link_up, omcid_ifevent (the instance an ifup refreshes, its
 * shadow), the placement's management VLAN (omcid_place.c: its LOCAL ME 47 / 171 point at it), the ip_hosts count (omcid_mibfile.c), omcid's API (mib.state / mib.dump `iphost`: rpcd luci.gpon iphost, the MIB page). */
static bool iph_can_bind(const struct me *me)
{
	return me && me->class_id == 134u && !(me->flags & (OMCI_ME_F_NO_IF | OMCI_ME_F_INACTIVE));
}

/* a ranks before b (both can bind): the one shown first, then the lower number */
static bool iph_before(struct mib *mib, const struct me *a, const struct me *b)
{
	bool sa = omcid_me_uploaded(mib, a), sb = omcid_me_uploaded(mib, b);
	return sa != sb ? sa : a->instance < b->instance;
}

/* THE RULE over the MIB as it stands (`skip`, an instance going away, left out) */
static struct me *iph_pick(struct mib *mib, const struct me *skip)
{
	struct me *best = NULL;
	for (struct me *me = mib_me_next(mib, 134, NULL); me; me = mib_me_next(mib, 134, me))
		if (me != skip && iph_can_bind(me) && (!best || iph_before(mib, me, best)))
			best = me;
	return best;
}

struct me *omcid_iphost_pick(struct mib *mib)
{
	return mib ? iph_pick(mib, NULL) : NULL;
}

struct me *omcid_iphost_me(struct mib *mib)
{
	struct me *me = mib && mib->iphost_bound ? mib_me_find(mib, 134, mib->iphost) : NULL;
	return iph_can_bind(me) ? me : NULL;
}

static void iph_bind(struct mib *mib, const struct me *me)
{
	mib->iphost_bound = me != NULL;
	mib->iphost = me ? me->instance : 0;
}

/* "host" for THE IP host, NULL for every other instance (no interface) */
static const char *iph_ifname(const struct mib *mib, const struct me *me)
{
	return mib && mib->iphost_bound && iph_can_bind(me) && me->instance == mib->iphost ? iph_dev() : NULL;
}

/*@ OMCID-FIX(ip host via netifd) (TASKS #675, port_scoping/a4_specs/W1019_iphost_netifd.md): stock2 wrote the OLT's
 * addressing into network.host / host6 with libuci and uci_save (an uncommitted /tmp/.uci delta, which netifd loads on
 * `network reload`), then ran `ifup`; its shutdown reverted the whole network package. That put the OLT's runtime state in
 * the owner's configuration store: LuCI listed it as unsaved changes, an unrelated Save & Apply committed it to flash (where
 * it outlived the MIB reset meant to clear it), and the revert threw away whatever the owner had staged in network. Ours
 * hands it to netifd as a DYNAMIC interface (`network add_dynamic`, replaced by the next one of that name) on device @host,
 * and removes it (`network.interface.<name> remove`) — nothing touches /etc/config or /tmp/.uci. Asynchronous: omcid's
 * loop sends it, the OLT's Set answer never waits for netifd. */
static void net_set(const char *name, const struct omcid_net_opt *o, u32 n)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->net_set)
		(void)h->net_set(h->user, name, o, n);   /* a refusal is logged by the daemon's hook (omcid_sys_uni.c) */
}

static void net_remove(const char *name)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->net_remove)
		(void)h->net_remove(h->user, name);
}

static long host_uci_get(const char *path, char *out, u32 cap)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	out[0] = 0;
	if (!h || !h->uci_get)
		return -1;
	return h->uci_get(h->user, path, out, cap);
}

/*@ parse "a.b.c.d[/n]" (the ucimap ip parse @0x42895c accepts a prefix; INFERENCE: the address is kept, the prefix dropped) */
static bool parse_quad(const char *s, u8 out[4])
{
	u32 v[4] = { 0 };
	for (int i = 0; i < 4; i++) {
		u32 n = 0, digits = 0;
		while (*s >= '0' && *s <= '9') {
			n = n * 10u + (u32)(*s - '0');
			s++;
			if (++digits > 3)
				return false;
		}
		if (!digits || n > 255)
			return false;
		v[i] = n;
		if (i < 3) {
			if (*s != '.')
				return false;
			s++;
		}
	}
	if (*s && *s != '/' && *s != ' ')
		return false;
	for (int i = 0; i < 4; i++)
		out[i] = (u8)v[i];
	return true;
}

/* ============================================================================== 134 IP host config data ==== */
/* The OLT's IPv4 addressing of THE IP host as netifd options: omcid_iph_cfg_build (omcid_net_cfg.c — the options, their
 * offsets, the client id's form). */

/* hand an OLT Set's addressing of THE IP host to netifd (or remove the interface when it holds none); struct mib
 * `iphost_handed` says which (r684 part IH2: what the host's carrier back hands over again) */
static void iph_apply(struct mib *mib, const u8 *nd)
{
	struct omcid_iph_cfg c;
	mib->iphost_handed = omcid_iph_cfg_build(&c, nd);
	if (mib->iphost_handed)
		net_set(OMCID_NET_IPHOST, c.o, c.n);
	else
		net_remove(OMCID_NET_IPHOST);
}

/* the OLT's interface removed (THE IP host goes, or moves): nothing of the OLT's addressing is in force */
static void iph_unhand(struct mib *mib)
{
	net_remove(OMCID_NET_IPHOST);
	mib->iphost_handed = false;
}

/* THE IP host's stored addressing handed to netifd (nothing when it holds none): the host's carrier back while it is in force,
 * and a pass-on (iph_shutdown) */
static void iph_hand_stored(struct mib *mib, const struct me *me)
{
	struct omcid_iph_cfg c;
	if (omcid_iph_cfg_build(&c, me->data)) {
		net_set(OMCID_NET_IPHOST, c.o, c.n);
		mib->iphost_handed = true;
	}
}

/*@ me_update (DATA: stock2 @0x4183d0). An instance with no interface (every one but THE IP host, above): nothing. Nothing either unless the mask
 * holds an attribute it writes (mask & ~0x40fa: IP options, ONT identifier, IP address, mask, gateway, primary/secondary DNS,
 * domain, host name — DNS, domain and host name are in the mask test but never sent). Then stock2's UCI write + ifup; ours:
 * the image's addressing to netifd (iph_apply, OMCID-FIX(ip host via netifd)). At init (the MIB build, a MIB reset's
 * re-create) nothing at all: there is no OLT state yet — OMCID-FIX(ip host init no stage) (stock2 wrote its just-read image
 * back: proto 'static' + 0.0.0.0 into network.host, TASKS #674). */
static int iph_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	(void)ctx;
	/* whether the OLT itself configured this IP host's addressing — its Set naming IP options (attr 1) or
	 * the IP address (attr 4) left DHCP on or an address — the addressing the builder hands netifd, omcid_iph_addressed —
	 * (OMCI_ME_F_OLT_ADDR, read by the placement: omcid_place.h R8; ME 347's on the same terms, ip6h_update). Before the
	 * interface test: an instance with no interface is still the OLT's to address */ /*@ TASKS #717 (W1123) */
	if (!initializing && mib && mib->origin == OMCID_ORIGIN_OLT && (mask & 0x9000u)) {
		if (omcid_iph_addressed(nd))
			me->flags |= OMCI_ME_F_OLT_ADDR;
		else
			me->flags &= ~OMCI_ME_F_OLT_ADDR;
	}
	if (!iph_ifname(mib, me))
		return 0;
	if ((mask & 0xbf06u) == 0)
		return 0;
	if (initializing)
		return 0;
	iph_apply(mib, nd);
	return 0;
}

/* netifd's `ifup` of interface `host` (its carrier back — host's carrier follows O5): netifd REMOVES a dynamic interface whose
 * link went down (interface.c: IFC_REMOVE on teardown of a dynamic interface), so the OLT's addressing is handed over again
 * from the ME's stored attributes (omcid_ifevent.c calls this) — only while the OLT's addressing of THE IP host is in force
 * (struct mib `iphost_handed`, r684 part IH2): nothing when the OLT configured none, nor for an image the init read (the owner's
 * network.host: the init is not the OLT's, iph_update). */
void omcid_iphost_link_up(struct mib *mib)
{
	struct me *me = omcid_iphost_me(mib);   /* THE IP host (above) */
	if (me && mib->iphost_handed)
		iph_hand_stored(mib, me);
	omcid_ip6host_link_up(mib);
}

/*@ me_init (DATA: stock2 @0x418574): the attributes start zero; for instance 0/1 the network.<ifname> section is read: ipaddr
 * -> IP address, netmask -> Mask, gateway -> Gateway, host_name -> Host name, clientid -> ONT identifier (proto is NOT read:
 * IP options stays 0); then me_data_write with every attribute (so the update writes UCI and runs ifup). Ours reads
 * network.host for THE IP host alone (OMCID-FIX(one ip host): the instance claims it here when it ranks first — iph_image
 * is also what omcid_iphost_settle writes into an instance the rest of a build ranked first).
 * OMCID-FIX(ip host init strcpy): stock2 strcpy()s host_name / clientid into the 25-byte attributes with no bound — a
 * longer UCI value overflows the on-stack image (122 B) of the ME. Ours copies at most 25 bytes. */
static int iph_image(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 buf[OMCID_ME_DATA_MAX];
	const char *ifn = iph_ifname(mib, me);
	u16 exec;
	memset(buf, 0, sizeof buf);
	if (ifn) {
		static const struct { const char *opt; u16 off; } q[] = { { "ipaddr", 32 }, { "netmask", 36 }, { "gateway", 40 } };
		char path[64], val[96];
		for (u32 i = 0; i < ARRAY_LEN(q); i++) {
			snprintf(path, sizeof path, "network.%s.%s", ifn, q[i].opt);
			if (host_uci_get(path, val, sizeof val) >= 0)
				(void)parse_quad(val, buf + q[i].off);
		}
		snprintf(path, sizeof path, "network.%s.host_name", ifn);
		if (host_uci_get(path, val, sizeof val) >= 0)
			memcpy(buf + 97, val, strnlen(val, 25));
		snprintf(path, sizeof path, "network.%s.clientid", ifn);
		if (host_uci_get(path, val, sizeof val) >= 0)
			memcpy(buf + 7, val, strnlen(val, 25));
	}
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

/* THE IP HOST moves to `to` (a claim, the settle; NULL: none). The instance it leaves holds what an unbound instance holds — its
 * image as an instance with no interface is built (no network.host value of the owner's stays in it) — and nothing of the OLT's
 * addressing stays in force for it on netifd (r684 part IH2) */
static void iph_move(struct omci_ctx *ctx, struct mib *mib, struct me *to)
{
	struct me *from = omcid_iphost_me(mib);
	iph_bind(mib, to);
	if (!from || from == to)
		return;
	if (mib->iphost_handed)
		iph_unhand(mib);
	(void)iph_image(ctx, mib, from);   /* (unbound now: iph_ifname reads no interface) */
}

static int iph_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	struct me *cur = omcid_iphost_me(mib);
	(void)init;   /* stock2 ignores the template's values (`134 0` carries none) */
	if (mib && iph_can_bind(me) && (!cur || iph_before(mib, me, cur)))
		iph_move(ctx, mib, me);   /* THE IP HOST claimed (above) */
	return iph_image(ctx, mib, me);
}

/*@ the end of every MIB build (mib_reset_ex): THE IP HOST by the rule over the whole MIB. A claim the rest of the build overtook
 * (an instance shown, or numbered lower, made after it) moves to the instance the rule picks, which gets the init's read of
 * network.host; the instance left is re-imaged as unbound (iph_move; in a shipped build the init's claim always stands: IH1.md §3) */
void omcid_iphost_settle(struct omci_ctx *ctx, struct mib *mib)
{
	struct me *want = iph_pick(mib, NULL);
	if (want == omcid_iphost_me(mib) && (want != NULL) == mib->iphost_bound)
		return;
	iph_move(ctx, mib, want);
	if (want)
		(void)iph_image(ctx, mib, want);
}

/*@ me_shutdown (DATA: stock2 @0x418308 -> @0x428a88): stock2 reverted the WHOLE "network" package (every unsaved network
 * delta, the owner's too). Ours: the OLT's dynamic interface removed at once — a MIB reset, a Delete or omcid's exit takes
 * the OLT's address off the stick (OMCID-FIX(ip host via netifd)); nothing else in network is touched. */
static void iph_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx;
	if (!iph_ifname(mib, me))
		return;   /*@ OMCID-FIX(one ip host): an instance with no interface handed nothing to netifd */
	iph_unhand(mib);
	/* THE IP HOST goes with it. In a teardown of the MIB (mib_destroy_ex: the exit, a re-registration, a MIB reset — the next
	 * build settles it) none is bound anew: every instance after it would take the binding in turn and remove omci_host again
	 * (r684 part IH2). At a single Delete (the MIB lives on: the command pipe's — ME 134 has no OLT Create / Delete) the next one
	 * by the rule is bound, and what the OLT wrote into it is in force at once: the IP host the OLT is shown is the one it
	 * addressed, and a Set of the value it already holds would be no update (uni_data_write), so waiting for the OLT's next Set
	 * could leave its addressing running nowhere for good (r684 part IH2, the pass-on) */
	if (mib->teardown) {
		iph_bind(mib, NULL);
		return;
	}
	me = iph_pick(mib, me);
	iph_bind(mib, me);
	if (me)
		iph_hand_stored(mib, me);
}

/*@ /etc/resolv.conf (DATA: stock2 @0x418170): after the line "# Interface <ifname>" ("# Interface %64s" 0x4604e4), the n-th
 * "nameserver a.b.c.d" line (0x4604f8; index 0 = the first, any other index = the second). The scan does NOT stop at the
 * next "# Interface" header (kept faithful: netifd writes one block per interface, so a later block's server can be taken
 * when this one has fewer). Not found / no file -> zeros. */
static bool next_line(const char **p, const char *end, char *line, u32 cap)
{
	u32 n = 0;
	if (*p >= end)
		return false;
	while (*p < end && **p != '\n') {
		if (n + 1 < cap)
			line[n++] = **p;
		(*p)++;
	}
	if (*p < end)
		(*p)++;
	line[n] = 0;
	return true;
}

static bool word_eq(const char *s, const char *w)
{
	u32 n = (u32)strlen(w);
	return memcmp(s, w, n) == 0 && (s[n] == 0 || s[n] == ' ' || s[n] == '\t');
}

static const char *after_prefix(const char *s, const char *pfx)
{
	u32 n = (u32)strlen(pfx);
	if (memcmp(s, pfx, n) != 0)
		return NULL;
	s += n;
	while (*s == ' ' || *s == '\t')
		s++;
	return s;
}

static long host_read(const char *path, char *buf, u32 cap)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (!h || !h->read_file)
		return -1;
	return h->read_file(h->user, path, buf, cap);
}

static void resolv_dns(const char *ifn, u32 index, u8 out[4])
{
	static char file[4096];
	char line[128];
	const char *p, *end, *w;
	long n = host_read("/etc/resolv.conf", file, sizeof file);
	bool hdr = false;
	u32 cnt = 0;
	memset(out, 0, 4);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		if (!hdr) {
			w = after_prefix(line, "# Interface");
			if (w && word_eq(w, ifn))
				hdr = true;
			continue;
		}
		w = after_prefix(line, "nameserver");
		if (w && parse_quad(w, out)) {
			cnt++;
			if ((cnt == 1 && index == 0) || (cnt == 2 && index != 0))
				return;
			memset(out, 0, 4);
		}
	}
	memset(out, 0, 4);
}

/*@ the domain (DATA: stock2 @0x418648): after "# Interface <ifname>", the first "search %25s" (0x4605ac).
 * OMCID-FIX(ip host domain sscanf): stock2's "%25s" stores 25 characters PLUS the NUL into the 25-byte attribute — one
 * byte past it. Ours stores at most 25 (no NUL when the name is 25 long — an OMCI string attribute needs none). */
static void resolv_domain(const char *ifn, u8 out[25])
{
	static char file[4096];
	char line[128];
	const char *p, *end, *w;
	long n = host_read("/etc/resolv.conf", file, sizeof file);
	bool hdr = false;
	memset(out, 0, 25);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		if (!hdr) {
			w = after_prefix(line, "# Interface");
			if (w && word_eq(w, ifn))
				hdr = true;
			continue;
		}
		w = after_prefix(line, "search");
		if (w && *w) {
			u32 k = 0;
			while (w[k] && w[k] != ' ' && w[k] != '\t' && k < 25)
				k++;
			memcpy(out, w, k);
			return;
		}
	}
}


/*@ /proc/net/route (DATA: stock2 @0x4187a4): the header line skipped; the FIRST line whose interface is <ifname>
 * ("%64s\t%8x\t%8x" 0x4605c8: iface, destination, gateway) gives the gateway — whatever its destination (kept faithful:
 * with a subnet route listed first the answer is 0.0.0.0). The kernel prints the __be32 as a host-order %08X, so on this
 * big-endian MIPS the hex digits ARE the address bytes in order; stock2 memcpy()s the parsed u32. Ours decodes the 8 hex
 * digits as bytes in order — the same answer on the unit (INFERENCE: identical on BE; a little-endian test host reads a
 * fixture written in that BE order). */
static void route_gw(const char *ifn, u8 out[4])
{
	static char file[4096];
	char line[256];
	const char *p, *end;
	long n = host_read("/proc/net/route", file, sizeof file);
	bool first = true;
	memset(out, 0, 4);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		const char *s = line, *g;
		u32 k = 0;
		if (first) {
			first = false;
			continue;
		}
		while (s[k] && s[k] != '\t' && s[k] != ' ')
			k++;
		if (k != strlen(ifn) || memcmp(s, ifn, k) != 0)
			continue;
		g = s + k;
		for (int f = 0; f < 2; f++) {           /* skip the separator + the destination field */
			while (*g == '\t' || *g == ' ')
				g++;
			if (f == 0)
				while (*g && *g != '\t' && *g != ' ')
					g++;
		}
		for (int i = 0; i < 4; i++) {
			int hi = hex_digit(g[2 * i]), lo = hi >= 0 ? hex_digit(g[2 * i + 1]) : -1;
			if (hi < 0 || lo < 0) {
				memset(out, 0, 4);
				return;
			}
			out[i] = (u8)(hi << 4 | lo);
		}
		return;
	}
}

/*@ THE IP host's MAC: the host netdev's own (SIOCGIFHWADDR "host", iph_ifname's one interface) — what ME 134 and ME 347 attribute 2
 * report to the OLT (and 347's DUID-LL), and what ME 47 TP type 4's destination-MAC filter admits (omcid_me_bridge.c,
 * OMCID-FIX(host mac from the netdev)): one read for all. 0 = read; -1 = no host netdev to read (mac zeroed). */
int omcid_iphost_netdev_mac(u8 mac[6])
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->if_hwaddr && h->if_hwaddr(h->user, iph_dev(), mac) == 0)
		return 0;
	memset(mac, 0, 6);
	return -1;
}

/*@ the 134 get hooks (DATA, each @ the address in the file header): 2 MAC = SIOCGIFHWADDR of the interface; 9/10 (DHCP: IP
 * options bit 0) = SIOCGIFADDR / SIOCGIFNETMASK, (static) = the IP address / Mask attributes; 11 = (DHCP) /proc/net/route,
 * (static) Gateway; 12/13 = (DHCP) resolv.conf, (static) Primary / Secondary DNS; 14 = the resolv.conf search domain (either
 * mode); 15 Host name = 25 zero bytes (current_host_name_get @0x418228 only memsets). A failed interface read -> zeros. */
static void iph_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	const char *ifn = iph_ifname(mib, me);
	u8 *d = me->data;
	bool dhcp = (d[0] & 1u) != 0;
	(void)ctx;
	/* a further IP host answers what it stores; its MAC address is the module's where the model says it is the unit's */
	if (!ifn && !omcid_persona_row_per_unit(134, me->instance, 2))
		return;
	if (mask & 0x4000u) {
		u8 mac[6];
		if (omcid_iphost_netdev_mac(mac) == 0)   /* (the module's one host interface) */
			memcpy(d + 1, mac, 6);
	}
	if (!ifn)
		return;
	for (int which = 0; which < 2; which++) {
		u16 bit = which ? 0x0040u : 0x0080u;
		if (!(mask & bit))
			continue;
		if (!dhcp) {
			memcpy(d + 52 + 4 * which, d + 32 + 4 * which, 4);
		} else {
			u8 a[4] = { 0, 0, 0, 0 };
			if (!h || !h->if_addr4 || h->if_addr4(h->user, ifn, which, a) != 0)
				memset(a, 0, 4);
			memcpy(d + 52 + 4 * which, a, 4);
		}
	}
	if (mask & 0x0020u) {
		if (dhcp)
			route_gw(ifn, d + 60);
		else
			memcpy(d + 60, d + 40, 4);
	}
	if (mask & 0x0010u) {
		if (dhcp)
			resolv_dns(OMCID_NET_IPHOST, 0, d + 64);   /* netifd's block of the OLT's interface */
		else
			memcpy(d + 64, d + 44, 4);
	}
	if (mask & 0x0008u) {
		if (dhcp)
			resolv_dns(OMCID_NET_IPHOST, 1, d + 68);
		else
			memcpy(d + 68, d + 48, 4);
	}
	if (mask & 0x0004u)
		resolv_domain(OMCID_NET_IPHOST, d + 72);
	if (mask & 0x0002u)
		memset(d + 97, 0, 25);
}

/* ============================================================================== 347 IPv6 host config data == */
/* an IPv6 address from its text (what omcid_v6_fmt, omcid_net_cfg.c, prints; the UCI values the init reads) */
static bool v6_parse(const char *s, u8 out[16])
{
	u16 w[8];
	int n = 0, dbl = -1;
	memset(w, 0, sizeof w);
	if (s[0] == ':' && s[1] == ':') {
		dbl = 0;
		s += 2;
	}
	while (*s && *s != '/' && *s != ' ') {
		u32 v = 0;
		int k = 0;
		while (hex_digit(*s) >= 0 && k < 4) {
			v = v << 4 | (u32)hex_digit(*s);
			s++;
			k++;
		}
		if (!k || n >= 8)
			return false;
		w[n++] = (u16)v;
		if (*s == ':') {
			s++;
			if (*s == ':') {
				if (dbl >= 0)
					return false;
				dbl = n;
				s++;
			}
		} else if (*s && *s != '/' && *s != ' ') {
			return false;
		}
	}
	if (dbl >= 0) {
		int tail = n - dbl;
		for (int i = 0; i < tail; i++)
			w[7 - i] = w[n - 1 - i];
		for (int i = dbl; i < 8 - tail; i++)
			w[i] = 0;
	} else if (n != 8) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		out[2 * i] = (u8)(w[i] >> 8);
		out[2 * i + 1] = (u8)w[i];
	}
	return true;
}

/* THE IPv6 HOST: the lowest-numbered ME 347 the OLT is shown, else the lowest — bound to the module's `host` as THE IP host is; every other
 * one is answered and stores what the OLT sets, bound to nothing */
static bool ip6h_bound(struct mib *mib, const struct me *me)
{
	bool shown = mib && omcid_me_uploaded(mib, me);
	for (struct me *o = mib ? mib_me_next(mib, 347, NULL) : NULL; o; o = mib_me_next(mib, 347, o)) {
		bool s = o != me && omcid_me_uploaded(mib, o);
		if (o != me && (s != shown ? s : o->instance < me->instance))
			return false;
	}
	return true;
}

/* the first (index 0) or second token of a uci list value ("a b c") */
static bool list_token(const char *v, u32 index, char *tok, u32 cap)
{
	u32 i = 0;
	while (*v) {
		u32 k = 0;
		while (*v == ' ')
			v++;
		if (!*v)
			break;
		while (v[k] && v[k] != ' ')
			k++;
		if (i == index) {
			if (k >= cap)
				return false;
			memcpy(tok, v, k);
			tok[k] = 0;
			return true;
		}
		v += k;
		i++;
	}
	return false;
}

/*@ me_init (DATA: stock2 @0x418a00): HIDDEN unless the feature word has 0x300 (@0x4086a0: (features & 0x300) != 0). The
 * attributes start zero; section host6 (0x460d20): ip6addr (list, entry 0) -> IPv6 address; ip6prefix -> On-link prefix
 * (byte 0 = its prefix length, bytes 1..16 the address); ip6gw (list, entry 0) -> Default router; dns (list) entries 0 / 1
 * -> Primary / Secondary DNS; then me_data_write with every attribute. */
static int ip6h_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	u8 buf[OMCID_ME_DATA_MAX];
	char val[256], tok[64];
	u16 exec;
	(void)init;
	(void)h;
	if (!omcid_omcc_supports(0x300u) && !omcid_persona_inst_states(347))
		me->flags |= OMCID_ME_F_HIDDEN;
	memset(buf, 0, sizeof buf);
	if (!ip6h_bound(mib, me))
		return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
	if (host_uci_get("network.host6.ip6addr", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok))
		(void)v6_parse(tok, buf + 48);
	if (host_uci_get("network.host6.ip6prefix", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok) &&
	    v6_parse(tok, buf + 194)) {
		const char *sl = tok;
		u32 len = 128;
		while (*sl && *sl != '/')
			sl++;
		if (*sl == '/') {
			len = 0;
			for (sl++; *sl >= '0' && *sl <= '9'; sl++)
				len = len * 10u + (u32)(*sl - '0');
		}
		buf[193] = (u8)len;   /* the ucimap ip struct's prefix byte (+16); 128 when no "/n" (INFERENCE) */
	}
	if (host_uci_get("network.host6.ip6gw", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok))
		(void)v6_parse(tok, buf + 64);
	if (host_uci_get("network.host6.dns", val, sizeof val) >= 0) {
		if (list_token(val, 0, tok, sizeof tok))
			(void)v6_parse(tok, buf + 80);
		if (list_token(val, 1, tok, sizeof tok))
			(void)v6_parse(tok, buf + 96);
	}
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

/*@ me_update (DATA: stock2 @0x418d58). Nothing unless the mask holds IP options / ONU identifier / IPv6 address / default
 * router / DNS / on-link prefix (mask & ~0x50f8). stock2 then wrote network.host6 (static when IP options & 6 == 0: the
 * non-zero IPv6 address, default router and DNS as lists — the list setter skipping an item equal to one already in it,
 * @0x428c82 —, a non-zero on-link prefix with a non-zero length as ip6prefix + ip6prefixlen; otherwise dhcpv6; a non-empty ONU
 * identifier as clientid) and ran `ifup host6` only when IP options bit 0 is set. Every address goes through the ip struct
 * with prefix byte 128 (@0x418dda), printed bare. Ours (OMCID-FIX(ip host via netifd)): with bit 0 set, the same options as
 * netifd's dynamic interface OMCID_NET_IPHOST6 on @host (the prefix as netifd's "ip6prefix <prefix>/<length>";
 * OMCID-FIX(ipv6 prefixlen int): stock2 wrote a heap address as the length); bit 0 clear, or static with no address
 * (netifd's static proto refuses an interface with none) -> no interface. At init nothing: OMCID-FIX(ip host init no stage). */
static int ip6h_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	struct omcid_ip6h_cfg c;
	(void)ctx;
	/* whether the OLT itself configured this IPv6 host's addressing, on ME 134's terms (iph_update): its Set naming IP options
	 * (attr 1) or the IPv6 address (attr 5) left the addressing the builder hands netifd — the enable bit with DHCPv6, or static
	 * with an address (omcid_ip6h_addressed). The placement holds its VLAN back as ME 134's (omcid_place.c host_me: an IP-host
	 * port naming no ME 134 names a ME 347; omcid_place.h R8 clause 3) — the review of r684 (LATER-4) found no writer for 347 */
	if (!initializing && mib && mib->origin == OMCID_ORIGIN_OLT && (mask & 0x8800u)) {
		if (omcid_ip6h_addressed(nd))
			me->flags |= OMCI_ME_F_OLT_ADDR;
		else
			me->flags &= ~OMCI_ME_F_OLT_ADDR;
	}
	if ((mask & 0xaf08u) == 0)
		return 0;
	if (initializing || !ip6h_bound(mib, me))
		return 0;
	if (omcid_ip6h_cfg_build(&c, nd))
		net_set(OMCID_NET_IPHOST6, c.o, c.n);
	else
		net_remove(OMCID_NET_IPHOST6);
	return 0;
}

/* `host` up again (omcid_iphost_link_up): the OLT's IPv6 addressing handed over again from THE IPv6 host, where it holds one */
void omcid_ip6host_link_up(struct mib *mib)
{
	struct omcid_ip6h_cfg c;
	for (struct me *me = mib_me_next(mib, 347, NULL); me; me = mib_me_next(mib, 347, me))
		if (ip6h_bound(mib, me) && omcid_ip6h_cfg_build(&c, me->data)) {
			net_set(OMCID_NET_IPHOST6, c.o, c.n);
			return;
		}
}

/*@ me_shutdown (DATA: stock2 @0x419010): stock2's "network" revert, as 134's; ours: the OLT's IPv6 interface removed. */
static void ip6h_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx;
	if (ip6h_bound(mib, me))
		net_remove(OMCID_NET_IPHOST6);
}

/*@ the 347 get hooks (DATA): 2 MAC = SIOCGIFHWADDR of "host" (0x44efbc — not host6); 4 link-local = the link-local address
 * of "host" (@0x42af08); 12 DUID (@0x418bf8): host6's clientid when set (longer than 25 -> -7, the hook fails), else a
 * DUID-LL 00 03 00 01 + the MAC of "host" (template 0x460df0), the rest zero. OMCID-FIX(ipv6 duid strcpy): stock2 accepts a
 * 25-character clientid and strcpy()s 26 bytes into the 25-byte attribute; ours copies 25. */
static void ip6h_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	u8 *d = me->data;
	(void)ctx;
	if (!ip6h_bound(mib, me))
		return;
	if (mask & 0x4000u) {
		u8 mac[6];
		if (omcid_iphost_netdev_mac(mac) == 0)
			memcpy(d + 1, mac, 6);
	}
	if ((mask & 0x1000u) && h && h->if_ll6) {
		u8 ll[16];
		if (h->if_ll6(h->user, iph_dev(), ll) == 0)
			memcpy(d + 32, ll, 16);
	}
	if (mask & 0x0010u) {
		char val[96];
		long n = host_uci_get("network.host6.clientid", val, sizeof val);
		if (n >= 0) {
			if (n < 26) {
				memset(d + 168, 0, 25);
				memcpy(d + 168, val, strnlen(val, 25));
			}
		} else {
			u8 duid[25];
			memset(duid, 0, sizeof duid);
			duid[1] = 3;
			duid[3] = 1;
			if (omcid_iphost_netdev_mac(duid + 4) == 0)
				memcpy(d + 168, duid, 25);
		}
	}
}

/* ============================================================================= 136 / 137 / 157 (OLT-created) == */
/*@ All stock defaults (create 0x42a850 / delete 0x42a928 / set / get; default update returns 0 for a non-PM class,
 * @0x42ab92: class prop & 0x18 == 0) — a pure MIB store; omcid_me_datapath.c's dp_create / dp_set / dp_delete_common are
 * that shape. 157's me_shutdown @0x4194cc only logs. */
#if OMCID_ME_DATA_MAX >= 376
static const struct vrule ls_rules[] = { { 1, VR_UINT, 0x0f, NULL, 0 } };    /* Large string "Number of parts" max 15 */
static enum omci_result ls_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	*exec_mask |= vrules_check(me->cls, ls_rules, ARRAY_LEN(ls_rules), data);
	return OMCI_MR_OK;
}
#endif

/* ===================================================================================== the me_class tables == */
/*@ Delete for 136 / 137 / 157 (stock2 generic delete @0x42a928 -> me_shutdown (default / 157's log) -> removal). */
static enum omci_result olt_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

static const struct me_class me_pptp = {
	.class_id = 11, .name = "PPTP Ethernet UNI",
	.attrs = pptp_attrs, .nattr = (u8)ARRAY_LEN(pptp_attrs), .data_size = 17,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_unig = {
	.class_id = 264, .name = "UNI-G",
	.attrs = unig_attrs, .nattr = (u8)ARRAY_LEN(unig_attrs), .data_size = 6,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_veip = {
	.class_id = 329, .name = "Virtual Eth i/f point",
	.attrs = veip_attrs, .nattr = (u8)ARRAY_LEN(veip_attrs), .data_size = 31,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_iph = {
	.class_id = 134, .name = "IP host config data",
	.attrs = iph_attrs, .nattr = (u8)ARRAY_LEN(iph_attrs), .data_size = 122,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get, [OMCID_UNI_ACT_TEST] = uni_test },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_tcpudp = {
	.class_id = 136, .name = "TCP/UDP config data",
	.attrs = tcpudp_attrs, .nattr = (u8)ARRAY_LEN(tcpudp_attrs), .data_size = 6,
	.sbc_mask = 0xF000,   /* attrs 1-4 set-by-create (DATA: model prop 'S') */
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class me_netaddr = {
	.class_id = 137, .name = "Network Address",
	.attrs = netaddr_attrs, .nattr = (u8)ARRAY_LEN(netaddr_attrs), .data_size = 4,
	.sbc_mask = 0xC000,   /* attrs 1-2 set-by-create (DATA: model prop 'S') */
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class me_ip6h = {
	.class_id = 347, .name = "IPv6 Host Config data",
	.attrs = ip6h_attrs, .nattr = (u8)ARRAY_LEN(ip6h_attrs), .data_size = 238,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get, [OMCID_UNI_ACT_TEST] = uni_test },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};

/* 157 Large string: 1 + 15 x 25 = 376 data bytes (DATA: record +0x624 = 0x178) — wider than OMCID_ME_DATA_MAX (256) in
 * today's omcid.h. It registers only once the shared constant is raised (a shared change, reported): until then a 157
 * Create answers UNKNOWN_ME, as for any unsupported class. */
#if OMCID_ME_DATA_MAX >= 376
static const struct me_attr ls_attrs[] = {
	{  1,  1,   0, 1, 1, "Number of parts" },
	{  2, 25,   1, 1, 1, "Part 1" },  {  3, 25,  26, 1, 1, "Part 2" },  {  4, 25,  51, 1, 1, "Part 3" },
	{  5, 25,  76, 1, 1, "Part 4" },  {  6, 25, 101, 1, 1, "Part 5" },  {  7, 25, 126, 1, 1, "Part 6" },
	{  8, 25, 151, 1, 1, "Part 7" },  {  9, 25, 176, 1, 1, "Part 8" },  { 10, 25, 201, 1, 1, "Part 9" },
	{ 11, 25, 226, 1, 1, "Part 10" }, { 12, 25, 251, 1, 1, "Part 11" }, { 13, 25, 276, 1, 1, "Part 12" },
	{ 14, 25, 301, 1, 1, "Part 13" }, { 15, 25, 326, 1, 1, "Part 14" }, { 16, 25, 351, 1, 1, "Part 15" },
};
static const struct me_class me_ls = {
	.class_id = 157, .name = "Large string",
	.attrs = ls_attrs, .nattr = (u8)ARRAY_LEN(ls_attrs), .data_size = 376,
	.sbc_mask = 0,        /* no set-by-create attribute (DATA: model) */
	.validate = ls_validate,
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
#define UNI_HAVE_157 1
#else
#define UNI_HAVE_157 0
#endif

/* the per-class ops */
static const struct uni_ops uni_ops_tab[] = {
	{ 11, pptp_init, pptp_update, pptp_shutdown, pptp_refresh, pptp_rules, ARRAY_LEN(pptp_rules), false },
	{ 134, iph_init, iph_update, iph_shutdown, iph_refresh, iph_rules, ARRAY_LEN(iph_rules), false },
	{ 264, default_init, unig_update, NULL, NULL, unig_rules, ARRAY_LEN(unig_rules), false },
	{ 329, veip_init, veip_update, veip_shutdown, NULL, NULL, 0, true },
	{ 347, ip6h_init, ip6h_update, ip6h_shutdown, ip6h_refresh, ip6h_rules, ARRAY_LEN(ip6h_rules), false },
};

static const struct uni_ops *ops_of(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(uni_ops_tab); i++)
		if (uni_ops_tab[i].class_id == class_id)
			return &uni_ops_tab[i];
	return NULL;
}

/*@ stock2's me_init with the template line's image (laid out like me.data, the rest zero); the framework has already set the
 * template's "?" hidden bit (OMCI_ME_F_NO_UPLOAD == OMCID_ME_F_HIDDEN). A failure: the framework runs uni_shutdown_ex and
 * removes the ME (stock2 mib_me_create @0x40c0a6). */
static enum omci_result uni_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	u8 buf[OMCID_ME_DATA_MAX];
	if (!ops || !ops->init)
		return mib_me_default_init(ctx, mib, me, init_data);
	memset(buf, 0, sizeof buf);
	if (init_data)
		memcpy(buf, init_data, me->cls->data_size);
	return ops->init(ctx, mib, me, init_data ? buf : NULL) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static void uni_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	if (ops && ops->shutdown)
		ops->shutdown(ctx, mib, me);
}

static enum omci_result uni_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	if (!ops || !ops->update)
		return OMCI_MR_OK;
	return ops->update(ctx, mib, me, nd, mask, false) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================== the exported entries == */
void omcid_uni_refresh_me(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct uni_ops *ops = me ? ops_of(me->class_id) : NULL;
	if (ops && ops->refresh)
		ops->refresh(ctx, mib, me, 0xffffu);
}

void omcid_uni_refresh(struct omci_ctx *ctx, struct mib *mib)
{
	for (u32 i = 0; i < ARRAY_LEN(uni_ops_tab); i++) {
		if (!uni_ops_tab[i].refresh)
			continue;
		for (struct me *p = mib_me_next(mib, uni_ops_tab[i].class_id, NULL); p;
		     p = mib_me_next(mib, uni_ops_tab[i].class_id, p))
			uni_ops_tab[i].refresh(ctx, mib, p, 0xffffu);
	}
}

/* ====================================================================================== registration === */
static const struct me_class *const uni_classes[] = {
	&me_pptp, &me_iph, &me_tcpudp, &me_netaddr,
#if UNI_HAVE_157
	&me_ls,
#endif
	&me_unig, &me_veip, &me_ip6h,
};

/* the group's private state (the VEIP / LCT / xDSL maps) belongs to the MEs a MIB build / MIB reset drops */
static void uni_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	omcid_uni_api_reset();
}

static const struct omcid_group uni_group = {
	"uni", uni_classes, (u32)ARRAY_LEN(uni_classes), NULL, 0, uni_reset
};
OMCID_GROUP(uni_group);
