/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_svc.h — the SERVICE MAP and the local intent: the fixed interface of TASKS #672's core
 * (port_scoping/a4_specs/W970_672_core_build_plan.md §2.1 / §2.2). PURE tier (host + mips).
 *
 * omcid decodes the OLT's MIB into a Service Map after each OLT change (once 1 s passes with no OMCI) and after each setting
 * change; a placement compiler (omcid_place.h) turns (Service Map, the router point P, the local intent) into an overlay
 * (omcid_overlay.h) that omcid's own per-ME handlers realise over MIB ⊕ overlay. The OLT never sees the overlay.
 *
 * Who does what (W970 §2): Part 1 fills the bodies of omcid_svc.c / omcid_place.c / omcid_overlay.c; Parts 2 / 3 only CALL
 * these functions or READ the document. The call sites are fixed: omcid_svc_init + omcid_svc_tick (omcid_main.c, the main
 * loop), omcid_svc_intent_parse (omcid_config.c omcid_cfg_resolve — every configuration load, the start's and each reload's),
 * omcid_svc_intent_set (omcid_main.c, wherever a resolved configuration comes into force: the start, the end of every
 * reload), omcid_svc_ubus (omcid_ubusapi.c, the ubus method `services`).
 *
 * W973 (Part 1, 2026-10-29): the bodies — omcid_svc.c (the intent, the tick's timing, the document), omcid_place.c (the
 * rules), omcid_overlay.c (the store, the OLT's view). The compile runs on the OLT's quiet second and on intent_set.
 */
#ifndef OMCID_SVC_H
#define OMCID_SVC_H
#include "base/base.h"
#include "../common/omng_intent.h"

struct omci_ctx;
struct omcid_rb_ops;

/*@ the local intent's structures and its grammar (gpon.onu.uvlan / tvlan / mgmt_vlan): src/common/omng_intent.h — ONE parser,
 * shared with the option registry's validator (src/common/gpon_keys.c, W1023) */
/* the configuration in force names this intent: at the start and at the end of every reload; recompiles at once.
 * 0 = done; < 0 = a write of the overlay was refused (the document's conflicts say which). */
int  omcid_svc_intent_set(struct omci_ctx *ctx, const struct omcid_intent *in);
/* once, after the MIB is built and before the main loop */
void omcid_svc_init(struct omci_ctx *ctx);
/*@ W1440 TI: after every in-process re-registration (omcid_main.c rq_run, before the reload's omcid_svc_intent_set): the line came
 * up again — the service-level check is armed (the start's intent_set arms it too; it observes only) */
void omcid_svc_line_restarted(struct omci_ctx *ctx);
/* every main-loop pass (now = mono ms, truncated: compare by unsigned difference): compiles once 1 s passes with no frame
 * from the OLT after a write to a placement class or a MIB rebuild — or 10 s with no such write, whatever it reads meanwhile */
u32 omcid_svc_wait_ms(u32 now_ms);
void omcid_svc_tick(struct omci_ctx *ctx, u32 now_ms);
/* msg_handle, one call per frame of the OLT's (origin OLT): its activity times the tick; a write to a class the placement
 * reads (or a MIB reset) asks for a compile */
void omcid_svc_olt_frame(u16 cls, u8 action);
/*@ the document's members (§2.2), rendered into the caller's open table: the ubus `services` reply. W972: the reply builder
 * is struct omcid_rb_ops (every ubus method renders through it). Before the first compile: the empty document (every
 * compile-derived member null, the lists empty) */
void omcid_svc_ubus(const struct omcid_rb_ops *rb);
/* the same members as one JSON object (what OMCID_SVC_DOC holds after each compile; the daemon writes it, MIPS only) into
 * buf: its length, 0 = it did not fit. OMCID_SVC_DOC_CAP: the daemon's buffer — the model with every bound filled fits it
 * (omcid_test_place.c t_svc_doc_bound); a document that does not is not written and the old one is removed, said in the log */
u32  omcid_svc_doc(char *buf, u32 cap);
#define OMCID_SVC_DOC_CAP 155648u   /*@ 152 KiB (W1457 UC: + td_unit and each rate's pir_kbps; 144 KiB before, 128 KiB before
                                     * TASKS #727 added each multicast service's traffic member) */
/* the writer's pid for the document's header (the daemon, before omcid_svc_init; unset = null) */ /*@ W1007 */
void omcid_svc_set_pid(u32 pid);
/* where the document is written (default OMCID_SVC_DOC; NULL = not written: the unit tests) */
void omcid_svc_doc_at(const char *path);
#define OMCID_SVC_DOC "/var/run/omci-ng/service_map.json"

#endif
