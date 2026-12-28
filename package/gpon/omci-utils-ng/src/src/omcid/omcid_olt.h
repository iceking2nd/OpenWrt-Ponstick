/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_olt.h — THE OLT'S IDENTITY, ONE OWNER (W1344: W1334 step 4, "ONE named-mode mechanism"; W1333 R2, W1306 §3.5, W1332
 * S2-S4) and THE IDENTIFICATION (W1334 §5.4.1, landing L5 (a), part I1). PURE tier.
 *
 * WHY. A stock ONT keeps TWO different things about the OLT it serves (DATA: W1306 §3.5, W1332 §2):
 *   THE MODE       what the stock ONT does per OLT maker — kept across MIB resets and entered by restarting: CIG's MecMgr
 *                  vendor type (its OLT-G handler rewrites gMibVendorType from the OLT's vendor id and the unit reboots into
 *                  it, W1137), the Nokia G-010G-D's /configs/oltInfo (its parser's OLT-to-table context, set at start from
 *                  the file and on an OLT-G Set: 0x408104-0x408164, 0x40d63c-0x40d894), the Sercomm FGS202's U-Boot variable
 *                  mib_file (its OLT-G handler stores a new vendor id and reboots into the template it selects, W1325 §2.3),
 *                  the Huawei HGUs' saved OLT type (OMCI_PRO_OltIdentifyInit @0x282f8);
 *   THE OLT-G ROW  this session's ME 131 — blank after a MIB reset, read live: CIG's per-release tables (libmib's
 *                  MIB_AluIsTableOnCurVersion reads the OLT-G row, W1297), stock2's ctx+2 vendor cache (ME 84 / 171 / 309).
 * Until W1344 the module held one fact in several stores (the equipment group's cache, the persona's two copies, the status
 * copy; W1325's branch added a file, W1333 R2): this module is the one owner of the first kind, and reads the second from the
 * MIB itself.
 *
 * THE KEPT RECORD IS THE IDENTIFICATION (W1334 §5.4.1 1): {identified, vendor, version, by} — the OLT the module last
 * identified: the vendor it named (four spaces: an OLT that names none), its version (fourteen spaces: none named — a rule
 * names no version) and the event that made it (`by`: olt_g, or a rule's `set N` / `create N`). Kept in OMCID_OLT_KEPT_PATH (one
 * line: 8 + 28 hex digits, a space, the event), written atomically and ONLY ON A CHANGE by the daemon's hook (as
 * /etc/omci-ng/olt_type is), read once at the first MIB build that needs it; a line of another form (the step-4 record had no
 * event) reads as no record. A MIB reset does not blank it: the mode in force stays the kept one until a new identification
 * differs. It is maintained only while a persona in force states MODES (struct omcid_persona.modes): with none — the module's
 * own ONT, a family stating none (broadcom), the household's line (no model, and its PTIN serial names no family: W1414) — no
 * record is read or written, no request is looked at and no mode is decided
 * (omcid_olt_stats: the tests assert it). OMCID-FIX(olt mode kept): stock2 keeps no record of the OLT's maker (its olt_type is
 * the driver's ALU type and stays the bring-up's input: omcid_me_equip.c).
 *
 * WHAT IDENTIFIES (W1334 §5.4.1 2-4; DATA, the Huawei HGUs R013 / R020 bin/omci: W1362 §4, W1370 §9, W1389):
 *   THE OLT-G RULE  every model's own: an OLT-origin Set of OLT-G that names a vendor id identifies the OLT by that vendor
 *                   and version, as THE OLT'S IDENTITY below holds them (by olt_g; omcid_olt_set where the module's class
 *                   stored the write, omcid_olt_request where the class in force does not take it) — read at any time, as
 *                   step 4 built it (the stock HGU
 *                   reads it only while its identification is open: §5.4.1's built-in rule, its shape ruled and not built
 *                   until a session shows the difference — counted, omcid_olt_stats.olt_g_after, and ONE log line each time,
 *                   naming no vendor and no version: D12; part I2)
 *   `identify`      ONE list, BY THE WALK: the first layer of the profile that states modes gives it — a model's own (or its
 *                   table document's), else its family's (omcid_olt_walk) — never a merge of two. The first rule an
 *                   OLT-origin request matches (its action and class: omcid_olt_request) identifies by the vendor it states.
 *                   A rule `while: unidentified` reads only while THE IDENTIFICATION IS OPEN: an OLT MIB reset opens it (the
 *                   stock ONT starts one at every reset: R013 OMCI_PRO_OltIdentifyOntData @0x2986c), any identification closes
 *                   it — a process that has seen no MIB reset has none open (the stock ONT's start loads its saved type)
 *   NO TIMER        the HGUs' identification timer decides only a session in which the OLT provisions nothing (§5.4.1)
 * A rule's identification that names the vendor the record already holds changes nothing of the record (it names no version);
 * the OLT-G rule's changes it when the vendor or the version differ.
 *
 * THE MODE IN FORCE of a persona p (omcid_mode_of): the first of p's modes whose `when` holds on the record, the last mode
 * unconditional — no record (the first boot) = the last mode. A MODEL's list is decided on the record as the LAST MIB BUILD took
 * it (omcid_olt_build); a FAMILY's list shapes no MIB (a family states none: W1334 §5.5 (B)) and follows the record AT ONCE
 * (§5.4.1 5, §5.4.1 (g): the Huawei HGU applies a new OLT type at the Set). A row that names a mode (a class entry, a value
 * refusal, a MIB text section) is judged against ITS OWN persona's mode.
 *
 * A CHANGE OF THE RECORD (§5.4.1 5: "the path that exists"): stored; if the BASE's mode for the new record differs from the
 * mode in force the module queues its own re-registration (the hooks' reregister: the daemon's request queue, run after the
 * request is answered) — the stand-in for the OEM's reboot (W1306 §6 S2). Once per change: the re-registration's build takes the
 * new record, so the mode then agrees and nothing is queued again for the same OLT. A family's list never re-registers (it
 * follows at once). OMCID-FIX(olt mode rereg).
 *
 * THE OLT'S IDENTITY AS THE ENGINE KNOWS IT (W1334 part M23; omcid_olt_named) — the OLT-G attributes 1-3 the OLT wrote this
 * MIB session: the vendor id the VLAN and multicast handlers branch on (omci_olt_vendor_is), the OLT type (omcid_me_equip.c),
 * the kept record and its re-registration (above), omcid.json `olt` and the `olt.identity` event read it, and nothing else.
 * The engine's knowledge of the OLT is the engine's own work: a model decides what the OLT is SHOWN and ANSWERED and never takes
 * that work away (the rule of parts M18, C6, M22). So each attribute is read from ONE place, chosen by the class in force:
 *   the ROW     where the class in force takes the OLT's write of it (omcid_attr_shown: writable — omcid's class, every shipped
 *               OLT-G entry): the row IS where the write lands, and the module's class learns it there, in its update, once
 *               the Set has stored it (omcid_olt_set) — stock2's order: its update caches the vendor id from the stored image
 *               (0x41f6f0). A Set the class refused or failed is then not learned (the row does not hold it), and no request
 *               is read for it, so nothing is learned twice;
 *   the NOTE    where the class in force does NOT take the write (a model whose OLT-G words attributes 1-3 read-only, the
 *               household's own ONT): the engine reads the OLT's Set as it parses it (omcid_olt_request, once the frame is
 *               answered), whatever the model answers it — result 0 under `unsupported` success, a refusal under `refuse`:
 *               the vendor id names the OLT that sent it whatever the ONT kept; the answer, the stored row, a later Get and
 *               the MIB upload stay the model's. Cleared with the row (the MIB build; another MIB reads the init's blank).
 * THE OLT'S REQUEST is a Set of OLT-G the engine's OWN class would take: its mask names only attributes omcid's class has,
 * supports and writes, valid at the session's OMCC version, and its content carries every one of them. A Set that class
 * would refuse (an attribute it lacks, a short content — stock2's own 9 or 1) is no request the engine parses: it teaches
 * nothing under any model or none, as stock2 learns nothing from it. What the engine took of each request is what the
 * facts note (omcid_olt_g_frame).
 * NOT COVERED (no shipped layer: W1334_parts/M23.md census): a model that answers an OLT-G Set BEFORE its class (a refusal or
 * fixed-answer row, the unknown-class word, the absent-action slot) over an entry that takes the write — the row then never
 * holds the Set and no note is kept for it, so the engine does not learn that OLT. */
#ifndef OMCID_OLT_H
#define OMCID_OLT_H

#include "base/base.h"

struct mib;
struct omci_msg;
struct omcid_persona;
struct omcid_mode;
struct omcid_olt_cond;
struct omcid_rb_ops;

/* the kept record: one line — the vendor id (4 bytes) and the version (14 bytes) as 8 + 28 lower-case hex digits, a space, the
 * event that made it (olt_g | set N | create N), a newline; 0644, replaced atomically, only when it changes (the daemon:
 * omcid_main.c). Kept across sysupgrade with /etc/omci-ng */
#define OMCID_OLT_KEPT_PATH "/etc/omci-ng/olt_kept"
#define OMCID_OLT_KEPT_MAX  52u                /* the longest line, its newline included ("… create 65535\n") */

/* an OLT's identity as the OLT-G carries it */
struct omcid_olt_id {
	u8   vendor[4];                        /* OLT-G attribute 1 */
	u8   version[14];                      /* OLT-G attribute 3 */
	bool known;                            /* the kept record: an identification is held (its vendor may be four spaces: none
						* named) · the row / the identity: the OLT named a vendor id (neither the OLT-G init's four
						* spaces nor all zero) */
};

/* the daemon's side (omcid_main.c; NULL members = not kept: the tests' default) */
struct omcid_olt_hooks {
	void *user;
	long (*load)(void *user, char *buf, u32 cap);             /* the record's text (<0 = none) */
	int  (*store)(void *user, const char *line, u32 len);      /* replace the record (0 or <0: the memory keeps it either way) */
	void (*reregister)(void *user, const char *line);         /*@ queue the module's own re-registration (once); line = what
								   * the log says (D12: never an OLT value, W1332 S3) */
	u64  (*now_ms)(void *user);                               /* monotonic ms (persona.mode.changed_s) */
};
void omcid_olt_hooks_set(const struct omcid_olt_hooks *h);

/* the kept record (loaded at the first need: a MIB build with a persona stating modes) */
const struct omcid_olt_id *omcid_olt_kept(void);
/* the event that made it: 0 = the OLT-G rule (or none held), else the rule's action (OMCI_ACT_SET / OMCI_ACT_CREATE) with *cls */
u8 omcid_olt_kept_by(u16 *cls);
/*@ THIS SESSION'S OLT-G ROW: ME 131 instance 0, attributes 1 / 3 of mib (NULL = the live MIB of the last build; none = blank:
 * four / fourteen spaces, the OLT-G init's own bytes) — what the OLT is shown; a class entry's release condition reads it (the
 * OEM's own reading: CIG's libmib reads its OLT-G row), the engine's knowledge of the OLT does not (omcid_olt_named) */
void omcid_olt_row(const struct mib *mib, struct omcid_olt_id *out);
/* THE OLT'S IDENTITY AS THE ENGINE KNOWS IT (above): attributes 1 / 3 into out (known: a vendor id named), attribute 2 into
 * equip (20 bytes; NULL = not wanted); mib NULL = the live MIB of the last build; blank (the init's spaces) until learned */
void omcid_olt_named(const struct mib *mib, struct omcid_olt_id *out, u8 *equip);
/* a class entry's release condition on an OLT-G row; a mode's condition on an OLT identity */
bool omcid_olt_cond_holds(const struct omcid_olt_cond *c, const struct omcid_olt_id *id);
bool omcid_olt_mode_holds(const struct omcid_mode *m, const struct omcid_olt_id *id);
/* p's MODE IN FORCE: the index of its mode in p->modes (above: a model's fixed at each MIB build, a family's at once); -1 = p
 * states no modes */
int omcid_mode_of(const struct omcid_persona *p);
/* the mode p's modes give an identity (the same rule; -1 = p states none) */
int omcid_mode_for(const struct omcid_persona *p, const struct omcid_olt_id *id);
/*@ the kept record AS THE LAST MIB BUILD TOOK IT — what a model's modes are decided on (not known: none held, or no persona in
 * force states modes). W1462 part A1: the G-010G-R daemon's ALU release is decided on the same record (omcid_alu.h) */
const struct omcid_olt_id *omcid_olt_built(void);

/* THE MIB BUILD (omcid_mib.c: mib_register_classes and mib_reset_ex's rebuild, before any class or template is chosen): m is
 * the live MIB; with a persona stating modes in force the kept record is read (once) and taken as the build's — a model's modes
 * are fixed by it until the next build */
void omcid_olt_build(struct mib *m);
/* the live MIB goes (a re-registration's teardown, the tests between two MIBs): the row reads blank until the next build */
void omcid_olt_unbind(void);
/* THE OLT-G RULE where the module's class stored the write (omcid_me_equip.c olt_g_update, after the Set — or the CLI's write —
 * stored its attributes in m's ME 131): the identity as omcid_olt_named then reads it; an OLT-origin write (m->origin) alone
 * identifies — the CLI's (rmr, meads) never */
void omcid_olt_set(const struct mib *m);
/* THE REQUEST (omcid_core.c, after the frame is answered): a Set of OLT-G (any frame's: the OLT's, or a replay's) the engine's
 * own class would take notes the attributes the class in force does not take (THE OLT'S IDENTITY above) and, where that changed
 * the identity, runs what follows (the OLT type; the OLT-G rule for an OLT-origin one) — whatever was answered; then, for an
 * OLT-origin request, the identification: its MIB reset opens one, else the walk's `identify` list is read. A response, a DB
 * frame or the CLI's frame is no request of the OLT */
void omcid_olt_request(const struct mib *mib, const struct omci_msg *m);
/* what the engine took of the frame omcid_olt_request last read (omcid_ubusapi.c omcid_api_frame_done, the same frame; read
 * once): true = a Set of OLT-G the engine's own class would take; *held = its attributes 1-3 the identity now holds as the Set
 * wrote them (the note's, or the row's where the class stored them or held them already) — 0x8000 vendor id, 0x4000 equipment
 * id, 0x2000 version */
bool omcid_olt_g_frame(u16 *held);
/* the layer whose `modes` (and `identify`) are in force for profile p: its base's when it states modes, else its family's,
 * else NULL — persona.mode's and the identification's one walk */
struct omcid_profile;
const struct omcid_persona *omcid_olt_walk(const struct omcid_profile *p);

/*@ the status document's persona.mode (STATUS_SCHEMA §24.1) for profile p: the walk's list, else null — kept_olt is the record
 * that list's mode was decided on (a model's: the last MIB build's; a family's: the record now), null until an identification
 * is held: its vendor (diagnostic: a maker code, D12), version (personal) and `by`, the event that made it (olt_g | set N |
 * create N, diagnostic: what identified the OLT — its own OLT-G, or a request an `identify` rule reads; W1334 part I2) */
void omcid_olt_mode_render(const struct omcid_rb_ops *rb, const char *key, const struct omcid_profile *p);

/*@ omcid.json `olt` (STATUS_SCHEMA §24, N1.1): the OLT-G the PROVIDER's OLT Set since this omcid started — moved here from
 * omcid_ubusapi.c (W1344: no file but this one holds the OLT's identity). note = one OLT-origin Set of ME 131 the engine took
 * (omcid_olt_g_frame): the attributes in held, as the identity holds them — what the engine LEARNED, never the module's own row
 * (W1334 part M23: a Set answered 0 that nothing kept said "known" with the row's four spaces) */
void omcid_olt_facts_note(const struct mib *mib, u16 held, u64 now_ms);
void omcid_olt_facts_render(const struct omcid_rb_ops *rb);
bool omcid_olt_facts_known(void);   /* the provider's OLT named its vendor id since the start */

/* what the mechanism did since the start (the tests: a profile without modes runs none of it) */
struct omcid_olt_stats {
	u32 loads;                             /* reads of the kept record */
	u32 stores;                            /* records stored (changes) */
	u32 decisions;                         /* MIB builds that fixed a mode */
	u32 reregs;                            /* re-registrations queued */
	u32 opened;                            /* identifications opened (OLT MIB resets) */
	u32 rule_fires;                        /* identifications made by an `identify` rule */
	u32 olt_g_after;                       /* OLT-G Sets naming another OLT than the record after an identification since the
						* last MIB reset: each that changed the record, or — under a list that reads OLT-G only
						* while unidentified — the first a session that was not read; each one logged */
};
const struct omcid_olt_stats *omcid_olt_stats(void);
/* the tests: forget the record, the build's copy, the identification, the counters and the facts (as a new process) */
void omcid_olt_reset(void);

#endif
