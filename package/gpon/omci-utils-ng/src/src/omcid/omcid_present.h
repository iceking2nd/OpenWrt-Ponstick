/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_present.h — THE PRESENTATION TABLE (W1440, design port_scoping/a4_specs/W1440_presentation_design.md §2.1, §2.6, §2.7;
 * stage S3). PURE tier (host + mips). Two views of one module: the ENGINE's (what the module runs — the MIB the template and the
 * model's rows build, its handlers, its ioctl stream) and the OLT's (what the model states). ONE entry per instance the OLT can see
 * that is NOT simply "the engine's instance at the same id"; anything else needs no entry (today's path).
 *
 * THE KINDS OF ENTRY
 *   SHOWN   (run: none) an instance the model's rows state at an id the module does not hold — a class in its ids alone
 *           (omcid_persona_module_gives: a shipped model's, or an owner's profile document adding an entity the original does not
 *           have — omcid_library.h LOCAL PROFILES), or the engine-owned UNI 11 / VEIP 329 / LCT 83 beyond the module's own (further
 *           UNIs, a VEIP beside the PPTP or the reverse, the OEM's LCT). NOT an engine MIB instance: no engine walk meets it
 *           (omcid_me_uni.c circuit_pack_admin and omcid_powershed.c shed_uni take the FIRST circuit pack of a type over the
 *           MIB — a shown card of the UNI's type there would take the real UNI's admin state, and every card costs a GTC serial
 *           read per walk). A Get answered from its image, a Set's values kept in it (omcid_present_get / _take); no alarm, no
 *           AVC, no driver request.
 *   BOUND   (W1440 S4c) a QoS entity the model shows running on an engine instance of the plan: NOT an entry of this kind —
 *           a lean entry of its own (struct omcid_present_bnd, THE BINDING below); the enum value names it in presented[].
 *
 * THE IMAGE of a SHOWN entry (design §1.4 "an instance at every stated id"), attribute by attribute on its layout (the class's
 * store-only stand-in, omcid_model.c — never a class with handlers: a Get of it runs no getter, so no driver read): the row's
 * value (its compiled id_values), else the class entry in force's default (omcid_persona_image_of), else ZERO — the bytes of the
 * zero attributes the class uploads are counted VALUE UNKNOWN (`unknown`, `unknown_bytes`; persona.json presented[]; the compiled
 * rows' value_unknown, lib_dist.py). The coordinator's ruling (W1440 S3J): never the module's own bytes — a copy invents a value the
 * real ONT never had and cannot be told from a decoded one afterwards; a counted zero can. Decision D7 (design §7): an instance
 * with value-unknown bytes is presented on a device chosen by name, never on an automatic one (not built).
 *
 * BUILT once per MIB build (omcid_mib.c mib_reset_ex: after the template, the capabilities, the LCT ME and the companions — from
 * the model's rows in force and the MIB they built), EMPTIED with the MIB (the next build starts from nothing; no model = empty).
 * The table grows in one anonymous mapping (omcid_rows.h); entries do not move between two builds. The build also HIDES the
 * module's own LCT ME 83 under a model whose rows state class 83 at other ids (design §2.7: the module's keeps running — never
 * uploaded; its OEM's 83 is a SHOWN entry, uploaded as its row states — stock2's "83 never uploaded" is the module's own LCT's
 * rule, never the OEM's).
 *
 * THE UPLOAD (W1440 S3J, the join: omcid_mib.c): every entry not hidden is uploaded — at its plan record's place, by the record's
 * mask and split, where the model states an upload plan naming it (mib_copy_plan); else in its class's place in instance order in
 * the class-ordered walk (walk_classes), by today's packing — the walk reads the table through omcid_present_at / _find (the
 * iterator and packer S3 exported for the join were not needed by it, and left with it).
 */
#ifndef OMCID_PRESENT_H
#define OMCID_PRESENT_H
#include "omcid.h"

enum { OMCID_PRESENT_SHOWN = 1, OMCID_PRESENT_BOUND };

struct omcid_present_ent {
	u8   kind;            /* OMCID_PRESENT_* */
	bool hidden;          /* never uploaded (the row's upload statement in the mode in force, or — a class not engine-owned —
			       * a class the module never uploads); the upload reads this alone (omcid_mib.c shown_uploaded) */
	u16  unknown;         /* the attributes of the image no source gave (zero: VALUE UNKNOWN) */
	u16  unknown_bytes;   /* their bytes */
	u16  run_cls, run_id; /*@ a QoS entity shown alone (W1440 S4c): its class, and the engine queue a pointer to it is carried
			       * on (0 none); any other SHOWN entry: 0 */
	struct me me;         /* class_id + instance = the id the OLT sees; cls = the layout; data = the image */
};

void omcid_present_reset(void);
void omcid_present_build(struct omci_ctx *ctx, struct mib *mib);
/* the table's ONE insertion (the build's; S4's BOUND entries): 0, or -1 when the memory floor refuses the growth. _drop: the
 * entry of (cls, inst) leaves — the engine's instance now stands at that id (an OLT's Create the class carried out) */
int  omcid_present_add(const struct omcid_present_ent *e);
void omcid_present_drop(u16 cls, u16 inst);
u32  omcid_present_count(void);
const struct omcid_present_ent *omcid_present_at(u32 i);   /* (class, then instance order: the upload's class-ordered walk) */
struct omcid_present_ent *omcid_present_find(u16 cls, u16 inst);
/* THE ANSWER (omcid_dispatch.c, an OLT request naming a SHOWN entry): _get — a Get answered from the image, by the class entry in
 * force (the model's own rule over it is the dispatcher's, as over a held instance's); _take — a Set's values the layout takes
 * written into the image (r untouched): the Set itself goes on down today's path, so its ANSWER and the record of it (the default
 * policy's store, which the Service Map reads; part C7's record once merged) are exactly as before S3, and a Get after it reads
 * the written value. Every other request naming the id is answered as before. Nothing driven, no alarm, no AVC */
void omcid_present_get(struct omci_ctx *ctx, struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m,
		       struct omci_rsp *r);
void omcid_present_take(struct mib *mib, struct omcid_present_ent *e, const struct omci_msg *m);
/* mask names a TABLE attribute of e's layout: its rows are not in the image — a Get naming one, and its Get next, go on down
 * today's path (the store keeps the rows the OLT wrote and snapshots them for the Get next) */
bool omcid_present_tbl(const struct omcid_present_ent *e, u16 mask);
/* the module's ANI-side card pair goes to the id a list row in force of a class in its ids alone states for a cardholder 5 /
 * circuit pack 6 of a PON plug-in type (G.988 Table 9.1.5-1: 243-249, the G-PON types): that id, else -1 (omcid_mibfile.c
 * xform_line, the M25 way: the engine's instance IS at the stated id, no conversion) */
int  omcid_present_ani_id(void);
bool omcid_present_pon_type(u8 type);
/*@ W1443 SV: THE SHOWN VALUES (omcid_present.c, the rule above over_build) — a model's values on an instance the module holds, laid
 * over the answer at the OMCI boundary, never on the instance: _upload — the upload copy's image of me (omcid_mib.c me_image, after
 * the getters); _out — a Get's answer r to m (omcid_dispatch.c finish); _taken — an OLT Set (a Create) answered done: its writable
 * attributes the engine's from then on. Each a no-op while no row in force states such a value */
void omcid_present_over_upload(const struct mib *mib, const struct me *me, u8 *data);
void omcid_present_over_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
void omcid_present_over_taken(const struct omci_msg *m, const struct omci_rsp *r);
/*@ W1446 ED3 (TASKS #871): ONE READ for the custom-profile editor's identity group (ubus `omcid unit_cells`, omcid_ubusapi.c): kinds[]
 * {class, attr, size} (the six of gpon.onu.unit_cell, gpon_keys.h gk_ucell_kind); cells[] {class, instance, attr, size, from:
 * module | shown, default: hex (what the OLT reads with no unit value: a module card through THE ACCESSOR, a shown card its image),
 * unit: hex | null} — every card of class 5 / 6 the model in force presents, at each kind its layout holds at the kind's width;
 * set_aside[] {class, instance, attr} (a unit value whose card is not presented); taken, refused, shown, set_aside_n */
struct omcid_rb_ops;
void omcid_present_unit_render(struct omci_ctx *ctx, struct mib *mib, const struct omcid_rb_ops *rb);
/* persona.json `presented[]` */ /*@ STATUS_SCHEMA.md §24.1 */
struct omcid_rb_ops;
void omcid_present_render(const struct omcid_rb_ops *rb);

/*@ ==== THE BOUNDARY (W1440 stage S4b; design §2.2-§2.5) AND THE BINDING (stage S4c; design §2.4, §2.5, §11 rulings 1-5) — a BOUND
 * entry {class, shown id} runs the engine instance {class, engine id}. omcid_present.c is the ONE place that converts between the
 * two id spaces (tools/present_ptr_check.py lints it: outside omcid_present.c nothing reads an entry's engine id, and only the
 * named callers call the converters). EVERY function below is a no-op while the table holds no BOUND entry
 * (omcid_present_active): a model that binds nothing runs byte for byte as before.
 *   THE BINDING (S4c): built in omcid_present_build (the MIB build, before the snapshot) from the model's rows in force of 262 /
 *     277 / 278 — engaged only where their `id_values` state 277 attributes 6 and 7 and 278 attributes 1 and 2 at every id (the
 *     rule in full above bind_plan, omcid_present.c). A BOUND entry is LEAN (struct omcid_present_bnd: the ids, a pointer to the
 *     row's values at the shown id, the OLT's writes — 56 bytes on the unit); a QoS id with no plan partner is a SHOWN entry of
 *     its class (run_cls = its class; run_id = the engine queue a pointer to it is CARRIED on, 0 none). Once engaged every engine
 *     instance of 262 / 277 / 278 no entry runs is engine-internal.
 *   INGRESS (omcid_dispatch.c, before the class code): the request's instance shown -> engine (omcid_present_in_id), the pointer
 *     values in a Create's / Set's content shown -> engine (omcid_present_in_content, THE POINTER TABLE). From there on the class
 *     code, the default policy's store, the overlay, the answer rule and every stored copy see ENGINE ids alone; the asked ledger
 *     keeps the frame as the OLT sent it. A pointer to a QoS entity shown alone goes to the queue it is carried on, else to an
 *     id no engine instance holds; a pointer to an engine-INTERNAL id likewise (THE RULING 4: the model does not show it) —
 *     each recorded "configured, not run as asked".
 *   EGRESS: a Get answer (the class's or the store's) and a Get all alarms next answer engine -> shown (omcid_present_out, from
 *     the dispatcher's finish()); alarms and AVCs by omcid_present_rsp_out (omcid_alarm.c notify_emit, before the frame is
 *     finalized), and the unsolicited test result the same way (omcid_me_equip.c omcid_equip_test_result, W1440 part HV). THE MIB UPLOAD SNAPSHOT is taken in the OLT's space (omcid_present_snap, omcid_mib.c: each entry of an engine
 *     instance as it is packed) and in the OLT's order (a presented class's records by shown id; under a plan, its records
 *     matched by the OLT's id, omcid_present_shown_id). The MIB data sync counter and every other stored copy stay in engine space.
 *   THE SHOWN IMAGE (design §2.3): what the OLT reads of attribute n of a bound entity — the OLT's write it was answered done
 *     for, else the row's value, else the engine instance's (pointer values converted). A Set is forwarded converted; the image
 *     takes what the OLT was ANSWERED done for (the brief's (d)); a Set the engine refused, or one whose attributes the engine
 *     stores and does not run (a policy, a queue's re-homing), is recorded in THE ONE LIST "configured, not run as asked"
 *     (omcid_present_not_run_render: the Service Map document and persona.json). */
#define OMCID_ME_F_PRESENT_INTERNAL 0x00200000u   /* (me->flags; free beside omcid.h's OMCI_ME_F_* — seal's own mark) */
enum { OMCID_PIN_PASS = 0, OMCID_PIN_MAPPED, OMCID_PIN_INTERNAL };
struct omcid_present_bnd;
struct omcid_inst_idval;
bool omcid_present_active(void);   /* the table holds a BOUND entry */
/* _bind: one shown entity {cls, shown} onto the engine instance {cls, engine} the MIB holds; row (may be NULL) = the row's
 * values at the shown id, what it states the OLT reads -> 0, or -1 (no such engine instance, its layout over the bound, the shown
 * id or the engine instance already presented, or the memory floor). _rebind: an entry's engine instance changed (bind on first
 * use, the part after) -> 0 / -1; safe BETWEEN two requests; a snapshot taken before it keeps the old mapping (re-take it:
 * mib_copy_ex). _seal: after a bind / rebind, every presented class's engine instances that no entry runs are made internal, and
 * a re-bound one given back. _internal: me is such an instance (omcid_alarm.c: never listed by Get all alarms) */
int  omcid_present_bind(struct mib *mib, u16 cls, u16 shown, u16 engine, const struct omcid_inst_idval *row);
int  omcid_present_rebind(struct mib *mib, u16 cls, u16 shown, u16 engine);
void omcid_present_seal(struct mib *mib);
bool omcid_present_internal(const struct me *me);
/* the dispatcher's: _in_id -> OMCID_PIN_* (*engine = the id the class code runs on); _in_content: a Create's / Set's content
 * (layout k: a Create's class, a Set's instance's; me: the engine instance a Set names, else NULL; shown = the frame's instance)
 * with its pointer values shown -> engine into buf -> true (em->content is then to point at buf), false = nothing to convert;
 * _out: the answer r to em (the request as the engine ran it) engine -> shown; _bound_of: the BOUND entry running {cls, engine},
 * else NULL; _set_taken: a Set on it once answered — engine_result the class's own result, r the answer the OLT gets */
/*@ _first_use (W1443 BF, omcid_present.c BIND ON FIRST USE): before _in_id, an OLT request that USES a shown T-CONT the start-up
 * binding left shown alone (its Alloc-ID Set, a GEM port network CTP Create naming it or one of its queues) binds it onto a free
 * plan T-CONT, its early writes replayed -> OMCI_MR_OK (go on), else the result the request is refused with (no free plan
 * T-CONT: recorded, its resource cause marked) */
u8   omcid_present_first_use(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m);
/*@ THE DEFAULT ALLOCATION'S T-CONT (W1443 EA2): _upload_begin / _upload_end bracket the upload's snapshot (omcid_mib.c mib_copy_ex):
 * the snapshot carries the engine's ONU-ID as such a T-CONT's Alloc-ID (no such T-CONT: nothing, no driver read); _upload_seen
 * (the OLT's MIB upload request, omcid_me_base.c): the image a Get answers takes it then.
 * THE "NO ALLOC-ID" MARKER (W1444 UM): _marker_upload (omcid_mib.c me_image) and _marker_out (omcid_dispatch.c finish) present the
 * model's unassigned_alloc_id in a T-CONT's attribute 1 while it reads unassigned */
void omcid_present_upload_begin(struct omci_ctx *ctx);
void omcid_present_upload_end(void);
void omcid_present_upload_seen(void);
void omcid_present_marker_upload(const struct mib *mib, const struct me *me, u8 *data);
void omcid_present_marker_out(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
int  omcid_present_in_id(struct mib *mib, u16 cls, u16 shown, u16 *engine);
/*@ THE OLT'S VIEW OF AN INSTANCE (the class handlers' one test: a parent or association the OLT sees is one the model
 * presents, not only an engine MIB instance): _held — the engine backs (cls, inst) as the OLT sees it (the engine's own
 * instance there, or the engine instance a BOUND entry runs; a SHOWN-only entry and a sealed internal instance are not
 * held); _olt_has — the OLT sees it (the held instance or a SHOWN entry); _shown_only — a SHOWN entry alone, nothing on the
 * engine runs it (no driver behind it) */
bool omcid_present_held(struct mib *mib, u16 cls, u16 inst);
bool omcid_present_olt_has(struct mib *mib, u16 cls, u16 inst);
bool omcid_present_shown_only(u16 cls, u16 inst);
bool omcid_present_in_content(struct mib *mib, const struct me_class *k, const struct me *me, const struct omci_msg *em, u16 shown,
			      u8 *buf, u32 cap);
void omcid_present_out(struct mib *mib, const struct omci_msg *em, struct omci_rsp *r);
struct omcid_present_bnd *omcid_present_bound_of(u16 cls, u16 engine);
void omcid_present_set_taken(struct mib *mib, struct omcid_present_bnd *e, const struct omci_msg *m, u8 engine_result,
			     const struct omci_rsp *r);
/* an autonomous notification (alarm, AVC) of an engine instance, before omci_rsp_finalize: its instance and an AVC's value as
 * the OLT reads them (omcid_alarm.c notify_emit) */
void omcid_present_rsp_out(struct mib *mib, struct omci_rsp *r);
/* THE UPLOAD (omcid_mib.c): _snap — one snapshot entry of engine instance me (mask, values, len) into the OLT's space, its
 * instance too; _class_on — cls is presented (omcid_mib.c walks its engine instances in the engine's order, every getter run
 * as without the model, then sorts its records by shown id); _shown_id — the id the OLT knows an engine instance by */
void omcid_present_snap(struct mib *mib, const struct me *me, u16 mask, u8 *values, u32 len, u16 *inst);
bool omcid_present_class_on(u16 cls);
u16  omcid_present_shown_id(u16 cls, u16 engine);
/*@ BOTH IDS (W1440 D12) and THE RECORD: _olt_id — the OLT's id of an engine instance of a bound class, -1 = not bound (the Service
 * Map, omcid_place.c); _not_run_render — the members `not_run` / `not_run_more` (always present; empty while no binding is in
 * force and the engine carried nothing); _not_run_carried — W1439 part FHB: the engine's own carry rules record there too, with
 * or without a binding (omcid_me_datapath.c: a GEM port network CTP's upstream queue the module neither holds nor shows, a GEM
 * interworking TP's option stock2 has no arm for — why `carried`); _nowhere — v is the id a pointer the binding cannot run was
 * sent to on its way in (a QoS entity shown alone that nothing carries): those carry rules leave it to its refusal */
s32  omcid_present_olt_id(u16 cls, u16 engine);
bool omcid_present_bound_at(u32 i, u16 *cls, u16 *shown, u16 *engine);   /* BOUND entry i (omcid_mibdump's `bind` lines) */
void omcid_present_not_run_render(const struct omcid_rb_ops *rb);
void omcid_present_not_run_carried(u16 cls, u16 inst, u16 attrs);
bool omcid_present_nowhere(struct mib *mib, u16 cls, u16 v);
u32  omcid_present_refusals(void);    /* forwarded Sets the engine refused (each also in the record) */

#endif
