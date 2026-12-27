/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_profile.h — THE PROFILE IN FORCE: what the OLT sees of the module, resolved (TASKS #734; the build spec
 * port_scoping/a4_specs/W1189_identity_build_spec.md §1.4 the rules R0-R7, §1.5 the document, §1.7 the export, §1.8 this
 * interface). PURE tier.
 *
 * VOCABULARY (one word each; W1334 §5.5, W1372): a DEVICE is a stock ONT model (the library's devices[]: an entry and the
 * MODEL it names); a FAMILY an OMCI software family (its families[]); THE LAYERS under the owner, top down: THE MODEL (the
 * device in force, the `base`) and THE FAMILY (the model's own, else the one the unit's serial names), then the module; a
 * CHANGE an owner's value over them; THE PROFILE IN FORCE = the owner's layer over the layers, resolved by ONE walk — a thing is given by the first layer, top down,
 * whose statement of it is in force. The status member stays `persona`; PROFILE_FIELDS (../common/profile_fields.h) lists
 * every field.
 *
 * THE RULES (W1189 §1.4; each is one place in omcid_config.c / omcid_profile.c, named there by its number):
 *   R0  the resolved profile is PART OF struct omcid_cfg (fixed size, copied with it): the owner's rows never enter the library
 *       or its cache key.
 *   R1  the base: gpon.onu.persona = a device's name -> that device; generic -> none; empty / auto -> the device whose match
 *       list names the configured vendor id and equipment id, among the AUTOMATIC devices (evidence model | maker); else none.
 *       A name the library lacks is refused and named; the automatic choice runs. W1334 §5.6 (step 6, part O2): a custom
 *       profile's name (u_NAME) -> the section of /etc/config/gpon of that name: ITS `base` chooses as the option would
 *       (auto, generic, a device; never another profile) and its `list cell` is the PROFILE layer below; a name no section has
 *       (or a section that is no `profile`) is refused and named, and the automatic choice runs — so does a base the
 *       section's validator refuses (the profile's cells stay in force).
 *   R2  the family (W1334 §5.5, W1372: a RUN-TIME layer, never chosen by name): the model's `family` -> the family whose
 *       maker_codes hold the serial's maker code -> none.
 *   R3  THE CELL LOOP (omcid_config.c cell_loop, W1334 §5.5, §5.6): every value row of PROFILE_FIELDS, by the FIVE LAYERS —
 *       THE UNIT (a common row: its option, gpon.onu.*, THE validator taking it — C2: no value is "not set") -> THE PROFILE (a
 *       row that is not common: the item of its coordinate in the `list cell` of the custom profile in force) -> the model's
 *       cell -> the family's cell -> the module. The unit and the profile state disjoint rows (C1: a profile holds no common
 *       cell — its validator refuses one), so the order of the two is fixed by the rule, not by a test. While an identity
 *       option is empty the model's cell is presented. A refused owner's value is named and the next layer applies. Card identity (cp_hw_ver_sync) mode 1 = every circuit pack's version is the ONU-G version in force (the
 *       owner's text, else the base's sample) unless that text is "CC4.A". A software version applies whenever its decoded
 *       first byte is not 0; image 1 takes image 0's unless it has its own (in each layer).
 *   R4  the shape is ONE group with one source: (a) the owner names gpon.onu.mib_file -> that /etc/mibs template (his uni_type
 *       and veip_layout are not read under it: the text wins); (b) else the base's own template (`mib`) — or (c') the module
 *       template it names (`module_mib`) — while the owner's uni_type is that shape's port type (omcid_prof_shape_uni; C3: kept,
 *       `same`) or he sets none; (c) else the module's automatic one for uni_type (+ veip_layout) — the owner's, else the base's.
 *       W1334 §5.6 R4 (part O4a): the owner's uni_type, pon_slot and ip_hosts win under ANY base — his pon_slot / ip_hosts
 *       transform every text in force, the base's own included; the base's own (a model document's) every text but the owner's
 *       named one. A named template replaces the SHAPE only: the base stays in force. The shape-bound facts (sink_classes,
 *       router_point) apply only under (b) — `shape_device`; every other fact of the base under any source; a template
 *       device's own classes register whenever the device is in force.
 *   R5  the answer facts: THE WALK (W1334 §5.5 (B); its units are ONE table, omcid_profile.c UNIT) — a thing is given by
 *       the first layer, top down, whose statement of it is in force, the thing's UNIT being its own: the policy (its slots
 *       and behaviours) and the extended lengths whole,
 *       from the first layer that states them in force (a slot that layer leaves unstated is the module's default, never the
 *       next layer's); then EACH ITEM of the custom profile's `list policy` replaces ONE slot or ONE behaviour and the layer
 *       gives the rest (W1334 §5.5 (B), §5.6: NAME=WORD of a PROFILE_POLICY row); the class set whole (a layer's success
 *       classes only beside its own known set); a refusal row, a fixed answer and a class fact by their key, merged over the
 *       layers. `unsupported` and the Dying Gasp rule by R3 — the custom profile's item, else the model's, else the module's —
 *       never a family's (a family's `answers` is shown); the card identity and the IOP mask are the cell loop's settings, the
 *       profile's item over the model's member. The custom profile's `list class` rows sit in front of the class set, its
 *       `list attr` rows in front of omcid_persona_class_fact (W1334 part O6d, W1431 §2: each row states its attribute WHOLE,
 *       laid by the class parser's own setters on the layers' fact — omcid_prof_attr_lay; `absent` = absent and nothing else
 *       of it, refused over a default with a non-zero byte (part O6h), `present` = in the set, `r` / `rw` = in the set and the
 *       access word R / RW: a restatement's item, else the writability, refused where omcid's class does not let the OLT read
 *       the attribute), its `list answer` rows, then the layers' fixed_answers,
 *       answer at the dispatcher's first step. (C) AN OWN RULE (the
 *       RESOLVED unsupported is refuse / success): the family gives no policy, lengths, fixed answers or class facts; no
 *       refusal row is read; a class set only where the policy in force answers a class outside it by a word of its own
 *       (omcid_policy_reads_set: unknown_class 4 or 0, or a Create's own word — W1334 C5).
 *   R6  (A) IN FORCE: a statement (a fact, a row) carries its own evidence; it is in force unless SET ASIDE (the custom
 *       profile's switch -LAYER.KIND), HELD — its evidence provisional, its layer an AUTOMATIC model or a family (only a model
 *       the identity never chooses consents to its own statements, W1440 S1: who chose it never changes what it presents), and no +LAYER.KIND switch — or NOT IN THE PROFILE: an
 *       installed model's rows of an evidence class its `rows_in_force` does not name (the profile it was exported from did
 *       not hold them in force); no switch applies them — removing the member, or picking the shipped device by name, does.
 *       LAYER model | family; a switch's
 *       KIND is a fact kind (PROFILE_FACTS — the parsed row IS the kind), or a CELL'S ROW (`omcc`: 257.2), which the cell loop
 *       judges by the same rule (omcid_prof_cell_in).
 *   R7  credentials, delivery and hardware never resolve from a profile.
 *
 * WHERE A FACT COMES FROM. Every statement of a layer document — a whole fact, a row — carries its own evidence (no held
 * twin, W1334 §5.5). The resolver decides ONCE, per fact kind (OMCID_PF_*) and SLOT (a layer and an evidence class), whether
 * it is IN FORCE (struct omcid_profile.on) and, where it is stated and not in force, why (.why: the document's facts[].why);
 * every accessor walks layer[] top down with the same test. Every answer rule reads the profile through the
 * accessors of omcid_persona.h (omcid_persona_known, _slot, _quirk, _class_fact, …), which read the RUNNING profile
 * (omcid_profile_set); the keys, the document and the export read the same rules over any profile (omcid_prof_*).
 */
#ifndef OMCID_PROFILE_H
#define OMCID_PROFILE_H
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_library.h"         /* OMCID_LIB_WHY_MAX: table_why */
#include "sysglue/omcid_rb.h"
#include "str/str.h"
#include "../common/omng_prof_rows.h"
#include "../common/profile_fields.h"

struct omcid_cfg;
struct omcid_cfg_io;

#define OMCID_PROFILE_DOC_V  2u     /* persona.v */
#define OMCID_PROFILE_KEY_HEX 16u   /* persona.key / model_key / base.key: the first 16 hex digits of a SHA-256 */

/*@ who gives a value: THE FIVE LAYERS, top down (W1334 §5.6 "In force"). UNIT = the unit's own options (gpon.onu.*: the six
 * common cells, the shape's options); PROFILE = the custom profile in force (its `list cell`; its `list policy`: the answer and
 * Dying Gasp rules, the card identity, the IOP mask — part O3). persona.cells[] says which (`unit` | `profile`) */
enum { OMCID_BY_UNIT = 0, OMCID_BY_PROFILE, OMCID_BY_MODEL, OMCID_BY_FAMILY, OMCID_BY_MODULE,
       OMCID_BY_LINE };   /*@ W1462 AO2: the row omcc only — THE VERSION LEARNED ON THIS LINE (gpon.onu.omcc_learned, the module's
			   * own home): under the owner's two layers, over the model and the family (omcid_config.c cell loop);
			   * persona.cells[] says `line`. Last in the enum: every other value keeps its number */
#define OMCID_BY_OWNERS(from) ((from) <= OMCID_BY_PROFILE)   /* one of the owner's two layers */
/* who chose the base (persona.base.by) and what gives the family layer (persona.family.by: the model's own, the serial's) */
enum { OMCID_BASE_NONE = 0, OMCID_BASE_IDENTITY, OMCID_BASE_OWNER };
enum { OMCID_FAM_NONE = 0, OMCID_FAM_MODEL, OMCID_FAM_SERIAL };
/*@ W1462 FV2: what named the presented version the build rule read (persona.base.build.why) */
enum { OMCID_BUILD_WHY_NONE = 0, OMCID_BUILD_WHY_OWNER, OMCID_BUILD_WHY_OLT, OMCID_BUILD_WHY_DEFAULT };
/*@ THE CELL LOOP's rows (W1334 §5.5; omcid_config.c cell_loop): the VALUE rows of PROFILE_FIELDS, in its order (persona.json's
 * cells[] rows of those with a coordinate, the settings' policy rows, the padding persona.base.ident_pad). A row's index: omcid_prof_row(id). THE ONE WALK KEEPS BOTH HALVES OF EVERY ROW (W1334 §5.8
 * W1419 P2): what is IN FORCE (`from`, `cell` — what the module presents, decided as the walk decides it), the OWNER's
 * statement (`own`), what THE LAYERS UNDER THE OWNER give (`under`, `under_from`: what would apply were his value removed, his
 * switches counted) and THE comparison of the two (`same`), made once, by the loop. A setting row (no coordinate: the padding,
 * the card identity, the IOP mask) has no cell: a layer states it by a member of its document */
#define OMCID_PROF_ROWS 24u
#define OMCID_PROF_TEXT_MAX (4u * 20u + 1u)   /* an identity text in its option's grammar (omng_ident_render of 20 bytes) */
#define OMCID_PROF_CELL_MAX 25u                /* the widest cell a profile states: an image's product code, 7.I.5 */
/* the owner's statement of a row: where it is stored, whether THE validator took it, its bytes. Its TEXT stays where it is
 * stored (a configuration is copied whole, R0: no pointer into it): store unit — the gpon.onu option of row `src` (the row's
 * own; image 1 without one of its own: image 0's, R3); store profile — item `src` of the custom profile's `list cell` (a
 * setting: of its `list policy`) */
struct omcid_prof_own {
	u8   store;                        /* OMCID_BY_UNIT | OMCID_BY_PROFILE; OMCID_BY_MODULE = the owner states nothing */
	bool taken;                        /* false: refused — named (owner.changes[]), the next layer applies */
	u8   src;
	u8   len;                          /* taken: its bytes in the row's form, as a model's cell holds them (0: none — a setting,
					    * whose value is its `list policy` item's: omcid_prof_policy_states; an -o with no text) */
	u8   bytes[OMCID_PROF_CELL_MAX];
};
struct omcid_prof_cell {
	const struct omcid_cell *cell;     /* IN FORCE: the layer's VALUE cell (NULL: the owner's value, the module's own, a setting) */
	const struct omcid_cell *under;    /*@ UNDER THE OWNER: the first layer's statement of the row IN FORCE (§5.5 (A), his switches
					    * counted) — a VALUE cell, else the first per-unit / not-known one (its state and words); NULL
					    * = none (a setting: under_from says whether the model states its member) */
	u8   from;                         /* IN FORCE: OMCID_BY_* */
	u8   under_from;                   /* OMCID_BY_MODEL | _FAMILY: the layer of `under` (a setting's: the model's member) | _MODULE */
	u8   same;                         /* gpon_keys.h GK_CMP_*: the owner's value (taken) against `under`'s — NONE: none taken. A
					    * setting's is its `list policy` item's, judged once by the resolver (prof_core) */
	struct omcid_prof_own own;
};
/*@ THE SHAPE's rows (R4; W1334 §5.6 "persona.cells[]": five shape rows; part O5a (3b)): PROFILE_FIELDS' kind `shape` rows, in
 * its order — a row's index: omcid_prof_shape_row(id). The shape step (omcid_config.c cfg_resolve, Phases 1 and 7b) decides
 * them, and THE LOOP'S RULE HOLDS THERE (W1419 P2): the step keeps both halves of every row beside what is in force (each row's
 * `from`, shape_device and the values it sets in the configuration) — the OWNER's statement (`own`: store unit, the row's own
 * option — the template's text stays in the configuration —, `taken` as the step reads it, the value it reads as bytes), what THE BASE
 * GIVES UNDER HIM (`under`: the
 * value the step would apply were his option removed, his other shape options counted; NULL = nothing to say — the template's
 * own value, or a base whose own text states no port type; `under_from` model | module) and THE comparison of the two (`same`:
 * gk_compare by the option's form; the template's value is its SOURCE — a text he names is never the base's, auto.ini is:
 * omcid_config.c shape_template), made once, there. Under a text he names, the base's slot and IP hosts do not apply, so their
 * `under` is the module's (the template's own). A shape row has no cell coordinate, so the loop's `cell` has no twin;
 * `under` is a text of the model document or one of the module's words, never a pointer into the configuration (R0) */
enum { OMCID_SH_TEMPLATE = 0, OMCID_SH_UNI_TYPE, OMCID_SH_VEIP_LAYOUT, OMCID_SH_PON_SLOT, OMCID_SH_IP_HOSTS, OMCID_SH__N };
struct omcid_prof_shape {
	const char *under;                 /* UNDER THE OWNER: the value the base (else the module) gives; NULL = none to say */
	u8   from;                         /* IN FORCE: OMCID_BY_UNIT (his option, the text he names) | _MODEL | _MODULE */
	u8   under_from;                   /* OMCID_BY_MODEL | _MODULE: who gives `under` */
	u8   same;                         /* gpon_keys.h GK_CMP_*: his option as the step reads it against `under` — NONE: none
					    * taken */
	struct omcid_prof_own own;         /* store OMCID_BY_UNIT (his option is set) | _MODULE (none); src = the shape row; bytes = the
					    * value the step reads (its word — VEIP reads veip — or its number as written); the template's
					    * none (its text stays in the configuration; taken = THE validator takes it) */
};
/* a change's state (owner.changes[].state) */
enum { OMCID_CS_APPLIED = 0, OMCID_CS_SAME, OMCID_CS_REFUSED, OMCID_CS_UNUSED };
/* THE LAYERS under the owner: the model, then the family — WALKED top down. A statement's IN-FORCE state is kept
 * per SLOT: a layer and an evidence class (confirmed: model | maker; provisional) — slot = layer * 2 + provisional */ /*@ W1334 §5.5 */
#define OMCID_LAYERS_MAX 2u
#define OMCID_SLOTS      (2u * OMCID_LAYERS_MAX)
struct omcid_layer {
	const struct omcid_persona *doc;
	bool consent;                              /* a model only a name chooses (not automatic): its provisional statements apply */
};
/* why a stated fact is not in force (persona.facts[].why: omcid_profile_why_text) — OMCID_PW_OWN_FACT: an upper layer states
 * its own; OMCID_PW_EXPORTED: an installed model's rows of an evidence class its `rows_in_force` does not name */
enum { OMCID_PW_NONE = 0, OMCID_PW_PROVISIONAL, OMCID_PW_ASIDE, OMCID_PW_OWN_RULE, OMCID_PW_OWN_FACT,
       OMCID_PW_NO_SET, OMCID_PW_OWNER_RULE, OMCID_PW_LEAVES, OMCID_PW_EXPORTED, OMCID_PW__N };
/* why the base choice is refused (struct omcid_profile.base_why): the option names no device of the library · no section of
 * that custom profile's name (or one that is no `profile`) · the custom profile's `base` is refused */
enum { OMCID_BB_NONE = 0, OMCID_BB_NAME, OMCID_BB_SECTION, OMCID_BB_PROFILE_BASE };
/* why a row of the owner's is not applied (struct omcid_prof_rows.why: omcid_profile_row_why) */
/*@ W1334 part O6d (W1431 §2.3): three refusals of an attribute row — UNREADABLE: `r` / `rw` over an attribute omcid's class does
 * not let the OLT read, on a class fact without access words (its `access` item gives the writability alone: it cannot say the
 * attribute readable) · PER_OLT: the layers state the class per OLT (more than one entry, or one under a mode / when): a row
 * laid over one of them would hold in every mode · MODEL_CLASS: the model states the class itself (a class of its own, a derived
 * class, a known-false entry): no fact of omcid's class to lay the row on. (Part O6i: `absent` is never refused for a default —
 * the row hides the attribute and keeps it, omcid_prof_attr_lay). W1334 part O10: CLASS_HIDDEN — an attribute row over a class
 * the custom profile's own class row states absent (applied or `same`), under a policy that answers the OLT's Get and Set of such
 * a class 4 (unknown_class 4: nothing carried out) and whose model's rows do not name it (no upload of it): the row changes
 * nothing the OLT sees (omcid_profile.c class_hides) */
enum { OMCID_RW_NONE = 0, OMCID_RW_GRAMMAR, OMCID_RW_TOO_MANY, OMCID_RW_TWICE, OMCID_RW_NO_CLASS, OMCID_RW_NO_ATTR,
       OMCID_RW_ALREADY, OMCID_RW_NOT_STATED, OMCID_RW_NOT_HELD, OMCID_RW_LATER, OMCID_RW_NO_EFFECT, OMCID_RW_UNREADABLE,
       OMCID_RW_PER_OLT, OMCID_RW_MODEL_CLASS, OMCID_RW_CLASS_HIDDEN, OMCID_RW__N };

/* one row option of the owner's as judged: item i of the option's list (in its order) has state[i] (OMCID_CS_*) and why[i]
 * (OMCID_RW_*); n = the items judged (at most OMNG_PROW_MAX; more = the rest is refused together: over) */
struct omcid_prof_rows {
	u8   n;
	bool over;
	u8   state[OMNG_PROW_MAX], why[OMNG_PROW_MAX];
};

/* THE RESOLVED PROFILE (R0: inside struct omcid_cfg). Pointers go into the library the configuration was resolved with
 * (struct omcid_cfg.lib: kept alive while a live configuration holds it) */
struct omcid_profile {
	/* R1 / R2 */
	const struct omcid_persona *base;          /* the model: the device in force (NULL = none) */
	const struct omcid_persona *family;        /* the family layer (NULL = none) */
	struct omcid_layer layer[OMCID_LAYERS_MAX];   /* the layers under the owner, top down (the model's, the family's) */
	u8   nlayer;
	const struct omcid_persona *matched;       /* the device the configured identity names (shown whoever chose) */
	const struct omcid_persona_id *matched_id; /* ... and the identity of its match list it matched */
	u8   base_by, family_by;                   /* OMCID_BASE_* / OMCID_FAM_* */
	bool generic;                              /* gpon.onu.persona is generic: no device */
	bool base_bad;                             /* the base choice is refused (named: base_why) — the automatic choice runs */
	u8   base_why;                             /* OMCID_BB_*: why */
	bool profile;                              /* a custom profile is in force (the section gpon.onu.persona names) */ /*@ W1334 §5.6 */
	const char *table_dev;                     /* the device chosen whose OEM table did not load (its label; NULL =
						    * none): no base, said with table_why */ /*@ W1303 */
	char table_why[OMCID_LIB_WHY_MAX];         /*@ (one reason of the loader, whole: W1334 part M17) */
	s8   idmatch;                              /* the base's match list names the configured identity: 1, 0; -1 = no base, or
						    * one that names no identity */
	/*@ W1462 FV2: THE BUILD RULE (omcid_profile.c build_pick) — under a base chosen by the identity whose device has builds: the
	 * version the active image presents (the owner's gpon.onu.omcid_version > the version an OLT's pushed image revealed >
	 * the device's default build), the build whose shape is in force, and why (OMCID_BUILD_WHY_*; 0 = the rule did not run) */
	char build_presented[OMCID_BUILD_MAX + 1u];
	char build_shape[OMCID_BUILD_MAX + 1u];
	u8   build_why;
	bool build_held;                           /* the presented version names a build of the device (else: the default's shape) */
	/* R4 */
	struct omcid_prof_shape shape[OMCID_SH__N];   /* the shape step's rows: both halves and `same` (struct omcid_prof_shape) */
	/*@ R3, THE CELL LOOP (omcid_config.c): each value row's two halves and what is in force (struct omcid_prof_cell), the five
	 * identity texts in force (OMCID_PL_*: the owner's option, else the model's cell in its option's grammar; "" = the module's
	 * own, or the model's ME 7 picture) and the owner's texts that were refused (they do not fit / decode to nothing: the next
	 * layer applies). THE PROFILE LAYER (W1334 §5.6, part O2) is the rows' `own` of store profile — the value each item of the
	 * custom profile's `list cell` states, which the resolver judges (prof_cells) before the loop runs —, and `cells` how each
	 * item was judged (in the list's order: OMCID_CS_APPLIED for one taken, its `same` the loop's; _REFUSED with a why) */
	struct omcid_prof_cell cell[OMCID_PROF_ROWS];
	char text[OMCID_PL__N][OMCID_PROF_TEXT_MAX];
	bool label_bad[OMCID_PL__N];
	struct omcid_prof_rows cells;
	/* R5 */
	u8   unsupported, unsupported_from;        /* OMCID_UNSUP_* / OMCID_BY_* (the row `unsupported`: in_force value, from) */
	bool dying_gasp;
	u8   dying_gasp_by;                        /* OMCID_BY_* (the row `dying_gasp`: in_force from) */
	struct omcid_policy policy;                /* THE POLICY in force: the slots and behaviours, the owner's rows laid over */
	u8   policy_slot;                          /* the slot whose policy the layers give (before the owner's items), OMCID_SLOTS = none */
	u8   omcc_run;                             /* THE RUN — the OMCC version the module runs under this
						    * configuration (omcid_config.c omcid_cfg_omcc_run: Phase 3's -o from the same inputs; a
						    * profile made without a configuration, the version in force): the layout an owner's row
						    * over a class no layer states is judged and laid on (omcid_prof_attr_model); part O6j: the
						    * version the daemon sets (omcid_omcc_set) and the cells view shows as `runs` */ /*@ W1334 part O6i */
	/*@ W1334 §5.8 W1419 P2: WHAT THE LAYERS UNDER THE OWNER GIVE of the policy rows, kept beside what is in force — the rule for
	 * what the module cannot carry out and the Dying Gasp rule with who states each (the model's, else the module's), the slots
	 * and behaviours of the layer policy_slot names (a slot it leaves unstated: the module's), all before the custom profile's
	 * `list policy` items are laid */
	struct {
		struct omcid_policy policy;
		u8   unsupported, unsupported_from;
		bool dying_gasp;
		u8   dying_gasp_by;
	} under;
	u8   on[OMCID_PF__N];                      /* bit SLOT: that layer states the fact under that evidence class, in force */
	u8   why[OMCID_SLOTS][OMCID_PF__N];        /* OMCID_PW_*: a stated fact that is not in force */
	u8   cell_sw[OMCID_LAYERS_MAX][OMCID_PROF_ROWS];   /* the owner's switch naming a cell's row, per layer, as it acts: 0 none
							    * (none, or one that changes nothing), 1 +, 2 - */
	/*@ W1334 §5.8 W1419 P2: THE OWNER'S FACT SWITCHES — his `list fact` item of each layer (OMNG_PL_MODEL, _FAMILY) and fact kind
	 * AS HE WROTE IT (the first; a later one is refused): 0 none, 1 +, 2 -. What it does is on[], why[] and rows[OMNG_PROW_SWITCH] */
	u8   fact_sw[2][OMCID_PF__N];
	/* the owner's rows in force (the parsed ones, in their order) and how each item of the custom profile's five lists was
	 * judged (by enum omng_prow_kind: its `list class`, `attr`, `answer`, `policy`, `fact`) */
	struct omng_prow answer[OMNG_PROW_MAX], attr[OMNG_PROW_MAX], cls[OMNG_PROW_MAX];
	u8   nanswer, nattr, ncls;
	struct omcid_prof_rows rows[OMNG_PROW__N];
	/*@ the custom profile's `list policy` items taken (W1334 §5.6, part O3): bit r = PROFILE_POLICY row r is stated, pol_pick[r]
	 * its word's index, pol_item[r] the item's index in the list (its judgment: rows[OMNG_PROW_POLICY]), pol_num the value of a
	 * row with a form (iop_mask) */
	u32  pol_set;
	u8   pol_pick[PP__N], pol_item[PP__N];
	u32  pol_num;
	/* the keys (computed once, at the resolve). rereg_key / answer_key are the reload plan's (omcid_reload.c): the part of
	 * the profile the OLT must re-read to see that no other comparison of the plan covers (the
	 * answer rule, the answer facts but the fixed answers), and the fixed answers — which apply at once */
	char key[OMCID_PROFILE_KEY_HEX + 1], model_key[OMCID_PROFILE_KEY_HEX + 1], base_key[OMCID_PROFILE_KEY_HEX + 1];
	char rereg_key[OMCID_PROFILE_KEY_HEX + 1], answer_key[OMCID_PROFILE_KEY_HEX + 1];
};

/* the resolver (R1-R6): c's profile from its inputs — called by omcid_cfg_resolve in two steps, since the shape and the
 * identity (omcid_config.c) sit between them:
 *   omcid_profile_resolve   R1, R2, the owner's rows, R5, R6 (the base, the family, unsupported, the Dying Gasp rule, the facts in
 *                           force). It reads c's option texts (the resolve has read them) and c->lib
 *   omcid_profile_finish    once c's shape and identity are resolved: the three keys */
void omcid_profile_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io);
void omcid_profile_finish(struct omcid_cfg *c);
/* R4: the port type of the base d's OWN shape — the `uni_type` it states beside a module template it names; NULL = d has no
 * shape of its own, or states no port type for it */
const char *omcid_prof_shape_uni(const struct omcid_persona *d);
/*@ THE MODEL'S PORT TYPE (W1334 §5.6: its service point) — ONE reader for the shape step's model half (omcid_config.c) and the
 * picker's `service_point` (omcid_profile_library_render): the word d states (pptp | veip; NULL = its own MIB layout states
 * none) and *from = OMCID_BY_MODEL where d states a shape (its own text, the module template it names, or a port type), else
 * OMCID_BY_MODULE (the result NULL: no layer states one, the module's own applies) */
const char *omcid_prof_model_uni(const struct omcid_persona *d, u8 *from);
/*@ (B)'s table: a family may state the fact kind `kind` (OMCID_PF_*) — what a model's `leaves` may name (W1334 §5.6, part O4b) */
bool omcid_prof_family_kind(u8 kind);
/*@ the owner's changes of the answer facts: the custom profile's five lists, as read (by enum omng_prow_kind; NULL / "" = the
 * list is empty) — W1334 §5.6, part O3: the r683 options gpon.onu.persona_* are read no more */
struct omcid_prof_opts {
	const char *rows[OMNG_PROW__N];
};
/* the custom profile's option of each list, by enum omng_prow_kind (its key: gpon.<section>.<option>; the registry's TYPE row
 * gpon.@profile.<option>) */
extern const char *const OMCID_PROF_LIST[OMNG_PROW__N];
/* the custom profile states the setting `name` (a PROFILE_POLICY row's name: card_identity, iop_mask) — true + *v (may be NULL):
 * its word's index, or the value of a row with a form */
bool omcid_prof_policy_states(const struct omcid_profile *p, const char *name, u32 *v);
/* the profile a device d and a family s give (R5 / R6; the resolver's own core, and the tests'): by_name = d was chosen by
 * name (R6: its held facts apply too); own = the owner's changes over them (NULL = none); the shape is d's own when it has a
 * template. The keys are not computed (they cover the configuration's values: omcid_profile_finish) */
void omcid_profile_of(struct omcid_profile *p, const struct omcid_persona *d, const struct omcid_persona *s, bool by_name,
		      const struct omcid_prof_opts *own);
/* the running one — every omcid_persona_* accessor reads it. A copy is kept: p may go (NULL = none: the module's own
 * answers). A change of the base (by name) clears the record of what was answered without being carried out */
void omcid_profile_set(const struct omcid_profile *p);
const struct omcid_profile *omcid_profile_get(void);

/* ---- the rules over ANY profile (the accessors of omcid_persona.h read the running one through these) ---- */
/* THE CELL LOOP's rows: the index of PROFILE_FIELDS' value row `id` (-1 = none), row i's field (NULL past the last), who gives
 * row `id` in p (OMCID_BY_MODULE for a row p has not resolved) */
int omcid_prof_row(const char *id);
const struct profile_field *omcid_prof_row_field(u32 i);
u8 omcid_prof_from(const struct omcid_profile *p, const char *id);
/* the word persona.cells[] says for a layer (OMCID_BY_*): unit · profile · model · family · module · line */
const char *omcid_prof_from_word(u8 from);
/* THE SHAPE's rows: the index of PROFILE_FIELDS' shape row `id` (OMCID_SH_*; -1 = none) and row i's field (NULL past the last) */
int omcid_prof_shape_row(const char *id);
const struct profile_field *omcid_prof_shape_field(u32 i);
/* the document of layer l (NULL past the last), the slot of layer l and evidence ev, and whether a statement of evidence ev of
 * layer l is in force for kind */
static inline const struct omcid_persona *omcid_prof_layer(const struct omcid_profile *p, u32 l)
{
	return p && l < p->nlayer ? p->layer[l].doc : NULL;
}
static inline u32 omcid_prof_slot(u32 l, u8 ev) { return l * 2u + (ev == OMCID_PEV_PROVISIONAL ? 1u : 0u); }
static inline bool omcid_prof_on(const struct omcid_profile *p, u8 kind, u32 slot) { return p && (p->on[kind] >> slot & 1u); }
static inline bool omcid_prof_in(const struct omcid_profile *p, u8 kind, u32 l, u8 ev)
{
	return omcid_prof_on(p, kind, omcid_prof_slot(l, ev));
}
/* (A) for a cell: layer l's statement of value row `row` IN FORCE — its cell of the row's coordinate in any state (a value, per
 * unit, not known: the caller reads ->state) — NULL = it states none, or the owner set it aside (-LAYER.ROW), or it is held
 * (provisional, the layer an automatic model or a family, and no +LAYER.ROW). THE CELL LOOP's one test */
const struct omcid_cell *omcid_prof_cell_in(const struct omcid_profile *p, u32 l, int row);
/* THE CELL IN FORCE of value row `row`, as a layer states it: the model's or the family's cell, or the custom profile's value
 * (built in *tmp, which must outlive the use); NULL = the unit's option gives it (the identity's own readers), or the module */
const struct omcid_cell *omcid_prof_cell_val(const struct omcid_profile *p, int row, struct omcid_cell *tmp);
/* an owner's text of row f (its option's, or a `list cell` item's value) as a model's cell holds it, by the row's form (a number
 * in one byte, two past 255; an identity text / hex in its bytes): true + out / *len (at most OMCID_PROF_CELL_MAX bytes) */
bool omcid_prof_value(const struct profile_field *f, const char *text, u8 *out, u8 *len);
/* the layer whose document is a model (the base) / a family: its index, -1 = none */
int omcid_prof_role(const struct omcid_profile *p, u8 kind);
/* a plain field of the MODEL layer (its sinks, router point, ME 7 picture, test readings, ME types) is in force */
bool omcid_prof_model_on(const struct omcid_profile *p, u8 kind);
bool omcid_prof_own_rule(const struct omcid_profile *p);                               /* the resolved unsupported is refuse / success */
bool omcid_prof_known(const struct omcid_profile *p, u16 cls);
/* a class set in force names cls, explicitly (the owner's rows aside) — what states a persona capability */ /*@ W1303 */
bool omcid_prof_set_names(const struct omcid_profile *p, u16 cls);
/* p's model layer's rows document names class cls — a row of it, or its not_decoded list — whatever the rows'
 * state: what the run-time rule "the model in force gives the class instances" (omcid_persona.c inst_gives_class) needs first */ /*@ W1334 part O10 */
bool omcid_prof_rows_name(const struct omcid_profile *p, u16 cls);
const struct omcid_refusal_row *omcid_prof_refusal(const struct omcid_profile *p, u16 cls, u8 action);
/*@ the fixed answer of this request (the owner's rows first, then each layer's, top down; in each the most specific
 * matching row: the instance's own before the class-wide one, a row naming the request's attribute mask before one naming none
 * — W1208; mask = the request's, 0 = it carries none): true + *result; *row (may be NULL) = the owner's row that answered,
 * NULL = a library fact */
bool omcid_prof_fixed(const struct omcid_profile *p, u16 cls, u8 action, u16 inst, u16 mask, u8 *result,
		      const struct omng_prow **row);
/*@ the library's fact about class cls (the first source in force that has one), else NULL — its FIRST entry whatever the OLT
 * (W1299 F1: the profile's keys and export never depend on the OLT); _now = the entry in force — its persona's mode and the
 * OLT-G row's release (the answer rules: a class with entries per mode / release, W1344 `mode`, W1297 `when`) */
const struct omcid_lib_class *omcid_prof_lib_class(const struct omcid_profile *p, u16 cls);
const struct omcid_lib_class *omcid_prof_lib_class_now(const struct omcid_profile *p, u16 cls);
/* ... with the owner's `list attr` rows of that class laid over it: the library's own entry when no row names the class;
 * else *tmp (the caller's), filled; NULL = no fact and no row */
const struct omcid_lib_class *omcid_prof_class_fact(const struct omcid_profile *p, u16 cls, struct omcid_lib_class *tmp);
/* ONE owner's attribute row laid on a class fact lc, by the class parser's own setters
 * (omcid_library.h omcid_library_attr_*) — THE ONE WAY, the judge's (omcid_profile.c attr_row: on a copy of the layers' fact,
 * `same` iff nothing moved) and the fact's (omcid_prof_class_fact), as an entry of lc's FORM states it (lc->restated, part
 * O6h); mc = omcid's model of its layout (omcid_prof_attr_model: the layout the loader kept, else the one the module registers
 * under p's run — p->omcc_run, part O6i). -> OMCID_RW_NONE, or OMCID_RW_UNREADABLE (the row cannot be laid: nothing of lc moved) */ /*@ W1334 part O6d (W1431 §2.1-2.4) */
u8 omcid_prof_attr_lay(struct omcid_lib_class *lc, const struct omcid_model_class *mc, const struct omng_prow *r);
const struct omcid_model_class *omcid_prof_attr_model(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc);
u8 omcid_prof_attr_layout(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc);   /* (its layout's number) */
const struct omcid_ext_len *omcid_prof_ext_len(const struct omcid_profile *p, u32 *n);   /* the table in force (NULL = G.988's) */
/* the next item of a list's text (its items joined by one space) into item, cut to cap; false past the last */
bool omcid_profile_item_next(const char **s, char *item, u32 cap);
const char *omcid_profile_why_text(u8 why);          /* OMCID_PW_* in the document's words (NULL = in force) */
const char *omcid_profile_row_why(u8 why);           /* OMCID_RW_* in plain words (NULL = none; _GRAMMAR: the parser's own) */
/* the OMCI action of an answer row's action index (OMNG_PACT_*) */
u8 omcid_profile_pact(u8 pact);

/*@ the member `persona`, version 2 — the top member of the status document persona.json (STATUS_SCHEMA.md §24.1; W1408 ruling
 * 8: omcid_config.h omcid_doc_render; there is no shorter form of it). o = the options in force after the parse (omcid.h): what
 * the module itself RUNS — the OMCC version (-o), the IOP mask (-i), the template (-p) — which a command line can set without the
 * configuration knowing */
void omcid_profile_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o);
/* the same with the live MIB — persona.not_delivered lists the device's own classes that MIB holds an ME of or the default
 * policy stored (mib NULL: the store alone) */ /*@ W1297 */
void omcid_profile_render_ex(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
			     const struct mib *mib);
/*@ W1446 FL (TASKS #871): WHEN persona.json's `fidelity.asked_unknown` asks for a write of its own. The member is rendered from the
 * read counters (omcid_asked.c omcid_asked_unknown_render) at EVERY write of the documents; between writes it would go stale, so
 * the daemon's one-second look (omcid_main.c doc_tick) compares this state with the one last written: *set = which of the model's
 * unknown attributes (persona.fidelity.ua, bit i = ua[i]) the OLT has read at all, *sum = their reads (saturating). A CHANGED SET
 * is written at once (it grows to ua's length, at most OMCID_FID_UA_MAX = 40 writes, then again only after the counters are
 * cleared: a MIB reset, itself a write); a count alone is written only with the next write the documents make anyway, or after
 * OMCID_FID_COUNT_WRITE_MS — so an OLT's periodic Gets cost at most one write in that time, never one a second.
 * c = the configuration in force; no model or no entry: 0 and *sum 0 */
#define OMCID_FID_COUNT_WRITE_MS 300000u
u64 omcid_profile_fid_reads(const struct omcid_cfg *c, u32 *sum);
/*@ W1419 P1 (W1334 §5.6 THE STATUS DOCUMENTS (2)): the member `owner` — the top member of the status document owner.json
 * (STATUS_SCHEMA.md §24.3): THE OWNER'S SETTINGS AS READ, {changes[], changes_n}: one row {uci, n, class, value, field, state,
 * why} per option of the owner's that is part of what the OLT sees and is set (but gpon.onu.persona), then per item of every
 * list of the custom profile in force (an item naming no row: field null), and one more per list naming the items past its
 * most. `value` is the text only where THE validator (gk_check under its key) takes it — a refused text is never quoted;
 * changes_n = the rows of state applied. Also a member of a draft's answer (omcid_profile_draft_render) */
void omcid_profile_owner_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o);
/*@ TEST SEAM (W1408, the status documents' size test): every class persona.not_delivered may list counts as held (the MIB at its
 * widest). Never set in the daemon */
void omcid_profile_test_all_held(bool on);
/*@ the export of c's profile (W1189 §1.7; library format 4): {"device": ENTRY, "model": MODEL, "based_on": {…}, "changes": […]}
 * as JSON text into out — `device` + `model` a DEVICE of the library's schema with every owner's change FOLDED in
 * (omcid_library.h: a local profile's loader takes it), its own template inline as model.mib_text, the custom profile's
 * switches of the family folded too (W1334 §5.6, part O6b: +family.K -> the model's own statement, -family.K -> its `leaves`,
 * -family.omcc -> its own cell with the value in force); 0, or -1 and why (plain words: nothing usable was written). A text
 * that is not UTF-8 cannot travel as JSON: refused */
int  omcid_profile_export(const struct omcid_cfg *c, strbuf *out, char *why, size_t cap);
/* ... its four members through the reply builder, into the caller's open table (the ubus method `profile_export`) */
int  omcid_profile_export_rb(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, char *why, size_t cap);
/*@ W1230 (the profile builder's "From this line", W1225 §3.8): THE SUGGESTED ANSWERS — every request of the OLT the module REFUSED
 * or KEPT without effect since its start (omcid_asked.h: the ledger) that profile p does not answer by a fixed answer (an owner's
 * row, or the stock ONT's in force), offered as ONE ready row of the custom profile's `list answer` (CLASS.ACTION[.INSTANCE][/MASK]=RESULT,
 * written and read back by THE row grammar, omng_prof_rows.h). Its RESULT, first that applies:
 *   the evidence of p's layers (the model, the family — every statement, IN FORCE OR NOT): a fixed answer
 *     the library states for the request (its own instance / mask scope kept), else a refusal row with a result of its own;
 *     evidence + source + not_in_force (why that fact is not applied: the document's facts[].why words) name it. A fact IN FORCE
 *     offers nothing: the module answers as the stock ONT already (a refusal it documents: the stock ONT refuses too);
 *   no evidence: a refused request -> 0 (done); a kept one -> the result the module's own path gave before the default policy kept
 *     it (omcid_asked_row.own), none -> not offered. evidence / source / not_in_force are null: nothing in the library says so.
 * The instance is the ledger's when the OLT asked for one instance only, else every instance. Members: suggest[] {row, class,
 * name, action, inst, result, answer, why, n, retried, reset, evidence, source, not_in_force} — the OLT's reaction first (a MIB
 * reset after it, then a repeat, then how often), at most OMCID_SUGGEST_MAX — and suggest_more (the rest). Two rows of one text
 * are offered once. Nothing is written or applied: the owner adds the row (the page's block, an agent's `try uci:…+=ROW`) */
#define OMCID_SUGGEST_MAX 32u
/*@ W1230: the answer of the ubus method `profile_resolve` (the profile builder's "What the OLT will see", W1225 §3.6) into the
 * caller's open table — now = the configuration omcid applied (+ its parsed options), dc = the draft's resolve
 * (omcid_config.h omcid_cfg_resolve_draft) + its options, d = the draft:
 *   ok        true
 *   same      the draft resolves to the profile in force (persona.key equal: the OLT sees no difference)
 *   checks[]  {uci, item, ok, why} per option of d, and of a list option per item (item = the item judged; null for a scalar, an
 *             option d unsets, or a fault of the list as a whole) — THE validator (gpon_keys.c gk_check, gk_check_items): what a
 *             Save & Apply or the journal refuses
 *   plan      {reregister[], live[], refused[{key, why}]} — omcid_reload.h omcid_rl_plan(now, dc): what a Save & Apply of the draft
 *             would do, by effect (re-register for these options, apply those at once, refuse those)
 *   persona   the draft's whole identity document — persona.json's member (omcid_profile_render_ex over dc and mib, the MIB the
 *             OLT has set up: cells[], every value in force)
 *   owner     the draft's owner document — owner.json's member (omcid_profile_owner_render: every change, its state and reason)
 *   suggest[], suggest_more   omcid_profile_suggest_render over dc's profile */
struct omng_draft;
void omcid_profile_draft_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *now, const struct omcid_opts *now_o,
				const struct omcid_cfg *dc, const struct omcid_opts *dc_o, const struct omng_draft *d,
				const struct mib *mib);
void omcid_profile_suggest_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p);
/*@ /var/run/omci-ng/library.json (STATUS_SCHEMA.md §24.2): the library as the picker reads it — every device's entry (its family,
 * grade, service point, the cells its model states, its instances' kind: W1334 §5.6 "The picker's list"), every family's texts
 * (`families`) and the row grammar's words — as the document's members (no envelope), through the reply builder. Its bound:
 * omcid_library.h OMCID_LIB_DOC_MAX */
struct omcid_library;
void omcid_profile_library_render(const struct omcid_rb_ops *rb, const struct omcid_library *lib);

#endif
