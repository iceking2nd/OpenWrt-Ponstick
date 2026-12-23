/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_config.h — OUR omcid configures itself (TASKS #619, DESIGN_NATIVE_CONFIG §5 Step 1, DECISIONS D34, 2026-10-15).
 *
 * Until r653 the vendor init script omcid.sh resolved omcid's configuration (Phases 1-7b) and handed it over as argv and
 * a patched /tmp copy of the MIB template. Since #619 omcid reads it itself, and the MIB is built IN CODE: the template
 * file is data, the patches are a typed transform stage between the loader's line parser and mib_me_create_ex
 * (omcid_mibfile.c). What each input means is omcid.sh's, decision for decision (cited per field below as "Phase N" of
 * the r653 omcid.sh, pinned at src/omcid/mibequiv/omcid.sh.r653); the proof that the MIB is the same is
 * `make test-mib_build_equiv` (src/omcid/mibequiv/).
 *
 * THE TWO STARTS (INFERENCE, our design):
 *   · no -p on the command line (the init script since #619): every setting from UCI (gpon.onu.*, network.lct.*) — W1189
 *     (TASKS #734): the U-Boot variables mib_file and omci_iop_mask are no longer read (omcid.sh let them beat UCI; the
 *     options alone are the owner's home of the template and the mask, OMCID-FIX(uboot overrides gone)) —
 *     any other option given on the command line overrides its key (source "argv");
 *   · -p FILE on the command line: stock2's argv start (omcid.sh up to r653, the exec-diff harness, a tinkerer): FILE is
 *     the complete MIB, loaded as it is, and every setting comes from the command line or its built-in default — nothing
 *     is read from UCI or the env.
 * The UCI start resolves the values into the SAME option words omcid.sh passed (-d -p -o -i [-gN] -l) and runs them
 * through the SAME parser as a real command line (omcid_opts_parse), so a value means exactly what it meant as argv.
 * PURE: every input through struct omcid_cfg_io (the daemon: libuci, fw_printenv, stat; the tests: tables).
 */
#ifndef OMCID_CONFIG_H
#define OMCID_CONFIG_H

#include "base/base.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"
#include "omcid_svc.h"          /* struct omcid_intent */ /*@ TASKS #672 */
#include "../common/gpon_keys.h"   /* GK_MIB_FILE_MAX (mib_uci) */ /*@ W1334 part O5c */
#include "omcid_profile.h"      /* struct omcid_profile, the resolved profile (R0: part of struct omcid_cfg) */ /*@ W1189 */
struct omcid_library;            /* omcid_library.h */ /*@ W1091 */

#define OMCID_CFG_MIBS        "/etc/mibs/"
#define OMCID_CFG_AUTO_PPTP   "data_1g_8q_us1280_ds512.ini"   /* omcid.sh Phase 1: the auto template, uni_type not veip */
#define OMCID_CFG_AUTO_VEIP   "data_1v_8q.ini"                /* omcid.sh Phase 1: uni_type veip */
#define OMCID_CFG_STOCK_VER   "CC4.A"                         /* omcid.sh STOCK_ONT_VER: 7b.3 runs only for another version */
#define OMCID_CFG_LOG_FILE    "/tmp/log/omcid_debug"          /* omcid.sh Phase 7: -l without omci_log_to_console */
#define OMCID_CFG_LOG_CONSOLE "/dev/console"

/* where a value came from (the status document's "source") */
enum omcid_src { OMCID_SRC_DEFAULT = 0, OMCID_SRC_AUTO, OMCID_SRC_UCI, OMCID_SRC_ARGV,
                 OMCID_SRC_PERSONA,     /* the base's (the device in force: its template, its IOP mask) */ /*@ TASKS #687 */
                 OMCID_SRC_LINE };      /*@ W1462 AO2: the OMCC version learned on this line (gpon.onu.omcc_learned) */
/*@ W1462 AO2: what became of the learned OMCC version (struct omcid_cfg.learn): none stored · in force · stored for another model
 * (its `for` is not the model in force) · outranked by the owner (his option, his custom profile's switch on the row) · refused
 * (not a version THE validator takes) */
enum { OMCID_LEARN_NONE = 0, OMCID_LEARN_IN_FORCE, OMCID_LEARN_OTHER_MODEL, OMCID_LEARN_OWNER, OMCID_LEARN_REFUSED };
const char *omcid_learn_state_name(u8 st);

/*@ W855: the log level's ONE range. omcid_dbg_level_set (the pipe's `dls`, main's -d) takes 0..4 (OMCI_DBG_MSG 0 .. OMCI_DBG_OFF
 * 4) and refuses 5 and up; until W855 the configuration reader accepted one digit 0-7 and the reload 0..4, so a stored 5
 * was passed as -d 5 (ignored by the setter) while the status said "level 5", and 42 / "abc" fell back to 3 without a word.
 * Every reader of gpon.onu.omci_log_level (the start, the reload, the status, the messages) goes through
 * omcid_log_level_parse — THE validator's verdict on the option (gpon_keys.c gk_check, W1334 part O5c: one judge; "04" is 4, as
 * the page and config_onu key_check take it); anything else is not a level: the default (3) is used, and the start's log, the
 * reload's answer and the status (`log.level_rejected`: the validator's words, never the text) say it. LuCI offers 0-4
 * (config_onu.js). */
#define OMCID_LOG_LEVEL_MAX     4
#define OMCID_LOG_LEVEL_DEFAULT 3
/* a level THE validator takes (a decimal number 0..OMCID_LOG_LEVEL_MAX), blanks around it ignored (omcid.sh's `echo $v`): the
 * level, else -1 */
int omcid_log_level_parse(const char *s);
const char *omcid_src_name(u8 src);

/* the command-line keys omcid_opts_parse saw (struct omcid_opts.given) */
#define OMCID_OPT_P  0x01u
#define OMCID_OPT_O  0x02u
#define OMCID_OPT_I  0x04u
#define OMCID_OPT_G  0x08u
#define OMCID_OPT_D  0x10u
#define OMCID_OPT_L  0x20u

/*@ ---------------------------------------------------------------------------- the identity (TASKS #621 Step 3)
 * ONE MECHANISM (DESIGN_NATIVE_CONFIG §3.3; DECISIONS D14 / D17 as amended by Step 3): every identity attribute the OLT reads
 * is set by omcid from /etc/config/gpon — resolved here once per configuration, applied by omcid itself. No answer rule, no
 * EEPROM round trip, no template sed. Until r657 the same bytes came from four places: config_onu's EEPROM write read back
 * by the ONU-G / ONU2-G / ME 6 inits, omcid.sh's (then the transform stage's) template edits, the shipped answer rules of
 * 00-answers.rules (onu-g-version-image, software-version-image*, onu-g-tm-option-*, the *-space twins, me6-identity*) and
 * the library's built-in floor. THE RULE: an existing configuration puts the SAME bytes on the wire as r657 did (the r617
 * lesson) — each field says which r657 mechanism it reproduces; `make test-ident-matrix` (src/omcid/identequiv/) proves it
 * against r657's own code. An option ABSENT keeps stock2's source.
 *   vendor_id     ONU-G 256/1 and every ME 6 attr 5 (stock2's circuit-pack init reads the same EEPROM field). r657:
 *                 config_onu wrote the TRIMMED text, decoded (omng_ident.h), into EEPROM A2[532] when it fits and has no
 *                 byte after a 0x00 (id_desired) — r657 never for an old-format file, which since #658 D2 (W908) is
 *                 applied as it is; the inits read the field, a first byte 0 -> "SPGA". Here: a text THE validator takes
 *                 (it fits, its 0x00 trailing, never zero bytes only — C2) -> its bytes; otherwise the EEPROM, as stock2
 *                 (absent, refused — named —, or blanks alone, which trim to no value: W1334 part O5c — r657's config_onu
 *                 wrote SPGA / SPGMAC for those, against the option's own meaning "empty = the module's own").
 *   equipment_id  ONU2-G 257/1: the same with "SPGMAC" and 20 bytes; then the rule equipment-id-space: ident_pad 'space'
 *                 and the RAW text decoding to a first byte != 0 -> its bytes, trailing 0x00 dropped, filled with ' '.
 *   ont_version   ONU-G 256/2: the RAW text set -> decoded, 0x00-padded / cut to 14 (7b.1; the rule onu-g-version-image
 *                 wrote the same bytes); ident_pad 'space' and a first byte != 0 -> space-padded (onu-g-version-image-space).
 *   tm_option     ONU-G 256/4 as PRESENTED to the OLT (Get, MIB upload, the command pipe): exactly '0' / '1' / '2' -> that
 *                 value (onu-g-tm-option-N). The MIB keeps the template's value: omcid's own QoS handling reads it
 *                 (omcid_traffic_management_opt) and the rules never changed that — neither does this.
 *   card identity   W1446 IDR: THE CARD-IDENTITY DERIVATION — per kind of gpon.onu.unit_cell (5.4, 5.5, 6.3, 6.4, 6.5, 6.9) the
 *                 source the original takes it from (gpon_keys.h gk_card_src): the custom profile's item card_identity (a preset:
 *                 0 none, 1 = 6.4 <- ont_version, all = that + 6.5 <- vendor_id + 6.9 <- equipment_id), else the model's
 *                 cp_hw_ver_sync (a preset word or a map), else nothing (the module's own: 6.3 the GTC serial, 6.5 ONU-G's vendor
 *                 id). Laid by card_resolve on every card the build makes (the transform stage, circuit_pack_init, a shown card's
 *                 image; 6.3 at its read); the unit's own gpon.onu.unit_cell value goes over it at the OMCI boundary. Until IDR this
 *                 was r657's two rules (7b.3: attr 4 := the ONT version unless "CC4.A"; me6-identity: attrs 4 / 5 / 9 when all
 *                 three texts were set) — now the presets 1 and all, each kind laid where its text is in force, by THE LAYING
 *                 (the label's bytes as its own coordinate presents them).
 *   omcid_version / omcid_version2   ME 7 attr 1 as PRESENTED (software-version-image*): the RAW text decoding to a first
 *                 byte != 0 -> instance 0 = omcid_version, instance 1 = omcid_version2 when set, else omcid_version
 *                 (space-padded with ident_pad 'space'); an instance whose version is an OLT-pushed one (TASKS #622: a
 *                 stored download, the pretence) keeps it (the rules' olt_image hold). Otherwise the env's imageN_version,
 *                 as stock2. (Until r680 the texts applied only while a separate on / off option was '1'; W1189 §1.4
 *                 R3: a typed version applies — the upgrade removes that option, and a text stored while it was off,
 *                 since it was never sent: config_onu's gpon_config_migrate.)
 * W1189 (TASKS #734, omcid_profile.h R3): EVERY value above resolves the owner's option -> the MODEL (the device in force:
 * its cells, its cp_hw_ver_sync / iop_mask / ident_pad) -> the module — THE CELL LOOP (omcid_config.c cell_loop). W1334 §5.6 (step 6,
 * part O2): the owner is TWO layers — the unit's options (the label texts, the versions, the OMCC version) and the custom
 * profile's `list cell` (the TM option, 256.4, and the other cells no option sets); `ident_pad` is no option any more (the
 * MODEL's padding applies to what an owner's text leaves unfilled), and every owner's text is taken by THE validator alone
 * (gk_check: C2, no "first byte 0 = unset"). While an identity option is empty the
 * base's sample is presented exactly as the option's text would be (the same decoding, padding and ME 6 rules); a refused
 * owner's text is named and the base's applies. With no base nothing moves: `make test-ident-matrix`.
 *   omci_loid / omci_lpwd   the LOID pair (DECISIONS D37, W804): ONU-G attrs 10 / 11 and ME 65530 attrs 2 / 3. Set ->
 *                 what the env WOULD hold after config_onu's EEPROM write and `sfp_i2c -g` in LOID mode (the r657 chain:
 *                 config_onu reads the option TRIMMED, `-i9` / `-i10` fill the 24 / 12-byte A2 field with its first bytes,
 *                 `-g` mirrors the field up to its first 0x00; omcid's env read stops at a newline), and the inits /
 *                 the Get-time read take it in place of the env's value. A text with a byte >= 0x80 in its field ->
 *                 REFUSED: sfp_i2c treats that field as a clear and `-g` mirrors nothing (sfp_loid_has_value /
 *                 ascii_run), so r657 sent whatever the env held — the env stays the source. Absent (or blank after the
 *                 trim: config_onu writes nothing) -> the env, as stock2: a LOID the HOST wrote into the EEPROM keeps
 *                 reaching the OLT. THE ONE KNOWING WIRE CHANGE (D37): r657 lost a configured LOID beside a PLOAM password
 *                 at every boot (config_onu init writes the PLOAM password last, the auth mode A2[232] ends at 2 and `-g`
 *                 deletes the env's LOID pair — W752 §1, W751 §2) and sent it after a Save & Apply until the next boot;
 *                 now what is configured is what is sent, at every boot. */
enum { OMCID_ME6_OFF = 0, OMCID_ME6_VERSION = 1, OMCID_ME6_ALL = 2 };
/*@ W1446 IDR: the three PRESETS of the card-identity derivation (the policy row card_identity's words 0 | 1 | all, its index the
 * OMCID_ME6_* word): 0 nothing, 1 = 6.4 <- ont_version, all = that + 6.5 <- vendor_id + 6.9 <- equipment_id — into card[6];
 * omcid_card_word: the preset a map is, else the one it summarises (6.4 <- ont_version: 1, with 6.5 / 6.9 as all: all; else 0);
 * omcid_card_lay: every derived value of class cls the identity lays, into an image of layout k (the attributes laid) */
void omcid_card_preset(u32 word, u8 *card);
u32 omcid_card_word(const u8 *card);
struct me_class;
struct omcid_ident;
u16 omcid_card_lay(const struct omcid_ident *id, u16 cls, const struct me_class *k, u8 *data);
enum { OMCID_ID_EEPROM = 0, OMCID_ID_CONFIG = 1, OMCID_ID_REFUSED = 2 };   /* vendor / equipment id: where they come from */
#define OMCID_UNIT_MAX 48u   /* gpon.onu.unit_cell's most items (gpon_keys.h: its row's hi) */
struct omcid_ident {
	bool on;                      /* the UCI start: omcid applies this (the argv start: stock2's sources only) */
	u8   vendor_src, equip_src;   /* OMCID_ID_EEPROM / _CONFIG / _REFUSED (configured but not writable: the EEPROM's) */
	u8   vendor[4];               /* _CONFIG: ONU-G attr 1, ME 6 attr 5 */
	bool pad_space;               /* ident_pad in force is 'space' (R3: the owner's option, else the base's, else nul) */
	bool equip_pad;               /* ident_pad 'space' over the equipment id (wins over equip_src) */
	u8   equip[20];               /* _CONFIG or equip_pad: ONU2-G attr 1 */
	bool version_set;             /* ONU-G attr 2 */
	u8   version[14];
	int  tm;                      /* ONU-G attr 4 as presented: -1 = the template's */
	bool tm_owner;                /*@ tm is the owner's (the unit's option or his custom profile), never the model's: it wins over
				       * the model's per-mode value (W1444 TM, omcid_onu_g_init) */
	int  product;                 /* ONU2-G attr 3 (the vendor product code) laid by the cell loop: the cell in force,
				       * -1 = none (the MIB's own: a text's filler 0, a module template's value) */ /*@ W1334 §5.5 */
	int  omcc;                    /* ONU2-G attr 2 as PRESENTED (the model's, else the family's): -1 = the -o version
				       * omcid runs */ /*@ TASKS #687 */
	/*@ W1446 IDR: THE CARD-IDENTITY DERIVATION in force (card_resolve: the custom profile's item card_identity — a preset —, else
	 * the model's cp_hw_ver_sync): per kind (gpon_keys.h gk_ucell_kind: 5.4, 5.5, 6.3, 6.4, 6.5, 6.9) its source (gk_card_src)
	 * and, where it is laid (card_laid bit k), the field's bytes. `serial` is never held: 6.3 is the module's own read of the GTC
	 * serial (omcid_me_equip.c). card_word: the preset the map is, or summarises (OMCID_ME6_*: the status, the policy row) */
	u8   card_src[6];
	u8   card_word;
	u16  card_laid;
	u8   card_val[6][20];
	bool sw_set[2];               /* ME 7 attr 1 per instance, as presented */
	u8   sw[2][14];
	u8   cred_src[2];             /* the LOID pair [0 LOID, 1 LOID password]: OMCID_CRED_* */ /*@ D37 */
	char cred[2][25];             /* OMCID_CRED_CONFIG: the text the inits take in place of the env's (24 / 12 bytes) */
	/*@ W1446 ED1 (4), TASKS #871: THE UNIT'S OWN CARD VALUES (gpon.onu.unit_cell; gpon_keys.h gk_ucell_parse) — every item THE validator
	 * takes, in the option's order (a coordinate named again: the later item refused); unit_refused counts the others (none applied).
	 * omcid_present.c shows each on its card wherever the model in force presents one (THE UNIT'S OWN VALUES, ED3) */
	u8   unit_n, unit_refused;
	struct gk_ucell unit[OMCID_UNIT_MAX];
};
enum { OMCID_CRED_ENV = 0, OMCID_CRED_CONFIG = 1, OMCID_CRED_REFUSED = 2 };   /* the LOID pair: where it comes from */
/* THE TEXT IN FORCE of a label value of a resolved configuration (which = OMCID_PL_*, omcid_persona.h) — the
 * unit's option when it is set and taken (*from OMCID_BY_UNIT), else the model's cell (_MODEL), else NULL: the module's
 * own source (_MODULE). from may be NULL */ /*@ W1189 (R3) */
struct omcid_cfg;
const char *omcid_cfg_label_text(const struct omcid_cfg *c, u32 which, u8 *from);
/* THE LAYING OF A LABEL: label `which`'s (OMCID_PL_*) decoded text b[0..n) as the OLT reads it at the label's
 * own coordinate — the cell its persona.json cells[] row names: vendor id ONU-G 256.1, equipment id ONU2-G 257.1, ONT version
 * ONU-G 256.2, the software versions ME 7 7.0.1 / 7.1.1; OMCID_PL_LEN bytes — under profile pr's padding, into out. THE ONE RULE:
 * the identity in force (ident_resolve: every label it presents) and persona.json's label cells (omcid_profile.c cell_attr: the
 * model's and the owner's hex; row_same: THE comparison) lay a label by it, and nothing else does. 0x00-filled; under the
 * MODEL's padding `space` in force (omcid_cfg_pad_space) every label but the vendor id has its trailing 0x00 dropped and is
 * filled with ' ' — the vendor id's coordinate has no space form (r657's rules: equipment-id-space, onu-g-version-image-space,
 * software-version-image-space; me6-identity-space pads ME 6 attribute 5, no label's own coordinate). A model's ME 7 picture
 * version is presented as it is, never laid (omcid_cfg_label_picture; omcid_me_swimage.c). omcid_cfg_label_row: the label of a
 * PROFILE_FIELDS row id, -1 = none. omcid_cfg_label_bytes: label w's bytes b[0..*n) as the OLT reads them — laid into out, or b
 * as it is where w < 0 (no label) or x is a model's ME 7 picture version; *n becomes the length returned. omcid_ident_lay: the
 * strip-and-fill itself, for any field (ME 6's attributes too) */ /*@ W1334 part O9b */
struct omcid_profile;
struct omcid_cell;
extern const u8 OMCID_PL_LEN[];
bool omcid_cfg_pad_space(const struct omcid_profile *pr);
int omcid_cfg_label_row(const char *id);
bool omcid_cfg_label_space(const struct omcid_profile *pr, u32 which);
bool omcid_cfg_label_picture(const struct omcid_profile *pr, const struct omcid_cell *x);
void omcid_cfg_label_lay(const struct omcid_profile *pr, u32 which, const u8 *b, u32 n, u8 *out);
const u8 *omcid_cfg_label_bytes(const struct omcid_profile *pr, int w, const struct omcid_cell *x, const u8 *b, u32 *n, u8 *out);
void omcid_ident_lay(const u8 *b, u32 n, u32 size, bool space, u8 *out);
/*@ THE CELL LOOP (W1334 §5.5, §5.6): every value row of PROFILE_FIELDS given by the first of the five layers that states it in force
 * — the unit's options (c's; c NULL = no unit layer), the custom profile's cells (the rows' `own` the resolver judged), pr's
 * layers, the module — into pr->cell[] and pr->text[] (and pr->label_bad[] from c). ONE WALK, BOTH HALVES (W1334 §5.8, W1419
 * P2): for every row it keeps the owner's statement, what the layers under him give in force and THE comparison of the two
 * (struct omcid_prof_cell: own, under, same) beside what is in force. The configuration's resolve runs it; so does
 * omcid_profile_of (the argv start's profile and the tests': c NULL), so that every reader of a cell in force reads THIS loop's
 * answer */
struct omcid_profile;
void omcid_cfg_cell_loop(struct omcid_profile *pr, const struct omcid_cfg *c, u32 given);
/* ... and of the software version ME 7 instance img (0 | 1) presents: in each layer image 1 takes image 0's unless it has
 * its own — the owner's omcid_version2, else omcid_version; else the base's sw_version2, else sw_version. NULL = the
 * module's own (the boot loader's imageN_version), or the base's ME 7 picture (sw_images: *from _DEVICE then) */
const char *omcid_cfg_sw_text(const struct omcid_cfg *c, u32 img, u8 *from);
/* the identity the running omcid applies (NULL = none: stock2's sources). The daemon points it at its applied
 * configuration's; the equipment, misc and software-image groups read it. */
void omcid_ident_set(const struct omcid_ident *id);
const struct omcid_ident *omcid_ident_get(void);
/*@ D37: the LOID pair as the inits read it. name = "omci_loid" / "omci_lpwd" (the env names stock2 reads): true + out (NUL-
 * terminated, cap >= 25) = the configured text when id sets it (OMCID_CRED_CONFIG); false = read the env, stock2's source.
 * omcid_ident_cred_read = the same over the identity the running omcid applies (omcid_ident_get), and it tells the
 * observer (the daemon's record of what a MIB build read — TASKS #620's LOID re-registration plan) each configured read. */
bool omcid_ident_cred(const struct omcid_ident *id, const char *name, char *out, u32 cap);
bool omcid_ident_cred_read(const char *name, char *out, u32 cap);
typedef void (*omcid_ident_cred_seen_fn)(const char *name, const char *value);
void omcid_ident_cred_observe(omcid_ident_cred_seen_fn fn);

/*@ ---------------------------------------------------------------------------- the MIB transform stage (typed)
 * omcid.sh's Phase 7b on the PARSED line (class, instance, the attribute image, how many attributes the loader stored):
 *   identity  ONU-G 256/0 attrs 1 (vendor id) and 2 (version), ONU2-G 257/0 attr 1 (equipment id), every ME 6 attrs 4 / 5
 *             / 9: the bytes struct omcid_ident resolved (TASKS #621; until r657 7b.1 / 7b.3 wrote the decoded texts here
 *             and the rest came from the EEPROM and the answer rules). The inits write the same bytes where stock2 reads
 *             the EEPROM (omcid_me_equip.c), so a line that does not store an attribute still gets it;
 *   prx126    (7b.2)  VEIP 329 attr 4 (TCP/UDP pointer) = 0xffff;
 *   slot      (7b.2)  ME 5 / 6 0xXX01 -> 0x01SS; ME 11, 264, 329, 65297, 65301, 65305, 65306 0x01PP -> 0xSSPP; ME 277 attr 6
 *                     (related port) 0x01PPqqqq -> 0xSSPPqqqq (G.988 §9.1.5/§9.1.6/§9.5.1/§9.5.5/§9.12.1/§9.2.10).
 *   ip_hosts  (OURS, W866 — TASKS #633 MT1; not an omcid.sh phase) gpon.onu.ip_hosts N = 2..10: after the template's
 *             last line, the MIB shows the OLT N IP host config data (ME 134) instances — those it shows already, then the
 *             lowest numbers it does not hold (0 .. N-1 beside a module's instance 0), each all attributes zero, uploaded,
 *             bound to NO interface (OMCI_ME_F_NO_IF: omcid_me_uni.c; omcid_mibfile.c THE ADDED INSTANCES). The harvest: Nokia's G-010S-A firmware uploads instances 0-2 to a ZTE OLT
 *             (ISPC8 N10, omciMgr BGCB22p03 CreateMEInstances 0x4123d0-0x41240c), ZTE's own F601 ONT ten, 0-9 (ISPC12
 *             §4.2, `mov r4,#10` @0x9dad4); a ZTE OLT addressing instance 1 or up is answered "unknown instance" without
 *             them. Unset, empty or 1 = the template's one instance (no ME is added); anything else is IGNORED with a
 *             log line (ip_hosts_bad). A MIB that shows the OLT no IP host of the module's (THE IP host, omcid_me_uni.c:
 *             none, or one the model holds out of the upload) gets none — said in the log and the status.
 * An attribute is rewritten only when the line stored it (the loader stops at an attribute the OMCC version lacks). ME 158
 * has NO transform (DECISIONS D35: always in the MIB). What the stage changed is logged per build (the status document's
 * mib.edits; mib.uc applies it to the template view). */
#define OMCID_XF_EDIT_MAX 96u
#define OMCID_XF_EDIT_MOVE  1u   /* an instance id moved: from -> to */
#define OMCID_XF_EDIT_VALUE 2u   /* an attribute's bytes (structure: 277/6, 329/4) */
#define OMCID_XF_EDIT_IDENT 3u   /*@ an attribute's bytes (identity: 256/1, 256/2, 257/1, 6/4, 6/5, 6/9 — D12 personal) */
#define OMCID_XF_EDIT_ADD   4u   /* an instance the stage ADDED (ip_hosts: ME 134); `to` = its id */ /*@ W866 */
#define OMCID_IP_HOSTS_MAX 10u   /*@ ZTE F601's ME 134 instance count (ISPC12 §4.2: the IP-host row's literal 10, the ME
                                  * entry's +0x13 limit 10) — the most any harvested firmware uploads */
struct omcid_xf_edit {
	u8  kind, attr, len;
	u16 cls, from, to;          /* to = the instance after the stage (VALUE / IDENT: the instance the bytes are in) */
	u8  bytes[20];
};
struct omcid_mib_xform {
	bool active;                 /* any transform configured */
	int  slot;                   /* -1 = no slot move, else 0..255 */
	bool prx126;
	u8   ip_hosts;               /* the ME 134 instances wanted in all, 2..OMCID_IP_HOSTS_MAX; 0 = none added */ /*@ W866 */
	bool ident;                  /* the identity below has something for the template */ /*@ TASKS #621 */
	const struct omcid_ident *id;   /* the configuration's identity (NULL: none) — set by omcid_cfg_resolve / _copy */
	/* the log of the last load (rebuilt by every template load) */
	u32  builds;
	u32  nedit;
	bool edit_trunc;
	bool ip_hosts_no_base;       /* ip_hosts asked for, but the MIB shows the OLT no IP host of the module's: none added */ /*@ W866 */
	struct omcid_xf_edit edit[OMCID_XF_EDIT_MAX];
};

/* ---------------------------------------------------------------------------- the inputs */
struct omcid_cfg_io {
	void *user;
	/* `uci -q get <path>`: >= 0 = the value's length (a list joined by one space), < 0 = no such option */
	long (*uci_get)(void *user, const char *path, char *out, u32 cap);
	/* one U-Boot variable (fw_printenv <name>): 0 = a value in out, anything else = unset / unreadable */
	int  (*env_get)(void *user, const char *name, char *out, u32 cap);
	/* `[ -f path ]`: a regular file (symlinks followed) */
	bool (*is_file)(void *user, const char *path);
	/* the device netifd reports for interface lct (`ubus call network.interface.lct status`: "device"): 0 = one in out;
	 * anything else (no netifd, no such interface, no answer in time; NULL hook: the tests, mibdump) = none — Phase 4 then reads
	 * netifd's rule over the configuration (gk_lct_device) */ /*@ W1035 */
	int  (*lct_netifd)(void *user, char *out, u32 cap);
	/* the command line's -o as the caller's parse holds it (0 when not given; read where `given` holds
	 * OMCID_OPT_O or OMCID_OPT_P) — THE RUN where the command line names it (omcid_cfg_omcc_run) */ /*@ W1334 part O6i */
	u32  omcc_argv;
};

/* ---------------------------------------------------------------------------- the resolved configuration */
#define OMCID_CFG_ARGV_MAX 14
/* the text of one list of the custom profile (its `list class` / `attr` / `answer` / `policy` / `fact`: the items joined by one
 * space) — the longest valid one is 32 answers of 31 characters */
#define OMCID_CFG_ROWS_TEXT 1088u
/* the text of the custom profile's `list cell`: its most items at the longest an item may be, joined by one space
 * (gpon_keys.h: 32 x GK_PCELL_ITEM_MAX + 31) */ /*@ W1334 §5.6 */
#define OMCID_CFG_CELL_TEXT 4096u
#define OMCID_OMCC_DEFAULT_TEXT "160"   /* -o when gpon.onu.omcc_version is absent or refused (omcid.sh's Phase 3 default) */
struct omcid_cfg {
	bool from_uci;               /* false: the command line named the MIB (-p) — stock2's argv start, nothing read */
	/* the option words the UCI start contributes (omcid.sh's Phase 8 argv, the keys the command line did not give) */
	int  argc;
	const char *argv[OMCID_CFG_ARGV_MAX];
	char wbuf[512];
	/* the MIB template (Phase 1) */
	char tmpl[192];              /* the path omcid loads */
	u8   tmpl_src;               /* AUTO | UCI | ARGV | PERSONA (the base's: its own template, or the module's it names) */
	char mib_uci[GK_MIB_FILE_MAX + 2];   /* gpon.onu.mib_file as read ("" = unset): one byte past THE validator's longest, so a
					      * longer text reads long enough to be refused, never loaded cut */ /*@ W1334 part O5c */
	bool mib_bad;                /* mib_file set but no name THE validator takes: not loaded, the automatic choice (logged) */
	bool mib_gone;               /* mib_file names no file of /etc/mibs: the template chosen as if it were unset, every other
				      * setting applied (logged) — a file that exists and cannot be used is the build's to refuse */
	char uni_type[24];           /* gpon.onu.uni_type as read */
	char veip_layout[24];        /* gpon.onu.veip_layout as read */
	char pon_slot[24];           /* gpon.onu.pon_slot as read */
	bool slot_bad;               /* pon_slot set but not a number 0..255: not applied (logged) */
	bool slot_row;               /* the slot in force is the base's row's (omcid_persona_row_slot), not the
				      * owner's: the export writes his alone (omcid_profile.c) */ /*@ W1334 part M14 */
	char ip_hosts[24];           /* gpon.onu.ip_hosts as read */ /*@ W866 */
	bool ip_hosts_bad;           /* set, not empty, and not a number 1..OMCID_IP_HOSTS_MAX: not applied (logged) */
	/* identity, as read — personal; resolved into id */ /*@ D12; TASKS #621 */
	char vendor_id[96], ont_version[96], equipment_id[96];
	struct omcid_ident id;
	struct omcid_mib_xform xf;   /* the transform stage's configuration (UCI start only) */
	/* the other keys: the effective value is struct omcid_opts' after the parse; here where it came from */
	u8   omcc_src, iop_src, lct_src, dbg_src, log_src;
	bool dbg_bad;                /* gpon.onu.omci_log_level is set but not a level 0..4 — the default is used */ /*@ W855 */
	char dbg_raw[24];            /* its text as read (cut to fit), for the messages and the status */
	/*@ W1036: the readers refuse what the registry refuses (gpon_keys.c gk_check / gk_num) — a refused value is named and the
	 * default (the OMCC version: 160) is used. (The IOP mask is the custom profile's item `iop_mask`, judged by the resolver
	 * with the profile's other items — W1334 §5.6, part O3) */
	bool omcc_bad;               /* gpon.onu.omcc_version set but not a version omcid knows */
	char omcc_raw[72];           /* its text as read */
	/*@ W1462 AO2: THE OMCC VERSION LEARNED ON THIS LINE — the module's own options (gpon.onu.omcc_learned, _for, _was; never the
	 * owner's omcc_version), as read; learn = OMCID_LEARN_* (the cell loop decides it: owner > learned > model > family) */
	char learn_v[8], learn_for[48], learn_was[8];
	u8   learn;
	char iop_word[16];           /* the -i word handed over: the mask in decimal */
	char soe_owner[16];          /* gpon.onu.start_offset as stored ("" = not set) */ /*@ W1447 part USO */
	bool soe_learn;              /* ... gpon.onu.start_offset_learn's truth (gk_flag: default on) */
	char lct_dev[24];            /*@ the LCT device as netifd uses it (W1035, gk_lct_device: netifd's answer, else network.lct.device,
				      * else the first word of network.lct.ifname) */
	bool lct_dev_set;
	/*@ the identity's other inputs (TASKS #621: resolved into id, which the reload's plan compares by effect) and ME 7's
	 * download mode (olt_fw_download). Never published (the versions are identity, D12 personal). (W1334 §5.6 part O2:
	 * gpon.onu.tm_option and gpon.onu.ident_pad are read no more — the custom profile's cell 256.4; a value's own padding) */
	char olt_fw_download[24];
	char olt_fw_version[96];     /*@ W1451 FWB: gpon.onu.olt_fw_version as read (an identity text: "\xHH" escapes), "" = none */
	/* gpon.onu.power_saving: its text as read ("" = absent) and what runs — ps_olt true only for `olt`; absent, `never` or a
	 * text THE validator refuses (ps_bad) run never. LIVE: the daemon hands ps_olt to omcid_power_saving_set whenever this
	 * configuration comes into force */
	char ps_raw[24];
	bool ps_olt, ps_bad;
	char omcid_version[96], omcid_version2[96];
	/*@ TASKS #672 (W970 §2.1, W972): the local intent — gpon.onu.uvlan / tvlan / mgmt_vlan as read (vi_core.c's sizes) and
	 * parsed by omcid_svc_intent_parse at every resolve; the daemon hands `intent` to omcid_svc_intent_set when this
	 * configuration comes into force. The reload's plan names a change of them LIVE (W970 §1.3 (2)) */
	char uvlan[64], tvlan[256], mgmt_vlan[64];
	char host_vlans[128];
	char mc_vlan[64];            /* gpon.onu.mc_vlan, the TV's delivery (omcid_svc_intent_parse_mc) */ /*@ TASKS #740 (W1160) */
	char igmp_version[8];        /* optional live IGMP version override (1/2/3) */
	char nto1_vlan[8];           /* N:1 VLAN mode: auto (default) / 1 / 0 */
	struct omcid_intent intent;
	int  intent_rc;              /* omcid_svc_intent_parse's answer: < 0 = a text it refused */
	char serial_prefix[5];       /* the 4-letter vendor code of the serial in use ("" = none) — never the rest */ /*@ W1079 */
	/* the library the configuration was resolved with. The library a LIVE copy of the configuration
	 * holds is never freed — the daemon hands every live copy's `lib` to omcid_library_keep after each refresh (omcid_main.c
	 * lib_refresh) — so the profile's pointers stay valid in every such copy */ /*@ W1091 (omcid_library.h) */
	const struct omcid_library *lib;
	/*@ W1189 (TASKS #734, omcid_profile.h): the owner's option that chooses the profile, as read (trimmed; "" = absent) —
	 * gpon.onu.persona ("auto" reads as absent) — and THE RESOLVED PROFILE (R0). (W1334 §5.5: the family is no owner's choice:
	 * no option names it. W1334 §5.6, part O3: the owner's changes are the custom profile's lists below; r683's
	 * gpon.onu.persona_* options, cp_hw_ver_sync and omci_iop_mask are read no more — the first-boot cleaner removes them) */
	char persona_opt[40];
	/* THE CUSTOM PROFILE gpon.onu.persona names (a section `config profile 'u_NAME'`), as
	 * read — prof_sec its name ("" = the option names none), prof_found = the section exists and is a `profile`, its `base`,
	 * its `list cell` and its five other lists (by enum omng_prow_kind: `list class`, `attr`, `answer`, `policy`, `fact` — the
	 * items joined by one space; "" = none, or no such section) */ /*@ W1334 §5.6 (step 6, parts O2, O3) */
	char prof_sec[25];
	bool prof_found;
	char prof_label[72];   /* (part O5a (4): its `label` — persona.base.profile.label; the OLT never reads it) */
	char prof_base[40];
	char prof_cell[OMCID_CFG_CELL_TEXT];
	char prof_rows[OMNG_PROW__N][OMCID_CFG_ROWS_TEXT];
	struct omcid_profile prof;
};

/* struct omcid_cfg.mib_gone in the words the documents and a reload's answer give it */
#define OMCID_MIB_GONE_WHY "there is no file of that name in /etc/mibs: the template is chosen automatically"

/* Resolve the UCI start's configuration: c->argv[0 .. argc) are the option words for the keys NOT in `given`
 * (OMCID_OPT_* of the real command line). With OMCID_OPT_P in given nothing is read (c->from_uci = false). */
void omcid_cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
/*@ W1334 part O6i (the layout seam): THE RUN — the OMCC version the module runs under configuration c, decided as Phase 3's -o
 * is, from the inputs the resolve has read before the owner's rows are judged: the command line's (io->omcc_argv, where it
 * gives -o — or wherever the start reads no configuration, -p: its -o, 0 without one), else the owner's gpon.onu.omcc_version
 * where THE validator takes it, else 160 — told as omcid_omcc_set tells it (a version stock2's mapping does not know, a value
 * past 255 included: 0x82). The resolve keeps it in the profile (struct omcid_profile.omcc_run); W1334 part O6j: every reader
 * of the version the module runs reads it there — the daemon's omcid_omcc_set, the cells view, the reload */
u8 omcid_cfg_omcc_run(const struct omcid_cfg *c, const struct omcid_cfg_io *io);
/* copy a resolved configuration — argv[] points into the struct's own wbuf, so a plain struct copy would leave
 * the copy's words pointing into the source; they are rebased onto dst->wbuf */ /*@ TASKS #620 */
void omcid_cfg_copy(struct omcid_cfg *dst, const struct omcid_cfg *src);
/*@ TASKS #666 — OMCID-FIX(mib build fallback): the configuration a START falls back to when the MIB cannot be built from the
 * one it resolved (omcid_main.c): the SHIPPED DEFAULTS — the resolve with every gpon option and every U-Boot override absent
 * (the auto PPTP template, -o 160, -i 0, no transform, no identity of the configuration's: stock2's sources) — except the keys
 * that keep the module reachable and its log where the user put it: the LCT device (-g, the LCT port: netifd's answer and the
 * three network.lct inputs of gk_lct_device) and gpon.onu.omci_log_level / omci_log_to_console (-d / -l). `given` and io as
 * omcid_cfg_resolve's. */
#define OMCID_CFG_FALLBACK_KEEP { "network.lct", "network.lct.device", "network.lct.ifname", "gpon.onu.omci_log_level", \
				  "gpon.onu.omci_log_to_console" }
void omcid_cfg_resolve_fallback(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
/*@ W1230 (the profile builder's preview, W1225 §3.6): the configuration a Save & Apply of the DRAFT d would resolve — the same
 * resolve over the same io, with d's options laid over the saved ones (src/common/omng_draft.h: an option d unsets reads as
 * absent) — and nothing else read: no credential (serial_prefix = the serial's maker code the caller holds, the running
 * configuration's; NULL = none), no netifd (the LCT port is no part of the profile). W1334 §5.6 (part O5b): d's gpon.u_NAME
 * options are laid over the SAVED section of that name as a Save lays them (its kind kept; none saved = a profile made), and
 * only the section d's own gpon.onu.persona names, else the saved one's (omng_draft_section). 0, or -1 and why when a key of d
 * is of another section (named) or a value of d is longer than the field omcid reads it into (it would be cut: refused, never
 * resolved). Nothing is applied or written */
struct omng_draft;
int omcid_cfg_resolve_draft(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const struct omng_draft *d,
			    const char *serial_prefix, char *why, u32 cap);
/* the log lines omcid.sh printed for its decisions ("[omcid] Use OMCI mib file: …", "Patching MIB …"), one per call */
typedef void (*omcid_cfg_say_fn)(void *user, const char *line);
/* the longest line omcid_cfg_log says: a device persona that cannot be used — its label and the loader's
 * reason, whole; a say function holds at least this much */ /*@ W1334 part M17 */
#define OMCID_CFG_TABLE_LINE "[omcid] The device persona %s cannot be used: %s. No device persona is in force"
#define OMCID_CFG_LINE_MAX (sizeof OMCID_CFG_TABLE_LINE + OMCID_LIB_LABEL_MAX + OMCID_LIB_WHY_MAX)
void omcid_cfg_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user);
/* (omcid_profile.c) one line per refused option of the owner's that has no line of its own in omcid_cfg_log, per refused item
 * of the custom profile in force and per list over its most — named by the option (an item: the list and its place) and the
 * validator's words (owner.json's), never by the text */
void omcid_profile_refusals_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user);

/* ---------------------------------------------------------------------------- the status document */ /*@ §24 */
struct omcid_opts;
struct omcid_mibfile_res;
#define OMCID_DOC_RR_MAX 24
#define OMCID_DOC_RL_MAX 8u   /* a reload's live keys / refusals the document keeps (= the plan's: omcid_reload.h) */
struct omcid_doc_state {
	const struct mib *mib;      /* the live MIB (persona.not_delivered: the classes it holds); NULL = none */ /*@ W1297 */
	int  loaded;                 /* -1 not built yet, 0 the load failed, 1 loaded */
	u32  mes;                    /* MEs the template created at the last load */
	char error[160];             /* the loader's message when it failed ("" = none) */
	/* the reload interface, this process's start, its re-registrations and its last reload */ /*@ TASKS #620; STATUS_SCHEMA §24 */
	bool ubus;                   /* the ubus object "omcid" is registered (else SIGHUP only) */
	const char *start_kind;      /* "boot" (the boot's first omcid) · "restart" · "respawn" (after a crash); NULL = "boot" */
	bool start_cycled;           /* this start switched the PON line off and on before the MIB build */
	const char *start_dg;        /* that cycle's Dying_Gasp (omng_line_dg_word); NULL = the line was not cycled */ /*@ TASKS #688 */
	u64  start_mono_ms;          /*@ TASKS #702 item 7: CLOCK_MONOTONIC ms of this start, stored once (the agent's omcid_start event) */
	u32  rr_count;               /* in-process re-registrations since the start */
	bool rr_active;              /* one is running now (the document is written at its begin and its end) */
	bool rr_have;                /* rr_* below hold the last one */
	u32  rr_mono_s, rr_ms;       /* its begin (CLOCK_MONOTONIC s) and its duration */
	char rr_by[40];              /*@ who asked: config_onu · luci · SIGHUP · olt-fw-activate · olt-change (W1344: the base's mode
					* changed with the OLT, omcid_olt.h) · a ubus caller's "by" */
	u32  rr_n;
	const char *rr_reasons[OMCID_DOC_RR_MAX];   /* the keys (static strings: the plan's), none for a plain `reregister` */
	const char *rr_result, *rr_line, *rr_cred;  /* ok · partial · failed / omcid_rr_line_word / omcid_cred_word */
	const char *rr_dg;           /* its leave's Dying_Gasp (omng_line_dg_word); NULL = the line was not switched off */ /*@ TASKS #688 */
	/*@ TASKS #666 (OMCID-FIX(mib build fallback)): the last template load's failing line (0 = none / not a line) and the build
	 * that could not be done with the configuration — what the MIB runs on instead (STATUS_SCHEMA §24 `mib_fallback`) */
	u32  err_line;
	bool fb_have;
	const char *fb_when;         /* "start" (the shipped defaults) · "reload" (the configuration before it) */
	const char *fb_running;      /* "defaults" · "previous" · "none" (the fallback build failed too) */
	u32  fb_mono_s;
	int  fb_rc;                  /* the failed build's code */
	u32  fb_line;                /* the template line it stopped at (0 = not a template line) */
	char fb_error[160];          /* the loader's message ("" = none) */
	char fb_template[72];        /* the failed configuration's template (basename) */
	u32  fb_omcc;                /* its -o */
	/*@ OMCID-FIX(log target fallback): the -l target written when the requested one could not be opened (omcid_main.c
	 * log_target_open: the default file, "" = none — syslog only); NULL = the requested one (log.target, log.target_source) */
	const char *log_in_use;
	bool rl_have, rl_rereg;      /* the last reload (not a plain reregister) and whether it re-registered */
	u32  rl_mono_s;
	char rl_by[40];
	u32  rl_nlive, rl_nref;
	const char *rl_live[OMCID_DOC_RL_MAX], *rl_ref_key[OMCID_DOC_RL_MAX];
	char rl_ref_why[OMCID_DOC_RL_MAX][128];       /* = omcid_rl_plan ref[].why */
};
/*@ the "omcid" section's configuration members (no envelope, no braces): the configuration as applied + the last template load,
 * through the reply builder (W906: the file's JSON text and the ubus `status` reply from this one renderer) */
void omcid_cfg_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st);
/*@ W1408 ruling 8, W1419 P1 (W1334 §5.6 THE STATUS DOCUMENTS): omcid's three status documents — ONE subject a document, ONE
 * bound each (omng_status.h OMNG_OMCID_DOC_MAX / OMNG_PERSONA_DOC_MAX / OMNG_OWNER_DOC_MAX) — and ONE composition of each: the
 * daemon's (omcid_main.c doc_write, api_status), the size tests' (omcid_test_profile.c) and the fixture producer's (mibdump.c).
 *   OMCID_DOC_DAEMON   omcid.json: the envelope and the `omcid` section — omcid_cfg_render, then the facts (e->facts)
 *   OMCID_DOC_PERSONA  persona.json: the same envelope (tool omcid, the pid) and the member `persona` (omcid_profile_render_ex
 *                      with st->mib), whole: there is no shorter form of any document
 *   OMCID_DOC_OWNER    owner.json: the same envelope and the member `owner` (omcid_profile_owner_render): the owner's
 *                      settings as read, item by item
 * e: the envelope's pid / uptime_s / updated_s (omng_status.h) and the low-change facts' renderer (omcid_api_facts_render's
 * shape; NULL = none). */
enum omcid_doc_kind { OMCID_DOC_DAEMON, OMCID_DOC_PERSONA, OMCID_DOC_OWNER, OMCID_DOC__N };
struct omcid_doc_env {
	s32 pid;
	u32 uptime_s, updated_s;
	void (*facts)(const struct omcid_rb_ops *rb, void *u);
	void *facts_u;
	/* a builder around the text's (NULL = none): the size tests' widening one — the daemon passes none */
	const struct omcid_rb_ops *(*wrap)(const struct omcid_rb_ops *in, void *u);
	void *wrap_u;
};
/* document k's members into the caller's open reply (`status`: the daemon's, then the persona's, then the owner's — the same
 * members as the three files, from the same renderers) */
void omcid_doc_members(const struct omcid_rb_ops *rb, enum omcid_doc_kind k, const struct omcid_cfg *c,
		       const struct omcid_opts *o, const struct omcid_doc_state *st, const struct omcid_doc_env *e);
/* document k whole, as its file holds it, into sb (its size = the bound: sb.overflow = it does not fit) */
void omcid_doc_render(strbuf *sb, enum omcid_doc_kind k, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st, const struct omcid_doc_env *e);
/* doc_write's rule, pure: the three documents IN TURN through ONE buffer (buf, buf_n bytes: the largest bound), omcid.json
 * first, then persona.json, then owner.json, each rendered into its own bound cap[k] (the defines; a test passes others) and
 * handed to put(u, path, text, len) — 0 = written —, or, over its bound, to over(u, path, the bound in bytes): it is not
 * written. One document's failure never keeps another from its write. Returns the number of documents written */
struct omcid_doc_pub {
	char *buf;
	u32 buf_n;
	u32 cap[OMCID_DOC__N];                            /* [OMCID_DOC_DAEMON], [OMCID_DOC_PERSONA], [OMCID_DOC_OWNER] */
	int (*put)(void *u, const char *path, const char *text, u32 len);
	void (*over)(void *u, const char *path, u32 bound);
	void *u;
};
u32 omcid_docs_publish(const struct omcid_doc_pub *pub, const struct omcid_cfg *c, const struct omcid_opts *o,
		       const struct omcid_doc_state *st, const struct omcid_doc_env *e);

#endif
