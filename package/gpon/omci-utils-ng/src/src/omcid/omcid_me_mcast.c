/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_mcast.c — per-ME handler group: MULTICAST (TASKS #375) — Multicast GEM interworking TP (281), Multicast operations
 * profile (309), Extended multicast operations profile (65531, the 7.5.1 vendor class), Multicast subscriber config info (310),
 * Multicast subscriber monitor (311). Table attributes ride the framework (omcid_table.c); the multicast control core they
 * feed is omcid_mcc.c; their omci_api layer is omcid_api_mcast.c.
 *
 * Decoded from STOCK2's omcid (md5 5a40144b, MIPS16e) through each class's me_class record (actions[] at +0x588, init +0x600,
 * shutdown +0x604, validate +0x608, update +0x60c, tbl_copy +0x610, tbl_ops +0x614 — the layout groups 1-2 confirmed):
 *   281  record 0x466e70: Create/Delete/Set/Get/Get-Next/Set-table; init 0x41c868, shutdown 0x41c908, validate 0x41c2fc,
 *        update 0x41c3f8, tbl_copy 0x41c178, tbl_ops 0x41bf5c; attribute 6's get hook op_state_get 0x41bed0.
 *   309  record 0x467718: the same six; init 0x41ce6c, shutdown 0x41cff8, validate = the default 0x42a980, update 0x41d724,
 *        tbl_copy 0x41d150, tbl_ops 0x41cb94; ACL row handler acl_tbl_entry_set 0x41d3a0; refresh timer handler 0x41cf84.
 *   65531 record 0x467f28: the same six; init 0x41df58, shutdown 0x41e0f4, update 0x41e504, tbl_copy 0x41ddfc, tbl_ops
 *        0x41da44; ACL row handler 0x41e264; refresh timer handler 0x41e07c.
 *   310  record 0x468848: Create/Delete/Set/Get/Set-table (NO Get-Next — see OMCID-FIX(msc get next)); init 0x41f104, shutdown
 *        0x41f010, validate = default, update 0x41ec24, tbl_copy 0x41e8f8, tbl_ops 0x41e6bc; profile_sacl_apply 0x41e9ec.
 *   311  record 0x468f68: Create/Delete/Set/Get/Get-Next; init 0x41f46c, shutdown 0x41f444 (nothing), update = default,
 *        tbl_copy 0x41f3b4; get hooks attr 2 @0x41f2b0, 3 @0x41f280, 4 @0x41f250.
 *   65282 (ZTE EMOP) record 0x47e1e0: Create/Delete/Set/Get (generic); init 0x428768, shutdown 0x42871c, validate = default,
 *        update 0x4286a0 (a 1-s timer, handler 0x4285ec -> every 310 refreshed); its DS translation is 310's update leg
 *        0x4438f0 (omcid_api_mcast.c).
 * Attribute tables = the model's (src/omcid/me_desc/omcid751_me.json), their offsets = the records' descriptors (DATA).
 */
#include "omcid_mcast.h"
#include "omcid_qos.h"     /* omci_api_uni2lan, omcid_iop_isset */
#include "omcid_equip.h"   /* omcid_omcc_supports */
#include "omcid_vlan.h"    /*@ omci_olt_vendor_is (W1344: the OLT-G row) */
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_pool.h"     /* the instances past the static part */ /*@ W874 */
#include "omcid_place.h"    /* the owner's TV tags (omcid_place_mc_tags) */ /*@ TASKS #740 */
#include "omcid_alu.h"      /*@ W1462 A1: the G-010G-R's ALU 4.0 multicast tag (omcid_alu_mc_tags) */
#include "base/base.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>


/* ======================================================================================== the group's state == */
/*@ the instances: a static first part, then omcid_pool.h chunks (W874, TASKS #648 (4) — stock2 mallocs each ME's internal data
 * with no count limit; see omcid_mcast.h) */
static struct omci_mgi_inst  mgi_base[OMCID_MC_INST_BASE];
static struct omci_mop_inst  mop_base[OMCID_MC_INST_BASE];
static struct omci_emop_inst emop_base[OMCID_MC_INST_BASE];
static struct omci_msc_inst  msc_base[OMCID_MC_INST_BASE];
static struct omcid_pool mgi_tab  = OMCID_POOL_OVER(mgi_base, struct omci_mgi_inst, used, "ME 281: an instance");
static struct omcid_pool mop_tab  = OMCID_POOL_OVER(mop_base, struct omci_mop_inst, used, "ME 309: an instance");
static struct omcid_pool emop_tab = OMCID_POOL_OVER(emop_base, struct omci_emop_inst, used, "ME 65531: an instance");
static struct omcid_pool msc_tab  = OMCID_POOL_OVER(msc_base, struct omci_msc_inst, used, "ME 310: an instance");

/*@ ZTE ME 65282 (ZTE EMOP, record 0x47e1e0 — class id 0xff02 in the record header): stock2 keeps a 4-B malloc'd internal per ME
 * (init 0x428768: `li a0,4` @0x428788), the pending 1-s timer's id. Ours: one slot per ME, as many as the MIB has nodes (so a
 * Create never fails for want of one — stock2's only failure there is malloc's, "Memory allocation error" -4). */
#define ZTE_CLASS 65282u
#define ZTE_TIMER_MS 1000u   /*@ DATA: `li a2,1000` @0x4286e0 */
struct zte_tmr { bool used; u16 inst; bool armed; u64 due; };
static struct zte_tmr zte_base[OMCID_MIB_POOL];   /* then chunks — the MIB's ME count is no longer bounded */ /*@ W874 */
static struct omcid_pool zte_tab = OMCID_POOL_OVER(zte_base, struct zte_tmr, used, "ME 65282: an instance");
static struct zte_tmr *zte_at(u32 i) { return omcid_pool_at(&zte_tab, i); }
static void zte_timers_run(struct omci_ctx *ctx, struct mib *mib, u64 now_ms);
static s64 zte_timers_next(void);

/* the instance of me_id in one table (NULL none); every instance struct starts {bool used; u16 me_id; …} */
#define SLOT_OF(tab, type, id) ((type *)slot_of(&(tab), (u32)offsetof(type, me_id), (id)))
static void *slot_of(const struct omcid_pool *t, u32 id_off, u16 id)
{
	for (u32 i = 0; i < omcid_pool_cap(t); i++) {
		void *e = omcid_pool_at(t, i);
		if (omcid_pool_used(t, e) && *(const u16 *)(const void *)((const u8 *)e + id_off) == id)
			return e;
	}
	return NULL;
}
static struct omci_mgi_inst *mgi_inst(u16 id) { return SLOT_OF(mgi_tab, struct omci_mgi_inst, id); }
static struct omci_mop_inst *mop_inst(u16 id) { return SLOT_OF(mop_tab, struct omci_mop_inst, id); }
static struct omci_emop_inst *emop_inst(u16 id) { return SLOT_OF(emop_tab, struct omci_emop_inst, id); }
static struct omci_msc_inst *msc_inst(u16 id) { return SLOT_OF(msc_tab, struct omci_msc_inst, id); }
const struct omci_mgi_inst  *omci_mcast_mgi(u16 me_id)  { return mgi_inst(me_id); }
const struct omci_mop_inst  *omci_mcast_mop(u16 me_id)  { return mop_inst(me_id); }
const struct omci_emop_inst *omci_mcast_emop(u16 me_id) { return emop_inst(me_id); }
const struct omci_msc_inst  *omci_mcast_msc(u16 me_id)  { return msc_inst(me_id); }

/*@ a fresh instance (stock: "Memory allocation error for 'me->internal_data'" when none: the static part full and the memory
 * floor refusing a chunk — OMCID-FIX(mc pools under the memory floor)) */
#define ALLOC_INST(tab, type, id) do { \
		type *e_ = omcid_pool_take(&(tab), NULL); \
		if (!e_) \
			return NULL; \
		memset(e_, 0, sizeof *e_); \
		e_->used = true; \
		e_->me_id = (id); \
		return e_; \
	} while (0)
static struct omci_mgi_inst *mgi_alloc(u16 id) { ALLOC_INST(mgi_tab, struct omci_mgi_inst, id); }
static struct omci_mop_inst *mop_alloc(u16 id) { ALLOC_INST(mop_tab, struct omci_mop_inst, id); }
static struct omci_emop_inst *emop_alloc(u16 id) { ALLOC_INST(emop_tab, struct omci_emop_inst, id); }
static struct omci_msc_inst *msc_alloc(u16 id) { ALLOC_INST(msc_tab, struct omci_msc_inst, id); }

/* ================================================================================ the create / delete glue == */
/* default_me_validate's checks (INFERENCE on 0x42a980's body, as the VLAN and bridge groups: an ENUM outside its code points or
 * a UINT above its maximum — the records' descriptor lists, read at +0x30/+0x34 and +0x28 — flags its attribute) */
static void enum_check(u16 *exec, u8 attr, u32 v, const u8 *ok, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (ok[i] == v)
			return;
	*exec |= omci_attr_bit(attr);
}
static void max_check(u16 *exec, u8 attr, u32 v, u32 max)
{
	if (v > max)
		*exec |= omci_attr_bit(attr);
}

/* an init failure inside mib_me_create: the class's shutdown runs (0x40c0a6), then the ME is freed */
static enum omci_result create_fail(struct mib *mib, struct me *me, struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	(void)mib_me_delete(mib, me->class_id, me->instance);
	dp_create_rsp(rsp, r, exec);
	return r;
}

/*@ the generic create's validate step (stock @0x42a850 = group 1's dp_create): a set-by-create attribute rejected -> PARAM_ERR +
 * its bit; another -> PROC_ERR. It runs BEFORE mib_me_create (0x429ca6): the refused ME never existed, no shutdown runs. */
static enum omci_result create_refuse(struct mib *mib, struct me *me, struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	(void)mib_me_discard(mib, me->class_id, me->instance);
	dp_create_rsp(rsp, r, exec);
	return r;
}

static enum omci_result create_validate(struct mib *mib, struct me *me, struct omci_rsp *rsp)
{
	u16 exec = 0;
	enum omci_result r;
	me_validate_fn vf = omcid_class_validate(me->cls);
	if (!vf)
		return OMCI_MR_OK;
	r = vf(mib, me, me->data, &exec);
	if (r == OMCI_MR_OK && (exec & dp_sbc_layout(me->cls)))   /* (the attributes the Create's content carried) */
		return create_refuse(mib, me, rsp, OMCI_MR_PARAM_ERR, (u16)(exec & dp_sbc_layout(me->cls)));
	if (r != OMCI_MR_OK || exec)
		return create_refuse(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	return OMCI_MR_OK;
}

static enum omci_result create_ok(struct mib *mib, struct omci_rsp *rsp)
{
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* a get hook's failure: stock's Get answers that attribute failed (result 9) — the framework's generic Get carries no
 * execution mask, so the result byte is what changes (INFERENCE: the 4.5.0 get_action_handle "attr_exec_mask |= bit") */
static enum omci_result hooked_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				   struct omci_rsp *rsp, bool failed)
{
	enum omci_result r = omci_tbl_get(ctx, mib, me, req, rsp);
	if (failed && rsp->clen > 0 && r == OMCI_MR_OK) {
		rsp->content[0] = (u8)OMCI_MR_ATTR_FAILED;
		r = OMCI_MR_ATTR_FAILED;
	}
	return r;
}

/* ======================================================================== 281 Multicast GEM interworking TP ===== */
static const struct me_attr mgi_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "GEM port network CTP ptr" },
	{ .number = 2,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Interworking option" },
	{ .number = 3,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Service profile ptr" },
	{ .number = 4,  .size = 2,  .offset = 5,  .readable = 1, .writable = 1, .name = "Interworking TP ptr" },
	{ .number = 5,  .size = 1,  .offset = 7,  .readable = 1, .writable = 0, .name = "PPTP counter" },
	{ .number = 6,  .size = 1,  .offset = 8,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 7,  .size = 2,  .offset = 9,  .readable = 1, .writable = 1, .name = "GAL profile ptr" },
	{ .number = 8,  .size = 1,  .offset = 11, .readable = 1, .writable = 1, .name = "GAL loopback config" },
	{ .number = 9,  .size = 12, .offset = 12, .readable = 1, .writable = 1, .name = "IPv4 MC address table" },
	{ .number = 10, .size = 24, .offset = 24, .readable = 1, .writable = 1, .name = "IPv6 MC address table" },
};
#define MGI_TBL_V4 0x0080u
#define MGI_TBL_V6 0x0040u

/* room for row n + 1 of a list (esize bytes a row) — its mapping grown under the memory floor; 0 or -4 */ /*@ W874 (TASKS #648 (4)) */
static int rows_room(struct omcid_rows *mem, u32 n, u32 esize, u16 cls, u16 id, const char *tbl)
{
	char what[64];
	snprintf(what, sizeof what, "ME %u 0x%04x %s", (unsigned)cls, (unsigned)id, tbl);
	if (omcid_rows_fit(mem, (n + 1u) * esize, what) != 0)
		return OMCID_MCAST_ERR_MEM;
	return 0;
}
static void mgi_v4_free(struct omci_mgi_inst *in) { omcid_rows_free(&in->v4mem); in->v4 = NULL; in->n4 = 0; }
static void mgi_v6_free(struct omci_mgi_inst *in) { omcid_rows_free(&in->v6mem); in->v6 = NULL; in->n6 = 0; }

/*@ validate (DATA: stock2 @0x41c2fc): the default checks (attribute 2 in {0, 1, 3, 5}) + the GEM port network CTP of
 * attribute 1 must exist (else attribute 1 flagged) */
static enum omci_result mgi_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	static const u8 iwo[] = { 0, 1, 3, 5 };
	(void)me;
	enum_check(exec, 2, d[MGI_D_IWOPT], iwo, sizeof iwo);
	if (!mib_me_find(mib, 268, get_be16(d + MGI_D_CTP)))
		*exec |= omci_attr_bit(1);
	return OMCI_MR_OK;
}

/*@ me_update (DATA: stock2 @0x41c3f8): an IPv4 row (mask 0x80) -> ipv4_mc_addr_table_entry_set; else an IPv6 row (0x40) ->
 * ipv6_...; else the api update with attribute 1 (an error -> -13). The IPv4 row: start = stop = 0 deletes every row of that
 * (GEM port, secondary index) (the api remove first, an error -> -13; none -> -14); else the api add (an error -> -13) and the
 * row overwritten / appended (as received). The IPv6 row: start LSB, stop LSB and the 12 MSBs all zero delete (none -> -14),
 * else overwrite / append — no api call either way (DATA @0x41c1c0-0x41c2f0). */
static int mgi_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)mib;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if (mask & MGI_TBL_V4) {
		const u8 *r = nd + MGI_D_V4ROW;
		u16 gem = get_be16(r), sec = get_be16(r + 2);
		if (get_be32(r + 4) == 0 && get_be32(r + 8) == 0) {
			u32 w = 0;
			bool found = false;
			if (omci_api_multicast_gem_interworking_tp_mc_addr_remove(ctx, me->instance, gem, sec) != 0)
				return OMCID_MCAST_ERR_DRV;
			for (u32 i = 0; i < in->n4; i++) {
				if (get_be16(in->v4[i]) == gem && get_be16(in->v4[i] + 2) == sec) {
					found = true;
					continue;
				}
				memcpy(in->v4[w++], in->v4[i], 12);
			}
			in->n4 = w;
			if (!w)
				mgi_v4_free(in);   /* the list emptied: its mapping given back (stock2 frees each node) */
			return found ? 0 : OMCID_MCAST_ERR_INVAL;
		}
		if (omci_api_multicast_gem_interworking_tp_mc_addr_add(ctx, me->instance, gem, sec, get_be32(r + 4), get_be32(r + 8)) != 0)
			return OMCID_MCAST_ERR_DRV;
		for (u32 i = 0; i < in->n4; i++)
			if (get_be32(in->v4[i]) == get_be32(r)) {
				memcpy(in->v4[i], r, 12);
				return 0;
			}
		/*@ a new row: stock2 mallocs a 20-B node (@0x41c5d2, NULL -> -4) with no count limit — ours grows the list under the
		 * memory floor (W874, OMCID-FIX(mc pools under the memory floor)) */
		if (rows_room(&in->v4mem, in->n4, 12u, 281, in->me_id, "IPv4 address table") != 0)
			return OMCID_MCAST_ERR_MEM;
		in->v4 = in->v4mem.p;
		memcpy(in->v4[in->n4++], r, 12);
		return 0;
	}
	if (mask & MGI_TBL_V6) {
		static const u8 zero[12];
		const u8 *r = nd + MGI_D_V6ROW;
		if (get_be32(r + 4) == 0 && get_be32(r + 8) == 0 && memcmp(r + 12, zero, 12) == 0) {
			u32 w = 0;
			bool found = false;
			for (u32 i = 0; i < in->n6; i++) {
				if (get_be32(in->v6[i]) == get_be32(r)) {
					found = true;
					continue;
				}
				memcpy(in->v6[w++], in->v6[i], 24);
			}
			in->n6 = w;
			if (!w)
				mgi_v6_free(in);
			return found ? 0 : OMCID_MCAST_ERR_INVAL;
		}
		for (u32 i = 0; i < in->n6; i++)
			if (get_be32(in->v6[i]) == get_be32(r)) {
				memcpy(in->v6[i], r, 24);
				return 0;
			}
		/*@ stock2: a 32-B node (@0x41c768, NULL -> -4), no count limit — grown as the IPv4 list */
		if (rows_room(&in->v6mem, in->n6, 24u, 281, in->me_id, "IPv6 address table") != 0)
			return OMCID_MCAST_ERR_MEM;
		in->v6 = in->v6mem.p;
		memcpy(in->v6[in->n6++], r, 24);
		return 0;
	}
	return omci_api_multicast_gem_interworking_tp_update(ctx, me->instance, get_be16(nd + MGI_D_CTP)) != 0
		? OMCID_MCAST_ERR_DRV : 0;
}

/*@ me_shutdown (DATA: stock2 @0x41c908): each IPv4 row through the api remove (an error only logged), the IPv6 rows dropped,
 * the api destroy (an error -> -13) */
static int mgi_teardown(struct omci_ctx *ctx, struct omci_mgi_inst *in)
{
	u16 id = in->me_id;
	for (u32 i = 0; i < in->n4; i++)
		(void)omci_api_multicast_gem_interworking_tp_mc_addr_remove(ctx, id, get_be16(in->v4[i]), get_be16(in->v4[i] + 2));
	mgi_v4_free(in);
	mgi_v6_free(in);
	memset(in, 0, sizeof *in);
	return omci_api_multicast_gem_interworking_tp_destroy(ctx, id) != 0 ? OMCID_MCAST_ERR_DRV : 0;
}

/*@ tbl_copy (DATA: stock2 @0x41c178): attribute 9 = n x 12 B, attribute 10 = n x 24 B, as stored; another -> -7 */
static enum omci_result mgi_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)ctx; (void)mib;
	*size = 0;
	if (!in || (attr != 9 && attr != 10))
		return OMCI_MR_PROC_ERR;
	if (attr == 9) {
		if (in->n4 * 12u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < in->n4; i++)
			memcpy(buf + 12u * i, in->v4[i], 12);
		*size = in->n4 * 12u;
	} else {
		if (in->n6 * 24u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < in->n6; i++)
			memcpy(buf + 24u * i, in->v6[i], 24);
		*size = in->n6 * 24u;
	}
	return OMCI_MR_OK;
}

/*@ Create = me_init (DATA: stock2 @0x41c868): instance 0xffff refused; the internal data; the update with the (OLT-create)
 * mask 0 -> the api update with attribute 1 */
static enum omci_result mgi_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct omci_mgi_inst *in;
	enum omci_result r;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	/*@ stock2 @0x41c886-0x41c898: instance 0xffff -> -12, which the create worker answers 3; the internal's failed malloc
	 * (@0x41c89a-0x41c8bc) -> -4 -> 6 (0x429d44-0x429d56). Until W874 ours answered 1 for both. */
	if (me->instance == 0xffffu)
		return create_fail(mib, me, rsp, OMCI_MR_PARAM_ERR, 0);
	if (!(in = mgi_alloc(me->instance)))
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	if (mgi_update(ctx, mib, me, me->data, 0) != 0)
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);   /* its shutdown (mgi_shutdown) runs there */
	return create_ok(mib, rsp);
}

/* the class shutdown (record +0x604 = 0x41c909): mgi_teardown for an instance with internal data. A Delete (the generic
 * 0x42a928), a failed init, a MIB reset and the SIGTERM shutdown all reach it through mib_me_delete. */
static void mgi_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)mib;
	if (in)
		(void)mgi_teardown(ctx, in);   /* an error is only logged: the delete goes on */
}

/*@ Get with attribute 6's hook (DATA: stock2 op_state_get @0x41bed0): the GEM port network CTP (attribute 1) -> its port id
 * (attribute 1) -> omci_api_gem_interworking_tp_op_state_get; a missing CTP or an api error fails the attribute (-13) */
static enum omci_result mgi_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	bool failed = false;
	u16 mask = req->content_len >= 2 ? get_be16(req->content) : 0;
	/*@ the hook runs once per WHOLE-ME read, and stock2's Get makes one per requested attribute (get_handle_helper 0x429aec
	 * -> 0x40acc0 -> me_data_read 0x40ab28; omcid_get_read_count) - whether or not attribute 6 is among them (#375 phase
	 * 3: a Get of attrs 1-4, 7, 8 = six GEM_PORT_GET + DS row reads on stock2, none on ours) */
	u32 n = omcid_get_read_count(me, mask, req->extended);
	struct me *ctp;
	/* a Get of a TABLE attribute (9 / 10) takes stock2's table path (0x42a4bc-0x42a4e4 -> 0x429808): no attribute
	 * getter runs, so no op-state read (hand_w874_bounds.txt k78 / k119: ours issued GEM_PORT_GET + a DS row read, stock2
	 * none) */ /*@ W874 */
	if (omci_tbl_get_attr(mib, me, mask))
		n = 0;
	ctp = n ? mib_me_find(mib, 268, get_be16(me->data + MGI_D_CTP)) : NULL;
	for (u32 i = 0; i < n; i++) {
		u8 st = 1;
		if (!ctp || omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, get_be16(ctp->data), &st) != 0)
			failed = (mask & omci_attr_bit(6)) != 0;   /* fails attribute 6 only, as before (INFERENCE) */
		else
			me->data[MGI_D_OPSTATE] = st;
	}
	return hooked_get(ctx, mib, me, req, rsp, failed);
}

/*@ the copy's size for the framework's buffer (W874): attribute 9 = n x 12 B, 10 = n x 24 B (stock2 tbl_copy @0x41c1ac-0x41c1b4 /
 * @0x41c242-0x41c25c, mallocs it) */
static u32 mgi_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_mgi_inst *in = mgi_inst(me->instance);
	if (!in)
		return 0;
	return attr == 9 ? in->n4 * 12u : attr == 10 ? in->n6 * 24u : 0u;
}

/*@ me_data_read for the MIB-upload snapshot (and every me_attr_get): stock2 runs each attribute's get handler — attribute 6's
 * op_state_get @0x41bed0 issues GEM_PORT_GET + the DS row read whatever is uploaded. W874 (hand_w874_bounds.txt k1137: stock2's
 * MIB upload read the op-state of ME 281 0x0fff, ours did not — ours had no data_read): the live value into the copy. */
static int mgi_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	struct me *ctp = mib_me_find(mib, 268, get_be16(me->data + MGI_D_CTP));
	u8 st = 1;
	if (ctp && omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, get_be16(ctp->data), &st) == 0)
		data[MGI_D_OPSTATE] = st;
	return 0;
}

static const struct omci_tbl_class mgi_tbl = {
	.tbl_mask = MGI_TBL_V4 | MGI_TBL_V6, .copy = mgi_copy, .update = mgi_update, .ops = NULL, .need = mgi_need,
};

/* ===================================================== 309 / 65531 Multicast operations profile (+ the extended one) == */
static const struct me_attr mop_attrs[] = {
	{ .number = 1,  .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "IGMP version" },
	{ .number = 2,  .size = 1,  .offset = 1,  .readable = 1, .writable = 1, .name = "IGMP function" },
	{ .number = 3,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Immediate leave" },
	{ .number = 4,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Upstream IGMP TCI" },
	{ .number = 5,  .size = 1,  .offset = 5,  .readable = 1, .writable = 1, .name = "Upstream IGMP tag ctrl" },
	{ .number = 6,  .size = 4,  .offset = 6,  .readable = 1, .writable = 1, .name = "Upstream IGMP rate" },
	{ .number = 7,  .size = 24, .offset = 10, .readable = 1, .writable = 1, .name = "Dynamic ACL table" },
	{ .number = 8,  .size = 24, .offset = 34, .readable = 1, .writable = 1, .name = "Static ACL table" },
	{ .number = 9,  .size = 10, .offset = 58, .readable = 1, .writable = 0, .name = "Lost groups list table" },
	{ .number = 10, .size = 1,  .offset = 68, .readable = 1, .writable = 1, .name = "Robustness" },
	{ .number = 11, .size = 4,  .offset = 69, .readable = 1, .writable = 1, .name = "Querier IP address" },
	{ .number = 12, .size = 4,  .offset = 73, .readable = 1, .writable = 1, .name = "Query interval" },
	{ .number = 13, .size = 4,  .offset = 77, .readable = 1, .writable = 1, .name = "Query max response time" },
	{ .number = 14, .size = 4,  .offset = 81, .readable = 1, .writable = 1, .name = "Last member query int" },
	{ .number = 15, .size = 1,  .offset = 85, .readable = 1, .writable = 1, .name = "Unauth. join req. beh." },
	{ .number = 16, .size = 3,  .offset = 86, .readable = 1, .writable = 1, .name = "Downstream IGMP/MC TCI" },
};
static const struct me_attr emop_attrs[] = {
	{ .number = 1,  .size = 1,  .offset = 0,   .readable = 1, .writable = 1, .name = "IGMP version" },
	{ .number = 2,  .size = 1,  .offset = 1,   .readable = 1, .writable = 1, .name = "IGMP function" },
	{ .number = 3,  .size = 1,  .offset = 2,   .readable = 1, .writable = 1, .name = "Immediate leave" },
	{ .number = 4,  .size = 2,  .offset = 3,   .readable = 1, .writable = 1, .name = "Upstream IGMP TCI" },
	{ .number = 5,  .size = 1,  .offset = 5,   .readable = 1, .writable = 1, .name = "Upstream IGMP tag ctrl" },
	{ .number = 6,  .size = 4,  .offset = 6,   .readable = 1, .writable = 1, .name = "Upstream IGMP rate" },
	{ .number = 7,  .size = 30, .offset = 10,  .readable = 1, .writable = 1, .name = "Dynamic ACL table" },
	{ .number = 8,  .size = 30, .offset = 40,  .readable = 1, .writable = 1, .name = "Static ACL table" },
	{ .number = 9,  .size = 16, .offset = 70,  .readable = 1, .writable = 0, .name = "Lost groups list table" },
	{ .number = 10, .size = 1,  .offset = 86,  .readable = 1, .writable = 1, .name = "Robustness" },
	{ .number = 11, .size = 16, .offset = 87,  .readable = 1, .writable = 1, .name = "Querier IP address" },
	{ .number = 12, .size = 4,  .offset = 103, .readable = 1, .writable = 1, .name = "Query interval" },
	{ .number = 13, .size = 4,  .offset = 107, .readable = 1, .writable = 1, .name = "Query max response time" },
	{ .number = 14, .size = 4,  .offset = 111, .readable = 1, .writable = 1, .name = "Last member query int" },
	{ .number = 15, .size = 1,  .offset = 115, .readable = 1, .writable = 1, .name = "Unauth. join req. beh." },
	{ .number = 16, .size = 3,  .offset = 116, .readable = 1, .writable = 1, .name = "Downstream IGMP/MC TCI" },
};
#define MOP_TBL_DACL 0x0200u
#define MOP_TBL_SACL 0x0100u
#define MOP_TBL_LGL  0x0080u
#define MOP_RATE_BIT 0x0400u
#define MOP_REFRESH_MASK 0x1901u   /*@ attributes 4, 5, 8, 16 (DATA: `li v0,6401` @0x41d7da / @0x41e5aa) */
#define MOP_REFRESH_MS 1000u       /*@ DATA: `li a2,1000` @0x41d80a */

static enum omci_result mop_validate_common(const u8 *d, u16 *exec, bool ext)
{
	static const u8 v309[] = { 1, 2, 3, 16, 17 }, v65531[] = { 2, 3, 16, 17 };
	if (ext)
		enum_check(exec, 1, d[MOP_D_VERSION], v65531, sizeof v65531);
	else
		enum_check(exec, 1, d[MOP_D_VERSION], v309, sizeof v309);
	max_check(exec, 2, d[MOP_D_FUNCTION], 3);
	max_check(exec, 3, d[MOP_D_IMMLEAVE], 1);
	max_check(exec, 5, d[MOP_D_US_CTRL], 3);
	max_check(exec, 15, d[ext ? EMOP_D_UNAUTH : MOP_D_UNAUTH], 1);
	return OMCI_MR_OK;
}
static enum omci_result mop_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{ (void)mib; (void)me; return mop_validate_common(d, exec, false); }
static enum omci_result emop_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{ (void)mib; (void)me; return mop_validate_common(d, exec, true); }

/*@ the forwarding-entry removal of one ACL node (DATA: stock2 dacl_fwd_rem @0x41ce10 / sacl_fwd_rem @0x41cdb4 walking ME 310
 * with cb @0x41ca18 (309) / @0x41d954 (65531)): for every ME 310 whose default profile (attribute 2) is this one the client VID
 * is 0xffff, else the FIRST service package row naming this profile gives its VID (no row: that ME is skipped); the range
 * {svid = the row's ANI VID, the destination range, the source} removed through mcc static (SACL) / dynamic (DACL)
 * flow_range_delete. 309: da_s/da_e LSB = part 0 bytes 10..13 / 14..17, source LSB = part 0 bytes 6..9, the source MSBs = part
 * 1 bytes 2..13, the destination MSBs = part 2 bytes 2..13 (a missing part 0 skips the node). 65531: da_s / da_e = node bytes
 * 32..47 / 62..77, source 0.
 * OMCID-FIX(acl fwd rem client) — a stock2 defect NOT copied: the range's client address is 0xff x 16 (`sw -1` x 4
 *   @0x41cb24-0x41cb2e), an IPv6 client no group ever holds, so mcc_port_mc_flow_control's delete finds no client and returns
 *   an error for every group: a removed DACL / SACL row never stops a single group. Ours passes the *any* client (all zero),
 *   which the delete defines as "every client of the group". */
static void acl_fwd_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const u8 *da_s, const u8 *da_e,
			const u8 *sa, u16 svid, bool is_static)
{
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		const struct omci_msc_inst *in = msc_inst(m->instance);
		struct omci_mcc_flow_range r;
		bool hit = false;
		memset(&r, 0, sizeof r);
		if (get_be16(m->data + MSC_D_MOP) == prof_id) {
			r.cvid = 0xffffu;
			hit = true;
		} else {
			for (u32 i = 0; in && i < in->n && !hit; i++)
				if (get_be16(in->pkg[i] + 10) == prof_id) {
					r.cvid = get_be16(in->pkg[i] + 2);
					hit = true;
				}
		}
		if (!hit)
			continue;
		r.svid = svid;
		memcpy(r.da_s, da_s, 16);
		memcpy(r.da_e, da_e, 16);
		memcpy(r.sa, sa, 16);
		/*@ r.ca stays all zero: OMCID-FIX(acl fwd rem client) */
		if (is_static)
			(void)omci_mcc_port_static_flow_range_delete(ctx, m->instance, &r);
		else
			(void)omci_mcc_port_dynamic_flow_range_delete(ctx, m->instance, &r);
	}
}

static void mop_node_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const struct omci_mop_node *n, bool is_static)
{
	u8 s[16] = { 0 }, e[16] = { 0 }, sa[16] = { 0 };
	if (!n->have[0])
		return;
	memcpy(s + 12, n->part[0] + 10, 4);
	memcpy(e + 12, n->part[0] + 14, 4);
	memcpy(sa + 12, n->part[0] + 6, 4);
	if (n->have[1])
		memcpy(sa, n->part[1] + 2, 12);
	if (n->have[2]) {
		memcpy(s, n->part[2] + 2, 12);
		memcpy(e, n->part[2] + 2, 12);
	}
	acl_fwd_rem(ctx, mib, prof_id, s, e, sa, get_be16(n->part[0] + 4), is_static);
}

static void emop_node_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const struct omci_emop_node *n, bool is_static)
{
	static const u8 zero[16];
	const u8 *b = n->part[0];
	acl_fwd_rem(ctx, mib, prof_id, b + 32, b + 62, zero, get_be16(b + 4), is_static);
}

static u32 mop_parts(const struct omci_mop_node *n) { return (u32)n->have[0] + n->have[1] + n->have[2]; }

/*@ TASKS #648 (2), W871: room for one more node in a 309 / 65531 ACL list — stock2 mallocs the node (309: 20 B @0x41d6ba + 24 B per
 * part; 65531: 128 B @0x41e3de) with no count limit; ours grows the list's mapping under the memory floor (omcid_rows.h). The
 * list's pointer is re-read from the store (a growth may move it). 0, or -4 = stock2's failed malloc ("Memory allocation error
 * for 'le'", -4 @0x41d6dc / @0x41e3fe). */
static int acl_room(struct omcid_rows *mem, u32 n, u32 esize, u16 cls, u16 id, bool sacl)
{
	char what[40];
	snprintf(what, sizeof what, "ME %u 0x%04x %s", (unsigned)cls, (unsigned)id, sacl ? "SACL" : "DACL");
	return omcid_rows_fit(mem, (n + 1u) * esize, what) != 0 ? OMCID_MCAST_ERR_MEM : 0;
}
/* the list pointers re-read from their stores (after a growth or a release: NULL while a list has no mapping) */
static void mop_lists(struct omci_mop_inst *in)
{
	in->d = (struct omci_mop_node *)in->dmem.p;
	in->s = (struct omci_mop_node *)in->smem.p;
}
static void emop_lists(struct omci_emop_inst *in)
{
	in->d = (struct omci_emop_node *)in->dmem.p;
	in->s = (struct omci_emop_node *)in->smem.p;
}

/*@ any present part's 10-bit key equals key (DATA: stock2 @0x41cb4c) */
static bool mop_key10(const struct omci_mop_node *n, u16 key)
{
	for (u32 p = 0; p < 3; p++)
		if (n->have[p] && (u16)((n->part[p][0] & 3u) << 8 | n->part[p][1]) == key)
			return true;
	return false;
}

/*@ part 0's 14-bit key equals the row's (the non-extended match, @0x41d4da / @0x41d670) */
static bool mop_key14(const struct omci_mop_node *n, const u8 *row)
{
	return n->have[0] && (u16)((n->part[0][0] & 0x3fu) << 8 | n->part[0][1]) == (u16)((row[0] & 0x3fu) << 8 | row[1]);
}

/*@ stock2 309 acl_tbl_entry_set @0x41d3a0 (attribute 7 = DACL, 8 = SACL). Row part = OMCC 0x300 ? row byte 0 bits 5..3 : 0.
 * Clear (0xC0): every node removed (its forwarding entries first). Delete (0x80): every node whose key matches (OMCC 0x300: any
 * present part's 10-bit key, else part 0's 14-bit key) removed; none -> -14. Set (0x40): byte 0 &= 0x3f (OMCC 0x300: also bit
 * 2 cleared — `li v1,5; neg` @0x41d5a2); the range test (stop >= start, bytes 10..13 / 14..17) for a non-extended row or
 * extended part 0 ("DACL range invalid" -14); the matching node's part replaced, or a new node; a part above 2 -> -14 ("row ID
 * unhandled"). Op 0 -> -14. The row counter counts held parts. */
static int mop_acl_set(struct omci_ctx *ctx, struct mib *mib, struct omci_mop_inst *in, bool sacl, const u8 *row_in)
{
	struct omci_mop_node *nodes = sacl ? in->s : in->d;
	u32 *nn = sacl ? &in->ns : &in->nd, *rows = sacl ? &in->rows_s : &in->rows_d;
	struct omcid_rows *mem = sacl ? &in->smem : &in->dmem;
	bool ext = omcid_omcc_supports(0x300u);
	u8 row[MOP_ROW];
	u32 part, op;
	memcpy(row, row_in, MOP_ROW);
	part = ext ? (u32)(row[0] >> 3) & 7u : 0u;
	op = row[0] & 0xc0u;
	if (op == 0xc0u) {
		for (u32 i = 0; i < *nn; i++)
			mop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
		*nn = 0;
		*rows = 0;
		omcid_rows_free(mem);   /* a list emptied: its mapping given back (stock2 frees every node) */
		mop_lists(in);
		return 0;
	}
	if (op == 0x80u) {
		u16 k10 = (u16)((row[0] & 3u) << 8 | row[1]);
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < *nn; i++) {
			if (ext ? mop_key10(&nodes[i], k10) : mop_key14(&nodes[i], row)) {
				mop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
				*rows -= mop_parts(&nodes[i]);
				found = true;
				continue;
			}
			if (w != i)
				nodes[w] = nodes[i];
			w++;
		}
		*nn = w;
		if (!w)
			omcid_rows_free(mem);   /* a list emptied: its mapping given back (stock2 frees every node) */
		mop_lists(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	if (ext)
		row[0] &= (u8)~4u;
	if ((!ext || (row[0] & 0x38u) == 0) && memcmp(row + 10, row + 14, 4) > 0)
		return OMCID_MCAST_ERR_INVAL;                    /* "DACL range invalid" */
	{
		u16 k10 = (u16)((row[0] & 3u) << 8 | row[1]);
		struct omci_mop_node *n = NULL;
		for (u32 i = 0; i < *nn && !n; i++)
			if (ext ? mop_key10(&nodes[i], k10) : mop_key14(&nodes[i], row))
				n = &nodes[i];
		if (part > 2)
			return OMCID_MCAST_ERR_INVAL;                /* "DACL row ID %u unhandled" (a new node is dropped) */
		if (!n) {
			if (acl_room(mem, *nn, (u32)sizeof *nodes, 309, in->me_id, sacl) != 0)
				return OMCID_MCAST_ERR_MEM;
			mop_lists(in);
			nodes = sacl ? in->s : in->d;
			n = &nodes[(*nn)++];
			memset(n, 0, sizeof *n);
		}
		if (!n->have[part]) {
			n->have[part] = 1;
			(*rows)++;
		}
		memcpy(n->part[part], row, MOP_ROW);
	}
	return 0;
}

/*@ the 65531 part index of a row in a node: the row's part id (byte 0 bits 5..4) and the 9-bit key equal (DATA: @0x41d850) */
static int emop_key(const struct omci_emop_node *n, const u8 *row)
{
	u32 p = (row[0] & 0x30u) >> 4;
	const u8 *q = n->part[p];
	if ((q[0] & 0x30u) != (row[0] & 0x30u))
		return -1;
	return (u16)((q[0] & 1u) << 8 | q[1]) == (get_be16(row) & 0x1ffu) ? (int)p : -1;
}

/*@ stock2 65531 acl_tbl_entry_set @0x41e264: clear / delete (every node whose part key matches; none -> -14) / set (byte 0 &=
 * 0x3f; every matching node's part overwritten (@0x41d914); none -> a new node with the four part ids 0x00/0x10/0x20/0x30 and
 * the row's 9-bit key preset, then the row copied in) / op 0 -> -14 */
static int emop_acl_set(struct omci_ctx *ctx, struct mib *mib, struct omci_emop_inst *in, bool sacl, const u8 *row_in)
{
	struct omci_emop_node *nodes = sacl ? in->s : in->d;
	u32 *nn = sacl ? &in->ns : &in->nd;
	struct omcid_rows *mem = sacl ? &in->smem : &in->dmem;
	u8 row[EMOP_ROW];
	u32 op;
	memcpy(row, row_in, EMOP_ROW);
	op = row[0] & 0xc0u;
	if (op == 0xc0u) {
		for (u32 i = 0; i < *nn; i++)
			emop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
		*nn = 0;
		omcid_rows_free(mem);
		emop_lists(in);
		return 0;
	}
	if (op == 0x80u) {
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < *nn; i++) {
			if (emop_key(&nodes[i], row) >= 0) {
				emop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
				found = true;
				continue;
			}
			if (w != i)
				nodes[w] = nodes[i];
			w++;
		}
		*nn = w;
		if (!w)
			omcid_rows_free(mem);
		emop_lists(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	{
		bool over = false;
		u32 p = (row[0] & 0x30u) >> 4;
		u16 k9 = get_be16(row) & 0x1ffu;
		for (u32 i = 0; i < *nn; i++)
			if (emop_key(&nodes[i], row) >= 0) {
				memcpy(nodes[i].part[p], row, EMOP_ROW);
				over = true;
			}
		if (over)
			return 0;
		if (acl_room(mem, *nn, (u32)sizeof *nodes, 65531, in->me_id, sacl) != 0)
			return OMCID_MCAST_ERR_MEM;
		emop_lists(in);
		nodes = sacl ? in->s : in->d;
		{
			struct omci_emop_node *n = &nodes[(*nn)++];
			memset(n, 0, sizeof *n);
			for (u32 k = 0; k < 4; k++) {
				n->part[k][0] = (u8)((k << 4) | (k9 >> 8));
				n->part[k][1] = (u8)k9;
			}
			memcpy(n->part[p], row, EMOP_ROW);
		}
	}
	return 0;
}

/*@ the refresh timer (DATA: stock2 309 @0x41d7da-0x41d818: a pending one removed, a new 1000-ms one armed for (309, instance);
 * its handler @0x41cf84 refreshes every ME 310 — me_attr_refresh @0x40b620 with mask 0 = the 310 update's tail) */
static void timer_arm(bool *on, u64 *due)
{
	*on = true;
	*due = omci_mcc_now_ms() + MOP_REFRESH_MS;
}

/*@ OMCID-FIX(mcc unaware without dacl) — the MCC's VLAN mode. stock2 (309 @0x41ce6c / 65531 @0x41df58) makes it UNAWARE with IOP
 * option 1 or an ALCL OLT, else AWARE. AWARE keys a join's forwarding row to a VLAN: a dynamic ACL row's ANI VID (the VLAN the
 * group arrives on), and with NO row the join's own outer VID (omcid_mcc.c omci_policy_wlist's `any:` arm) — the VID of the
 * report AFTER the upstream re-tag, which on MEO's PTIN profile is 808 while the TV arrives on VLAN 12 (ME 84 of the multicast
 * GEM's bridge port): no FID for VLAN 12, the row under FID(808), every TV frame discarded (W1451 TV: notjones r696; the same line
 * forwarded in UNAWARE, r679 with omci_iop_mask 1). Ours: AWARE only while some multicast operations profile (309 / 65531) holds
 * a dynamic ACL row — the OLT has named the stream's VLAN; otherwise UNAWARE (FID 0, the SCE's vlan_unaware_l3_mc), as for an
 * ALCL OLT. Evaluated at each profile's Create (stock2's call, always issued) and again, on a CHANGE only, after a dynamic ACL
 * Set and after a profile that is not its class's last goes. */
static bool mcc_dacl_rows(void)
{
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		const struct omci_mop_inst *e = omcid_pool_at(&mop_tab, i);
		if (omcid_pool_used(&mop_tab, e) && e->nd)
			return true;
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		const struct omci_emop_inst *e = omcid_pool_at(&emop_tab, i);
		if (omcid_pool_used(&emop_tab, e) && e->nd)
			return true;
	}
	return false;
}
static u8 mcc_mode_wanted(struct omci_ctx *ctx)
{
	if (omcid_iop_isset(ctx, 0x01u) || omci_olt_vendor_is(ctx, KB_VENDOR_ALCL))
		return OMCI_MCC_VLAN_UNAWARE;
	return mcc_dacl_rows() ? OMCI_MCC_VLAN_AWARE : OMCI_MCC_VLAN_UNAWARE;
}
static int mcc_mode_follow(struct omci_ctx *ctx)
{
	u8 m = mcc_mode_wanted(ctx);
	return m == omci_mcc_vlan_mode_get() ? 0 : omci_mcc_vlan_mode_set(ctx, m);
}

/*@ 309 me_update (DATA: stock2 @0x41d724): attribute 6 -> the ANI exception meter rate (an error -> -13); attribute 7 -> the DACL
 * row, attribute 8 -> the SACL row (each error returned); attributes 4/5/8/16 -> the refresh timer */
static int mop_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_mop_inst *in = mop_inst(me->instance);
	int rc;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if ((mask & MOP_RATE_BIT) && omci_api_ani_exception_meter_rate_update(ctx, get_be32(nd + MOP_D_US_RATE)) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mask & MOP_TBL_DACL) {
		rc = mop_acl_set(ctx, mib, in, false, nd + MOP_D_DACL);
		if (rc == 0)
			rc = mcc_mode_follow(ctx);   /*@ OMCID-FIX(mcc unaware without dacl) */
		if (rc != 0)
			return rc;
	}
	if (mask & MOP_TBL_SACL) {
		rc = mop_acl_set(ctx, mib, in, true, nd + MOP_D_SACL);
		if (rc != 0)
			return rc;
	}
	if (mask & MOP_REFRESH_MASK)
		timer_arm(&in->timer, &in->timer_due);
	return 0;
}

/*@ 65531 me_update (DATA: stock2 @0x41e504): the rate as 309; the DACL row, ELSE the SACL row (an `else if` @0x41e584); the
 * refresh timer.
 * OMCID-FIX(emop refresh class) — a stock2 defect NOT copied: the timer is armed for class 309 (`li v0,255; addiu v0,54`
 *   @0x41e5ca) while its handler @0x41e07c looks the ME up by that class: with no 309 of the same instance nothing is
 *   refreshed, and with one it stores 0 at offset 264 of a 52-byte 309 internal block (heap corruption). Ours arms the timer for
 *   this 65531 instance. */
static int emop_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_emop_inst *in = emop_inst(me->instance);
	int rc = 0;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if ((mask & MOP_RATE_BIT) && omci_api_ani_exception_meter_rate_update(ctx, get_be32(nd + MOP_D_US_RATE)) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mask & MOP_TBL_DACL) {
		rc = emop_acl_set(ctx, mib, in, false, nd + EMOP_D_DACL);
		if (rc == 0)
			rc = mcc_mode_follow(ctx);   /*@ OMCID-FIX(mcc unaware without dacl) */
	} else if (mask & MOP_TBL_SACL)
		rc = emop_acl_set(ctx, mib, in, true, nd + EMOP_D_SACL);
	if (rc != 0)
		return rc;
	if (mask & MOP_REFRESH_MASK)
		timer_arm(&in->timer, &in->timer_due);   /*@ OMCID-FIX(emop refresh class) */
	return 0;
}

/*@ 309 tbl_copy (DATA: stock2 @0x41d150): attribute 7 / 8 = rows x 24 B — per node part 0 (bytes 0..21, 22..23 zero) and, with
 * OMCC 0x300, part 1 (bytes 0..21, 22..23 zero) and part 2 (bytes 0..13, 14..23 zero); attribute 9 = the lost groups (10 B
 * rows {VLAN, source, destination LSB}); another -> -7.
 * OMCID-FIX(lgl copy advance) — a stock2 defect NOT copied: the lost-group loop @0x41d33c-0x41d376 never advances its input or
 *   output pointer, so every row of the answer is the first lost group (and the rest of the buffer is malloc garbage). Ours
 *   writes row i from lost group i. (Unreachable in 7.5.1, where no group is ever marked lost — omcid_mcc.c grp_refresh.) */
static enum omci_result mop_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_mop_inst *in = mop_inst(me->instance);
	(void)mib;
	*size = 0;
	if (!in)
		return OMCI_MR_PROC_ERR;
	if (attr == 7 || attr == 8) {
		const struct omci_mop_node *nodes = attr == 8 ? in->s : in->d;
		u32 n = attr == 8 ? in->ns : in->nd, rows = attr == 8 ? in->rows_s : in->rows_d, o = 0;
		bool ext = omcid_omcc_supports(0x300u);
		if (rows * MOP_ROW > cap)
			return OMCI_MR_PROC_ERR;
		memset(buf, 0, rows * MOP_ROW);
		for (u32 i = 0; i < n && o + MOP_ROW <= rows * MOP_ROW; i++) {
			if (nodes[i].have[0]) {
				memcpy(buf + o, nodes[i].part[0], 22);
				o += MOP_ROW;
			}
			if (!ext)
				continue;
			if (nodes[i].have[1] && o + MOP_ROW <= rows * MOP_ROW) {
				memcpy(buf + o, nodes[i].part[1], 22);
				o += MOP_ROW;
			}
			if (nodes[i].have[2] && o + MOP_ROW <= rows * MOP_ROW) {
				memcpy(buf + o, nodes[i].part[2], 14);
				o += MOP_ROW;
			}
		}
		*size = rows * MOP_ROW;
		return OMCI_MR_OK;
	}
	if (attr == 9) {
		u8 lgl[OMCID_TBL_COPY_MAX];
		u32 num = 0;
		if (omci_mcc_policy_lgl_get(ctx, 309, me->instance, lgl, sizeof lgl, &num) != 0 || num * 10u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < num; i++) {   /*@ OMCID-FIX(lgl copy advance) */
			const u8 *g = lgl + 22u * i;
			memcpy(buf + 10u * i, g, 6);          /* VLAN, source */
			memcpy(buf + 10u * i + 6, g + 18, 4); /* the destination's low 4 bytes */
		}
		*size = num * 10u;
		return OMCI_MR_OK;
	}
	return OMCI_MR_PROC_ERR;
}

/*@ 65531 tbl_copy (DATA: stock2 @0x41ddfc): attribute 7 / 8 = nodes x 120 B verbatim; attribute 9 = lost groups x 16 B (the
 * destination — the same never-advancing loop: OMCID-FIX(lgl copy advance)); another -> -7 */
static enum omci_result emop_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_emop_inst *in = emop_inst(me->instance);
	(void)mib;
	*size = 0;
	if (!in)
		return OMCI_MR_PROC_ERR;
	if (attr == 7 || attr == 8) {
		const struct omci_emop_node *nodes = attr == 8 ? in->s : in->d;
		u32 n = attr == 8 ? in->ns : in->nd;
		if (n * 120u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < n; i++)
			memcpy(buf + 120u * i, nodes[i].part, 120);
		*size = n * 120u;
		return OMCI_MR_OK;
	}
	if (attr == 9) {
		u8 lgl[OMCID_TBL_COPY_MAX];
		u32 num = 0;
		if (omci_mcc_policy_lgl_get(ctx, 65531, me->instance, lgl, sizeof lgl, &num) != 0 || num * 16u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < num; i++)   /*@ OMCID-FIX(lgl copy advance) */
			memcpy(buf + 16u * i, lgl + 22u * i + 6, 16);
		*size = num * 16u;
		return OMCI_MR_OK;
	}
	return OMCI_MR_PROC_ERR;
}

static void mop_teardown(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id);

/*@ me_init (DATA: stock2 309 @0x41ce6c / 65531 @0x41df58): the internal data; the MCC VLAN mode = UNAWARE with IOP option 1 or an
 * ALCL OLT, else AWARE (mcc_vlan_mode_set, its error returned) — ours: else AWARE only while a profile holds a dynamic ACL row
 * (OMCID-FIX(mcc unaware without dacl), mcc_mode_wanted); me_data_write of the set-by-create attributes */
static enum omci_result mop_create_common(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					  const struct omci_msg *req, struct omci_rsp *rsp, bool ext)
{
	enum omci_result r;
	int rc;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (ext ? !emop_alloc(me->instance) : !mop_alloc(me->instance))   /*@ stock2 -4 @0x41cea8 / @0x41df96 -> 6 (W874) */
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	rc = omci_mcc_vlan_mode_set(ctx, mcc_mode_wanted(ctx));   /*@ OMCID-FIX(mcc unaware without dacl) */
	if (rc == 0)   /* (me_data_write of the attributes the Create's content carried: dp_sbc_layout) */
		rc = ext ? emop_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls))
			 : mop_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls));
	if (rc != 0)   /*@ 7.5.1 mib_me_create @0x40c0a6 runs the shutdown of a failed init: mop_shutdown, in create_fail */
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	return create_ok(mib, rsp);
}
static enum omci_result mop_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{ return mop_create_common(ctx, mib, me, req, rsp, false); }
static enum omci_result emop_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{ return mop_create_common(ctx, mib, me, req, rsp, true); }

static u32 class_count(struct mib *mib, u16 cls)
{
	u32 n = 0;
	for (struct me *m = mib_me_next(mib, cls, NULL); m; m = mib_me_next(mib, cls, m))
		n++;
	return n;
}

/*@ me_shutdown (DATA: stock2 309 @0x41cff8 / 65531 @0x41e0f4): the timer removed; the last instance of the class puts the MCC
 * back to VLAN mode 0; the DACL then the SACL emptied (each node's forwarding entries removed); the data freed. Ours: when it is
 * not the last, the mode follows the dynamic ACL rows left (OMCID-FIX(mcc unaware without dacl)) */
static void mop_teardown_lists(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id);
static void mop_teardown(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id)
{
	bool last = class_count(mib, cls) <= 1;
	if (last)
		(void)omci_mcc_vlan_mode_set(ctx, OMCI_MCC_VLAN_UNAWARE);
	mop_teardown_lists(ctx, mib, cls, id);
	if (!last)
		(void)mcc_mode_follow(ctx);   /*@ OMCID-FIX(mcc unaware without dacl) — (void) as stock2's own mode set above */
}
static void mop_teardown_lists(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id)
{
	if (cls == 309) {
		struct omci_mop_inst *in = mop_inst(id);
		if (!in)
			return;
		for (u32 i = 0; i < in->nd; i++)
			mop_node_rem(ctx, mib, id, &in->d[i], false);
		for (u32 i = 0; i < in->ns; i++)
			mop_node_rem(ctx, mib, id, &in->s[i], true);
		omcid_rows_free(&in->dmem);
		omcid_rows_free(&in->smem);
		mop_lists(in);
		in->nd = in->ns = in->rows_d = in->rows_s = 0;
		in->used = false;
	} else {
		struct omci_emop_inst *in = emop_inst(id);
		if (!in)
			return;
		for (u32 i = 0; i < in->nd; i++)
			emop_node_rem(ctx, mib, id, &in->d[i], false);
		for (u32 i = 0; i < in->ns; i++)
			emop_node_rem(ctx, mib, id, &in->s[i], true);
		omcid_rows_free(&in->dmem);
		omcid_rows_free(&in->smem);
		emop_lists(in);
		in->nd = in->ns = 0;
		in->used = false;
	}
}

/* the class shutdown of 309 (+0x604 = 0x41cff9) and 65531 (0x41e0f5): reached through mib_me_delete from a Delete, a
 * failed init, a MIB reset and the SIGTERM shutdown — the ME is still listed, so class_count counts it */
static void mop_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	mop_teardown(ctx, mib, me->class_id, me->instance);
}

/*@ the copy's size for the framework's buffer (TASKS #648 (2)): attribute 7 / 8 as the copies above compute it (309 rows x 24,
 * stock2 @0x41d186-0x41d19c; 65531 nodes x 120); attribute 9 fits the static buffer (0) */
static u32 mop_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_mop_inst *in = mop_inst(me->instance);
	if (!in || (attr != 7 && attr != 8))
		return 0;
	return (attr == 8 ? in->rows_s : in->rows_d) * MOP_ROW;
}
static u32 emop_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_emop_inst *in = emop_inst(me->instance);
	if (!in || (attr != 7 && attr != 8))
		return 0;
	return (attr == 8 ? in->ns : in->nd) * 120u;
}

static const struct omci_tbl_class mop_tbl = {
	.tbl_mask = MOP_TBL_DACL | MOP_TBL_SACL | MOP_TBL_LGL, .copy = mop_copy, .update = mop_update, .ops = NULL,
	.need = mop_need,
};
static const struct omci_tbl_class emop_tbl = {
	.tbl_mask = MOP_TBL_DACL | MOP_TBL_SACL | MOP_TBL_LGL, .copy = emop_copy, .update = emop_update, .ops = NULL,
	.need = emop_need,
};

/* =========================================================================== 310 Multicast subscriber config info === */
static const struct me_attr msc_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "ME type" },
	{ .number = 2, .size = 2,  .offset = 1,  .readable = 1, .writable = 1, .name = "Multicast oper prof ptr" },
	{ .number = 3, .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Max simultaneous groups" },
	{ .number = 4, .size = 4,  .offset = 5,  .readable = 1, .writable = 1, .name = "Max multicast bandwidth" },
	{ .number = 5, .size = 1,  .offset = 9,  .readable = 1, .writable = 1, .name = "Bandwidth enforcement" },
	{ .number = 6, .size = 20, .offset = 10, .readable = 1, .writable = 1, .name = "Service package table" },
	{ .number = 7, .size = 22, .offset = 30, .readable = 1, .writable = 1, .name = "Allowed preview Gr." },
};
#define MSC_TBL_PKG 0x0400u
#define MSC_TBL_PREVIEW 0x0200u   /*@ attribute 7 (TASKS #629): OMCID-FIX(msc preview table) at msc_copy */
#define MSC_MOP_BIT 0x4000u   /*@ attribute 2: the port reset (`li v0,16384` @0x41efae) */

static enum omci_result msc_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	(void)mib; (void)me;
	max_check(exec, 1, d[MSC_D_TYPE], 1);
	max_check(exec, 5, d[MSC_D_BWENF], 1);
	return OMCI_MR_OK;
}

/*@ stock2 profile_sacl_apply @0x41e9ec: the subscriber's LAN port unknown -> nothing; the profile (309, else 65531; neither ->
 * nothing); for every SACL row its range {da_s, da_e, source} (309 range_get @0x41e650 / 65531 @0x41e6dc) and, for every
 * address a from the start's low word to the end's, one static flow {svid = the row's ANI VID, da = da_s with low word a,
 * source, client 0x0f x 16} created / deleted (each result ignored).
 * OMCID-FIX(sacl cvid uninit) — a stock2 defect NOT copied: the flow's client VID (sp+32) is never written — stack garbage
 *   reaches flw->cvid, which the service capacity / GMI lookups then compare. Ours: 0xffff (no client VID).
 * OMCID-FIX(sacl range end) — a stock2 defect NOT copied: the address loop is `for (a = lo; !(hi < a); a++)` on u32, endless
 *   when the end's low word is 0xffffffff. Ours counts in 64 bits; and a create that fails for memory ends the walk (each further
 *   address would fail the same way — a /8 range would otherwise block the daemon for minutes).
 * OMCID-FIX(emop range ipv4) — a stock2 defect NOT copied: 65531's range_get copies an IPv4 row's address from node+32 /
 *   node+62 (the 12 zero MSB bytes it has just tested) instead of node+44 / node+74, so every IPv4 static range starts and ends
 *   at 0.0.0.0. Ours copies the address. */
static void profile_sacl_apply(struct omci_ctx *ctx, struct mib *mib, struct omci_msc_inst *msc, bool add, u16 prof_id)
{
	static const u8 zero[12];
	struct me *prof;
	u32 nrows;
	if (msc->lan < 0)
		return;
	prof = mib_me_find(mib, 309, prof_id);
	if (!prof)
		prof = mib_me_find(mib, 65531, prof_id);
	if (!prof)
		return;
	if (prof->class_id == 309) {
		const struct omci_mop_inst *in = mop_inst(prof_id);
		nrows = in ? in->ns : 0;
	} else {
		const struct omci_emop_inst *in = emop_inst(prof_id);
		nrows = in ? in->ns : 0;
	}
	/*@ the rows (DATA): stock2 takes attribute 8's tbl_ops (@0x41ea74) through a per-class descriptor {attr 8, row size, vid,
	 * range} — 309 @0x468ebc {12, 0x41e630, 0x41e650}, 65531 @0x468eac {120, 0x41e644, 0x41e6dc} — and walks the SACL with
	 * the ops' get: 309 sacl_get 0x41cc94 (12-B rows, list head at the internal +24, next at node +12), 65531 sacl_get
	 * 0x41dbe8 (120-B rows, head at +132, next at node +120): list order from the head, NULL past the last = s[0 .. ns) */
	for (u32 i = 0; i < nrows; i++) {
		struct omci_mcc_flow f;
		u8 s[16] = { 0 }, e[16] = { 0 }, sa[16] = { 0 };
		u16 vid;
		if (prof->class_id == 309) {   /*@ range_get @0x41e650 + vid @0x41e630 (the same code as the MCC's @0x42eee0) */
			const struct omci_mop_node *n = &mop_inst(prof_id)->s[i];
			if (n->have[0]) {
				memcpy(s + 12, n->part[0] + 10, 4);
				memcpy(e + 12, n->part[0] + 14, 4);
				memcpy(sa + 12, n->part[0] + 6, 4);
			}
			if (n->have[1])
				memcpy(sa, n->part[1] + 2, 12);
			if (n->have[2]) {
				memcpy(s, n->part[2] + 2, 12);
				memcpy(e, n->part[2] + 2, 12);
			}
			vid = n->have[0] ? get_be16(n->part[0] + 4) : 0;
		} else {                       /*@ range_get @0x41e6dc + vid @0x41e644 */
			const u8 *b = emop_inst(prof_id)->s[i].part[0];
			if (memcmp(b + 32, zero, 12) == 0)
				memcpy(s + 12, b + 44, 4);   /*@ OMCID-FIX(emop range ipv4) */
			else
				memcpy(s, b + 32, 16);
			if (memcmp(b + 62, zero, 12) == 0)
				memcpy(e + 12, b + 74, 4);   /*@ OMCID-FIX(emop range ipv4) */
			else
				memcpy(e, b + 62, 16);
			vid = get_be16(b + 4);
		}
		for (u64 a = get_be32(s + 12); a <= get_be32(e + 12); a++) {   /*@ OMCID-FIX(sacl range end) */
			int rc;
			memset(&f, 0, sizeof f);
			f.cvid = 0xffffu;                                 /*@ OMCID-FIX(sacl cvid uninit) */
			f.svid = vid;
			memcpy(f.da, s, 16);
			set_be32(f.da + 12, (u32)a);
			memcpy(f.sa, sa, 16);
			memset(f.ca, 0x0f, 16);
			rc = add ? omci_mcc_port_static_flow_create(ctx, msc->me_id, &f)
				 : omci_mcc_port_static_flow_delete(ctx, msc->me_id, &f);
			if (add && rc == OMCID_MCAST_ERR_MEM)
				break;                                    /*@ OMCID-FIX(sacl range end) */
		}
	}
}

static void msc_pkg_free(struct omci_msc_inst *in) { omcid_rows_free(&in->pkgmem); in->pkg = NULL; in->n = 0; }

/*@ the service package row (DATA: stock2 msp_tbl_entry_set, inlined @0x41ec4e-0x41ede2): clear (0xC0); delete (0x80: every row
 * whose 10-bit key matches; none -> -14); set (0x40: byte 0 &= 0x3f; every matching row overwritten, else appended); op 0 ->
 * -14 */
static int msc_pkg_set(struct omci_msc_inst *in, const u8 *row_in)
{
	u8 row[MSC_ROW];
	u16 key;
	u32 op;
	memcpy(row, row_in, MSC_ROW);
	op = row[0] & 0xc0u;
	key = (u16)((row[0] & 3u) << 8 | row[1]);
	if (op == 0xc0u) {
		msc_pkg_free(in);   /*@ every node freed (stock2 @0x41ec7a-0x41eca8): the mapping given back */
		return 0;
	}
	if (op == 0x80u) {
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < in->n; i++) {
			if ((get_be16(in->pkg[i]) & 0x3ffu) == key) {
				found = true;
				continue;
			}
			if (w != i)
				memcpy(in->pkg[w], in->pkg[i], MSC_ROW);
			w++;
		}
		in->n = w;
		if (!w)
			msc_pkg_free(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	{
		bool over = false;
		for (u32 i = 0; i < in->n; i++)
			if ((get_be16(in->pkg[i]) & 0x3ffu) == key) {
				memcpy(in->pkg[i], row, MSC_ROW);
				over = true;
			}
		if (over)
			return 0;
	}
	/*@ a new row: stock2 mallocs a 28-B node (@0x41ed90, NULL -> -4 @0x41eda6-0x41edb2) with no count limit; the 10-bit key bounds
	 * the list at OMCID_MSC_PKG_KEYS rows. Ours grows it under the memory floor (W874, OMCID-FIX(mc pools under the memory floor)) */
	if (rows_room(&in->pkgmem, in->n, MSC_ROW, 310, in->me_id, "service package table") != 0)
		return OMCID_MCAST_ERR_MEM;
	in->pkg = in->pkgmem.p;
	memcpy(in->pkg[in->n++], row, MSC_ROW);
	return 0;
}

/*@ TASKS #842, OMCID-FIX(a non-router subscriber binds nothing): what a subscriber that HELD its LAN port's multicast pair had
 * programmed, undone — its static flows (each package row's profile and attribute 2's, as the shutdown removes them) and the
 * multicast ext-VLAN of its key with the LAN port's four fields (then the ZTE leg's, as the shutdown clears them): the pair is
 * free for the LAN's owner. Its data (the package rows) stays: it is still stored and answered. */
static int msc_unbind(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct omci_msc_inst *in)
{
	int rc = 0;
	if (!in->bound)
		return 0;
	for (u32 i = 0; i < in->n; i++)
		profile_sacl_apply(ctx, mib, in, false, get_be16(in->pkg[i] + 10));
	profile_sacl_apply(ctx, mib, in, false, get_be16(me->data + MSC_D_MOP));
	if (in->lan >= 0 && (omci_api_mcast_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0 ||
			     omci_api_mcast_zte_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0))
		rc = OMCID_MCAST_ERR_DRV;
	in->bound = in->tags = in->owner = false;
	return rc;
}

/* ... every OTHER subscriber holding LAN lan's pair gives it up (the owner is about to program it: one pair, one holder) */
static void msc_unbind_others(struct omci_ctx *ctx, struct mib *mib, s32 lan, u16 self)
{
	for (u32 i = 0; i < omcid_pool_cap(&msc_tab); i++) {
		struct omci_msc_inst *o = omcid_pool_at(&msc_tab, i);
		struct me *m;
		if (!o->used || !o->bound || o->lan != lan || o->me_id == self)
			continue;
		if ((m = mib_me_find(mib, 310, o->me_id)) != NULL)
			(void)msc_unbind(ctx, mib, m, o);
		else
			o->bound = false;
	}
}

/*@ TASKS #841, OMCID-FIX(tv choice) — the owner's TV delivery on a router port the OLT gave NO subscriber (ME 310): no ME is made;
 * the LAN port's multicast EGRESS set alone is programmed, under the key an OLT subscriber of that bridge port would have (309 << 16
 * | bp), the INGRESS set left off (the channel requests cross as the port's plain VLAN rules send them). It is one more holder of
 * the LAN's one pair (TASKS #842): it takes the pair from any subscriber holding it, and gives it up before an OLT subscriber of
 * the LAN programs (msc_update). A MIB reset or the daemon's stop clears it in the hardware (mcast_reset with a context: it runs
 * before the VLAN group forgets the ext-VLAN maps, the groups running in source-name order); a MIB build forgets it. */
static struct { bool held; u16 bp, lan; u8 ds_ctrl; u16 ds_tci; int rc; } g_port;

int omci_mcast_port_tv_clear(struct omci_ctx *ctx)
{
	int rc;
	if (!g_port.held)
		return 0;
	rc = omci_api_mcast_ext_vlan_clear(ctx, g_port.bp, g_port.lan);
	if (rc == 0)
		memset(&g_port, 0, sizeof g_port);   /* (a failed clear is tried again by the next compile) */
	return rc;
}

int omci_mcast_port_tv_set(struct omci_ctx *ctx, struct mib *mib, u16 bp, u16 lan, u8 ds_ctrl, u16 ds_tci)
{
	if (g_port.held && (g_port.bp != bp || g_port.lan != lan) && omci_mcast_port_tv_clear(ctx) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mib)
		msc_unbind_others(ctx, mib, (s32)lan, bp);
	if (g_port.held && g_port.rc == 0 && g_port.ds_ctrl == ds_ctrl && g_port.ds_tci == ds_tci &&
	    omci_api_mcast_ext_vlan_check(ctx, bp, lan, 0, ds_ctrl) == 1)
		return 0;   /* held and read back: nothing to write again */
	g_port.held = true;   /* (from the first request on: an entry may be mapped under the key) */
	g_port.bp = bp;
	g_port.lan = lan;
	g_port.ds_ctrl = ds_ctrl;
	g_port.ds_tci = ds_tci;
	g_port.rc = omci_api_mcast_ext_vlan_set(ctx, bp, lan, 0, 0, ds_ctrl, ds_tci);
	return g_port.rc;
}

/*@ 310 me_update (DATA: stock2 @0x41ec24): the service package row (attribute 6); then the profile = the first row's MOP pointer,
 * else attribute 2; no such 309 / 65531 -> done (0); its SACL applied (add); the MC ext-VLAN of the LAN port (US control =
 * profile attr 5, US TCI = attr 4, DS control / TCI = attr 16 bytes 0 / 1..2 — both 0 when a ZTE ME 65282 of the profile's
 * instance exists; an error -> -13); the ZTE leg (below); attribute 2 in the mask -> mcc_port_reset (its error returned).
 * The ZTE leg (DATA @0x41ef36-0x41efaa): the ME 65282 found at @0x41eea2 (the same lookup that zeroed the DS control) is read
 * whole through its getters under its lock (me_data_read 0x40ab28, 26 B @0x41ef52; an error returned as is — 65282 has no
 * getter, so the stored bytes), then 0x4438f0(me_id, LAN, control mode = byte 0, n = byte 1, the rows = bytes 2..25); an
 * error -> -13 "DS ExtVLAN update failed" (@0x41ef94-0x41efa8). */
/* #CLONE-DELTA(owner multicast VLAN) (user 2026-11-11: the 19.07 firmware's mvlan / mvlansource, as its vlan.sh
 * funWithmVlan did them): with gpon.onu.mcast_vlan set (omci_mcast_owner_vlan_set) the DS leg is the owner's — A[@P] (mvlan):
 * DS control 3 (replace TCI with PCP P) when router_pcp in 0..7, else DS control 4 (replace the VID, G.988 9.3.27 attr 16)
 * with VID A, in place of the profile's control AND of a ZTE ME 65282's rows; M (mvlansource) besides: the profile's
 * dynamic ACL row 0 as vlan.sh wrote it (mop_owner_dacl). The US leg (the joins) stays the OLT's. */
static u16 mc_own_router, mc_own_olt;   /* gpon.onu.mcast_vlan: A, M (0 = none) */
static s8 mc_own_pcp = -1;              /* gpon.onu.mcast_vlan: @P (-1 = unset, 0..7 = replace TCI) */
static u8 mc_own_igmp_ver = 0;          /* gpon.onu.igmp_version: 0 = follow OLT, 1..3 = force */

/* vlan.sh's `omci meads 309 $me309 7 40 00 $muti_port $sb309 00 00 00 00 e0 00 01 00 ef ff ff ff 00 00 00 00 00 00`: a Set of
 * the dynamic ACL's row 0 (it replaces the OLT's row 0, as there) = the GEM port of the first multicast GEM IW TP (ME 281 ->
 * its ME 268's port ID), VID M, any source, 224.0.1.0-239.255.255.255, no imputed bandwidth. It admits the operator's
 * multicast VLAN; the VID the router gets is attribute 16's. Through the handler an OLT's Set reaches (mop_acl_set). No
 * multicast GEM TP yet: nothing (vlan.sh: the same), the next 310 update writes it. A 65531 profile: none (vlan.sh: ME 309). */
static void mop_owner_dacl(struct omci_ctx *ctx, struct mib *mib, u16 prof_id)
{
	struct omci_mop_inst *in = mop_inst(prof_id);
	struct me *mgi = mib_me_next(mib, 281, NULL), *ctp;
	u8 row[MOP_ROW] = { 0x40, 0x00 };
	if (!in || !mgi)
		return;
	ctp = mib_me_find(mib, 268, get_be16(mgi->data + MGI_D_CTP));
	if (!ctp)
		return;
	memcpy(row + 2, ctp->data, 2);
	set_be16(row + 4, mc_own_olt);
	row[10] = 0xe0; row[12] = 0x01;                                  /* 224.0.1.0 */
	row[14] = 0xef; row[15] = 0xff; row[16] = 0xff; row[17] = 0xff;  /* 239.255.255.255 */
	if (mop_acl_set(ctx, mib, in, false, row) == 0)
		(void)mcc_mode_follow(ctx);
}

static int msc_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_msc_inst *in = msc_inst(me->instance);
	struct me *prof, *zte;
	u16 prof_id;
	u8 ds_ctrl, us_ctrl;
	u16 ds_tci, us_tci;
	const u8 *pd;
	bool ext;
	int rc;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if (mask & MSC_TBL_PKG) {
		rc = msc_pkg_set(in, nd + MSC_D_PKG);
		if (rc != 0)
			return rc;
	}
	if (in->lan >= 0 && !omcid_place_lan_owner(ctx, me->instance)) {   /*@ OMCID-FIX(a non-router subscriber binds nothing) */
		in->tags = in->owner = false;
		return msc_unbind(ctx, mib, me, in);
	}
	if (in->lan >= 0) {
		msc_unbind_others(ctx, mib, in->lan, me->instance);
		if (g_port.held && g_port.lan == (u16)in->lan)   /*@ OMCID-FIX(tv choice): the OLT's subscriber takes the pair */
			(void)omci_mcast_port_tv_clear(ctx);
	}
	prof_id =in->n ? get_be16(in->pkg[0] + 10) : get_be16(nd + MSC_D_MOP);
	prof = mib_me_find(mib, 309, prof_id);
	if (!prof)
		prof = mib_me_find(mib, 65531, prof_id);
	in->tags = in->owner = false;   /*@ (TASKS #740: set again below when the LAN port's multicast ext-VLAN is programmed) */
	if (!prof)
		return 0;
	in->bound = in->lan >= 0;       /* from here this subscriber writes its LAN's pair and static flows */ /*@ TASKS #842 */
	profile_sacl_apply(ctx, mib, in, true, prof_id);
	ext = prof->class_id != 309;
	pd = prof->data;
	us_ctrl = pd[MOP_D_US_CTRL];
	us_tci = get_be16(pd + MOP_D_US_TCI);
	zte = mib_me_find(mib, ZTE_CLASS, prof_id);
	if (zte) {
		ds_ctrl = 0;
		ds_tci = 0;
	} else {
		const u8 *t = pd + (ext ? EMOP_D_DS_TCI : MOP_D_DS_TCI);
		ds_ctrl = t[0];
		ds_tci = get_be16(t + 1);
		/*@ W1462 A1 (TASKS #862): a G-010G-R on an ISAM 4.0 — its UNI's 65297 / 65305 over the profile's controls, as its
		 * daemon's Alu40 filler (omcid_alu.h); the owner's TV choice below stays over both */
		(void)omcid_alu_mc_tags(mib, me->instance, &us_ctrl, &ds_ctrl, &ds_tci, NULL, NULL);
	}
	/*@ OMCID-FIX(tv choice) — TASKS #740 (W1160), ours: the owner's TV delivery (gpon.onu.mc_vlan) is realised HERE, on the
	 * LAN port's multicast ext-VLAN the profile's controls would program — the placement's last compile names the controls for
	 * this subscriber (omcid_place.h R7's TV arm); the profile, and every OLT read of it, keep the OLT's values. Not under a
	 * ZTE ME 65282 (its own downstream tags: the choice is refused there) */
	in->owner = !zte && omcid_place_mc_tags(mib, me->instance, &us_ctrl, &us_tci, &ds_ctrl, &ds_tci);
	in->tags = true;
	in->us_ctrl = us_ctrl;
	in->us_tci = us_tci;
	in->ds_ctrl = ds_ctrl;
	in->ds_tci = ds_tci;
	if (mc_own_router) {
		in->owner = true;
		if (mc_own_pcp >= 0 && mc_own_pcp <= 7) {
			in->ds_ctrl = ds_ctrl = 3;
			in->ds_tci = ds_tci = (u16)(((u16)(mc_own_pcp & 7) << 13) | (mc_own_router & 0x0fffu));
		} else {
			in->ds_ctrl = ds_ctrl = 4;
			in->ds_tci = ds_tci = mc_own_router;
		}
	}
	in->rc = omci_api_mcast_ext_vlan_set(ctx, me->instance, (u16)in->lan, us_ctrl, us_tci, ds_ctrl, ds_tci);
	if (in->rc != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mc_own_olt && !ext)
		mop_owner_dacl(ctx, mib, prof_id);
	if (zte && !mc_own_router) {
		u8 zd[OMCID_ME_DATA_MAX];
		omcid_me_data_read(ctx, mib, zte, zd);
		if (omci_api_mcast_zte_ext_vlan_set(ctx, me->instance, (u16)in->lan, zd[0], zd[1], zd + 2) != 0)
			return OMCID_MCAST_ERR_DRV;
	}
	if (mask & MSC_MOP_BIT)
		return omci_mcc_port_reset(ctx, me->instance);
	return 0;
}

void omci_mcast_owner_vlan_set(struct omci_ctx *ctx, struct mib *mib, u16 router_vid, s8 router_pcp, u16 olt_vid)
{
	if (router_pcp < 0 || router_pcp > 7)
		router_pcp = -1;
	if (!router_vid) {
		olt_vid = 0;
		router_pcp = -1;
	}
	if (router_vid == mc_own_router && router_pcp == mc_own_pcp && olt_vid == mc_own_olt)
		return;
	mc_own_router = router_vid;
	mc_own_pcp = router_pcp;
	mc_own_olt = olt_vid;
	if (!mib)
		return;
	/* M taken away leaves the ACL row it wrote, as vlan.sh did (the OLT's own row 0 is gone; its next Set or registration
	 * brings it back) */
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m))
		(void)msc_update(ctx, mib, m, m->data, 0);
}

void omci_mcast_owner_igmp_ver_set(u8 ver)
{
	mc_own_igmp_ver = (ver >= 1u && ver <= 3u) ? ver : 0u;
}

u8 omci_mcast_owner_igmp_ver_get(void)
{
	return mc_own_igmp_ver;
}

int omci_mcast_msc_retag(struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	struct me *m = mib ? mib_me_find(mib, 310, inst) : NULL;
	if (!m)
		return -11;
	return msc_update(ctx, mib, m, m->data, 0);
}

void omci_mcast_lan_owner_sync(struct omci_ctx *ctx, struct mib *mib)
{
	if (!mib)
		return;
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		struct omci_msc_inst *in = msc_inst(m->instance);
		if (in && in->lan >= 0 && in->bound != omcid_place_lan_owner(ctx, m->instance))
			(void)msc_update(ctx, mib, m, m->data, 0);
	}
}

/*@ 310 tbl_copy (DATA: stock2 @0x41e8f8): attribute 6 = rows x 20 B, bytes 0..11 as stored, 12..19 zero; another -> -7.
 * OMCID-FIX(msc preview table) — attribute 7 "Allowed preview groups table" (G.988, 22-B rows, OMCC 0xA1 and later: at the
 *   default -o 160 it stays invalid, so nothing changes on the wire there). Stock2's record 0x468848 has 6 attributes. MaxLinear
 *   omcid 8.19.3 (record 0xf6938, DATA: omcid819_later.json) declares it but keeps no rows: its update (0x70db4) acts on the
 *   service package bit 0x400 only, so a Set of attribute 7 is accepted and dropped, and its tbl_copy (0x70754) answers
 *   attribute 6 only (`li v0,6; bne` @0x707b4 -> -20), so its Get of attribute 7 FAILS (result 9). Ours accepts the Set as
 *   8.19.3 does (nothing in our multicast control uses preview groups) and answers the Get with the table it holds: empty
 *   (result 0, size 0) — the honest size of a table no row is kept in, where 8.19.3's answer contradicts its own Set. */
static enum omci_result msc_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_msc_inst *in = msc_inst(me->instance);
	(void)ctx; (void)mib;
	*size = 0;
	if (in && attr == 7)
		return OMCI_MR_OK;
	if (!in || attr != 6 || in->n * MSC_ROW > cap)
		return OMCI_MR_PROC_ERR;
	for (u32 i = 0; i < in->n; i++) {
		memcpy(buf + MSC_ROW * i, in->pkg[i], 12);
		memset(buf + MSC_ROW * i + 12, 0, 8);
	}
	*size = in->n * MSC_ROW;
	return OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x41f010): each row's profile SACL removed, then attribute 2's; a known LAN port: the MC ext-VLAN
 * cleared (@0x41f09a -> 0x43e200), then the ZTE one (@0x41f0b2 -> 0x443d48: map 40 key 0xff02 << 16 | me_id, and the LAN
 * port's egress MC ext-VLAN pair written (0, 0) again — #375 2026-10-14, the 2nd table-67 read/write the teardown harness
 * showed); either error -> -13, the rest skipped; the data freed; mcc_port_reset (its error returned) */
static int msc_teardown(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct omci_msc_inst *in)
{
	/*@ OMCID-FIX(a non-router subscriber binds nothing) — TASKS #842: a subscriber that never held its LAN's pair has nothing to
	 * undo there — no static flow, no LAN write, no port reset (the joins the core holds on that LAN are the owner's) */
	if (!in->bound) {
		msc_pkg_free(in);
		in->used = false;
		return 0;
	}
	in->bound = false;
	for (u32 i = 0; i < in->n; i++)
		profile_sacl_apply(ctx, mib, in, false, get_be16(in->pkg[i] + 10));
	msc_pkg_free(in);
	profile_sacl_apply(ctx, mib, in, false, get_be16(me->data + MSC_D_MOP));
	if (in->lan >= 0 && (omci_api_mcast_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0 ||
			     omci_api_mcast_zte_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0))   /*@ @0x41f09a / @0x41f0b2 */
		return OMCID_MCAST_ERR_DRV;
	in->used = false;
	return omci_mcc_port_reset(ctx, me->instance);
}

/*@ Create = me_init (DATA: stock2 @0x41f104): the internal data (36 B; ours starts with no LAN port —
 * OMCID-FIX(msc lan uninit): stock's malloc'd LAN word is unset until the checks pass, and a failed init's shutdown hands
 * that garbage to the ext-VLAN clear); ME type (attribute 1) other than 0 -> -1; the bridge port (ME 47, same instance; absent -> its error); its TP
 * type must be 1, 11 or 7 ("invalid connection" -14); the LAN port = uni2lan(TP pointer) (an error -> -1); me_data_write of the
 * set-by-create attributes (the update above, attribute 2 included -> a port reset); then mcc_port_reset again. */
static enum omci_result msc_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct omci_msc_inst *in;
	struct me *bp;
	enum omci_result r;
	u8 lan;
	int rc = 0;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	in = msc_alloc(me->instance);
	if (!in)   /*@ stock2 -4 @0x41f12c-0x41f146 -> 6 (W874) */
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	in->lan = -1;                                               /*@ OMCID-FIX(msc lan uninit) */
	bp = mib_me_find(mib, 47, me->instance);
	if (me->data[MSC_D_TYPE] != 0)
		rc = OMCI_API_ERROR;
	else if (!bp)
		rc = -11;                                               /* mib_me_find's error: the create worker answers 3 */
	else if (bp->data[3] != 1 && bp->data[3] != 11 && bp->data[3] != 7)
		rc = OMCID_MCAST_ERR_INVAL;
	else if (omci_api_uni2lan(ctx, get_be16(bp->data + 4), &lan) != 0)
		rc = OMCI_API_ERROR;
	if (rc == 0) {
		in->lan = lan;
		rc = msc_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls));   /* (the Create's layout) */
	}
	if (rc == 0 && omcid_place_lan_owner(ctx, me->instance))   /*@ OMCID-FIX(a non-router subscriber binds nothing): not a */
		rc = omci_mcc_port_reset(ctx, me->instance);          /* non-owner's (the LAN's joins are the owner's) */
	if (rc != 0)   /* the create worker's mapping (0x429d44-0x429d64): -12 / -11 -> 3, -4 -> 6, any other -> 1 */
		return create_fail(mib, me, rsp, (rc == -11 || rc == -12) ? OMCI_MR_PARAM_ERR :
				   rc == -4 ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR, 0);   /* its shutdown (msc_shutdown) runs there */
	return create_ok(mib, rsp);
}

/* the class shutdown (record +0x604 = 0x41f011): msc_teardown for an instance with internal data, the data freed. A
 * Delete (the generic 0x42a928), a failed init, a MIB reset and the SIGTERM shutdown all reach it through mib_me_delete. */
static void msc_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omci_msc_inst *in = msc_inst(me->instance);
	if (in) {
		(void)msc_teardown(ctx, mib, me, in);
		in->used = false;
	}
}

/*@ the copy's size (W874): attribute 6 = rows x 20 B (stock2 tbl_copy @0x41e8f8 mallocs it) */
static u32 msc_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_msc_inst *in = msc_inst(me->instance);
	return in && attr == 6 ? in->n * MSC_ROW : 0u;
}

static const struct omci_tbl_class msc_tbl = { .tbl_mask = MSC_TBL_PKG | MSC_TBL_PREVIEW, .copy = msc_copy, .update = msc_update,
					      .ops = NULL, .need = msc_need };

/* =============================================================================== 311 Multicast subscriber monitor === */
static const struct me_attr msm_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "ME type" },
	{ .number = 2, .size = 4,  .offset = 1,  .readable = 1, .writable = 0, .name = "Current MC bandwidth" },
	{ .number = 3, .size = 4,  .offset = 5,  .readable = 1, .writable = 0, .name = "Join msg counter" },
	{ .number = 4, .size = 4,  .offset = 9,  .readable = 1, .writable = 0, .name = "Bandwidth exc counter" },
	{ .number = 5, .size = 24, .offset = 13, .readable = 1, .writable = 0, .name = "IPv4 Active group list" },
	{ .number = 6, .size = 58, .offset = 37, .readable = 1, .writable = 0, .name = "IPv6 Active group list" },
};

static enum omci_result msm_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	(void)mib; (void)me;
	max_check(exec, 1, d[MSM_D_TYPE], 1);
	return OMCI_MR_OK;
}

/*@ tbl_copy (DATA: stock2 @0x41f3b4): attribute 5 = the port's IPv4 active groups (24-B rows), 6 = the IPv6 ones (58 B), from
 * mcc_port_monitor_ipv4/ipv6_agl_get (@0x42b64c / @0x42b690); another -> -7 */
static enum omci_result msm_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	u32 row = attr == 5 ? 24u : 58u, num = 0;
	(void)mib;
	*size = 0;
	if (attr != 5 && attr != 6)
		return OMCI_MR_PROC_ERR;
	if (omci_mcc_port_agl_get(ctx, me->instance, row, NULL, 0, &num) != 0 || num * row > cap)
		return OMCI_MR_PROC_ERR;
	if (num && omci_mcc_port_agl_get(ctx, me->instance, row, buf, num * row, &num) != 0)
		return OMCI_MR_PROC_ERR;
	*size = num * row;
	return OMCI_MR_OK;
}

/*@ Get with the attribute 2 / 3 / 4 hooks (DATA: stock2 @0x41f2b0 / @0x41f280 / @0x41f250 -> mcc_port_monitor_data_get type 0 /
 * 1 / 2); a failing hook fails the Get's result */
static enum omci_result msm_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	bool failed = false;
	if (req->content_len >= 2) {
		u16 mask = get_be16(req->content);
		static const u8 attr[3] = { 2, 3, 4 }, off[3] = { MSM_D_CURBW, MSM_D_JOINS, MSM_D_BWEXC };
		for (u8 t = 0; t < 3; t++) {
			u32 v = 0;
			if (!(mask & omci_attr_bit(attr[t])))
				continue;
			if (omci_mcc_port_monitor_data_get(ctx, me->instance, t, &v) != 0)
				failed = true;
			else
				set_be32(me->data + off[t], v);
		}
	}
	return hooked_get(ctx, mib, me, req, rsp, failed);
}

/*@ me_data_read for the read-out (meg / mib.dump / me.get / the agent / the logger's MIB) and the MIB-upload snapshot. stock2's
 * me_data_read 0x40ab28 runs every attribute's get hook on each whole-ME read (W874, measured on ME 281: k1137), and the 311
 * record @0x468f68 holds hooks for attributes 2 / 3 / 4 at descriptor +0x14 (DATA: 0x41f2b1 / 0x41f281 / 0x41f251, the same
 * slot as 281's attribute 6 hook 0x41bed1 that W874's mgi_data_read mirrors). Ours had no data_read until W1138 (TASKS #728),
 * so every read-out showed the counters the OLT's last Get had stored — sudo's r677: join counter 0, no OLT Get of 311 in
 * his session, whatever the multicast core had counted. The live values into the copy; a failing hook leaves its stored
 * value (the read-out has no per-attribute result). */
static int msm_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	static const u8 off[3] = { MSM_D_CURBW, MSM_D_JOINS, MSM_D_BWEXC };
	(void)mib;
	for (u8 t = 0; t < 3; t++) {
		u32 v = 0;
		if (omci_mcc_port_monitor_data_get(ctx, me->instance, t, &v) == 0)
			set_be32(data + off[t], v);
	}
	return 0;
}

/*@ Create = me_init (DATA: stock2 @0x41f46c): ME type other than 0 -> -1; the ME 47 of the same instance must exist; the data
 * written. Shutdown @0x41f444 does nothing. */
static enum omci_result msm_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (me->data[MSM_D_TYPE] != 0)                /* init 0x41f46c: -1 -> 1 */
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	if (!mib_me_find(mib, 47, me->instance))      /* mib_me_find's -11 -> 3 (the create worker 0x429d4a) */
		return create_fail(mib, me, rsp, OMCI_MR_PARAM_ERR, 0);
	return create_ok(mib, rsp);
}


/*@ the copy's size (W874): the port's active groups x 24 / 58 B (stock2 tbl_copy @0x41f3b4 mallocs it; the MCC's groups have no
 * count limit since W874, so a port past 170 IPv4 groups no longer fits the static 4,096-B copy) */
static u32 msm_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	u32 row = attr == 5 ? 24u : 58u, num = 0;
	if ((attr != 5 && attr != 6) || omci_mcc_port_agl_get(ctx, me->instance, row, NULL, 0, &num) != 0)
		return 0;
	return num * row;
}

static const struct omci_tbl_class msm_tbl = { .tbl_mask = 0x0c00u, .copy = msm_copy, .update = NULL, .ops = NULL,
					      .need = msm_need };

/* =============================================================================== the timers (daemon hook) ====== */
/*@ stock2 refresh handlers @0x41cf84 (309) / @0x41e07c (65531): the timer cleared, then me_attr_refresh(mask 0) of every ME 310
 * (@0x41ca0c) — the 310 update with an empty mask: the profile's SACL re-applied and the MC ext-VLAN re-set */
static struct mib *timer_mib;   /* the MIB the timers refresh (the last one a Create / Set / reset saw) */

void omci_mcast_timers_run(struct omci_ctx *ctx, u64 now_ms)
{
	u32 fired = 0;
	struct mib *mib = ctx && ctx->mib ? ctx->mib : timer_mib;
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		if (t->used && t->timer && now_ms >= t->timer_due) {
			t->timer = false;
			fired++;
		}
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		if (t->used && t->timer && now_ms >= t->timer_due) {
			t->timer = false;
			fired++;
		}
	}
	if (!mib)
		return;
	while (fired--)   /* one refresh of every ME 310 per expired timer, as stock's one handler run per timer */
		for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m))
			(void)msc_update(ctx, mib, m, m->data, 0);
	zte_timers_run(ctx, mib, now_ms);   /* ME 65282's 1-s timers (0x4285ec) */
}

s64 omci_mcast_timers_next(void)
{
	s64 best = -1;
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		const struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		if (t->used && t->timer && (best < 0 || (s64)t->timer_due < best))
			best = (s64)t->timer_due;
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		const struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		if (t->used && t->timer && (best < 0 || (s64)t->timer_due < best))
			best = (s64)t->timer_due;
	}
	{
		s64 z = zte_timers_next();
		if (z >= 0 && (best < 0 || z < best))
			best = z;
	}
	return best;
}

/* ============================================================================= 65282 ZTE EMOP (ZTE OLTs) ===== */
/* The class (DATA, record 0x47e1e0 +0x588..+0x628): Create 0x42a850 / Delete 0x42a928 / Set 0x42a154 / Get 0x42a44c (the
 * generic handlers), init 0x428768, shutdown 0x42871c, validate = default_me_validate 0x42a980 (attr 1 ENUM {0, 1, 2}, attr 2
 * UINT 0..6), update 0x4286a0; no get hook, no table attribute; data 26 B = 1 Control mode (1) · 2 Number of translation
 * entries (1) · 3 VLAN translation table (24 = 6 rows of 4 B), all set-by-create.
 * What it does (INFERENCE from the code below): every Create / changed Set (re)arms a 1-s timer; when it fires, every ME 310
 * re-runs its update with an empty mask — which re-programs the MC ext-VLAN with the DS control zeroed and, because this ME
 * exists, the ZTE DS translation of 0x4438f0 (msc_update). So a 65282 change reaches the hardware 1 s later, once per burst. */
static struct zte_tmr *zte_slot(u16 inst, bool alloc)
{
	struct zte_tmr *free_slot;
	for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
		if (zte_at(i)->used && zte_at(i)->inst == inst)
			return zte_at(i);
	if (!alloc || !(free_slot = omcid_pool_take(&zte_tab, NULL)))
		return NULL;
	memset(free_slot, 0, sizeof *free_slot);
	free_slot->used = true;
	free_slot->inst = inst;
	return free_slot;
}

/*@ update 0x4286a0(ctx, me, data, mask) — the data and the mask are not read: a pending timer removed (timeout_event_remove
 * 0x410544 @0x4286c2, its error returned — it always answers 0, `jr ra; li v0,0` @0x410326), the id cleared (@0x4286d0), then
 * timeout_event_add 0x41045c(ctx, &id, 1000 ms, handler 0x4285ec, class 65282, the ME's instance) (@0x4286ee; its error
 * returned). The init 0x428768 reaches it through me_data_write 0x40afd8 (@0x4287ca: the set-by-create mask), so a Create arms
 * the timer too; a Set reaches it only when a value changed (is_data_updated 0x40af44). */
static enum omci_result zte_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct zte_tmr *t = zte_slot(me->instance, true);
	(void)ctx; (void)mib;
	if (!t)
		return OMCI_MR_PROC_ERR;   /* stock2's failed malloc of the 4-B internal (the memory floor refused a chunk) */
	t->armed = true;
	t->due = omci_mcc_now_ms() + ZTE_TIMER_MS;
	return OMCI_MR_OK;
}

/*@ shutdown 0x42871c(ctx, me): the pending timer removed (@0x428734; its error returned, never), the internal freed (@0x42874a) */
static void zte_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct zte_tmr *t = zte_slot(me->instance, false);
	(void)ctx; (void)mib;
	if (t)
		memset(t, 0, sizeof *t);
}

/*@ the timer handler 0x4285ec(ctx, event): the MIB read-locked (FRAMEWORK), the ME found by the event's class / instance (event +12 /
 * +14, mib_me_find 0x40bd58 @0x428600; a miss returns its error — ours cannot miss: the shutdown drops the timer); under the
 * ME's lock its timer id cleared (@0x428620); then mib_walk_by_class 0x40c5b8(ctx, 310, 0x4284b0) (@0x428630) — per ME 310,
 * in the class list's order, under its ME lock: 0x4284b0 = me_attr_refresh 0x40b620(ctx, me, mask 0): an ACTIVE ME's update
 * (record +0x60c, `jalr` @0x40b664) on its own data with that empty mask, an inactive one's omci_hook "update" (@0x40b674,
 * answering 0). The walk STOPS at the first non-zero answer (`bnez s1` @0x40c61c) and the handler logs "ERROR(%d) Can't
 * refresh Subscriber(s)" (@0x42863e). The locks and the timer thread are FRAMEWORK: ours runs from the multicast group's
 * timer tick in the one loop. */
static void zte_fire(struct omci_ctx *ctx, struct mib *mib, struct zte_tmr *t)
{
	t->armed = false;
	if (!mib || !mib_me_find(mib, ZTE_CLASS, t->inst))
		return;
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		if (m->flags & OMCI_ME_F_INACTIVE) {
			if (ctx && ctx->run.hook)
				ctx->run.hook(ctx, "update", m->class_id, m->instance);
			continue;
		}
		if (omcid_me_update(ctx, mib, m, NULL, 0) != OMCI_MR_OK)
			break;
	}
}

static void zte_timers_run(struct omci_ctx *ctx, struct mib *mib, u64 now_ms)
{
	for (;;) {
		struct zte_tmr *first = NULL;
		for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
			if (zte_at(i)->used && zte_at(i)->armed && now_ms >= zte_at(i)->due &&
			    (!first || zte_at(i)->due < first->due))
				first = zte_at(i);
		if (!first)
			return;
		zte_fire(ctx, mib, first);   /* the earliest first, as stock2's timeout list fires them */
	}
}

static s64 zte_timers_next(void)
{
	s64 best = -1;
	for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
		if (zte_at(i)->used && zte_at(i)->armed && (best < 0 || (s64)zte_at(i)->due < best))
			best = (s64)zte_at(i)->due;
	return best;
}

static const struct me_attr zte_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0, .readable = 1, .writable = 1, .name = "Control Mode" },
	{ .number = 2, .size = 1,  .offset = 1, .readable = 1, .writable = 1, .name = "Number of Trans Entries" },
	{ .number = 3, .size = 24, .offset = 2, .readable = 1, .writable = 1, .name = "VLAN Trans Table" },
};

/* ================================================================================ the static me_class tables = */
static const struct me_class me_mgi = {
	.class_id = 281, .name = "Multicast GEM TP",
	.attrs = mgi_attrs, .nattr = (u8)ARRAY_LEN(mgi_attrs), .data_size = MGI_SIZE,
	.sbc_mask = 0xF300,   /* attrs 1-4, 7, 8 (DATA: model prop 'S') */
	.validate = mgi_validate,
	.data_read = mgi_data_read,   /*@ attr 6 get handler @0x41bed0 (W874) */
	.shutdown_ex = mgi_shutdown,   /*@ @0x41c908 */
	.tbl = &mgi_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = mgi_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = mgi_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class me_mop = {
	.class_id = 309, .name = "Multicast oper profile",
	.attrs = mop_attrs, .nattr = (u8)ARRAY_LEN(mop_attrs), .data_size = MOP_SIZE,
	.sbc_mask = 0xFC79,   /* attrs 1-6, 10-13, 16 */
	.validate = mop_validate,
	.shutdown_ex = mop_shutdown,   /*@ @0x41cff8 */
	.tbl = &mop_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = mop_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class me_emop = {
	.class_id = 65531, .name = "Ext MC Oper Profile",
	.attrs = emop_attrs, .nattr = (u8)ARRAY_LEN(emop_attrs), .data_size = EMOP_SIZE,
	.sbc_mask = 0xFC59,   /* attrs 1-6, 10, 12, 13, 16 */
	.validate = emop_validate,
	.shutdown_ex = mop_shutdown,   /*@ @0x41e0f4 */
	.tbl = &emop_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = emop_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

/*@ OMCID-FIX(msc get next) — a stock2 defect NOT copied: 310's record @0x468848 has no Get-Next action, so the OLT can read the
 *   service package table's size (Get) but never its rows ("command not supported"). Ours wires the framework's Get-Next. */
static const struct me_class me_msc = {
	.class_id = 310, .name = "Multicast subscriber conf",
	.attrs = msc_attrs, .nattr = (u8)ARRAY_LEN(msc_attrs), .data_size = MSC_SIZE,
	.sbc_mask = 0xF800,   /* attrs 1-5 */
	.validate = msc_validate,
	.shutdown_ex = msc_shutdown,   /*@ @0x41f010 */
	.tbl = &msc_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = msc_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
		[OMCI_ACT_GET_NEXT] = omci_tbl_get_next,   /*@ OMCID-FIX(msc get next) */
	},
};

static const struct me_class me_msm = {
	.class_id = 311, .name = "Multicast subscriber mon",
	.attrs = msm_attrs, .nattr = (u8)ARRAY_LEN(msm_attrs), .data_size = MSM_SIZE,
	.sbc_mask = 0x8000,   /* attr 1 */
	.validate = msm_validate,
	.data_read = msm_data_read,   /*@ attrs 2 / 3 / 4 get hooks @0x41f2b0 / @0x41f280 / @0x41f250 (W1138) */
	.tbl = &msm_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = msm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = msm_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};

/* 65282: Create = the generic create worker (validate, then mib_me_create + the init 0x428768: the internal, then me_data_write
 * = validate again + the update above, which arms the timer) — dp_create's shape; Set / Get / Delete the generic ones. */
static const struct me_class me_zte = {
	.class_id = ZTE_CLASS, .name = "ZTE EMOP",
	.attrs = zte_attrs, .nattr = (u8)ARRAY_LEN(zte_attrs), .data_size = 26,
	.sbc_mask = 0xE000,   /* attrs 1-3 (model prop 'S') */
	.update = zte_update,
	.shutdown_ex = zte_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};

static const struct me_class *const mcast_classes[] = { &me_mgi, &me_mop, &me_msc, &me_msm, &me_emop, &me_zte };

/*@ MIB build (ctx NULL): every multicast state empty — the ME tables, map 22 + the ANI exception meter record, the MCC (call
 * omci_mcc_init AFTER mib_init). MIB-Reset / SIGTERM (ctx set): the driver teardown has ALREADY run — mib_destroy deleted
 * every 65531, 309, 310, 311 and 281 in stock2's class order through their shutdown hooks (mop_shutdown: the VLAN mode at the
 * class's last instance and the ACL nodes; msc_shutdown: the SACLs, the MC ext-VLAN, mcc_port_reset; mgi_shutdown: the
 * addresses and the destroy). #375, 2026-10-14: this hook used to emulate them after every class (MC ext-VLAN clears,
 * every MCC port cleared, the multicast IWTPs, the VLAN mode); what is left is the state. The ANI exception meter reset
 * (0x432124) is mib_destroy's api tail (omcid_startup.c). */
static void mcast_reset(struct omci_ctx *ctx)
{
	if (ctx) {
		omci_mcc_ports_forget(ctx);            /* (a group joined on a port no ME 310 names) */
		(void)omci_mcast_port_tv_clear(ctx);   /* no ME owns the router port's own TV program — cleared here */
		timer_mib = ctx->mib;
	} else {
		omci_api_mcast_reset();
		omci_mcc_reset();
		memset(&g_port, 0, sizeof g_port);
		timer_mib = NULL;
	}
	/*@ every list's mapping given back first (TASKS #648 (2), W874), then the grown instance chunks */
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		omcid_rows_free(&t->dmem);
		omcid_rows_free(&t->smem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		omcid_rows_free(&t->dmem);
		omcid_rows_free(&t->smem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&mgi_tab); i++) {
		struct omci_mgi_inst *t = omcid_pool_at(&mgi_tab, i);
		omcid_rows_free(&t->v4mem);
		omcid_rows_free(&t->v6mem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&msc_tab); i++)
		omcid_rows_free(&((struct omci_msc_inst *)omcid_pool_at(&msc_tab, i))->pkgmem);
	omcid_pool_release(&mgi_tab);
	omcid_pool_release(&mop_tab);
	omcid_pool_release(&emop_tab);
	omcid_pool_release(&msc_tab);
	omcid_pool_release(&zte_tab);
	memset(mgi_base, 0, sizeof mgi_base);
	memset(mop_base, 0, sizeof mop_base);
	memset(emop_base, 0, sizeof emop_base);
	memset(msc_base, 0, sizeof msc_base);
	memset(zte_base, 0, sizeof zte_base);
}

static const struct omcid_group mcast_group = {
	"mcast", mcast_classes, (u32)ARRAY_LEN(mcast_classes), NULL, 0, mcast_reset
};
OMCID_GROUP(mcast_group);
