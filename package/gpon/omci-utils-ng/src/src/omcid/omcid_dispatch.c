/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_dispatch.c — the central router msg_handle (PURE tier).
 *
 * DATA shape: SPEC_transport_mib §4.2 — rsp_create (echo TCI/MT) -> drop a response/malformed frame -> find the
 * ME instance -> resolve the me_class -> me_class->actions[MT] -> lock -> call -> unlock. A NULL action slot is
 * OMCI_MR_CMD_NOT_SUPPORTED; an unknown class is OMCI_MR_UNKNOWN_ME; a known class with no instance is
 * OMCI_MR_UNKNOWN_ME_INST. The MIC + framing are the codec's (omcid_omci.c).
 * An OLT frame's answer then takes the persona's rule, or with no persona THE DEFAULT POLICY (TASKS #689, omcid_persona.h):
 * a refused configuration request stored (omcid_accept.c) and answered done; a request on what is stored answered from the
 * store before the class lookup; a probe keeps the codes above.
 */
#include "omcid.h"
#include "omcid_overlay.h"   /* the OLT never sees the overlay */ /*@ TASKS #672; W973 */
#include "omcid_svc.h"
#include "omcid_place.h"   /* an OLT ME 171 takes back the slot a LOCAL one holds */ /*@ TASKS #696 */
#include "omcid_alarm.h"   /* omcid_notify_rx */
#include "omcid_persona.h" /* the persona's answer rule */ /*@ TASKS #687 */
#include "omcid_present.h" /*@ W1440 S3: the presentation table */
#include "omcid_asked.h"   /* the ledger of what the OLT asked and how it was answered */ /*@ W1158 (TASKS #738) */
#include "omcid_alu.h"     /*@ W1462 A1: the G-010G-R's ALU 4.0 multicast tag, re-applied on a 65297 / 65305 Set */
#include "base/base.h"
#include <string.h>
#include <errno.h>

/*@ ---- the retransmission cache (omcid.h; stock2 service_retransmission 0x409dc8 + the action thread's store
 * 0x409a84-0x409acc + mib_reset's clear 0x40c704). Slot = TCI >> 15 (`srl v0,s1,8; srl v0,7; sll v0,3` @0x409dd8: ctx+1512
 * + 8 * priority = {u8 valid, u16 tci, msg *copy}). One daemon, one context: file-static as stock2's ctx fields. ---- */
static struct { bool valid; u16 tci; u32 len; u8 rsp[OMCI_FRAME_MAX]; } retx[2];

bool omcid_retx_lookup(const u8 *req, u32 req_len, const u8 **out, u32 *out_len)
{
	u16 tci;
	u32 s;
	if (!req || req_len < 3)
		return false;
	tci = (u16)((u32)req[0] << 8 | req[1]);
	s = tci >> 15;
	if (!retx[s].valid || retx[s].tci != tci)
		return false;
	/*@ stock2 (@0x409e0a-0x409e18): a cached message without AK is dropped from the cache's use ("service_retransmission -
	 * Drop message with Ak == 0") and the request goes on to the dispatch; only AK responses are ever stored, so this
	 * is the same test */
	if (!omci_rsp_wants_reply(retx[s].rsp, retx[s].len))
		return false;
	*out = retx[s].rsp;
	*out_len = retx[s].len;
	return true;
}

void omcid_retx_store(const u8 *req, u32 req_len, const u8 *rsp, u32 rsp_len)
{
	u32 s;
	if (!req || req_len < 2 || !rsp || rsp_len > sizeof retx[0].rsp || !omci_rsp_wants_reply(rsp, rsp_len))
		return;
	s = req[0] >> 7;
	retx[s].tci = (u16)((u32)req[0] << 8 | req[1]);
	retx[s].len = rsp_len;
	memcpy(retx[s].rsp, rsp, rsp_len);
	retx[s].valid = true;
}

void omcid_retx_clear(void)
{
	retx[0].valid = retx[1].valid = false;
}

/*@ stock2 msg_handle 0x4095b8's return, for failsafe mode (omcid_core.c): non-zero on the -9 paths (@0x4096c4-0x4096da
 * a response / DB / out-of-range / unknown-device request with AK cleared; @0x409692 unknown instance, result 5;
 * @0x4097f2 unknown class, result 4; @0x409862 unsupported action, result 2) and when the class's action handler returns
 * non-zero (@0x4098aa-0x4098b0, its return IS msg_handle's). INFERENCE: a handler of ours that answers a result other than
 * 0 is one whose stock2 twin returned non-zero (DATA for the generic Set: set_action_handle 0x42a154 returns the set
 * core's error, 0x42a1c2 / 0x42a23a). */
static bool g_failed;

bool omcid_msg_handle_failed(void) { return g_failed; }

/* the result the handler put in the answer (its first content byte), else its return */
static u8 rsp_result(const struct omci_rsp *r, enum omci_result hr)
{
	return r->clen ? r->content[0] : (u8)hr;
}

/*@ TASKS #687 (W1064): an OLT frame's answer as the persona's OEM gives it (omcid_persona_answer: under a promiscuous persona
 * a failing Create / Delete / Set / Get / Set table answers success, omcid_persona.h); with no persona, the default policy's
 * answer (TASKS #689, W1066: a refused configuration request stored and answered done, omcid_accept.c) */
static const struct omci_msg *g_olt_msg;
static struct mib *g_olt_mib;
/*@ W1440 S4b (omcid_present.h THE BOUNDARY): g_olt_msg is the request AS THE ENGINE RUNS IT from the boundary on (its instance and
 * pointer values engine ids); g_olt_frame the frame as the OLT sent it (what an answer frame is started from); g_out: this
 * answer goes out through the boundary (engine -> shown) — set only past the shown-only branch, under a table with BOUND entries */
static const struct omci_msg *g_olt_frame;
static bool g_out;
/*@ W1443 SV (from part BF's record, item 6): a Set naming a SHOWN-ONLY instance — its image takes the values only once the OLT is
 * ANSWERED done (finish), never before: a Set answered 5 (a shown-alone QoS id that is also an engine-internal one) or refused
 * leaves the image as it was, so nothing replayed later carries a write the OLT was told failed. The request (its frame, alive
 * until handle returns) and the entry's ids — re-found in finish: the table may move between the two */
static const struct omci_msg *g_take_msg;
static u16 g_take_cls, g_take_inst;

/* what this OLT request was and how each step answered it — filled along the paths below
 * (the result before and after the answer rule, the store), recorded by msg_handle once the answer is built. Observes only. */ /*@ W1158 (TASKS #738, omcid_asked.h) */
static struct omcid_asked_obs g_ob;
static bool g_ob_on;

/*@ W1334 part M22: THE WORD 0 CARRIES OUT WHAT THE MODULE HOLDS (handle: the unknown-class branch). The policy word 0 answers an
 * OLT request on a class outside the stock ONT's class set "done", with nothing (W1334 C5); the word decides that ANSWER, never the
 * module's own work: a Set, Set table or Delete addressed to an instance the module holds (one the OLT sees: no LOCAL overlay
 * instance, no hidden companion) of a class the module keeps (omcid_module_keeps: engine-owned, module-made or a handler group's)
 * goes on to the class as with no model, and finish() then answers it exactly as the word does (result 0, every other byte 0; the
 * MIB data sync one step whether or not the class took it). What the module lacks — a Create, an instance it does not hold, a
 * class it does not keep — stays the word's: answered 0, nothing made or kept. The word 4 is untouched: the stock ONT tells the OLT
 * the write failed, and a write carried out behind a refusal would leave the module's state other than the OLT's (C5 §2) */
static bool g_carry0;   /* this request is carried out under the word 0 (msg_handle saves it around a nested frame) */
static bool unknown0_carries(struct mib *mib, const struct omci_msg *m)
{
	struct me *me;
	if (m->action != OMCI_ACT_SET && m->action != OMCI_ACT_SET_TABLE && m->action != OMCI_ACT_DELETE)   /* persona-mutant:cu_carried_write */
		return false;
	if (!omcid_module_keeps(m->class_id))
		return false;
	me = mib_me_find(mib, m->class_id, m->instance);
	return me && !omcid_overlay_is_local(m->class_id, m->instance) &&
	       !omcid_persona_companion_hidden(mib, me);
}

/*@ the answer framed: an OLT frame's extended answer first takes the stock ONT's content length (TASKS #745,
 * omcid_persona_ext_shape) — every path below ends here */
static int finish(struct omci_rsp *rsp, u8 *out, u32 cap, u32 *out_len)
{
	int rc;
	if (g_carry0 && g_olt_msg) {   /* persona-mutant:cu_carried_answer (part M22: carried out under the word 0 — its answer) */
		bool took = rsp->clen && rsp->content[0] == OMCI_MR_OK;
		g_carry0 = false;
		omci_rsp_start(rsp, g_olt_frame ? g_olt_frame : g_olt_msg);   /*@ (the frame's own ids: W1440 S4b) */
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
		if (!took) {
			mib_data_sync_bump(g_olt_mib);   /* (the class did not count it: the OLT's MIB copy holds it all the same) */
			g_ob.fixed = true;               /* (the ledger: the stock ONT's own answer, not carried out — as_oem) */
		}
		g_failed = false;
		g_ob.result = omcid_asked_result(g_ob.action, rsp);
	}
	if (g_out && g_olt_msg)
		omcid_present_out(g_olt_mib, g_olt_msg, rsp);   /*@ W1440 S4b: EGRESS — the answer as the OLT reads it (engine -> shown) */
	if (g_olt_msg)
		omcid_present_over_out(g_olt_mib, g_olt_msg, rsp);   /*@ W1443 SV: the model's Get values on an instance the module holds */
	if (g_olt_msg)   /*@ W1444 UM: a T-CONT's "no Alloc-ID" marker while unassigned — by the frame's own (shown) id */
		omcid_present_marker_out(g_olt_mib, g_olt_frame ? g_olt_frame : g_olt_msg, rsp);
	if (g_olt_msg)
		omcid_persona_ext_shape(g_olt_msg, rsp);
	if (g_take_msg) {   /*@ W1443 SV: a shown-only instance's Set answered done — its image takes the values now */
		struct omcid_present_ent *pe = omcid_present_find(g_take_cls, g_take_inst);
		if (pe && pe->kind == OMCID_PRESENT_SHOWN && rsp->clen && rsp->content[0] == OMCI_MR_OK)
			omcid_present_take(g_olt_mib, pe, g_take_msg);
		g_take_msg = NULL;
	}
	g_olt_msg = NULL;
	g_olt_frame = NULL;
	g_out = false;
	rc = omci_rsp_finalize(rsp, out, cap, out_len);
	return rc != 0 ? rc : (int)*out_len;
}

/* Build a result-only response (the error/ack case: result byte, the rest zero-padded by the codec). */
static int result_only(struct omci_rsp *rsp, u8 result, u8 *out, u32 cap, u32 *out_len)
{
	omci_rsp_put_u8(rsp, result);
	g_ob.own = omcid_asked_result(g_ob.action, rsp);
	if (g_olt_msg && !g_carry0 && omcid_persona_answer(g_olt_mib, g_olt_msg, rsp)) {   /* (M22: the word answers, nothing kept) */
		g_failed = false;   /*@ answered success (a persona's rule or the default policy's, TASKS #689) */
		g_ob.rewritten = true;
		g_ob.kept = omcid_accept_took();   /*@ (W1334 part M33, N1: the store kept what it wrote) */
	}
	g_ob.result = omcid_asked_result(g_ob.action, rsp);
	return finish(rsp, out, cap, out_len);
}

/*@ W1334 C2 (TASKS #804; §5.3 M1b finding 2): does the stock ONT refuse this request as one its class does not take? The policy
 * slot absent_action = 2 in force (its source: the executed MecMgr sweep — the G-010G-R answers 2 to every Create of a class
 * whose table lacks the Create bit, an instance it holds included, and to every Set of an instance it holds of a class whose
 * table lacks the Set bit) and the class's entry in force (omcid_persona_class_fact: its mode, its release) carries its table's
 * `actions` word without the request's action. A Set is judged once its instance is found — its ME as the OLT sees it (me; the
 * transient ME 287 counts, a LOCAL overlay instance is absent to the OLT), or one the default policy's store answers as present;
 * MecMgr looks the instance up first. A class with no word is never judged. Nothing is read before the slot: under a policy
 * without it (no device, a family alone, any other model) the dispatcher goes on as it did */
static bool action_absent(const struct omci_msg *m, const struct me *me, const struct me *transient, bool unheld)
{
	const struct omcid_lib_class *lc;
	bool found;
	if (m->action != OMCI_ACT_CREATE && m->action != OMCI_ACT_SET)
		return false;
	if (omcid_persona_slot(OMCID_POL_ABSENT_ACTION) != OMCID_AA_2)   /* request-mutant:aa_slot */
		return false;
	lc = omcid_persona_class_fact(m->class_id);
	if (!lc || !lc->act_word || (lc->actions & (1u << (m->action - 1u))))   /* request-mutant:aa_word */
		return false;
	found = m->action == OMCI_ACT_SET && ((me && (me == transient || !omcid_overlay_is_local(m->class_id, m->instance))) ||
					      unheld);   /*@ (W1334 part M33: an instance the rows state, the module not holding it, as held) */
	return m->action == OMCI_ACT_CREATE || found || omcid_accept_kind(m->class_id, m->instance, NULL) != 0;   /* request-mutant:aa_found */
}

static int handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap)
{
	struct omci_msg m;
	struct omci_rsp r;
	struct me *me, transient;
	struct omcid_present_ent *pe;   /*@ W1440 S3: a shown-only instance the request names */
	/*@ W1440 S4b (omcid_present.h THE BOUNDARY): em = the request as the engine runs it (= m but for a BOUND entry's ids), ebuf its
	 * content where pointer values were converted; pv = the instance's verdict; bpe = the BOUND entry the request names */
	struct omci_msg em;
	u8 ebuf[OMCI_EXT_CONTENT_MAX];
	int pv = OMCID_PIN_PASS;
	struct omcid_present_bnd *bpe = NULL;
	u8 eres = OMCI_MR_OK;
	const struct me_class *cls;
	me_action_fn handler;
	u32 out_len = 0;
	u8 uword = 0;   /*@ W1334 C5: the policy's word for a class outside the stock ONT's class set (omcid_persona_unknown) */

	bool olt, made = false;   /* made: the dispatcher made the instance for this Create */ /*@ W1334 part M4b */
	bool unheld = false;      /* an instance a row in force states, the module not holding it (the model's rule) */ /*@ W1334 part M33 */
	g_failed = true;
	g_olt_msg = NULL;
	g_olt_frame = NULL;
	g_out = false;
	if (!mib || !req || !rsp)
		return -EINVAL;
	olt = mib->origin == OMCID_ORIGIN_OLT;

	/*@ parse + validate (bad device id / MIC / short frame -> drop, SPEC §4.2) */
	if (omci_parse(req, req_len, &m) != 0)
		return 0;
	/* a response (AK set), a DB-set frame, or an action outside the request set -> drop with no reply */
	if (m.ak || m.db || m.action < OMCI_ACTION_MIN || m.action > OMCI_ACTION_MAX)
		return 0;
	/*@ an accepted extended request switches the ONU's notifications to the extended format until MIB-Reset (stock2
	 * msg_handle @0x409614-0x409636; the latch is the alarm group's) */
	omcid_notify_rx(&m);
	if (olt) {
		memset(&g_ob, 0, sizeof g_ob);
		g_ob.cls = m.class_id;
		g_ob.inst = m.instance;
		g_ob.tci = m.tci;
		g_ob.action = m.action;
		g_ob.content = m.content;
		g_ob.content_len = m.content_len;
		g_ob.own = g_ob.result = 0xff;   /* (no answer until one is built: an AR=0 download section stays so) */
		g_ob_on = true;
	}

	omci_rsp_start(&r, &m);
	g_olt_msg = olt ? &m : NULL;   /* the persona's answer rule: OLT frames only */ /*@ TASKS #687 */
	g_olt_frame = g_olt_msg;
	omcid_resource_begin();        /* what this frame's handling could not fit (omcid_persona.h) */ /*@ W1079 */
	(void)omcid_persona_value_take();   /* no OEM value refusal of an earlier frame carries over */ /*@ W1164 */
	g_olt_mib = mib;

	/*@ W1189 (TASKS #734, omcid_profile.h R5; TASKS #739 item 6 before it): THE FIXED ANSWER — a row of the owner's
	 * gpon.onu.persona_answer for this (class, action[, instance]), else a fixed_answers row of the base, else of the stack,
	 * decides the answer before every other path: its result alone, NOTHING carried out (no store, no answer rule, no handler,
	 * no driver). A success answer carries no data (a Get: no attribute); a Create answered 0 creates nothing. OLT frames
	 * only; no row = this is never true (every answer the engine's). The ledger records the owner's row as answer `owner`
	 * with the row's text, the stock ONT's own as `as_oem` (omcid_asked.h). W1208: a row may name the request's attribute
	 * MASK (the content's first two bytes of a Set / Get / Get next / Get current data / Set table); a write answered 0
	 * here counts in the MIB data sync like one carried out — G.988's counter of the successful Creates, Deletes and Sets
	 * the OLT's MIB copy now holds, and the stock ONT's own rule on this path (W1201 §2.3: the FGW5 increments it at once
	 * for the requests its not-supported handler answers 0) */
	if (olt) {
		u8 ar = 0;
		const struct omng_prow *row = NULL;
		/* (the content's first two bytes whatever the action: a row names a mask only for an action whose request carries
		 * one — omng_prow_action_masked, the loader's and the row grammar's rule — so a Create's never meets a mask) */
		u16 rmask = m.content_len >= 2 ? get_be16(m.content) : 0;
		if (omcid_persona_fixed(m.class_id, m.action, m.instance, rmask, &ar, &row)) {   /* profile-mutant:answer_first */
			omci_rsp_put_u8(&r, ar);
			g_failed = ar != OMCI_MR_OK;
			if (ar == OMCI_MR_OK && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_DELETE ||
						 m.action == OMCI_ACT_SET || m.action == OMCI_ACT_SET_TABLE))
				mib_data_sync_bump(mib);   /* profile-mutant:answer_sync */
			g_ob.fixed = true;
			g_ob.owner = row;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			/*@ the result is the row's; the frame stays the stock ONT's (finish: the extended lengths in force, W1163) */
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}

	/*@ TASKS #748 (W1171): a stock ONT whose stack answers a class outside its class set before any handler, by the policy's word
	 * (omcid_persona_unknown: unknown_class, a Create by create_unknown_class's own word where it states one) — answered so
	 * whatever the module holds of the class (its own ME 287 included); nothing carried out.
	 * 4: CIG's MecMgr — its receive path looks the class up in libmib's tables and answers 4, every other byte 0, for every
	 * message type (W1171's harness, Get / Set / Create / Delete / Get current data of 336, 297, 48, 79, 65529, 347 and 287).
	 * 0 (W1334 C5): DONE WITH NOTHING — the household ONT's own answer to a class its firmware lacks (its capture: the Gets of FEC
	 * PM 312 answered 0 with mask 0): result 0, every other byte 0 — no attribute, no mask —, nothing kept or created, never the
	 * answer rule over it (it is no refusal); a write so answered counts in the MIB data sync, as the fixed answer's does (the
	 * OLT's MIB copy now holds it). The ledger reads it as the stock ONT's own answer (as_oem) */
	if (olt && omcid_persona_unknown(m.class_id, m.action, &uword)) {   /* request-mutant:cu_answer */
		if (uword != OMCID_UC_0)   /* request-mutant:cu_zero */
			return result_only(&r, (u8)OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);
		/* THE WORD DECIDES THE ANSWER, NEVER THE MODULE'S OWN WORK — under 0 a write to an instance the module
		 * holds of a class it keeps goes on to its class (carried out as with no model); finish() answers it the word's 0 */ /*@ W1334 part M22 */
		g_carry0 = unknown0_carries(mib, &m);   /* persona-mutant:cu_carried */
		if (!g_carry0) {
			omci_rsp_put_u8(&r, (u8)OMCI_MR_OK);
			g_failed = false;
			if (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_DELETE || m.action == OMCI_ACT_SET ||
			    m.action == OMCI_ACT_SET_TABLE)
				mib_data_sync_bump(mib);   /* request-mutant:cu_sync */
			g_ob.fixed = true;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}
	/* a class registered FOR THE MIB ALONE — a row of the model's in force names it and no table of the mode
	 * in force holds it (omcid_persona_mib_alone) — is stored and uploaded, and every OLT request naming it is answered as for a
	 * class the stock ONT does not know: omcid's answer to a class it lacks, the answer rule over it (outside the stock ONT's
	 * class set: nothing faked or stored) */ /*@ W1334 §5.3 (part M2) */
	if (olt && omcid_persona_mib_alone(m.class_id))   /* persona-mutant:inst_alone_answered */
		return result_only(&r, (u8)OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);

	/* the class's own message-level answer, before the instance (struct me_class.front: the stock ONT's parser's checks;
	 * ME 441's are Nokia's) — the OEM's answer as it is, no answer rule over it */ /*@ W1310 */
	if (olt) {
		const struct me_class *fc = mib_class_lookup(mib, m.class_id);
		if (fc && fc->front && fc->front(&m, &r)) {
			g_failed = r.clen && r.content[0] != OMCI_MR_OK;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}

	/*@ W1440 S4b (omcid_present.h THE BOUNDARY): INGRESS, THE INSTANCE — an OLT request naming a BOUND entry's shown id runs on its
	 * engine instance (em); in a bound class an engine instance no entry shows is not the OLT's (INTERNAL: no instance). Every
	 * check above is the OLT's own view (the owner's rows, the class-level words) and keeps the frame's id */
	em = m;
	if (olt) {
		u8 fu = omcid_present_first_use(ctx, mib, &m);   /*@ W1443 BF: a shown-alone T-CONT the request uses binds first */
		if (fu != OMCI_MR_OK)
			return result_only(&r, fu, rsp, rsp_cap, &out_len);
		pv = omcid_present_in_id(mib, m.class_id, m.instance, &em.instance);
	}
	me  = pv == OMCID_PIN_INTERNAL ? NULL : mib_me_find(mib, em.class_id, em.instance);
	cls = mib_class_lookup(mib, m.class_id);
	/*@ W1297, W1344: a class the stock ONT lays out per mode or OLT release (the G-010G-R's cig / alu classes, its 65281 / 65291
	 * / 65293 / 65308: libmib's MIB_AluIsTableOnCurVersion, read off this session's OLT-G row) — the OLT's request meets the
	 * entry in force: the MIB creates with it from now on, and an ME made under another release's entry is another table's,
	 * absent here (MecMgr's MIB_GetTableIndexByClassId picks ONE table per class, @0x16d20) */
	if (olt && omcid_persona_variants(m.class_id)) {
		const struct me_class *v = omcid_persona_class(m.class_id);
		if (v && v != cls && mib_class_repoint(mib, m.class_id, v))
			cls = v;
		if (me && v && me->cls != v)
			me = NULL;
	}
	/*@ W1334 §5.3 THE MECHANISM "`parent`" (part M3b): a companion the module's own code made that no row in force gives, of a class
	 * the model decodes, is the module's alone — an OLT request other than a Create naming it meets no instance, as one naming an
	 * instance the stock ONT lacks (omcid_persona.c THE MODULE'S OWN COMPANIONS; a Create still finds it there) */
	if (olt && me && m.action != OMCI_ACT_CREATE && omcid_persona_companion_hidden(mib, me))   /* persona-mutant:inst_hidden_answered */
		me = NULL;
	/* ME 287 (OMCI) has no MIB instance: stock2 serves instance 0 from a transient ME (msg_handle 0x4096de;
	 * omcid_me_selfdesc.c) */
	if (!me && m.action != OMCI_ACT_CREATE && omcid_selfdesc_transient(cls, em.class_id, em.instance, &transient))
		me = &transient;

	/*@ W1334 C2 (TASKS #804): THE REQUEST THE CLASS DOES NOT TAKE — answered 2 (command not supported) before the class and before
	 * the default policy's store, the answer rule never over it: nothing carried out, nothing stored, no data-sync step. A Set
	 * once its instance is found (an ME as the OLT sees it — a LOCAL overlay instance is absent to it, below —, or the store's)
	 * — one the module lacks stays the closure's (5) */
	/*@ W1435 §2.3, W1334 part M33 (D2): AN INSTANCE A MODEL'S ROWS STATE THAT THE MODULE DOES NOT HOLD ANSWERS EVERY REQUEST AS A
	 * HELD INSTANCE OF ITS CLASS DOES (the stock ONT holds it) — under the model's own answer rule: the store serves its values
	 * (the Get family and the Sets its class takes, below); every other request is answered here as on an instance the module holds
	 * (omcid_accept_unheld_answer: a Create 7, nothing stored; a request the class has no handler for 2; one its handler would carry
	 * out, which the module cannot at an instance it does not have, 1), the model's rule over it as over a held instance's */
	/*@ W1440 S3 (omcid_present.h): A SHOWN-ONLY INSTANCE — one a model's rows state at an id the module does not hold, never an
	 * engine MIB instance — answers a Get from its image (the model's own rule over the answer, as over a held instance's) and
	 * takes a Set's values into it; the Set itself, and every other request naming it, goes on as before (below: its answer and
	 * the record of it unchanged). Nothing driven, no alarm, no AVC. (A BOUND entry is S4's: the boundary converts its ids here) */
	pe = olt && !me ? omcid_present_find(m.class_id, m.instance) : NULL;
	if (pe && pe->kind == OMCID_PRESENT_SHOWN && m.action == OMCI_ACT_SET && !action_absent(&m, NULL, &transient, true)) {
		g_take_msg = &m;   /*@ (W1443 SV: taken in finish, once answered done) */
		g_take_cls = m.class_id;
		g_take_inst = m.instance;
	} else if (pe && pe->kind == OMCID_PRESENT_SHOWN && m.action == OMCI_ACT_GET &&
		 !omcid_present_tbl(pe, m.content_len >= 2 ? (u16)get_be16(m.content) : 0)) {
		omcid_svc_olt_frame(m.class_id, m.action);
		omcid_present_get(ctx, mib, pe, &m, &r);
		g_failed = r.clen && r.content[0] != OMCI_MR_OK;
		g_ob.own = omcid_asked_result(m.action, &r);
		g_ob.oem_value = omcid_persona_value_take();
		if (!g_ob.oem_value && omcid_persona_answer(mib, &m, &r)) {
			g_failed = false;
			g_ob.rewritten = true;
			g_ob.kept = omcid_accept_took();
		}
		g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}
	/*@ W1440 S4b (omcid_present.h THE BOUNDARY): INGRESS, THE CONTENT — a Create's / Set's pointer values (THE POINTER TABLE) shown
	 * -> engine, before the class code and the default policy's store (every stored copy in engine space). From here on every
	 * path runs on em; an answer leaves through finish(), engine -> shown (EGRESS). The asked ledger keeps the frame as sent */
	if (olt) {
		const struct me_class *k = m.action == OMCI_ACT_CREATE ? cls : (me ? me->cls : cls);
		if (pv != OMCID_PIN_INTERNAL && omcid_present_in_content(mib, k, me, &em, m.instance, ebuf, sizeof ebuf))
			em.content = ebuf;
		g_olt_msg = &em;
		g_out = omcid_present_active();
		bpe = pv == OMCID_PIN_MAPPED ? omcid_present_bound_of(em.class_id, em.instance) : NULL;
	}
	unheld = olt && !me && cls && omcid_persona_replaces_policy() &&
		 omcid_persona_row_unheld(mib, em.class_id, em.instance);   /* persona-mutant:unheld_as_held */
	if (olt && action_absent(&em, me, &transient, unheld)) {
		omci_rsp_put_u8(&r, (u8)OMCI_MR_NOT_SUPPORTED);
		g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}

	if (unheld) {
		u8 ua = omcid_accept_unheld_answer(cls, m.action);
		if (ua != 0xff)
			return result_only(&r, ua, rsp, rsp_cap, &out_len);
	}
	/* THE DEFAULT POLICY — a request on what the module STORED for the OLT (an entity it created and the
	 * module could not, an instance it configured that the module lacks) is answered from the store (omcid_accept.c); a probe
	 * of a configured-only one falls through to omcid's own answer. No persona selected only; OLT frames only. */ /*@ TASKS #689 (W1066) */
	if (olt && !me && omcid_accept_serve(ctx, mib, &em, &r)) {
		omcid_svc_olt_frame(m.class_id, m.action);   /* a write kept there is the OLT's plan too (R5 reads it) */ /*@ TASKS #696 */
		g_failed = r.clen && r.content[0] != OMCI_MR_OK;
		g_ob.served = true;
		g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}
	if (!cls)
		return result_only(&r, OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);
	/*@ TASKS #672 (W970 §0, W973): the OLT's frame — its activity times the compile (omcid_svc.c); a LOCAL instance of the
	 * overlay is not the OLT's: it answers as an absent one, and an OLT Create of an id of a LOCAL family takes the id back
	 * (ours goes, with what its id names: a ME 84 Create at our bridge port's id too — else the OLT's filter would bind our
	 * port, where stock2 refuses a ME 84 with no ME 47 — W1030 F3); a Create the class does not take answers as it would */
	if (olt) {
		omcid_svc_olt_frame(m.class_id, m.action);
		/* an ME 171 of the OLT's naming a LAN whose ext-VLAN slot a LOCAL one of ours holds takes it back first */ /*@ TASKS #696 */
		if (m.class_id == 171 && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_SET))
			omcid_place_olt_ev(ctx, mib, em.action, em.instance, em.content, em.content_len);
		if (m.class_id == 78 && m.action == OMCI_ACT_CREATE)
			omcid_place_olt_78(ctx, mib, em.instance, em.content, em.content_len);
		/* TV281: an ME 47 of the OLT's making a TP-6 port of an ME 281 takes it back from the LOCAL one a service profile
		 * pointer gave that TP — before its update programs the GEM port */
		if (m.class_id == 47 && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_SET))
			omcid_place_olt_bp(ctx, mib, em.action, em.instance, em.content, em.content_len);
		if (me != &transient && omcid_overlay_is_local(em.class_id, em.instance)) {
			if (m.action == OMCI_ACT_CREATE && cls->actions[OMCI_ACT_CREATE]) {
				omcid_overlay_yield(ctx, mib, em.class_id, em.instance);
				me = mib_me_find(mib, em.class_id, em.instance);
			} else {
				me = NULL;
			}
		}
	}
	/*@ DATA (stock2 create_handle_helper @0x429c34): an existing instance -> "OLT tried to create ME %u@%u that already
	 * exists", result 7, nothing touched */
	if (me && m.action == OMCI_ACT_CREATE)
		return result_only(&r, OMCI_MR_INSTANCE_EXISTS, rsp, rsp_cap, &out_len);

	if (!me) {
		if (m.action != OMCI_ACT_CREATE)
			return result_only(&r, OMCI_MR_UNKNOWN_ME_INST, rsp, rsp_cap, &out_len);
		/* Create on a supported class: none of the stub classes (2/256/257) is OLT-created, so the slot is
		 * NULL -> CMD_NOT_SUPPORTED. TODO (later): create the instance, then call actions[CREATE]
		 * (SPEC_me_handlers create path). */
		if (pv == OMCID_PIN_INTERNAL)   /*@ W1440 S4b: the engine instance at that id is presented elsewhere — the engine's answer */
			return result_only(&r, OMCI_MR_INSTANCE_EXISTS, rsp, rsp_cap, &out_len);
		if (!cls->actions[OMCI_ACT_CREATE])
			return result_only(&r, OMCI_MR_NOT_SUPPORTED, rsp, rsp_cap, &out_len);
		me = mib_me_create(mib, em.class_id, em.instance, NULL);
		if (!me) {
			omcid_resource_mark(OMCID_RES_MIB);   /* no room for the ME (a resource refusal, never answered done) */ /*@ W1079 */
			return result_only(&r, OMCI_MR_PROC_ERR, rsp, rsp_cap, &out_len);
		}
		made = true;
	}

	handler = me->cls ? me->cls->actions[m.action] : NULL;
	if (!handler)
		return result_only(&r, OMCI_MR_NOT_SUPPORTED, rsp, rsp_cap, &out_len);

	/*@ lock -> call -> unlock. TODO (SPEC §4.2): the daemon takes the per-ME read/write lock here (and the
	 * MIB-wide write lock for MIB-Reset/Delete instead); the skeleton's depth guard proves the wrap + no
	 * double-lock (omcid.h struct mib_lock). */
	mib_lock(mib);
	{
		/* the request's context is the one every hook reached from this handler runs under (mib_me_delete's
		 * shutdown hooks included — a MIB built ctx-less by mib_init still tears down through the driver) */
		struct omci_ctx *prev = mib->ctx;
		enum omci_result hr;
		/* an OLT read sees the OLT's values, never the overlay's; an OLT Set naming an attribute the overlay
		 * overrides runs on the OLT's image, as stock2 would on its MIB, and the ME's overrides wait for the next compile
		 * (omcid_overlay.h) */ /*@ TASKS #672 */
		bool view = olt && (m.action == OMCI_ACT_GET || m.action == OMCI_ACT_GET_NEXT || m.action == OMCI_ACT_GET_CURRENT);
		bool oset = olt && m.action == OMCI_ACT_SET && m.content_len >= 2 &&
			    omcid_overlay_set_begin(me, get_be16(m.content));
		/* a promiscuous persona's Get answers the supported attributes only (omcid_persona_get_mask) */ /*@ TASKS #687 (W1065) */
		struct omci_msg pm;
		u8 pmc[OMCI_EXT_CONTENT_MAX];
		const struct omci_msg *mp = &em;
		if (olt && m.action == OMCI_ACT_GET && em.content_len >= 2 && em.content_len <= sizeof pmc) {
			u16 mk = get_be16(em.content), keep = omcid_persona_get_mask(mib, me, mk);
			if (keep != mk) {
				pm = em;
				memcpy(pmc, em.content, em.content_len);
				set_be16(pmc, keep);
				pm.content = pmc;
				mp = &pm;
				omcid_persona_note_get(&m, mk & (u16)~keep);
			}
		}
		if (ctx)
			mib->ctx = ctx;
		if (view)
			omcid_overlay_view_begin(me);
		/*@ W1334 §5.3 THE CLASS'S INITIAL IMAGE (part M4b, moment (a)): an OLT's Create made the instance with its class's own init
		 * data (above) — the class entry's defaults over it, then the class's handler: the content by the Create's layout, the
		 * validation, the update, the answer, each on that one image (omcid_persona.c) */
		if (olt && made)
			(void)omcid_persona_image_lay(me->cls, em.class_id, em.instance, 0, me->data);   /* persona-mutant:image_create */
		hr = handler(ctx, mib, me, mp, &r);
		/*@ W1334 §5.3 THE MECHANISM "`parent`" (part M3a): an OLT Create its class carried out — the instance stands in the
		 * MIB; a Create the class refused left none, and the default policy's store that keeps it is no MIB — gets the
		 * companions the model's rows make beside it, before the answer (omcid_persona.c THE COMPANIONS A ROW MAKES) */
		if (olt && m.action == OMCI_ACT_CREATE && hr == OMCI_MR_OK &&
		    mib_me_find(mib, em.class_id, em.instance)) {   /* persona-mutant:inst_companion_stored */
			omcid_persona_companions_made(ctx, mib, em.class_id, em.instance);
			omcid_present_drop(m.class_id, m.instance);   /*@ W1440 S3: the engine's instance stands at the id now */
		}
		if (view)
			omcid_overlay_view_end(me);
		if (oset)
			omcid_overlay_set_end(mib_me_find(mib, em.class_id, em.instance), hr == OMCI_MR_OK);
		/* what the default policy HELD for this ME (a value its class refused): read by an OLT Get, ended
		 * by a Set the class accepts or by its Delete */ /*@ TASKS #689 (W1066) */
		if (olt && me != &transient)
			g_ob.held_read = omcid_accept_after(mib, me, &em, &r);
		/*@ W1462 A1 (TASKS #862): a G-010G-R on an ISAM 4.0 — a 65297 Set or a 65305 row its class took re-applies the multicast
		 * tags, as its daemon's connection timer (omcid_alu.h; any other class or identity: nothing) */
		if (olt && me != &transient && hr == OMCI_MR_OK && m.action == OMCI_ACT_SET && em.content_len >= 2)
			omcid_alu_olt_set(ctx, mib, me, get_be16(em.content));
		mib->ctx = prev;
		g_failed = hr != OMCI_MR_OK && hr != OMCI_RESULT_NO_REPLY;
		/* a row the OLT wrote may have taken ours' place; a Delete drops the ME's entries */ /*@ TASKS #672 */
		if (olt && (m.action == OMCI_ACT_SET || m.action == OMCI_ACT_SET_TABLE || m.action == OMCI_ACT_DELETE))
			omcid_overlay_olt_wrote(mib, em.class_id, em.instance, m.action,
						m.action == OMCI_ACT_SET && m.content_len >= 2 ? get_be16(m.content) : 0,
						rsp_result(&r, hr));
		if (hr == OMCI_RESULT_NO_REPLY) {   /* the handler declines a reply (ME 7, an AR=0 Download Section) */
			mib_unlock(mib);
			return 0;
		}
	}
	mib_unlock(mib);
	eres = r.clen ? r.content[0] : (u8)OMCI_MR_PROC_ERR;   /*@ (W1440 S4b: the engine's own result, before the answer rule) */

	g_ob.own = omcid_asked_result(m.action, &r);
	/* the stock ONT refuses the value (omcid_set_perm: a persona `refuse` rule) — its answer stands, no answer rule
	 * rewrites it (the default policy would store a refused value and answer it done) */ /*@ W1164 */
	g_ob.oem_value = g_olt_msg && omcid_persona_value_take();
	if (g_olt_msg && !g_ob.oem_value && !g_carry0 && omcid_persona_answer(mib, &em, &r)) {   /* (M22: the word answers) */
		g_failed = false;
		g_ob.rewritten = true;
		g_ob.kept = omcid_accept_took();
	}
	if (g_out)   /*@ W1440 S4b / S4c: a Set on a BOUND entry the OLT is answered done is the shown image's too (as written), one the
		      * engine itself refused counted; a GEM port network CTP's pointers kept as the OLT wrote them */
		omcid_present_set_taken(mib, bpe, &m, eres, &r);
	if (g_olt_msg)   /*@ W1443 SV: a writable attribute the OLT was answered done for is the engine's from then on */
		omcid_present_over_taken(&m, &r);
	g_ob.result = omcid_asked_result(m.action, &r);
	return finish(&r, rsp, rsp_cap, &out_len);
}

/*@ the central router (above) and, for an OLT request, its record (W1158, TASKS #738: omcid_asked.h — the ledger reads what the
 * paths above set; it changes no answer) */
int msg_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap)
{
	struct omcid_asked_obs prev = g_ob;   /* (a frame handled inside another's handling keeps the outer one's record) */
	bool prev_on = g_ob_on, prev_carry = g_carry0;
	const struct omci_msg *prev_take = g_take_msg;   /*@ (W1443 SV: a nested frame never takes the outer one's Set) */
	u16 prev_tc = g_take_cls, prev_ti = g_take_inst;
	int rc;
	g_ob_on = false;
	g_carry0 = false;
	g_take_msg = NULL;
	rc = handle(ctx, mib, req, req_len, rsp, rsp_cap);
	g_carry0 = prev_carry;
	g_take_msg = prev_take;
	g_take_cls = prev_tc;
	g_take_inst = prev_ti;
	if (g_ob_on) {
		g_ob.cause = omcid_resource_cause();
		omcid_asked_note(&g_ob);
	}
	g_ob = prev;
	g_ob_on = prev_on;
	return rc;
}
