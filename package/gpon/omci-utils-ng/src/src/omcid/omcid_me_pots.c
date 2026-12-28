/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_pots.c — the "pots" handler group of OUR omcid (TASKS #375, the last DEFERRED group of the coverage ledger):
 * ME 53 PPTP POTS UNI. PURE tier (host + mips).
 *
 * D6: every body is re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e; `port_scoping/scripts/mips16_dis.py`),
 * the stock2 VA cited at each site. Class record 0x46e170 (DATA, +0x588..+0x628): actions Set 0x42a154 / Get 0x42a44c (the
 * generic ones) / Test 0x422380 (actions[18]); init 0x4225f8 · shutdown 0x4223b0 · validate 0x42259c · update 0x4223c8 ·
 * no tbl_copy / tbl_ops / PM hooks; data size 14 (+0x624), prop 0x8004 (HAS_ARC); attribute 10 (Hook state) has a get hook,
 * 0x4224dc. Attributes (the model, omcid751_me.json; offsets = cumulative sizes, = the record's descriptors): 1 Admin state
 * (1) · 2 Interworking TP pointer (2) · 3 ARC (1) · 4 ARC interval (1) · 5 Impedance (1) · 6 Transmission path (1) · 7 Rx
 * gain (1) · 8 Tx gain (1) · 9 Operational state (1, R) · 10 Hook state (1, R) · 11 POTS holdover time (2) · 12 Nominal feed
 * voltage (1, OMCC 0x300 only).
 *
 * What this class does on this ONU (DATA: no handler calls an omci_api function or omci_api_dev_ctl 0x432244 — SPEC_misc_classes
 * §1; this unit has no POTS port): it decides REPLIES and MIB values only — the validate's results, the Test answer, the ARC
 * timer (alarm group) and the shutting-down sequence (Administrative state 2 -> 1). The templates that carry ME 53 are the
 * stock voice_*.ini / alu_voice_*.ini (two instances each, 0x0601 / 0x0602, beside UNI-G 264 of the same instances — whose
 * update refreshes this ME on an unlock: omcid_me_uni.c unig_update).
 *
 * The per-ME internal (stock2: 60 B malloc'd by the init, `li a0,60` @0x422600; ARC attributes 3 / 4 written into the ME's ARC
 * context @0x42262c / @0x422634 — the alarm group's class table row for 53) holds an IFXOS thread control block at +8 (its
 * valid flag at +56) and the context / ME at +0 / +4 for the "pots_sd" thread. Ours keeps only what that thread needs: a
 * pending "lock it" step per ME, run by the alarm group's tick (omcid_pots_tick) — the thread itself is FRAMEWORK (one loop).
 */
#include "omcid.h"
#include "omcid_pots.h"
#include "omcid_table.h"   /* omci_tbl_set */
#include "omcid_alarm.h"   /* omcid_arc_interval_set, omcid_avc_send, omcid_class_avc_mask */
#include "omcid_equip.h"   /* omcid_omcc_supports (0x4086a0) */
#include "omcid_pool.h"     /* the pending steps past the static part */ /*@ W874 */
#include "base/base.h"
#include <string.h>

#define POTS_ADMIN_BIT 0x8000u   /* attribute 1 */
#define POTS_ARC_MASK  0x3000u   /*@ attributes 3 + 4 (`li v1,12288` @0x4223ce) */

/*@ the pending shutting-down steps: one per ME 53 whose Administrative state went to 2 (stock2: one "pots_sd" thread per ME,
 * its control in the ME's internal data). A static first part, then omcid_pool.h chunks under the memory floor (W874: the
 * MIB's nodes are no longer bounded by OMCID_MIB_POOL, so neither may this be). */
static struct pots_sd { bool used; u16 inst; } g_sd_base[OMCID_MIB_POOL];
static struct omcid_pool g_sd = OMCID_POOL_OVER(g_sd_base, struct pots_sd, used, "ME 53: a shutting-down step");
static struct pots_sd *sd_at(u32 i) { return omcid_pool_at(&g_sd, i); }
static u32 g_sd_n;   /* the steps pending: 0, as nearly always, and no pass of the daemon's loop reads the pool */

static struct pots_sd *sd_find(u16 inst)
{
	for (u32 i = 0; g_sd_n && i < omcid_pool_cap(&g_sd); i++)
		if (sd_at(i)->used && sd_at(i)->inst == inst)
			return sd_at(i);
	return NULL;
}

static void sd_drop(struct pots_sd *s)
{
	memset(s, 0, sizeof *s);
	g_sd_n--;
}

static void sd_stop(u16 inst)
{
	struct pots_sd *s = sd_find(inst);
	if (s)
		sd_drop(s);
}

/*@ the update's start arm (@0x42242a-0x422452): a still-valid thread control -> -1 (@0x422454; INFERENCE: unreachable — the
 * stop above always ran first and IFXOS_ThreadDelete clears the valid flag); else context / ME stored and the IFXOS thread
 * created (FRAMEWORK: "pots_sd", 0x4226d8, stack 0, priority 5, arg1 = the internal) — its result returned. */
static enum omci_result sd_start(u16 inst)
{
	struct pots_sd *free_slot;
	if (sd_find(inst))
		return OMCI_MR_PROC_ERR;
	free_slot = omcid_pool_take(&g_sd, NULL);
	if (!free_slot)
		return OMCI_MR_PROC_ERR;   /* stock2's thread create failing (the memory floor refused a chunk) */
	free_slot->used = true;
	g_sd_n++;
	free_slot->inst = inst;
	return OMCI_MR_OK;
}

/* ================================================================================================ the hooks == */
/*@ validate 0x42259c(ctx, class, &exec, data): default_me_validate 0x42a980 first (`jal 0x42a981` @0x4225a2; its non-zero
 * result returned — it is always 0; omcid_class_validate runs it before this: kind 2 in omcid_validate_tbl.c), then:
 *  - with OMCC 0x300 support (0x4086a0 @0x4225b0) a Nominal feed voltage (byte 13) other than 48 is only LOGGED ("Nominal
 *    Feed Voltage of %u is not supported by POTS profile set", @0x4225be) — no execution bit;
 *  - Administrative state (byte 0) >= 2 fails attribute 1 (`sh` of exec | 0x8000 @0x4225dc-0x4225ea) unless it is exactly 2
 *    and the session supports OMCC 0x300 (@0x4225cc-0x4225da) — G.988's "shutting down" value is a later-version code. */
static enum omci_result pots_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib; (void)me;
	if (data[0] >= 2u && (data[0] != 2u || !omcid_omcc_supports(0x300u)))
		*exec |= POTS_ADMIN_BIT;
	return OMCI_MR_OK;
}

/*@ update 0x4223c8(ctx, me, data, mask):
 *  1. ARC or ARC interval in the mask (`and` 0x3000 @0x4223d2): the ME's own ARC byte := the new one (`sb v1,3(v0)`
 *     @0x4223ee — before the commit, so arc_interval_set reads it), then arc_interval_set 0x4291b4(ctx, me, &data[4], 1)
 *     (@0x4223f0) — a non-zero result returned;
 *  2. Administrative state not in the mask (`srl 15` @0x4223e0) -> 0;
 *  3. the ADMIN_LOCK flag (me+56 bit 16) set for 1, cleared otherwise (@0x4223fa-0x42240e) — not kept: nothing reads it
 *     (W1433 AU6);
 *  4. 1 (lock) -> 0; anything else: the "pots_sd" thread stopped (0x422384 @0x422420, its error returned); then 2 (shutting
 *     down) -> the thread started (@0x42244c, its result returned); 0 -> 0. */
static enum omci_result pots_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	(void)mib;
	if (mask & POTS_ARC_MASK) {
		me->data[3] = nd[3];
		if (omcid_arc_interval_set(ctx, me, nd[4]) != 0)
			return OMCI_MR_PROC_ERR;
	}
	if (!(mask & POTS_ADMIN_BIT))
		return OMCI_MR_OK;
	if (nd[0] == 1)
		return OMCI_MR_OK;
	sd_stop(me->instance);
	if (nd[0] == 2)
		return sd_start(me->instance);
	return OMCI_MR_OK;
}

/*@ shutdown 0x4223b0(ctx, me): the thread stopped (0x422384 @0x4223b4), the internal freed (@0x4223ba), 0 */
static void pots_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib;
	sd_stop(me->instance);
}

/* Test (actions[18]) 0x422380 = `jr ra; li v0,0`: nothing done, nothing written into the response. The answer is the result
 * byte 0, as the UNI group's 134 / 347 Test (same stock2 body). */
static enum omci_result pots_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib; (void)me; (void)req;
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/* ============================================================================ the "pots_sd" thread, as a step == */
/*@ me_attr_write 0x40b1d8 for attribute 1 = 1 (the thread's call @0x422736: size 1, suppress mask 0): the whole ME through its
 * getters (me_data_read 0x40ab28 — 53's only getter, 0x4224dc, writes nothing), the value put in, then me_data_write: nothing
 * changed -> 0; the validate (attribute 1 flagged -> -7); an active ME's update with that attribute's mask (an error -> -13)
 * — admin 1: the ADMIN_LOCK flag, nothing else; the commit; an AVC for an AVC attribute that changed — attribute 1 is one
 * (the model's 'A'), but avc_send 0x40a0f0 sends nothing for an ME whose flags hold 0x10001 (@0x40a0f0-0x40a102), and the
 * update has just set ADMIN_LOCK: no AVC (ours: omcid_avc_send's admin-state test). The same steps as the power-shedding
 * group's attr_write (omcid_powershed.c). */
static int sd_admin_lock(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 image[OMCID_ME_DATA_MAX];
	u16 upd, exec = 0;
	omcid_me_data_read(ctx, mib, me, image);
	image[0] = 1;
	upd = omcid_me_changed(me, image, POTS_ADMIN_BIT);
	if (!upd)
		return 0;
	(void)omcid_me_validate(ctx, mib, me, image, &exec);
	if (exec & POTS_ADMIN_BIT)
		return -7;
	if (me->flags & OMCI_ME_F_INACTIVE)
		memcpy(me->data, image, OMCID_ME_DATA_MAX);
	else if (omcid_me_update(ctx, mib, me, image, POTS_ADMIN_BIT) != OMCI_MR_OK)
		return -13;
	if (omcid_class_avc_mask(me->class_id) & upd & POTS_ADMIN_BIT)
		return omcid_avc_send(ctx, me, 1);
	return 0;
}

/*@ pots_shutdown_thread 0x4226d8(params): "POTS Shutdown - Started (tid %d)" (getpid @0x4226ee); while running and not told to
 * shut down (params +24 == 1 and +28 == 0, @0x4226fc-0x42270c): the MIB read-locked, the ME locked (me_lock line 113),
 * me_attr_write(ctx, me, 1, &1, 1, 0) (@0x422736), unlocked, "Admin state set failed, error=%d" on an error (@0x422758); then
 * "CoreThread - Bye" and running := 0 (@0x42276c). There is no wait: G.988's shutting down (lock once the calls end) is
 * immediate on a unit with no calls. Ours: the step runs at the loop's next tick — after the Set that started it was
 * answered and committed (stock2's thread blocks on that Set's ME lock until then). */
void omcid_pots_tick(struct omci_ctx *ctx, u64 now_ms)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	(void)now_ms;
	if (!mib)
		return;
	for (u32 i = 0; g_sd_n && i < omcid_pool_cap(&g_sd); i++) {   /* (in the pool's order, until none is left) */
		struct me *me;
		u16 inst;
		if (!sd_at(i)->used)
			continue;
		inst = sd_at(i)->inst;
		sd_drop(sd_at(i));   /* the thread ends ("CoreThread - Bye") */
		me = mib_me_find(mib, OMCID_POTS_CLASS, inst);
		if (!me)
			continue;
		mib_lock(mib);
		(void)sd_admin_lock(ctx, mib, me);
		mib_unlock(mib);
	}
}

u64 omcid_pots_next_deadline(void)
{
	return g_sd_n ? 1 : 0;   /* due at once */
}

/* ================================================================================================ the class == */
/* attribute 10's get hook hook_state_get 0x4224dc(ctx, me, data, size): `assert(data_size == 1)` (always true), writes
 * nothing, 0 — the stored byte is answered, which is what our generic Get does with no hook */
static const struct me_attr pots_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Administrative state" },
	{ .number = 2,  .size = 2, .offset = 1,  .readable = 1, .writable = 1, .name = "Interworking TP pointer" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 1, .name = "ARC" },
	{ .number = 4,  .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "ARC interval" },
	{ .number = 5,  .size = 1, .offset = 5,  .readable = 1, .writable = 1, .name = "Impedance" },
	{ .number = 6,  .size = 1, .offset = 6,  .readable = 1, .writable = 1, .name = "Transmission path" },
	{ .number = 7,  .size = 1, .offset = 7,  .readable = 1, .writable = 1, .name = "Rx gain" },
	{ .number = 8,  .size = 1, .offset = 8,  .readable = 1, .writable = 1, .name = "Tx gain" },
	{ .number = 9,  .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 10, .size = 1, .offset = 10, .readable = 1, .writable = 0, .name = "Hook state" },
	{ .number = 11, .size = 2, .offset = 11, .readable = 1, .writable = 1, .name = "POTS holdover time" },
	{ .number = 12, .size = 1, .offset = 13, .readable = 1, .writable = 1, .name = "Nominal feed voltage" },
};

/*@ init 0x4225f8 = the default init's shape: the internal (malloc 60 @0x422604, -4 on failure — ours has none to fail), the
 * ARC attribute numbers, then me_data_write(init data, every valid attribute: ~(record+0x658 word 0) @0x42263e-0x42264a) —
 * our framework's default init (init_ex NULL: mib_me_default_init = the validate, then this update with the valid mask). */
static const struct me_class me_pots = {
	.class_id = OMCID_POTS_CLASS, .name = "PPTP POTS UNI",
	.attrs = pots_attrs, .nattr = (u8)ARRAY_LEN(pots_attrs), .data_size = 14,
	.validate = pots_validate,
	.update_ex = pots_update,
	.shutdown_ex = pots_shutdown,
	.actions = {
		[OMCI_ACT_SET] = omci_tbl_set,   /* the generic Set 0x42a154: validate, update_ex with the Set mask, commit */
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_TEST] = pots_test,
	},
};

static const struct me_class *const pots_classes[] = { &me_pots };

static void pots_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(g_sd_base, 0, sizeof g_sd_base);
	g_sd_n = 0;
	omcid_pool_release(&g_sd);   /* the grown steps given back */
}

static const struct omcid_group pots_group = {
	"pots", pots_classes, (u32)ARRAY_LEN(pots_classes), NULL, 0, pots_reset
};
OMCID_GROUP(pots_group);
