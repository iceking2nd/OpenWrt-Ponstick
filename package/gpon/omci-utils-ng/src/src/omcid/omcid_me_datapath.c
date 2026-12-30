/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_datapath.c — the FIRST per-ME provisioning group (TASKS #375): the GEM/T-CONT datapath core.
 *
 * Classes: T-CONT(262), GEM port network CTP(268), GEM interworking TP(266), GAL Ethernet profile(272). This is
 * the PATTERN-SETTER the ~90 remaining MEs copy: a static me_class with
 *   (1) an attribute table (DATA: src/omcid/me_desc/omcid751_me.json — {number,size,R/W}; offset = cumulative size;
 *       set-by-create 'S' -> me_class.sbc_mask),
 *   (2) an me_update hook that reads the stored wire attributes and drives the omci_api_* layer (omcid_api_gem.c),
 *   (3) wiring into the shared generic action handlers (dp_create/dp_set here, omci_generic_get for Get).
 *
 * The provisioning map (SPEC_me_handlers.md §262/§266/§268/§272; arg orders re-confirmed per omcid_api_gem.c D6):
 *   262 T-CONT          Set only (ONU-auto-created): me_update first time -> tcont_create(policy), later -> update(alloc_id).
 *   268 GEM CTP         Create/Set/Delete: me_update -> gem_port_network_ctp_update(port_id,tcont,dir,tm_us,td_us/ds,pq_ds).
 *   266 GEM IWTP        Create/Set/Delete: me_update -> gem_interworking_tp_update(port_id resolved from the CTP ptr,...).
 *   272 GAL             Create/Set/Delete: me_update -> gal_ethernet_profile_update(max_gem_payload_size).
 * me_shutdown/validate are the generic Delete/validate hooks' LATER subsystem (SPEC §3.3 cascade); the Delete
 * handlers here issue the omci_api destroy directly (they hold ctx, which the ctx-less me_shutdown vtable slot
 * does not) then remove the MIB instance.
 */
#include "omcid.h"
#include "omcid_qos.h"   /* the QoS group finishes ME 262 / 268 (TASKS #375) */
#if defined(__mips__)
#include "gpon/pon_hal.h"
#endif
#include "omcid_mcast.h" /* omci_api_gem_interworking_tp_op_state_get (stock2 @0x43b378), ported for ME 281 */
#include "omcid_persona.h"   /* W1439 part FHB: omcid_accept_answers_done (the carry rules below) */
#include "omcid_present.h"   /* W1439 part FHB: the one list "configured, not run as asked"; a pointer the binding sent nowhere */
#include "base/base.h"
#include <string.h>

/*@ read a big-endian u16 / the stored wire bytes are big-endian as received (DATA: G.988 attribute encoding). Not lib/base's
 * get_be16 (W906, measured): read through the struct, GCC knows the member's alignment and merges the two byte loads into
 * one lhu; through get_be16's pointer it does not (+72 B of .text over this file's eleven calls) */
static u16 dp_rd16(const struct me *m, u16 off) { return (u16)((u32)m->data[off] << 8 | m->data[off + 1]); }

/* the action (Create / Set) whose class validate is running — dp_create / dp_set set it around their validate
 * calls, 0 outside them (a validate called on its own carries nothing). The carry rules below read it: the profile's answer to a
 * refused write is per action (omcid_accept_answers_done) */ /*@ W1439 part FHB */
static u8 dp_vact;
static enum omci_result dp_validate(me_validate_fn vf, u8 act, struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	enum omci_result r;
	u8 was = dp_vact;
	dp_vact = act;
	r = vf(mib, me, data, exec);
	dp_vact = was;
	return r;
}

/* THE CARRY RULES' COMMON TEST — an OLT frame's Create / Set, under a profile that answers done what the class
 * refuses (the default policy; a model's `success` rule — never a `refuse` one, where stock2's refusal stands) */ /*@ W1439 part FHB */
static bool carry_ok(const struct mib *mib, u16 cls)
{
	return dp_vact && mib && mib->origin == OMCID_ORIGIN_OLT && omcid_accept_answers_done(cls, dp_vact);
}

/* ================================================================== shared generic datapath action handlers
 * Exported (omcid.h): the later handler groups wire these same handlers into their classes (the bridge group does). */

/*@ THE CREATE'S LAYOUT (W1334 C1, TASKS #804): which attributes a Create's content carries — each attribute the ONE accessor
 * says the OLT sets by create (omcid_attr_shown's set_by_create: the class table in force where the profile states the class,
 * omcid's own set-by-create elsewhere). An OEM ONT parses a Create by ITS class table: under the G-010G-R the ISAM's 14th
 * byte of an ME 47 Create is attribute 13 for omcid's class and nothing for CIG's (attribute 13 is RW there: MecMgr keeps 00,
 * no learning limit), so the parse, the validators' set-by-create refusal, the Create's update masks and the owner's `mec`
 * (the request it composes) all read this one layout. No class table in force: omcid's class's set-by-create attributes,
 * bit for bit (the household's path) */
u16 dp_sbc_layout(const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; cls && i < cls->nattr; i++) {
		struct omcid_attr_shown sh;
		omcid_attr_shown(NULL, cls, cls->attrs[i].number, &sh);   /* (no OMCC version gate: stock2's parse has none) */
		if (sh.set_by_create)
			m |= omci_attr_bit(cls->attrs[i].number);
	}
	return m;
}

/* the set-by-create attributes (dp_sbc_layout, in attribute-number order) positionally from a Create's content into
 * data (laid out like me.data); a content shorter than the sbc block leaves the remaining attributes as they were. */
void dp_sbc_parse(const struct me_class *cls, const struct omci_msg *req, u8 *data)
{
	u16 sbc = dp_sbc_layout(cls);   /* request-mutant:parse_layout */
	u32 cur = 0;
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if (!(sbc & bit))
			continue;
		if (cur + at->size > req->content_len)
			break;   /* content shorter than the sbc block: remaining attrs keep their init defaults */
		memcpy(data + at->offset, req->content + cur, at->size);
		cur += at->size;
	}
}

/*@ the Create response body (DATA: stock2 create_action_handle @0x42a850: rsp byte 8 = result, bytes 9-10 = the
 * attribute execution mask, always — extended: length 3; G.988 Create response). */
void dp_create_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask)
{
	omci_rsp_put_u8(rsp, (u8)result);
	omci_rsp_put_be16(rsp, exec_mask);
}

/* Create (action 4): parse the set-by-create attributes into me.data, run the class's validate (if any), then
 * me_update to drive the hardware. The instance was already created by the dispatcher; on a validate or me_update
 * failure we remove it so a failed Create leaves no half-ME. Response: result + attribute execution mask
 * (dp_create_rsp); a set-by-create attribute failing validation -> PARAM_ERR with its bit in the mask; any other
 * failed attribute is a processing error (DATA: 4.5.0 create_action_handle l.781-856, OMCI_MR_CMD_ERROR). */
enum omci_result dp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result = OMCI_MR_OK;
	dp_sbc_parse(me->cls, req, me->data);
	me_validate_fn vf = omcid_class_validate(me->cls);
	if (vf) {
		u16 exec = 0;
		result = dp_validate(vf, OMCI_ACT_CREATE, mib, me, me->data, &exec);
		/* the first validate is the create worker's, BEFORE mib_me_create (0x429c9e-0x429d22): its rc -> 1, a
		 * set-by-create attribute flagged -> 3 + those; either refusal leaves no ME and runs no shutdown
		 * (mib_me_discard). A flagged attribute OUTSIDE the set-by-create mask passes here and fails in the init's
		 * me_data_write below (-7 -> 1, the ME deleted WITH its shutdown) */
		if (result != OMCI_MR_OK) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
			return OMCI_MR_PROC_ERR;
		}
		exec &= dp_sbc_layout(me->cls);   /* (the attributes this Create's content carried) */
		if (exec) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PARAM_ERR, exec);
			return OMCI_MR_PARAM_ERR;
		}
		/*@ stock2 validates TWICE (DATA, 2026-10-14): the create worker 0x429c00 calls class->validate (+1544) on the
		 * parsed data (0x429c9e-0x429caa) BEFORE mib_me_create, whose init (default_me_init 0x42ade0) writes the data
		 * through me_data_write 0x40afd8 - validate again (0x40b05c-0x40b06a), then update (+1548, 0x40b0ae). The
		 * same data gives the same verdict; what the second run adds is its side effects - 268's me_attr_get of
		 * ONU-G (its serial-number getter, a driver read - #375 phase 3, r604 k215). */
		exec = 0;
		(void)dp_validate(vf, OMCI_ACT_CREATE, mib, me, me->data, &exec);   /*@ me_data_write does not test the rc (@0x40b06e) */
		if (exec & omcid_me_valid_mask(mib, me->cls))
			result = OMCI_MR_PROC_ERR;            /* -7 -> 1 */
	}
	if (result == OMCI_MR_OK && me->cls->update)
		result = me->cls->update(ctx, mib, me);
	if (result != OMCI_MR_OK) {
		/* the init failed inside mib_me_create: its shutdown runs (0x40c0a6), then the ME is freed */
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ the Set response body (DATA: stock2 set_action_handle @0x42a154: rsp byte 8 = result, 9-10 = the optional-
 * attribute mask, 11-12 = the attribute execution mask, always; G.988 Set response). We do not track unsupported
 * optional attributes, so the optional mask is 0. */
static void dp_set_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask)
{
	omci_rsp_put_u8(rsp, (u8)result);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec_mask);
}

/*@ Set (action 8), stock2's core 0x429e24: the shared front (omcid_set_front: the length and permission checks, the
 * fetch over a copy of me.data), then nothing changed -> 0, the validate (a requested attribute it flags -> 3 + those),
 * the update (a failure -> 3 + the mask, the MIB unchanged), the commit — so a rejected Set applies nothing. A successful
 * Set bumps the MIB data-sync (DATA: SPEC_transport §3.2). */
enum omci_result dp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask;
	u8 stage[OMCID_ME_DATA_MAX];
	enum omci_result result = OMCI_MR_OK;
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &result))
		return result;
	/*@ nothing changed -> result 0 WITHOUT validate or update (DATA, stock2: the Set core 0x429e24 -> me_data_write 0x40afd8,
	 * whose is_data_updated 0x40af44 memcmps each requested attribute - a table attribute always counts as changed - and
	 * returns at 0x40b04c-0x40b056 when none did; the framework's omci_tbl_set does the same through omcid_me_changed).
	 * An OLT re-sending identical values drives no driver call (#375 phase 3: the live session's Set 802.1p mapper,
	 * stock2 0 calls, ours re-programmed the mapper and its GEM rows). A successful Set bumps the data sync either way. */
	if (result == OMCI_MR_OK && omcid_me_changed(me, stage, mask) == 0) {
		dp_set_rsp(rsp, OMCI_MR_OK, 0);
		mib_data_sync_bump(mib);
		return OMCI_MR_OK;
	}
	if (result == OMCI_MR_OK && omcid_class_validate(me->cls)) {
		u16 exec = 0;
		enum omci_result v = dp_validate(omcid_class_validate(me->cls), OMCI_ACT_SET, mib, me, stage, &exec);
		if (v != OMCI_MR_OK) {
			result = OMCI_MR_PROC_ERR;
		} else if (exec & mask) {
			/*@ 3, the execution mask = the flagged requested attributes, the optional-attribute mask = ~exec & the
			 * class's not-supported mask (@0x429f8a-0x429fb0) */
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~exec & omcid_me_nsup_mask(mib, me->cls)), (u16)(exec & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	if (result == OMCI_MR_OK) {
		u8 old[OMCID_ME_DATA_MAX];
		u16 held = me->held;
		memcpy(old, me->data, sizeof old);
		memcpy(me->data, stage, sizeof stage);   /* the old-style update reads me->data */
		me->held &= (u16)~mask;                  /* (what the OLT writes is driven: omcid_me_hold) */
		if (me->cls->update && me->cls->update(ctx, mib, me) != OMCI_MR_OK) {
			/*@ stock2's Set core: update rc != 0 -> result 3 with the WHOLE Set mask as the execution mask (`li v0,3` /
			 * `sh s1` @0x42a03a-0x42a03e) and the MIB unchanged (the commit @0x42a04a follows success only) */
			memcpy(me->data, old, sizeof old);
			me->held = held;
			dp_set_rsp(rsp, OMCI_MR_PARAM_ERR, mask);
			return OMCI_MR_PARAM_ERR;
		}
	}
	dp_set_rsp(rsp, result, result == OMCI_MR_ATTR_FAILED ? mask : 0);
	if (result == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return result;
}

/* Delete (action 6): issue the per-class omci_api destroy (which reads the stored attributes), then remove the
 * MIB instance. The baseline Delete response is the single result byte. */
enum omci_result dp_delete_common(struct mib *mib, struct me *me, struct omci_rsp *rsp)
{
	enum omci_result rc = mib_me_delete(mib, me->class_id, me->instance);
	omci_rsp_put_u8(rsp, (u8)rc);
	if (rc == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return rc;
}

/*@ stock2's ONE Delete action (0x42a928, actions[6] of every creatable class — record +0x5a0, 2026-10-14): mib_me_delete
 * (0x40c188: the class's shutdown handler +0x604 for an active ME, its error only logged; then the instance freed) and the
 * result byte. A class's teardown therefore lives in its shutdown hook ONLY, so a Delete, a failed init, a MIB reset and
 * the SIGTERM shutdown (mib_destroy 0x40c2f0) all run the same code (#375: the teardown of 45/47/130/171/84/78/281/309/
 * 310/266/272 and the PM classes ran on a Delete only - a MIB reset left their driver state behind). */
enum omci_result omcid_generic_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp)
{
	enum omci_result rc = mib_me_delete_ex(ctx, mib, me->class_id, me->instance);
	(void)req;
	omci_rsp_put_u8(rsp, (u8)rc);
	if (rc == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return rc;
}

/* ================================================================================ 262 T-CONT =============== */
static const struct me_attr tcont_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Alloc-id" },
	{ .number = 2, .size = 1, .offset = 2, .readable = 1, .writable = 0, .name = "Mode indicator" },
	{ .number = 3, .size = 1, .offset = 3, .readable = 1, .writable = 1, .name = "Policy" },
};

/*@ me_update (DATA: stock2 @0x423a70): not yet initialized -> omci_api_tcont_create(policy = attr 3); later, Alloc-ID (attr
 * 1) 0xff / 0xffff -> unless the IOP mask has 0x02 ("IOP option to skip Alloc-IDs termination upon T-CONT deactivation"
 * @0x423ab0, success, no ioctl) omci_api_tcont_delete; any other Alloc-ID -> omci_api_tcont_set (the T-CONT mapper + the
 * FIO_GPE_TCONT_GET slot walk, omcid_api_qos.c). Failure -> -13 (here PROC_ERR). CORRECTED vs 4.5.0 (no IOP gate, and the
 * dispatch lived in omci_api_tcont_update). ⚠ "first update = create" is stock's MIB-build call (me_init -> me_data_write
 * -> me_update with is_initialized false); a template loader must run it once per T-CONT it creates. */
static enum omci_result tcont_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	u16 alloc;
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		rc = omci_api_tcont_create(ctx, me->instance, me->data[3] /* attr3 Policy */);
		me->flags |= OMCI_ME_F_INITIALIZED;
		return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
	}
	alloc = dp_rd16(me, 0);   /* attr1 Alloc-id */
	if (alloc == 0xffu || alloc == 0xffffu) {
		if (omcid_iop_isset(ctx, 0x02u))
			return OMCI_MR_OK;
		rc = omci_api_tcont_delete(ctx, me->instance);
	} else {
		rc = omci_api_tcont_set(ctx, me->instance, alloc);
	}
	return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x423990): omci_api_tcont_destroy(me_id, alloc_id) — the map entry only. Reached through
 * omcid_qos_me_shutdown (a T-CONT has no Delete action; it goes at MIB-Reset). */
enum omci_result omcid_tcont_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_tcont_destroy(ctx, me->instance) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================ 268 GEM port network CTP = */
static const struct me_attr gemctp_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "Port id value" },
	{ .number = 2, .size = 2, .offset = 2,  .readable = 1, .writable = 1, .name = "T-CONT ptr" },
	{ .number = 3, .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "Direction" },
	{ .number = 4, .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Traffic manage ptr US" },
	{ .number = 5, .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Traffic desc prof ptr US" },
	{ .number = 6, .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "UNI counter" },
	{ .number = 7, .size = 2, .offset = 10, .readable = 1, .writable = 1, .name = "Priority queue ptr DS" },
	{ .number = 8, .size = 1, .offset = 12, .readable = 1, .writable = 0, .name = "Encryption state" },
	{ .number = 9, .size = 2, .offset = 13, .readable = 1, .writable = 1, .name = "Traffic desc prof ptr DS" },
	/*@ OMCID-FIX(gem ctp key ring) — attribute 10 "Encryption key ring" (G.988: 0 no encryption, 1 unicast both directions,
	 * 2 broadcast/multicast, 3 unicast downstream only; R, W, set-by-create, optional). Stock2's record 0x45f120 has 9
	 * attributes: a Get or Set naming it answers 1, a Create's byte after attribute 9 is ignored. MaxLinear omcid 8.19.3
	 * (record 0xeaec0, DATA: omcid819_later.json) has it, bounded 0..3 by its record (a Create / Set outside -> attribute
	 * failed: our generated vd_at_268 row), and its update (0x5d964 @0x5dab0-0x5dac0) hands it to its PON adapter's GEM
	 * port update — XGS-PON, where OMCI drives the encryption. In G-PON the OLT drives it by PLOAM (7.5.1: the O5
	 * Encrypted_Port-ID handler -> gtc_port_id_encryption_set, W203) and 7.5.1's GEM port ioctls carry no key-ring field:
	 * ours STORES it (Create, Set, Get, MIB upload) and drives nothing from it — attribute 8 Encryption state stays the
	 * driver's view. */
	{ .number = 10, .size = 1, .offset = 15, .readable = 1, .writable = 1, .name = "Encryption key ring" },
};


/* the omci ctx the running Create/Set came from: me_validate_fn has no ctx (framework gap, reported) and stock2's
 * validate reads the OMCC-version mask (omci ctx+4416). Set by gemctp_create/gemctp_set around dp_create/dp_set. */
static struct omci_ctx *gemctp_vctx;

/* stock2's validate requires the upstream traffic-management pointer to name a priority queue (below): ONU-G attribute 4 (as the
 * OLT reads it) 0, or 2 with the session's OMCC version in mask 1020 */
static bool us_pq_named(const struct omci_ctx *ctx, u8 tm)
{
	return tm == 0 || (tm == 2 && omcid_omcc_isset(ctx, 1020u));
}

/*@ OMCID-FIX(ctp queue carried) — W1439 part FHB: A GEM PORT NETWORK CTP WHOSE UPSTREAM QUEUE THE MODULE NEITHER HOLDS NOR SHOWS IS
 * CARRIED OUT on its own T-CONT. Stock2 refuses the Create / Set (attribute 4), and under a profile that answers such a write done
 * (the default policy, a `success` rule) the OLT was told "done" while nothing was built: the GEM port network CTP was stored, its
 * GEM interworking TP after it refused too (no CTP), and the service the OLT set up never existed (a FiberHome OLT naming an
 * upstream queue of its own ONT's numbering). Carried here: the direction carries upstream traffic, the T-CONT the CTP names
 * exists, the pointer names no ME 277 and is no id the binding sent nowhere (a QoS entity a model SHOWS keeps its refusal,
 * omcid_present_nowhere) -> attribute 4 is not flagged, the OLT's value is kept as written (it reads it back), and the GEM port
 * runs on the T-CONT's first upstream queue (omcid_gemctp_us_queue OMCID_USQ_CARRIED: tcont_first_queue, the queue the engine
 * takes where a CTP names the T-CONT itself) and is recorded `carried` in "configured, not run as asked". A `refuse` rule
 * (ma5671a_own) keeps stock2's refusal; a T-CONT the module lacks keeps its refusal (attribute 2) under every profile */
static bool usq_carry(struct mib *mib, u16 tcont, u16 tm_us, u8 dir)
{
	return (dir & 1u) && mib_me_find(mib, 262, tcont) && !omcid_present_nowhere(mib, 277, tm_us) && carry_ok(mib, 268);
}

/*@ me_validate (DATA: stock2 @0x417948): the generic validate; ONU-G (256,0) must exist and its attr 4 (traffic management
 * option) is read (either failure -> processing error). Direction 2 (DS only) -> nothing else. A T-CONT pointer != 0 must
 * resolve (else attr 2). The US traffic-management pointer: option 0 -> it must be a priority queue; option 2 AND the
 * OMCC version in mask 1020 (@0x417a00, `li a1,1020`) -> a priority queue; option 1 -> when it equals the T-CONT pointer
 * it must resolve as a T-CONT (when it differs: only "doesn't redundantly point to the T-CONT, ignoring attr validate");
 * any failure -> attr 4. ⚠ Kept (stock quirk): with option 2 outside mask 1020, or an option > 2, attr 4 is flagged
 * exactly when the T-CONT check above failed (`beqz s1` @0x417a46 tests the T-CONT lookup's result). CORRECTED vs 4.5.0
 * (option 2 checked a priority queue unconditionally, and the quirk is absent). */
enum omci_result omcid_gemctp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	struct me *g = mib_me_find(mib, 256, 0);
	u16 tcont = get_be16(data + 2), tm_us = get_be16(data + 5);
	bool tcont_bad = false, pq_check = false;
	u8 tm;
	(void)me;
	if (!g)
		return OMCI_MR_PROC_ERR;
	/*@ me_attr_get(ONU-G, 4) @0x417998 -> 0x40acc0: a whole-ME read, so ONU-G's getters run (its vendor id and serial
	 * number read FIO_GTC_SERIAL_NUMBER_GET: two driver calls before any other of this Create/Set - #375 phase 3, r604
	 * k215). Without a ctx (a unit test's direct call) the stored byte, as before. */
	if (!gemctp_vctx || omcid_me_attr_get(gemctp_vctx, mib, g, 4, &tm, 1) != 0)
		tm = g->data[26];
	if (data[4] == 2)
		return OMCI_MR_OK;
	if (tcont && !mib_me_find(mib, 262, tcont)) {
		*exec_mask |= 0x4000u;
		tcont_bad = true;
	}
	if (us_pq_named(gemctp_vctx, tm)) {
		pq_check = true;
	} else if (tm == 1) {
		if (tcont == tm_us && !mib_me_find(mib, 262, tm_us))
			*exec_mask |= 0x1000u;
	} else if (tcont_bad) {
		*exec_mask |= 0x1000u;
	}
	if (pq_check && !mib_me_find(mib, 277, tm_us) && !usq_carry(mib, tcont, tm_us, data[4]))   /*@ OMCID-FIX(ctp queue carried) */
		*exec_mask |= 0x1000u;
	return OMCI_MR_OK;
}

/*@ traffic management option 1 + bidirectional: the GEM -> priority-queue allocator (DATA: stock2 me_update @0x417756-
 * 0x41787a, the map at omci ctx+2030, 64 x {u16 pqueue_id, u16 gem_port_id, u8 mapped}). The FIRST traffic scheduler
 * whose T-CONT pointer equals this CTP's (mib_me_find_where @0x40cb90: instance order; none -> failure), then its
 * priority queues (attr 7 = that scheduler's id, instance order; none -> failure; more than 64 -> "Not enough memory",
 * failure). Slot i belongs to the i-th queue: the first slot either free (take queue i) or already holding this GEM port
 * (reuse its queue) wins; none -> "Can't map US pqueue to GEM", failure. The map is ONE table for every T-CONT (stock).
 * take false: the walk alone — a free slot first means the GEM port holds no queue (false), nothing is written */
static bool gem2pq_alloc(struct omci_ctx *ctx, struct mib *mib, const u8 *d, bool take, u16 *pq_out)
{
	struct me *sched = NULL, *pq[OMCID_QOS_GEM2PQ_MAX];
	u32 n = 0;
	u16 port = get_be16(d);
	for (struct me *m = mib_me_next(mib, 278, NULL); m; m = mib_me_next(mib, 278, m))
		if (m->data[0] == d[2] && m->data[1] == d[3]) {
			sched = m;
			break;
		}
	if (!sched)
		return false;
	for (struct me *m = mib_me_next(mib, 277, NULL); m; m = mib_me_next(mib, 277, m))
		if (get_be16(m->data + 13) == sched->instance) {
			if (n < OMCID_QOS_GEM2PQ_MAX)
				pq[n] = m;
			n++;
		}
	if (n == 0 || n > OMCID_QOS_GEM2PQ_MAX)
		return false;
	for (u32 i = 0; i < n; i++) {
		struct omci_qos_gem2pq *e = &ctx->api.qos.gem2pq[i];
		if (!e->mapped) {
			if (!take)
				return false;
			e->mapped = 1;
			e->pqueue_id = pq[i]->instance;
			e->gem_port_id = port;
			*pq_out = e->pqueue_id;
			return true;
		}
		if (e->gem_port_id == port) {
			*pq_out = e->pqueue_id;
			return true;
		}
	}
	return false;
}

/*@ OMCID-FIX(tcont first queue) — W1433 AU6: the T-CONT's first upstream queue is the first ME 277 (instance order) whose
 * Related port (attribute 6, data 9-12) names this T-CONT in its high 16 bits; stock2's formula
 * ((T-CONT & 0x7fff) + 0x1000) << 3 only when the MIB holds none. The formula assumes 8 upstream queues per T-CONT, which
 * every 8-queue template and persona has (0x8000 + 8t: the walk finds the same queue). The 4-queue templates (*_4q.ini;
 * data_1g_4q.ini l.113-121: T-CONT 0x8001 owns 0x8004-0x8007) broke it: 0x8001 got 0x8008, T-CONT 0x8002's queue, and
 * T-CONTs 0x8004-0x8007 got queues that do not exist. */
static u16 tcont_first_queue(struct mib *mib, u16 tcont)
{
	for (struct me *m = mib_me_next(mib, 277, NULL); m; m = mib_me_next(mib, 277, m))
		if (get_be16(m->data + 9) == tcont)
			return m->instance;
	return (u16)(((tcont & 0x7fffu) + 0x1000u) << 3);
}

/*@ THE UPSTREAM QUEUE OF A GEM PORT (W1430 §4 (e)): the priority-queue pointer the module hands the driver for the GEM port on
 * CTP me (DATA: stock2 me_update @0x417730-0x417870), decided HERE once and read by the programming (gemctp_update, take
 * true) and by the owner's Service Map (omcid_place.c gem_read, take false: option 1's allocator read, never written). It
 * follows the traffic management option the module RUNS (omcid_traffic_management_opt: the template's, latched — what ONU-G
 * attribute 4 presents to the OLT never moves it), the direction (attr 3) and the two pointers (attr 2 T-CONT, attr 4 US):
 *   option 1 + direction 3: the allocator's queue (gem2pq_alloc) -> OMCID_USQ_ALLOC, or OMCID_USQ_NONE when it has none;
 *   option 2 + direction 3 + the two pointers equal: the T-CONT's first upstream queue (tcont_first_queue below; stock2:
 *     ((T-CONT & 0x7fff) + 0x1000) << 3, @0x41785e-0x417870; gemctp_update stores it as attr 4 and switches ani_pcp on)
 *     -> OMCID_USQ_TCONT_FIRST;
 *   W1439 part FHB, OMCID-FIX(ctp queue carried): the direction carries upstream traffic, stock2's validate requires attr 4 to
 *     name a queue (us_pq_named: ONU-G attribute 4 as the OLT reads it), it names none and the T-CONT exists — a CTP only the
 *     carry rule let in (usq_carry: under any other profile it was refused) -> the T-CONT's first upstream queue, attr 4 kept as
 *     the OLT wrote it, no ani_pcp switch -> OMCID_USQ_CARRIED (the driver gets what the same CTP naming that queue gets);
 *   otherwise attr 4 as stored -> OMCID_USQ_STORED — or OMCID_USQ_DOWN where the direction carries no upstream traffic
 *     (bit 0 clear: the api writes no upstream row; the pointer is handed all the same).
 * *pq = the pointer handed (unchanged on OMCID_USQ_NONE) */
enum omcid_usq omcid_gemctp_us_queue(struct omci_ctx *ctx, struct mib *mib, const struct me *me, bool take, u16 *pq)
{
	const u8 *d = me->data;
	const struct me *g;
	u8 tm = omcid_traffic_management_opt(ctx);
	if (tm == 1 && d[4] == 3)
		return gem2pq_alloc(ctx, mib, d, take, pq) ? OMCID_USQ_ALLOC : OMCID_USQ_NONE;
	if (tm == 2 && d[4] == 3 && get_be16(d + 2) == get_be16(d + 5)) {
		*pq = tcont_first_queue(mib, get_be16(d + 2));
		return OMCID_USQ_TCONT_FIRST;
	}
	if ((d[4] & 1u) && (g = mib_me_find(mib, 256, 0)) != NULL && us_pq_named(ctx, g->data[26]) &&
	    !mib_me_find(mib, 277, get_be16(d + 5)) && mib_me_find(mib, 262, get_be16(d + 2))) {
		*pq = tcont_first_queue(mib, get_be16(d + 2));   /*@ OMCID-FIX(ctp queue carried) */
		return OMCID_USQ_CARRIED;
	}
	*pq = get_be16(d + 5);
	return (d[4] & 1u) ? OMCID_USQ_STORED : OMCID_USQ_DOWN;
}

/*@ me_update (DATA: stock2 @0x417730). The US priority-queue pointer handed to the api: omcid_gemctp_us_queue's (above) —
 * where it is the T-CONT's first queue (option 2), SCE ani_pcp_en switched on once (the static flag @0x4a34dc; failure -> -1)
 * and the pointer REWRITTEN in the ME's data; the allocator without a queue -> failure. The DS
 * priority-queue pointer becomes 0xffff when no such ME 277 exists (@0x417888). Then omci_api_gem_port_network_ctp_update
 * (port id, T-CONT, direction, US queue, US TD, DS queue, DS TD; mcc_enable 1). Failure -> -13 (PROC_ERR). CORRECTED vs
 * 4.5.0 (no option-2 / ani_pcp arm, no DS queue existence check). */
static enum omci_result gemctp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 *d = me->data;
	u16 us_pq = 0, ds_pq = get_be16(d + 10);
	enum omcid_usq usq;
	int rc;
	if (!ctx)
		return OMCI_MR_PROC_ERR;   /* no omci ctx: no api state to provision through */
	usq = omcid_gemctp_us_queue(ctx, mib, me, true, &us_pq);
	if (usq == OMCID_USQ_NONE)
		return OMCI_MR_PROC_ERR;
	if (usq == OMCID_USQ_TCONT_FIRST) {
		if (!ctx->api.qos.ani_pcp_enabled) {
			if (omci_api_ani_pcp_set(ctx, 1) != 0)
				return OMCI_MR_PROC_ERR;   /* "ERR(%d) Can't enable ani_pcp_enable" */
			ctx->api.qos.ani_pcp_enabled = 1;
		}
		d[5] = (u8)(us_pq >> 8);
		d[6] = (u8)us_pq;
	}
	if (!mib_me_find(mib, 277, ds_pq))
		ds_pq = 0xffffu;
#if defined(__mips__)
	if (pon_hal_is_active())
		pon_hal_gem_enc_hint(get_be16(d), d[15] & 0x3u);
#endif
	rc = omci_api_gem_port_network_ctp_update(ctx, me->instance,
						  get_be16(d),    /* attr1 Port id value */
						  get_be16(d + 2),    /* attr2 T-CONT ptr */
						  d[4],         /* attr3 Direction */
						  us_pq,        /* attr4: omcid_gemctp_us_queue's */
						  get_be16(d + 7),    /* attr5 Traffic desc prof ptr US */
						  ds_pq,        /* attr7 Priority queue ptr DS (0xffff if absent) */
						  get_be16(d + 13));  /* attr9 Traffic desc prof ptr DS */
	if (rc < 0)
		return OMCI_MR_PROC_ERR;
	if (usq == OMCID_USQ_CARRIED)   /*@ OMCID-FIX(ctp queue carried): "configured, not run as asked" */
		omcid_present_not_run_carried(268, me->instance, omci_attr_bit(4));
	return OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x417a74): omci_api_gem_port_network_ctp_destroy(me_id, port id, US TD pointer = attr 5)
 * (failure -> -13, nothing else); then, if ani_pcp was switched on by ANY CTP, it is switched off (failure -> -1) and the
 * flag cleared; the whole gem2pq map is emptied (memset 384 @0x417af4). */
enum omci_result omcid_gemctp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	if (!ctx)
		return OMCI_MR_PROC_ERR;
	if (omci_api_gem_port_network_ctp_destroy(ctx, me->instance, dp_rd16(me, 0), dp_rd16(me, 7)) != 0)
		return OMCI_MR_PROC_ERR;
	if (ctx->api.qos.ani_pcp_enabled) {
		if (omci_api_ani_pcp_set(ctx, 0) != 0)
			return OMCI_MR_PROC_ERR;
		ctx->api.qos.ani_pcp_enabled = 0;
	}
	memset(ctx->api.qos.gem2pq, 0, sizeof ctx->api.qos.gem2pq);
	return OMCI_MR_OK;
}


static enum omci_result gemctp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				      const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	gemctp_vctx = ctx;
	r = dp_create(ctx, mib, me, req, rsp);
	gemctp_vctx = NULL;
	return r;
}

static enum omci_result gemctp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	gemctp_vctx = ctx;
	r = dp_set(ctx, mib, me, req, rsp);
	gemctp_vctx = NULL;
	return r;
}

/* ================================================================================ 266 GEM interworking TP === */
static const struct me_attr gemiwtp_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "GEM port network CTP ptr" },
	{ .number = 2, .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Interworking option" },
	{ .number = 3, .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Service profile ptr" },
	{ .number = 4, .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Interworking TP ptr" },
	{ .number = 5, .size = 1, .offset = 7,  .readable = 1, .writable = 0, .name = "PPTP counter" },
	{ .number = 6, .size = 1, .offset = 8,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 7, .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "GAL profile ptr" },
	{ .number = 8, .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "GAL loopback config" },
};

/* the two ME 47 walk callbacks of stock2's 266 me_update (mib_walk_by_class 0x40c5b8 over class 47, which stops at the
 * first nonzero callback result — INFERENCE, as the equipment group's walks). Every attribute is read through
 * me_attr_get 0x40ad70 = omcid_me_attr_get; its error is the callback's result. */
/*@ @0x416ff0 (the 802.1p-mapper case): attrs 1 (bridge ptr), 3 (TP type), 4 (TP ptr); a port of TP type 3 pointing at
 * the list's id (the mapper) while count < 16 -> the list's id := that port's bridge, entry[count] = {instance, attr 3,
 * attr 4} (re-read), count := 16 (`li v1,16; sh v1,98(s1)` @0x417088: the first match ends the collection). */
static int iwtp_walk_pmapper(struct omci_ctx *ctx, struct mib *mib, struct me *p, struct omcid_iwtp_ports *l)
{
	u8 br[2], tp = 0, ptr[2];
	if (omcid_me_attr_get(ctx, mib, p, 1, br, 2) != 0 || omcid_me_attr_get(ctx, mib, p, 3, &tp, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	if (tp != 3 || (u16)((u32)ptr[0] << 8 | ptr[1]) != l->bridge_me_id || l->count >= OMCID_IWTP_PORTS)
		return 0;
	l->bridge_me_id = (u16)((u32)br[0] << 8 | br[1]);
	l->e[l->count].me_id = p->instance;
	if (omcid_me_attr_get(ctx, mib, p, 3, &l->e[l->count].tp_type, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	l->e[l->count].tp_ptr = (u16)((u32)ptr[0] << 8 | ptr[1]);
	l->count = OMCID_IWTP_PORTS;
	return 0;
}

/*@ @0x41717c (the bridge's ports): attr 1 (bridge ptr) equal to the list's id and count < 16 -> entry[count] = {instance,
 * attr 3, attr 4}, count + 1 */
static int iwtp_walk_bridge(struct omci_ctx *ctx, struct mib *mib, struct me *p, struct omcid_iwtp_ports *l)
{
	u8 br[2], ptr[2];
	if (omcid_me_attr_get(ctx, mib, p, 1, br, 2) != 0)
		return -1;
	if ((u16)((u32)br[0] << 8 | br[1]) != l->bridge_me_id || l->count >= OMCID_IWTP_PORTS)
		return 0;
	l->e[l->count].me_id = p->instance;
	if (omcid_me_attr_get(ctx, mib, p, 3, &l->e[l->count].tp_type, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	l->e[l->count].tp_ptr = (u16)((u32)ptr[0] << 8 | ptr[1]);
	l->count++;
	return 0;
}

static int iwtp_walk(struct omci_ctx *ctx, struct mib *mib, struct omcid_iwtp_ports *l,
		     int (*cb)(struct omci_ctx *, struct mib *, struct me *, struct omcid_iwtp_ports *))
{
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		int rc = cb(ctx, mib, p, l);
		if (rc != 0)
			return rc;
	}
	return 0;
}

/*@ me_update (DATA: stock2 @0x4172bc): the port list cleared (memset 0xff, count 0); GEM port network CTP ptr (attr 1)
 * == 0 -> 0, nothing issued (@0x4172f4); else the CTP must exist (me_find @0x4172fc; its error returned) and its attr 1
 * (Port id) is read through me_attr_get (@0x41731c); interworking option (attr 2) 1 (MAC bridged LAN) -> list id = the
 * service profile ptr (attr 3), walk 47 with @0x41717c; option 5 (802.1p mapper) -> list id = attr 3, walk 47 with
 * @0x416ff0, and when it found the mapper's port, count := 0 and walk 47 with @0x41717c over that bridge; a walk error is
 * returned (@0x417382). Then omci_api_gem_interworking_tp_update(me_id, port id, attr 2, attr 3, attr 4, attr 8 GAL
 * loopback, &list) (@0x4173ba) — nonzero -> -13. 4.5.0 resolved the port id the same way (l.85) and had no walk. */
static enum omci_result gemiwtp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omcid_iwtp_ports l;
	struct me *ctp;
	u16 ctp_ptr = dp_rd16(me, 0);   /* attr1 GEM port network CTP ptr */
	u8 port[2];
	int rc = 0;
	memset(&l, 0xff, sizeof l);
	l.count = 0;
	if (ctp_ptr == 0)
		return OMCI_MR_OK;
	ctp = mib_me_find(mib, 268, ctp_ptr);
	if (!ctp || omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return OMCI_MR_PROC_ERR;
	if (me->data[2] == 1) {
		l.bridge_me_id = dp_rd16(me, 3);
		rc = iwtp_walk(ctx, mib, &l, iwtp_walk_bridge);
	} else if (me->data[2] == 5) {
		l.bridge_me_id = dp_rd16(me, 3);
		rc = iwtp_walk(ctx, mib, &l, iwtp_walk_pmapper);
		if (rc == 0 && l.count != 0) {
			l.count = 0;
			rc = iwtp_walk(ctx, mib, &l, iwtp_walk_bridge);
		}
	}
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	rc = omci_api_gem_interworking_tp_update(ctx, me->instance, (u16)((u32)port[0] << 8 | port[1]),
						 me->data[2],     /* attr2 Interworking option */
						 dp_rd16(me, 3),  /* attr3 Service profile ptr */
						 dp_rd16(me, 5),  /* attr4 Interworking TP ptr */
						 me->data[11],    /* attr8 GAL loopback config */
						 &l);
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	if (me->data[2] != 1 && me->data[2] != 5 && me->data[2] != 6)   /*@ OMCID-FIX(iw option kept): "configured, not run as asked" */
		omcid_present_not_run_carried(266, me->instance, omci_attr_bit(2));
	return OMCI_MR_OK;
}

/*@ attribute 6 (Operational state) — stock2's get handler op_state_get @0x4170f0 (record 266 attr 6): data_size must be 1
 * (assert @0x4170f0); me_find(268, attr 1 = the GEM port network CTP ptr) (@0x417118; a miss -> its error); the CTP's
 * attribute 1 (Port id, 2 B) through me_attr_get @0x40ad70 under the ME lock (@0x41713a; error -> it); then
 * omci_api_gem_interworking_tp_op_state_get(me_id, port id, out) @0x43b378 (@0x41715e) — nonzero -> -13 (`addiu s0,-13`
 * @0x417166). The state goes into the caller's buffer, never into the stored data. */
static int gemiwtp_opstate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *st)
{
	struct me *ctp;
	u8 port[2];
	if (!ctx)
		return -1;
	ctp = mib_me_find(mib, 268, dp_rd16(me, 0));
	if (!ctp)
		return -1;
	if (omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return -1;
	if (omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, (u16)((u32)port[0] << 8 | port[1]), st) != 0)
		return -13;
	return 0;
}

/*@ me_validate (DATA: stock2 @0x41740c, 2026-10-14): default_me_validate first (omcid_class_validate runs it), then the GEM
 * port network CTP attribute 1 points at must exist — mib_me_find(268, attr 1) @0x41744e, a miss ORs attribute 1 (0x8000)
 * into the execution mask (@0x417456-0x417464); returns 0. So a Create naming a missing CTP answers 3 + exec before any
 * init (the differential fuzzer's Create_266_0x7a57: stock2 3 / 0xc000, ours 1 from the update's failure) */
static enum omci_result gemiwtp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)me;
	if (mib && !mib_me_find(mib, 268, (u16)((u32)data[0] << 8 | data[1])))
		*exec |= 0x8000u;
	/*@ OMCID-FIX(iw option kept) — W1439 part FHB: A GEM INTERWORKING TP WHOSE ONLY FAULT IS AN INTERWORKING OPTION STOCK2 HAS NO ARM
	 * FOR is carried out. Stock2's default validate takes attribute 2 from {1, 5, 6} alone (omcid_validate_tbl.c vd_cp_266_2) and
	 * refuses any other value (attribute 2, result 3); under a profile that answers such a write done (the default policy, a
	 * `success` rule) the TP was stored and never built (a FiberHome OLT's vendor option value). Carried: every other check
	 * passes (its CTP exists, every other attribute in range) -> not flagged, the OLT's value kept (it reads it back), and the
	 * update programs what stock2's code does for an option it has no walk for (omci_api_gem_interworking_tp_update: the GEM IW TP
	 * -> GPIX map and the GAL loopback, no bridge walk, no bridge direction — a TP-type-5 bridge port on it writes its downstream
	 * GEM row as option 6 whatever the TP's option, omcid_api_bridge.c), recorded `carried`. A `refuse` rule keeps the refusal */
	if (*exec == 0x4000u && carry_ok(mib, 266))
		*exec = 0;
	return OMCI_MR_OK;
}

/*@ me_data_read (the MIB-upload snapshot and me_attr_get, stock2 me_data_read @0x40ab28 runs every get handler; its result
 * is not tested): attribute 6 live into the copy */
static int gemiwtp_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	u8 st = 0;
	if (gemiwtp_opstate(ctx, mib, me, &st) == 0)
		data[8] = st;
	return 0;   /* (a failing getter leaves the stored value: the upload's and the read-out's rule) */
}

/*@ Get: EVERY getter, once per requested attribute (stock2 get_handle_helper 0x429aec -> 0x40acc0 -> me_data_read), so
 * a Get of 266 issues the op-state ioctls whatever it asks for; the reply is built from a copy (the stored byte never
 * changes). A failed getter -> the 281 sibling's answer (ATTR_FAILED, omcid_me_mcast.c hooked_get). INFERENCE: stock2's
 * failure path (0x429b6a-0x429bdc) answers result 9 with the attribute mask 0 and the failed attributes in the execution
 * mask (or 1 when the class's runtime mask @record+0x658 has them) — a framework shape no group builds yet. */
static enum omci_result gemiwtp_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	bool failed = false;
	enum omci_result r;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	tmp = *me;
	for (u32 i = omcid_get_read_count(me, (u16)((u32)req->content[0] << 8 | req->content[1]), req->extended); i > 0; i--) {
		u8 st = 0;
		if (gemiwtp_opstate(ctx, mib, me, &st) != 0)
			failed = true;
		else
			tmp.data[8] = st;
	}
	r = omci_generic_get(ctx, mib, &tmp, req, rsp);
	if (failed && rsp->clen > 0 && r == OMCI_MR_OK) {
		rsp->content[0] = (u8)OMCI_MR_ATTR_FAILED;
		r = OMCI_MR_ATTR_FAILED;
	}
	return r;
}

/*@ me_shutdown (DATA: stock2 @0x41747c, 2026-10-14): mib_me_find(268, attr 1 = the GEM port network CTP ptr) — a miss
 * returns its error BEFORE any teardown (@0x4174aa-0x4174e6); the CTP's attribute 1 (Port id) through me_attr_get under
 * the ME lock (@0x4174b4-0x4174d4; an error -> it, no teardown); then omci_api_gem_interworking_tp_destroy(me_id, port id,
 * attr 2, attr 3) @0x43b338 — which reads only the me_id: map 42 (GEMITP -> GPIX) looked up and its entry removed, no
 * ioctl (@0x43b344-0x43b36c) — an error -> -13. So on a MIB reset (class order 266 before 268) the CTP still exists; an
 * OLT that deleted the CTP first leaves the GPIX binding in stock2 (kept: the binding is internal). */
static void gemiwtp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct me *ctp = mib_me_find(mib, 268, dp_rd16(me, 0));
	u8 port[2];
	if (!ctp || omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return;
	(void)omci_api_gem_interworking_tp_destroy(ctx, me->instance);
}

/* ================================================================================ 272 GAL Ethernet profile == */
static const struct me_attr gal_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Maximum GEM payload size" },
};

static enum omci_result gal_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	(void)mib;
	rc = omci_api_gal_ethernet_profile_update(ctx, me->instance, dp_rd16(me, 0) /* attr1 max payload */);
	return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/*@ Create: the attribute is stored, NO driver call. DATA (stock2, 2026-10-14): create_action_handle 0x42a850 ->
 * 0x429c00 -> mib_me_create 0x40be20 runs only the class INIT (class+1536, jalr 0x40c000) and then copies the parsed
 * data in (memcpy 0x429d9a) - the class UPDATE is not called on a Create; ME 272's init 0x416f04 is trace in / trace
 * out / return 0. So a Create never reaches omci_api_gal_ethernet_profile_update (only a Set does, through update
 * 0x416f34, and even there a successful GPE_CFG_GET ends it: omci_api_gal_ethernet_profile_update). The harness saw it
 * (#375 phase 3: wacke's Create 272 - ours GPE_CFG_GET + SET, stock2 nothing). */
static enum omci_result gal_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x416f98): omci_api_gal_ethernet_profile_destroy @0x43b0a4 (`jr ra; li v0,0`: nothing) */
static void gal_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_gal_ethernet_profile_destroy(ctx, me->instance);
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_tcont = {
	.class_id = 262, .name = "T-CONT",
	.attrs = tcont_attrs, .nattr = (u8)ARRAY_LEN(tcont_attrs), .data_size = 4,
	.sbc_mask = 0,   /* ONU-auto-created: the OLT never issues Create (prop has no 'S') */
	.update = tcont_update,
	.shutdown_ex = omcid_qos_shutdown_ex,   /* T-CONT: no Delete action — torn down at the MIB rebuild */
	.actions = {
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_SET] = dp_set,
	},
};

static const struct me_class me_gem_ctp = {
	.class_id = 268, .name = "GEM port network CTP",
	.attrs = gemctp_attrs, .nattr = (u8)ARRAY_LEN(gemctp_attrs), .data_size = 16,
	.sbc_mask = 0xFAC0,   /*@ set-by-create attrs 1,2,3,4,5,7,9 (DATA: model prop 'S') + 10 (8.19.3's 'S', TASKS #629: a Create
	                       * content without it leaves it 0, dp_sbc_parse). QoS group fix: was 0xFE80, which also consumed
	                       * attr 6 (UNI counter, "R---O---NE-", NOT set-by-create) and shifted attrs 7 + 9 */
	.validate = omcid_gemctp_validate,   /*@ stock2 @0x417948 (QoS group) */
	.update = gemctp_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_CREATE] = gemctp_create,
		[OMCI_ACT_SET]    = gemctp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_gem_iwtp = {
	.class_id = 266, .name = "GEM interworking TP",
	.attrs = gemiwtp_attrs, .nattr = (u8)ARRAY_LEN(gemiwtp_attrs), .data_size = 12,
	.sbc_mask = 0xF200,   /* set-by-create attrs 1,2,3,4,7 (DATA: model prop 'S') */
	.validate = gemiwtp_validate,   /*@ @0x41740c (+ the default, omcid_class_validate) */
	.update = gemiwtp_update,
	.data_read = gemiwtp_data_read,   /*@ attr 6 get handler @0x4170f0 */
	.shutdown_ex = gemiwtp_shutdown,  /*@ @0x41747c */
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = gemiwtp_get,
	},
};

static const struct me_class me_gal = {
	.class_id = 272, .name = "GAL Ethernet profile",
	.attrs = gal_attrs, .nattr = (u8)ARRAY_LEN(gal_attrs), .data_size = 2,
	.sbc_mask = 0x8000,   /* set-by-create attr 1 (DATA: model prop 'S') */
	.update = gal_update,
	.shutdown_ex = gal_shutdown,      /*@ @0x416f98 */
	.actions = {
		[OMCI_ACT_CREATE] = gal_create,   /* stock2: init only (0x416f04), no update */
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const datapath[] = { &me_tcont, &me_gem_ctp, &me_gem_iwtp, &me_gal };

/* registered, not auto-instantiated; its state lives in ctx->api (emptied by the base group's reset hook) */
static const struct omcid_group datapath_group = { "datapath", datapath, (u32)ARRAY_LEN(datapath), NULL, 0, NULL };
OMCID_GROUP(datapath_group);
