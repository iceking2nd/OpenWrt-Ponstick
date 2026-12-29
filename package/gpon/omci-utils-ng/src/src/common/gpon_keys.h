/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gpon_keys.h — THE option table: every configuration option that affects the GPON stack, ONE row per option holding every
 * property of it — who owns it, what a change costs, who reads it, which values it takes, its default, how an agent's trial of it
 * is judged, and its texts for the owner and for an AI agent (DESIGN_NATIVE_CONFIG.md §3.4, TASKS #621 Step 4, W798; W1023 the
 * form; W1265 the texts; W1280 (TASKS #777 R3): the three tables keyed by the same string — GPON_KEYS, GPON_KEY_FORM,
 * GPON_KEY_GUIDE — and GPON_KEY_BITS / GPON_KEY_ALSO merged into this one, so no check has to hold tables aligned).
 *
 * WHY ONE TABLE. A setting that nothing reads is a silent no-op (DESIGN_NATIVE_CONFIG F3, F12; the dead omcid.sh flag that
 * hid the identity for months). Every option LuCI can write has a row here, every row names a reader whose source carries
 * the option, and every key a reader reads has a row — port_scoping/scripts/gpon_keys_check.py (the gate) proves all three
 * over the image's sources. config_onu's old RULES table IS this table's GK_DECL subset: `config_onu apply_rules` prints
 * exactly those rows, in this order, in the line format luci.gpon's parse_apply_rules reads (TASKS #465, #620) — the LuCI
 * contract did not change. `config_onu keys` prints the whole table (TSV, gpon_keys_tsv.c) for rpcd luci.gpon key_forms, the
 * gates, the agent reference's generator (src/agent/ref/gen_ref.py, through the host build of the same printer) and a human.
 *
 * THE INSTANCE. The table is defined ONCE, in gpon_keys_table.c (it defines GK_TABLE_DEFINE before including this header);
 * every other file sees `extern const struct gpon_key GPON_KEYS[]`. The texts are wrapped in GK_T(): a program built with
 * -DGK_NO_TEXTS (omcid: it validates and reads flags, it never prints a text) gets NULL for every text; a program that prints
 * them (config_onu keys, the agent's get key:) references gk_texts_compiled, which only a table built WITH the texts defines —
 * a text-less table linked there is a link error, never an empty text.
 *
 * COLUMNS (designated initialisers: an omitted member is 0 / NULL)
 *   key      "<config>.<section>.<option>" — the UCI path (sfp_pins: "sfp_pins.<pin name>.pin", the pin section whose
 *            `option name` is <pin name>: the sections are anonymous and read BY NAME, F9)
 *   trigger  change | off (off = a "1" becomes anything else; the on-direction is another row's or the same reader's)
 *   effect   what a change costs (§3.1): reregister (omcid's in-process re-registration) · live (its reader applies it at
 *            once) · next_boot (read at boot only) · uboot (read by U-Boot: next boot by nature) · action (the option is an
 *            action: Reboot Once) · ui (a LuCI page's own state; no backend reader)
 *   owner    the program that applies a change: omcid · config_onu (the Save & Apply transaction: persist + driver knobs) ·
 *            omci_ngd · monitor · sfp_i2c (the EEPROM daemon, HUP) · netifd · boot (an init script, at boot only) · luci ·
 *            pon_watch · fwguard (omcid's PATH guard) · agent · lldp_mndp (its service, /etc/init.d/lldp_mndp)
 *   reader   the source that reads it, relative to the outer repo (owrt: = openwrt-build/openwrt/); the gate requires the
 *            option name in it
 *   flags    GK_DECL printed by `apply_rules` (LuCI's declaration) · GK_SECRET a credential's value (never in a log, a reply
 *            or a status document: D12, R7) · GK_LUCI written by a LuCI page · GK_OLT part of what the OLT sees (W1189 §1.3,
 *            TASKS #734): the home of exactly one row of PROFILE_FIELDS (src/common/profile_fields.h) of class label / model /
 *            family / change — the owner's value over the device in force; never a delivery option, a credential or the
 *            hardware's (port_scoping/scripts/profile_fields_check.py K) · GK_OWNER the owner's only (W1280): an agent never
 *            changes it, whatever the route (the agent API's own switch, its idle switch-off and trial times — every row of
 *            config omci_agent, the configuration agent.uc's OWNER_ONLY refuses whole — and the logger's personal-data consent;
 *            agent.uc's try / run refuse it, the reference flags it O)
 *   judge    how an agent's trial of the option is judged (W1280; agent.uc writes the classes of a trial's changes into its
 *            journal, ag_timer.c dispatches on them): GKJ_LINE (omitted: the line state — O5 held, the OLT's acceptance) ·
 *            GKJ_CREDENTIAL a GPON credential the OLT reads at registration (D38's cloning values: the serial, the PLOAM
 *            password, the LOID pair): its value never reaches the agent's history, and the trial reverts at the OLT's first
 *            refusal · GKJ_ROUTER what the router's own frames meet: the trial is judged by the service too (omcid's
 *            service_check) · GKJ_TV the TV delivery: judged by TV reaching the router · GKJ_REBOOT no trial judges it — the
 *            option's only effect is a reboot: try refuses switching it on and names the verb that reboots announced
 *   kind lo hi arg   the FORM (W1023, below): which values the option takes
 *   def      the DEFAULT (W1280): the stored forms that ARE the default, '|' separated, an empty item = the option absent; the
 *            first item is the value as the package ships it (empty = shipped absent). Every other item is a VALID form (one the
 *            form accepts) its reader treats exactly as the first, so a page derives "unchanged" from this column alone
 *            (`config_onu keys` → rpcd luci.gpon key_forms). NULL = only the absent option is the default. The bring-up's value
 *            for an empty or refused driver argument is gk_def_value() (the first non-empty item); a flag's truth when absent
 *            is gk_flag()'s. keys_test.c D holds the first item equal to the shipped configuration
 *   side     where a change shows: GKS_OLT the OLT reads it or meets its effect (identity, PLOAM, OMCI answers) · GKS_ROUTER
 *            the router meets it (delivery, the EEPROM it reads, the host lane, the LCT) · GKS_MODULE the module's own
 *            behaviour. Every GK_OLT row is GKS_OLT (keys_test.c R)
 *   meaning  the CONTRACT (W1023), every row: one line of plain words — what the option does, its unit, what each value and
 *            empty mean. The agent reference's keys.meaning, `get key:` and the key table print it; never translated
 *   detail   the OWNER's help (W1265): the text the LuCI pages show for the option, in English (NULL: no page shows one). The
 *            pages take it through `config_onu keys` → rpcd luci.gpon key_forms → gpon.js keyText, and translate it at run
 *            time, so a text is its msgid: the generated luci-app-gpon/msgids/gpon_keytext.js lists every one as a _() literal
 *            for the translation pass (port_scoping/scripts/key_guide.py writes it and fails when it is stale). GK_PART
 *            separates the parts a page sets apart (each part is one msgid; gpon.keyText(key) joins them one per line,
 *            keyText(key, i) is part i). meaning and detail are two fields on purpose (W1280 spec §2): different readers, a
 *            different contract (complete and terse vs. explanatory and page-shaped), and only detail is a msgid
 *   when     the AGENT's text (`omng agent help keys.guide`): the symptom that makes a change the right move, and the status
 *            field or command that shows it
 *   verify   the agent's text: what to read after the change
 *   risk     the agent's text: what a wrong value costs (beyond the effect class `help keys` gives)
 *   label    THE OPTION'S OWN LABEL, where a page names the option itself as a place (W1334 K2c: the first-boot notice's place
 *            `option:KEY`, config_onu.c cmd_notice) — the words the page titles its field with, a msgid like detail; NULL for
 *            every other row. Rows that have one: gpon.onu.persona (ONU Configuration's model chooser), gpon.onu.power_saving
 *            (its field's title) and every row of the last-resort list below (W1461 LR1: `stage` set — the list's row title).
 *            An option a page shows as a row of the identity's tables takes that row's name (profile_fields.h), never this
 *   THE LAST-RESORT SETTINGS (W1461 LR1; the owner, 2026-12-06: "any setting that is used to get to O5 or to deliver service
 *            should be seen as last resort from our point of view"): ONE list — GPON › Connection's section, the agent's
 *            `omci_assist rescue` — made from these members alone (src/assist/fixes.uc rescue_get; a bit row has the same):
 *   rescue   true: the option exists to reach O5, to be accepted by the OLT or to make a service or the router's link work
 *            where the module's own automation did not (a preference, an identity value or a diagnostic is never one)
 *   stage    the step of the Connection page's ladder the setting concerns: light · registered · olt (communicating with the
 *            OLT) · service · traffic · router (the link to the router). Set on every rescue row, and on a row that is none but
 *            a finding's fix proposes (gpon.onu.tvlan): such a row is listed only while a finding proposes it
 *   helps    the OWNER's one sentence, starting with the case anyone can match to what they see ("The line never gets past
 *            Registered."): a msgid like detail; never a source, never "ask the operator"
 *   tech     the one sentence for a reader who knows the protocol: what the setting changes (an ME, a PLOAM state, a VLAN
 *            operation), never where it came from — a msgid (luci.gpon rescue_get's `detail`)
 *   untested true: a behaviour no line of ours has shown to work (the list's chip "Untested on our lines")
 *   suggest  the finding codes (src/assist/CODES.md) whose fix proposes this setting, '|' separated (NULL = none); the value
 *            is the finding's fix's — ONE fix per finding (TASKS #672): the finding's fix IS the suggestion.
 *            port_scoping/scripts/key_guide.py clause X: a row with a stage has a label, both sentences and a known stage
 *            word; helps / tech / untested / suggest only on such a row; every code named is in CODES.md or key_guide's
 *            PENDING_CODES
 *   also     WHAT A CHANGE ALSO CHANGES: the side effect its owner applies elsewhere — what the agent API's `try --dry-run`
 *            shows beside the change (TASKS #669; `omng agent get key:` carries it as `also`), so an agent can judge a change's
 *            reach (a new host-side interface may cut it off: --heartbeat). Each text names the source that does it; only the
 *            declared side effects, each read in its owner's apply path
 *   report   (W1334 part G1b, §5.4.1's D12 table) THE CLASS A REPORT GIVES THE VALUE of a custom profile's option — every
 *            gpon.@profile.* row carries one and no other row does (`uci show gpon` is in every logger report, and a section
 *            u_NAME is the owner's own): "diagnostic" (kept in every report) · "personal" (kept only with the owner's
 *            consent) · "cell" (by ITEM: an item COORD=VALUE takes the `report` of the profile_fields.h PROFILE_FIELDS row
 *            whose cell is COORD). The logger (gpon-pon-watch pon_watch.c) reads it from the row itself: it links THE
 *            validator and this table (libomng_keys.a, src/common/tool.mk) to judge every `uci show` value, and gk_row()
 *            answers gpon.u_NAME.OPTION with its gpon.@profile.OPTION row (port_scoping/scripts/gpon_keys_check.py K12 fails
 *            a profile row without a class and a class on any other row). The unit's own options take their class elsewhere: a credential's from the logger's credential rules,
 *            an identity value's from its PROFILE_FIELDS row (`report`, at its `uci` home). A custom profile's NAME is
 *            personal wherever it stands — the section's name (the pages make it from the label) and gpon.onu.persona's
 *            value when it is a u_NAME —: the class is the VALUE's, by its form (gk_profile_section), so a library model's
 *            name in gpon.onu.persona stays diagnostic
 * THE BITS (W1265): the one value with bits is the IOP mask — since W1334 step 6 (part O3) an item of the custom profile's
 *   `list policy` (the policy row iop_mask, profile_fields.h), no option — and its bits are their own table, GK_IOP_BITS: one row
 *   per bit a reader tests, ended by a row with bit 0, exactly the masks our omcid tests with omcid_iop_isset (key_guide.py
 *   clause B holds the two sets, and each row's `src` files, equal). A bit row: bit · word (a short name, the agent
 *   reference's) · known (false = what the bit changes in the traffic is not decoded; the LuCI switch says so) · src (the omcid
 *   sources testing it, blank-separated, under omci-utils-ng/src/omcid) · label (the OWNER's text: the LuCI switch's label, a
 *   msgid like detail) · detail (what the bit does, from omcid's source: the agent's) · when / verify / risk as above ·
 *   stage / helps / tech / untested / suggest as THE LAST-RESORT SETTINGS above (every bit whose effect is decoded is one: it is set
 *   only on a custom profile, by an owner whose line the model did not serve). W1461 LR2: a bit with known false has NONE of them
 *   — a setting we cannot say a case for has no place in the list; the list's builder leaves such a bit out by that rule
 *   (diagnose.uc rescue_list) and key_guide.py clause X refuses one that carries them
 * when / verify / risk are plain professional English for an AI agent; NULL = not written yet. A text never holds a tab or a
 * carriage return (`config_onu keys` escapes \n, \f and \\; keys_test.c R).
 * ⚠ Changing a detail or a label changes a msgid: run key_guide.py --write-stub, and the translation pass re-translates it.
 *
 * THE FORM (W1023): what each option takes. THE validator is gk_check() (gpon_keys.c). Who runs it: config_onu's bring-up
 * before it hands a value to a driver (cb_steps.c cb_opt), omcid's own option readers (omcid_config.c: the OMCC version, the PON
 * slot — W1036 —, the identity texts, the port type, the VEIP layout, the template's name, the IP hosts and the log level — W1334
 * part O5c: a reader takes what THE validator takes and nothing else, so nothing in force is ever shown refused), and the writers that are not C through `config_onu key_check` (the agent API, the Connection
 * Assistant: src/assist/fixes.uc key_check). LuCI's fields run the same rules in the browser (gpon.js KEYS-PURE, on the forms
 * rpcd luci.gpon key_forms serves from `config_onu keys`); rpcd itself checks nothing — a page stores through rpcd's uci object.
 * The format text the reference shows is gk_format_text(). Where a reader has its own grammar the validator CALLS it (the
 * identity grammar omng_ident.h, the local intent omng_intent.c, the PLOAM password / serial co_pure.c, the EEPROM fields
 * sfp_img.c, the number grammar gk_num below), so a writer refuses exactly what the reader would refuse. An empty value is
 * always accepted: it means the option's default (the option removed).
 * BLANKS (W1036, R2 #8 — ONE rule): a blank (space, tab, CR, LF) at either end is never part of a value, for every option but
 * the PLOAM password (gpon.onu.ploam_password: in its text notation a space is a character, so it is read and checked RAW).
 * gk_check REFUSES such a value — a writer stores exactly what it means — and every reader DROPS the blanks before it parses
 * (config_onu co_pure.c co_trim: co_uci_get, the bring-up's cb_cfg, the knob phase, omcid's option reader, the monitor; gk_flag),
 * so a hand edit or an older configuration (' 3') is read as stock2's shell read it ('3'), and a reader that validates calls
 * gk_check on the trimmed text.
 * Kinds: GKF_UINT a decimal number lo..hi · GKF_NUM a number lo..hi, decimal or hex after 0x (gk_num: no sign, no blank; a
 * leading 0 is decimal, never octal) · GKF_ENUM one of arg ("a|b"); lo 1 (W1334 part O5c: the port type and the VEIP layout, which
 * omcid.sh read lower-cased) in any case — the word a reader takes is the row's own spelling (gk_enum_word), the form for a
 * program "enumi:a|b" · GKF_FLAG (W1280) a switch: "0" or "1" (arg "1": only "1" —
 * gpon.onu.disable_rx_los_status, whose off is the option removed), ON exactly when gk_flag() says so; its form for a program
 * is the enum's ("enum:0|1"), so LuCI's validator needs no kind · GKF_WORD one word, no blank (the boot splits a driver
 * argument on blanks) · GKF_TEXT printable text up to hi bytes · GKF_SAFE letters, digits and . _ @ : + = % , / ^ - up to hi ·
 * GKF_FILE a file name up to hi: printable, a blank inside it (none at either end), never '/', '.' or '..' — the name of a file of
 * the reader's directory (W1334 part O5c: the template step loads every such name its field holds, GK_MIB_FILE_MAX) · GKF_IDENT the identity grammar into hi bytes · GKF_SERIAL the GPON serial ·
 * GKF_PLOAM the PLOAM password (per gpon.onu.ploam_password_fmt) · GKF_OMCC an OMCC version omcid knows · GKF_UVLAN / GKF_TVLAN /
 * GKF_MGMT the local intent's three options · GKF_IPV4 an IPv4 address (lo 1: a /prefix allowed) · GKF_MAC six hex pairs, unicast
 * (omng_mac_check: not all zeros, not multicast / broadcast — every row is a netdev's MAC; N5) ·
 * GKF_A0 the SFP A0h field lo (sfp_img.h SFP_A0V_*) · GKF_BR the A0h bit rate · GKF_PERSONA auto, generic or a device name of the
 * INSTALLED persona library (the list the program set: gk_persona_devices_set below) — lo 1 (gpon.onu.persona alone, W1334 §5.6):
 * a custom profile section's name too (u_NAME, any well-formed one: whether the section exists is the resolver's to say) · GKF_MCVLAN the TV's delivery (TASKS #740:
 * omng_intent.c omcid_svc_intent_parse_mc, uvlan's grammar plus the word x — its form for a program is uvlan's with a third argument
 * "x" (W1437), so LuCI's validator needs no kind) ·
 * GKF_PROW (W1189) a LIST of
 * the owner's rows, arg the row kind ("quirk" "answer" "attr" "class" "fact": src/common/omng_prof_rows.h, THE grammar — gk_check
 * calls omng_prow_parse per item), hi the most items. A list reaches a C reader as its items joined by one space (no item holds a
 * blank), so a value here is one item or several separated by ONE space; `config_onu key_check` takes one KEY=ITEM line per
 * item and counts the items of all its lines for that key.
 * W1334 §5.6 (step 6) — THE CUSTOM PROFILE: a section `config profile 'u_NAME'` of /etc/config/gpon (u_ + 1 to 22 of a-z0-9_;
 * the prefix is reserved — no fixed section starts so, and the library refuses a device named u_…). Its options are rows under
 * the TYPE key gpon.@profile.OPTION, and gk_row() answers that row for gpon.u_NAME.OPTION (gk_profile_option), so every
 * validator knows a profile section's option by its name alone — no library and no UCI read. Its list kinds:
 * GKF_PCELL hi items, each COORD=VALUE — COORD a cell row of profile_fields.h PROFILE_FIELDS that is not common (C1: the six
 * common cells are set on the unit itself), VALUE in that row's form (THE validator by form, gk_form_check; a blank inside a
 * text written \x20, the identity grammar's own escape), never empty · GKF_PPOLICY hi items, each NAME=WORD — THE row
 * grammar's POLICY kind (omng_prof_rows.h: NAME a row of PROFILE_POLICY, WORD one of its words or a value of its form) ·
 * GKF_PROW arg "fact" with lo 1: the switches +LAYER.KIND (the row grammar's SWITCH kind). In these three a COORD, a NAME, a
 * LAYER.KIND pair is named at most once (gk_list_item_id; `config_onu key_check` over all the lines of one key too).
 * C2 (W1334 §5.6, the six common cells: "no value is 'not set'" — the option removed is): GKF_IDENT with lo 1 refuses a text
 * that decodes to zero bytes only (until step 6 a version whose first byte was 0x00 read as unset).
 * ⚠ A range here that is narrower than the reader's own is a decision with its reason in the meaning (the rogue repeat counts:
 *   7.5.1's gtc_cfg_set refuses anything but 1..3 with -5 and then stores nothing — DATA, its range check at +0x10..0x38,
 *   port_scoping/archive/2026-07_replan/CFG_SET_VALIDATION_SWEEP.md D37 and our drv_onu_gtc.c #FAITHFUL D61; the message ids
 *   land in 8-bit fields of GTC_RST_ROGUE, drv_onu_ll_gtc.c gtc_rogue_set).
 *
 * ⚠ Adding an option: a row here (gpon_keys_check.py fails otherwise) and its reader. A GK_DECL row changes what the ONU
 *   Configuration page says about the option (luci_apply_check.py T1-T8).
 */
#ifndef GPON_KEYS_H
#define GPON_KEYS_H

#include <stddef.h>
#include <stdbool.h>

#define GK_DECL   1u
#define GK_SECRET 2u
#define GK_LUCI   4u
#define GK_OLT    8u
#define GK_OWNER  16u

#define GK_PART "\f"
#ifdef GK_NO_TEXTS
#define GK_T(s) NULL
#else
#define GK_T(s) s
#endif

/* the kind and the side start at 1: a row that omits either is a finding (keys_test.c R) */
enum gk_kind { GKF_UINT = 1, GKF_NUM, GKF_ENUM, GKF_FLAG, GKF_WORD, GKF_TEXT, GKF_SAFE, GKF_FILE, GKF_IDENT, GKF_SERIAL, GKF_PLOAM,
	       GKF_OMCC, GKF_UVLAN, GKF_TVLAN, GKF_MGMT, GKF_IPV4, GKF_MAC, GKF_A0, GKF_BR, GKF_PERSONA, GKF_MCVLAN, GKF_PROW,
	       GKF_HEX, GKF_PCELL, GKF_PPOLICY, GKF_UCELL, GKF_A0BYTE };
enum gk_side { GKS_OLT = 1, GKS_ROUTER, GKS_MODULE };
enum gk_judge { GKJ_LINE = 0, GKJ_CREDENTIAL, GKJ_ROUTER, GKJ_TV, GKJ_REBOOT, GKJ_HOST };

struct gpon_key_bit {
	unsigned bit;
	const char *word;
	bool known;
	const char *src;
	const char *label, *detail, *when, *verify, *risk;
	const char *stage, *helps, *tech;   /*@ W1461 LR1: THE LAST-RESORT SETTINGS (above) */
	bool untested;
	const char *suggest;
};

struct gpon_key {
	const char *key;
	const char *trigger, *effect, *owner, *reader;
	unsigned flags;
	enum gk_judge judge;
	enum gk_kind kind;
	unsigned lo, hi;            /*@ GKF_UINT / GKF_NUM: the range · GKF_ENUM: lo 1 = in any case · GKF_TEXT / SAFE / FILE / IDENT: hi = the
				     * most bytes · GKF_A0: lo = the
				     * field · GKF_PROW / PCELL / PPOLICY: hi = the most items · GKF_IPV4: lo 1 = a /prefix allowed ·
				     * GKF_IDENT: lo 1 = never zero bytes only (C2) · GKF_PROW "fact": lo 1 = the switches +LAYER.KIND ·
				     * GKF_PERSONA: lo 1 = a custom profile section's name (u_NAME) is taken too ·
				     * GKF_UCELL: hi = the most items (W1446 ED1: the unit's own card values) */
	const char *arg;            /* GKF_ENUM: the values, '|' separated · GKF_FLAG: NULL ("0|1") or "1" · GKF_PROW: the row kind */
	const char *def;
	enum gk_side side;
	const char *meaning, *detail, *when, *verify, *risk, *also;
	const char *report;         /* a custom profile's option (gpon.@profile.*) only: its value's class in a report (COLUMNS) */
	const char *label;          /* the option's own label (gpon.onu.persona and the last-resort rows — the COLUMNS' label) */
	bool rescue;                /*@ W1461 LR1: THE LAST-RESORT SETTINGS (COLUMNS) */
	const char *stage, *helps, *tech;
	bool untested;
	const char *suggest;
};

/* the most bytes of gpon.onu.mib_file — the template step's field (omcid_config.h mib_uci holds one byte more, so
 * a longer text is read long enough for THE validator to refuse it, never loaded cut). The row states it as a number (the table's
 * source readers take literals: tools/gpon_keys_src.py); keys_test.c V holds the two equal */ /*@ W1334 part O5c */
#define GK_MIB_FILE_MAX 71u

#define GK_CO   "omci-utils-ng/src/config_onu/config_onu.c"
#define GK_KN   "omci-utils-ng/src/config_onu/co_knobs.c"
/* N3: THE MAC resolver every reader of an interface's MAC asks (config_onu, omcid, the monitor, unit_env) */
#define GK_MACH "omci-utils-ng/src/common/omng_mac_home.h"
#define GK_OMC  "omci-utils-ng/src/omcid/omcid_config.c"
#define GK_MON  "omci-utils-ng/src/monitor/mon_core.c"
#define GK_SFP  "omci-utils-ng/src/sfp_i2c/sfp_daemon.c"
#define GK_SFPIMG "omci-utils-ng/src/sfp_i2c/sfp_img.c"
#define GK_SFPI2C "omci-utils-ng/src/sfp_i2c/sfp_i2c.c"
/*@ TASKS #657 step B (W884 §4.3, W888): the boot-only options' ONE reader — `config_onu boot` (until the switch-over the init
 * scripts it replaced read them: onu.sh, lan.sh, lib/falcon.sh, sfp_eeprom_early, sfp_eeprom.sh — gone since the switch-over) */
#define GK_BOOT  "omci-utils-ng/src/config_onu/boot/cb_steps.c"
#define GK_LUCI_RPC "owrt:package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon"

extern const struct gpon_key GPON_KEYS[];
extern const unsigned GPON_KEYS_N;
extern const struct gpon_key_bit GK_IOP_BITS[];   /* the IOP mask's bits (the policy row iop_mask) */
/* defined by gpon_keys_table.c only when it was built WITH the texts (THE INSTANCE above) */
extern const char gk_texts_compiled[];

#ifdef GK_TABLE_DEFINE
const struct gpon_key GPON_KEYS[] = {
	/*@ ==== the LuCI declaration (GK_DECL, the order `apply_rules` has printed since TASKS #620) ==== */
	/*@ the MIB template and its transforms, the OMCI options omcid reads (TASKS #619: omcid itself; #620: re-read at reload) */
	/* the router point follows the OLT's plan — the type is what the OLT sees, not where services go */ /*@ TASKS #696 (W1089) */
	{ .key = "gpon.onu.uni_type", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Port type presented to the OLT"),
	  .helps = GK_T("The line registers, but the OLT refuses the module's Ethernet port."),
	  .tech = GK_T("Presents the Ethernet port as a PPTP Ethernet UNI (ME 11) or as a VEIP (ME 329), each with its own MIB template."),
	  .suggest = "me.uni_type",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_ENUM, .lo = 1u, .arg = "pptp|veip", .side = GKS_OLT,
	  .meaning = GK_T("How the Ethernet port is presented to the OLT: pptp (a PPTP Ethernet UNI) or veip (a virtual Ethernet interface); empty = the presented ONT model's, else pptp"),
	  .detail = GK_T("Whether the operator's own ONT is a fibre box with a separate router behind it, or one box that is both."
		  " Some OLTs expect one of the two and refuse the other: choose what the operator's ONT is.\nTechnical names:"
		  " PPTP (an Ethernet port, for a separate router) and VEIP (a virtual port inside a router box). Each has its"
		  " own MIB template; MIB Template (Expert mode) offers other operators' variants, and the MIB page shows the"
		  " one in use." GK_PART
		  "It changes only what the OLT sees; the services reach the router either way."),
	  .when = GK_T("the OLT refuses or retries the Ethernet port's entities (PPTP UNI ME 11 / VEIP ME 329) in doc:olt_asked; assistant "
		  "me.uni_type"),
	  .verify = GK_T("doc:olt_asked: no refusal of ME 11 / ME 329; doc:service_map services delivered"),
	  .risk = GK_T("re-registration (an attempt); it changes only what the OLT sees: the services reach the router on either type. "
		  "Under a model with its own MIB layout, the other type replaces that layout with the module's own (get profile: "
		  "the cells[] row shape.template, in_force.from); ignored with an explicit mib_file") },
	/*@ W1010: the Expert-mode MIB file selector writes it (luci.gpon mib_templates lists the files); "auto.ini" or empty = the
	 * automatic choice (omcid_config.c Phase 1). W1189 (§2 G5): the U-Boot variable mib_file is no longer read — this option is
	 * the template's one home (the U-Boot page names a variable still set as unused: co_uboot.c unused_variable) */
	{ .key = "gpon.onu.mib_file", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("MIB template"),
	  .helps = GK_T("The line registers, but the OLT keeps asking for parts this module does not have."),
	  .tech = GK_T("Loads another MIB template from /etc/mibs: another port numbering, other upstream schedulers or phone ports in the MIB the OLT uploads."),
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_FILE, .hi = 71u, .side = GKS_OLT,   /* (= GK_MIB_FILE_MAX: keys_test.c V) */
	  .meaning = GK_T("The OMCI MIB template omcid loads from /etc/mibs (a file name); empty or auto.ini = the presented ONT model's template, else the module's for the UNI type"),
	  .detail = GK_T("Each port type has one template that is used automatically. The other shipped templates are variants of"
		  " other operators' ONTs: another Ethernet port slot, other upstream schedulers, phone ports. Choose one only"
		  " when a setup guide for this line names it; the MIB page shows the template in use."),
	  .when = GK_T("the OLT expects another port numbering or scheduler set than the automatic template gives (unknown-instance refusals in"
		  " doc:olt_asked)"),
	  .verify = GK_T("state omcid.mib.template names the file; doc:olt_asked refusals fall"),
	  .risk = GK_T("re-registration (an attempt); a template whose ports or schedulers differ from what the OLT expects keeps services from"
		  " being set up") },
	{ .key = "gpon.onu.vendor_product_code", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_NUM, .lo = 0u, .hi = 65535u, .side = GKS_OLT,
	  .meaning = GK_T("Vendor product code reported in ONU2-G attribute 3 (ME 257.3, 0-65535 decimal or 0x hex); empty = preset or MIB template default"),
	  .detail = GK_T("Sets the 16-bit Vendor product code reported to the OLT in ONU2-G (ME 257 attribute 3), accepting decimal (e.g. 463) or hexadecimal with 0x prefix (e.g. 0x01cf).\nLeave empty to follow the selected ONT preset or MIB template."),
	  .when = GK_T("the OLT verifies ONU2-G attribute 3 against the operator's original ONT hardware code"),
	  .verify = GK_T("omci MIB ME 257 attribute 3 reports the configured value"),
	  .risk = GK_T("re-registration") },
	{ .key = "gpon.onu.omcc_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "registered", .label = GK_T("OMCC version"),
	  .helps = GK_T("The OLT switches the module off again and again shortly after registering it."),
	  .tech = GK_T("Sets the OMCC version the module reports in ONU2-G (attribute 2) and runs, for example 128 (0x80) instead of the model's or the maker's own."),
	  .suggest = "reg.deact_omcc",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_OMCC, .side = GKS_OLT,
	  .meaning = GK_T("The OMCI channel version omcid reports to the OLT (ONU2-G attribute 2); empty = what the presented ONT model or the serial's maker sends (a Huawei serial: 133, 0x85), else 160 (0xA0)"),
	  .detail = GK_T("The OMCI protocol version the module announces, as a decimal number. A version set here is announced and"
		  " also run by the module. Switched off, the model's or the maker's own is announced (Huawei: 133), else 160, and"
		  " the module runs 160, the G.988 baseline. 161-164 are later G.988 versions; 176-180 also announce the extended"
		  " message set. Run by the module, 161-164 and 177-180 add, among other things, IPv6 (MLD) multicast and, unless the"
		  " model states its own, ONU-G's logical ONU ID attributes in the upload; 128-134 and 150 (G.984.4) use the older"
		  " VLAN filter table, which for some operations filters one direction only.\nChange it only if the operator's own"
		  " ONT reports another value."),
	  .when = GK_T("the OLT stops OMCI right after reading ONU2-G, or the operator's device is known to report another version (a Huawei "
		  "serial: 133)"),
	  .verify = GK_T("get profile: the cells[] row omcc (in_force); state omcid.omcc_version"),
	  .risk = GK_T("re-registration (an attempt); a version the OLT does not handle can stop OMCI provisioning") },
	/*@ W1462 AO2: THE OMCC VERSION LEARNED ON THIS LINE — the MODULE's own home, never the owner's option above: written only by
	 * the Connection assistant's repair (fixes.uc auto, through the journal's trial; CODES.md §9), read by omcid's ONE resolver
	 * as the layer under the owner (his option, his custom profile's switch) and over the model and the family; `for` stamps the
	 * model it was learned under (another model in force: not applied, omcid.json omcc_version.learned.state), `was` the
	 * version the OLT kept switching off. No page writes them (no GK_LUCI); the owner takes it back with the assistant's Undo */
	{ .key = "gpon.onu.omcc_learned", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_OLT, .kind = GKF_OMCC, .side = GKS_OLT,
	  .meaning = GK_T("The OMCC version the module learned on this line (its own repair); under the owner's own, over the model's"),
	  .when = GK_T("the module's own (omci_assist auto)"),
	  .verify = GK_T("doc:omcid omcc_version.learned"),
	  .risk = GK_T("re-registration (an attempt)") },
	{ .key = "gpon.onu.omcc_learned_for", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_OLT, .kind = GKF_WORD, .side = GKS_OLT,
	  .meaning = GK_T("The model omcc_learned was learned under; another model in force: not applied"),
	  .when = GK_T("the module's own"), .verify = GK_T("doc:omcid omcc_version.learned.for"), .risk = GK_T("none of its own") },
	{ .key = "gpon.onu.omcc_learned_was", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = 0, .kind = GKF_OMCC, .side = GKS_MODULE,
	  .meaning = GK_T("The OMCC version the OLT kept switching off before omcc_learned (shown only)"),
	  .when = GK_T("the module's own"), .verify = GK_T("doc:omcid omcc_version.learned.was"), .risk = GK_T("none: shown, never applied") },
	{ .key = "gpon.onu.pon_slot", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Ethernet port slot"),
	  .helps = GK_T("The line registers, but the OLT looks for the Ethernet port in another place."),
	  .tech = GK_T("Moves the Ethernet port and the entities of its slot (ME 11, 329, 264 and the related ones) from slot 1 (0x01PP) to the given slot in the MIB the OLT uploads."),
	  .suggest = "me.unknown_instance",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_NUM, .hi = 255u, .side = GKS_OLT,
	  .meaning = GK_T("The slot number of the Ethernet port in the MIB the OLT reads; empty = the template's (slot 1)"),
	  .detail = GK_T("The OLT finds the module's Ethernet port by an address: the slot it sits in and the port on that slot — slot 1, port 1 "
		  "here. Operators whose own ONTs number the port differently (slot 10 is common) look for it there. The services reach "
		  "the router either way: only what the OLT sees changes.\nLeave it empty unless the Connection page says the OLT "
		  "requested another slot; it then names the number to enter.\nThe number is written into the MIB file omcid loads (the "
		  "Ethernet port, its card and its downstream queues)."),
	  .when = GK_T("the assistant reports me.unknown_instance with a slot: the OLT addresses the Ethernet port at another slot (10 is "
		  "common)"),
	  .verify = GK_T("doc:olt_asked: no unknown-instance answers for the port's entities"),
	  .risk = GK_T("re-registration (an attempt)") },
	{ .key = "gpon.onu.veip_layout", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("VEIP layout"),
	  .helps = GK_T("The line registers, but the OLT looks for the virtual port at slot 14."),
	  .tech = GK_T("With a VEIP and the automatic template, numbers the VEIP (ME 329) 0x0E01 and sets its TCP/UDP config pointer to 0xFFFF."),
	  .untested = true,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_ENUM, .lo = 1u, .arg = "stock|prx126", .side = GKS_OLT,
	  .meaning = GK_T("With uni_type veip and no mib_file: stock (VEIP 0x0101) or prx126 (the 8311 / PRX126 shape, slot 14)"),
	  .detail = GK_T("How the OLT finds the virtual port (VEIP).\nStock: slot 1 (0x0101), as in the original firmware.\nPRX126 /"
		  " 8311: slot 14 (0x0e01), as on the WAS-110 module with the 8311 firmware. Choose it only when the"
		  " operator's line expects that module.\nThe services reach the router either way; only what the OLT sees"
		  " changes. Ignored when a MIB template is chosen explicitly; \"Ethernet Port Slot\" below, when set, gives"
		  " the slot instead of 14."),
	  .when = GK_T("uni_type veip, no mib_file, and the OLT addresses the VEIP at slot 14 as on a WAS-110 / 8311 module (assistant "
		  "me.unknown_instance)"),
	  .verify = GK_T("get profile: the cells[] row shape.veip_layout (in_force); get doc:owner: its changes[] row (state unused) says why it does not apply; "
		  "doc:olt_asked: no unknown-instance answers"),
	  .risk = GK_T("re-registration (an attempt); ignored with an explicit mib_file, uni_type pptp or a model's own MIB layout; the "
		  "services reach the router either way") },   /*@ TASKS #517 */
	/* the IP host config data (ME 134) instances in omcid's MIB — the added ones change the MIB upload */ /*@ W866 (TASKS #633 MT1) */
	{ .key = "gpon.onu.ip_hosts", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("IP hosts offered"),
	  .helps = GK_T("The line registers, but the OLT keeps retrying settings for more internet connections than the module offers."),
	  .tech = GK_T("Adds IP host config data instances (ME 134) to the MIB the OLT uploads, up to 10; the module runs no interface on the added ones."),
	  .untested = true, .suggest = "me.ip_hosts",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_UINT, .lo = 1u, .hi = 10u, .side = GKS_OLT,
	  .meaning = GK_T("How many IP host instances (ME 134) the module offers the OLT; empty = 1"),
	  .detail = GK_T("Some OLTs (ZTE) provision several internet connections on the ONT, one per IP host. This module offers one; it answers "
		  "for the extra ones as the device it presents would, and the Connection page offers the number when it matters.\n"
		  "The extra IP hosts only answer the operator: the module runs no connection on them, the router does."),
	  .when = GK_T("the OLT provisions several IP hosts (ZTE) and refuses or retries ME 134 instances (assistant me.ip_hosts)"),
	  .verify = GK_T("get me:134; doc:olt_asked: no refusal of ME 134"),
	  .risk = GK_T("re-registration (an attempt); the added instances change the MIB the OLT uploads") },
	/* what omcid does with an OLT-pushed software image; applied inside the re-registration */ /*@ TASKS #622 (D36) */
	{ .key = "gpon.onu.olt_fw_download", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "pretend|refuse", .def = "pretend|", .side = GKS_OLT,
	  .meaning = GK_T("What omcid does with a firmware image the OLT pushes: pretend (keep it in RAM, never install it, report it running) or refuse"),
	  .detail = GK_T("Some operators push their own firmware to the module. This firmware never installs it: the current firmware"
		  " and settings are kept.\nDownload and keep it (default): the module checks the download and keeps a copy in"
		  " memory when there is room; it can be downloaded from the Connection page. When the OLT then requests that"
		  " it start, the module reports the new version, so the OLT does not send it again. Nothing is written to"
		  " flash.\nRefuse: the module reports the download as failed; some OLTs then resend it repeatedly."),
	  .when = GK_T("the OLT keeps pushing a firmware image (doc:olt_requests sw_download)"),
	  .verify = GK_T("doc:olt_requests sw_download.mode"),
	  .risk = GK_T("refuse: some operators then send it again and again; pretend (the default) reports it running so the OLT stops. Neither"
		  " installs it") },
	/*@ W1451 FWB: the version ME 7 reports for the image the OLT last pushed, when the module could not read it (or reads it wrong) */
	{ .key = "gpon.onu.olt_fw_version", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Firmware version to report"),
	  .helps = GK_T("The OLT pushes the same firmware to the module again and again."),
	  .tech = GK_T("Sets the version the software image (ME 7) reports for the image the OLT last pushed, where the version read from the image is missing or wrong."),
	  .flags = GK_DECL | GK_OLT | GK_LUCI, .kind = GKF_IDENT, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the module reports for the firmware the OLT last pushed (ME 7, 14 bytes); empty = the version read from the image"),
	  .detail = GK_T("When the operator pushes a firmware, the module reads its version from the image where it can and reports it"
		  " to the OLT, as the operator's ONT would after installing it. When the version could not be read (the Connection"
		  " page says so), or reads wrong, enter the version that firmware reports on the operator's own ONT. It applies at"
		  " once to the image the OLT last pushed, and to the next push.\n\"\\xHH\" writes a byte that cannot be typed."),
	  .when = GK_T("the OLT pushed a firmware whose version the module could not read (doc:olt_requests sw_download.version_source null, version_why says why)"),
	  .verify = GK_T("doc:olt_requests sw_download.version_source owner; get me:7"),
	  .risk = GK_T("a version the OLT does not expect makes it push the firmware again") },
	/* what the module does with the power-saving mode the OLT sets in ME 336: the OLT reads its own setting back under both
	 * values, and what ME 336 advertises (its capability) is the model's under both; only what the driver is handed differs
	 * (omcid_me_equip.c, the one rule of both layouts). Live: a change tells the driver at once (never: mode 0; olt: the mode the
	 * OLT set, if any). The two parts of the detail are the two values' texts, in the order of arg: ONU Configuration ›
	 * Advanced shows them as the field's two choices */ /*@ TASKS #884 (the owner, 2026-12-07) */
	{ .key = "gpon.onu.power_saving", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .label = GK_T("Power saving"),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "never|olt", .def = "|never", .side = GKS_OLT,
	  .meaning = GK_T("What the module does with the power-saving mode the OLT sets (ME 336 attribute 2): never (stays awake; the mode is stored and read back as written) or olt (the mode is used); empty = never"),
	  .detail = GK_T("Never (the default): the module stays awake whatever the OLT asks." GK_PART
		  "Follow the OLT: the module uses the power-saving mode the OLT sets. Untested on our lines."),
	  .when = GK_T("the owner wants the module to doze or sleep as the OLT sets it; omcid's log says \"The OLT set power saving (mode N)\" at each Set of ME 336"),
	  .verify = GK_T("get me:336 (attribute 2: the OLT's mode, as written, unchanged by the switch); omcid's log says \"Power saving switched to\" at the Save & Apply, and each later Set of ME 336 names the value in force"),
	  .risk = GK_T("olt: the module dozes or sleeps when the OLT sets a mode (1 doze, 2 cyclic sleep, 4 watchful sleep) — untested on our lines; a module that does not wake when the OLT expects it can lose the line. never changes nothing the OLT reads") },
	/*@ W1451 FWC: where each firmware the OLT pushes is handed as it arrives (the sink's service, /etc/init.d/olt_image_sink, and
	 * `omng olt_image sink`, which read it). An ftp URL may carry a password: a report blanks the value in both consent modes
	 * (pon_watch.c CRED_KEYS); it is no GPON credential, so not GK_SECRET (keys_test R) */
	{ .key = "gpon.onu.olt_image_sink", .trigger = "change", .effect = "live", .owner = "olt_image",
	  .reader = "omci-utils-ng/src/olt_image/olt_image.c",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_SAFE, .hi = 200u, .side = GKS_MODULE,
	  .meaning = GK_T("Where each firmware the OLT pushes is sent while it arrives: tcp://HOST:PORT, tftp://HOST[:PORT][/NAME] or ftp://[USER:PASS@]HOST[:PORT][/PATH]; empty = not sent"),
	  .detail = GK_T("The module never installs a firmware the operator pushes. With this set, it sends each one, as it arrives,"
		  " to a computer you choose: tcp://HOST:PORT (a listener such as nc -l PORT > image.bin), tftp://HOST/NAME (a TFTP"
		  " server that accepts uploads) or ftp://USER:PASS@HOST/DIR/ (an FTP server). Any size works: nothing has to fit in"
		  " the module's memory. The computer must be listening before the push starts. The Connection page shows how the"
		  " last one went. Empty (default): nothing is sent; the firmware can still be fetched with ssh root@MODULE omng"
		  " olt_image follow --wait > image.bin."),
	  .when = GK_T("the owner wants a copy of every firmware the operator pushes, including ones larger than the module's memory"),
	  .verify = GK_T("doc:olt_requests sw_download.sink (state waiting, then sending / done; error says why)"),
	  .risk = GK_T("none on the line: the push is answered as before whatever happens to the copy; the target and any password are stored on the module") },
	/*@ identity (D17): omcid reads each from the config ITSELF and sets the attribute (TASKS #621 Step 3, W797: omcid_config.c
	 * ident_resolve; no EEPROM hand-over, no answer rule); a change re-registers only when what omcid presents moves
	 * (omcid_reload.c ident_plan). config_onu still writes vendor / equipment id into the EEPROM: the #559 anchor + the host's view */
	{ .key = "gpon.onu.vendor_id", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 4u, .side = GKS_OLT,
	  .meaning = GK_T("The vendor id the OLT reads (ONU-G, 4 bytes); \\0 = a zero byte, \\xHH = any byte; empty = the module's own"),
	  .detail = GK_T("The maker code the OLT reads, for example HWTC (Huawei), ALCL (Nokia/Alcatel-Lucent) or ZTEG (ZTE). Where to"
		  " find it: the first 4 letters of the serial number on the operator's ONT. Switched off, the model's value is"
		  " sent.\n\"\\xHH\" writes a byte that cannot be typed; \"\\0\" pads at the end."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row vendor_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes "
		  "part in choosing the device the module answers as") },
	{ .key = "gpon.onu.equipment_id", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 20u, .side = GKS_OLT,
	  .meaning = GK_T("The equipment id the OLT reads (ONU2-G, 20 bytes), in the identity grammar (\\0, \\xHH)"),
	  .detail = GK_T("The model name the OLT reads; some OLTs serve only their own models. A model the module knows also chooses"
		  " how it answers the OLT. Where to find it: on the sticker of the operator's ONT, for example HG8245H. Up to 20"
		  " characters; switched off, the model's value is sent.\n\"\\xHH\" writes a byte that cannot be typed; \"\\0\""
		  " pads at the end."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row equipment_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes "
		  "part in choosing the device the module answers as") },
	{ .key = "gpon.onu.ont_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The hardware version the OLT reads (ONU-G version, 14 bytes), in the identity grammar (\\0, \\xHH)"),
	  .detail = GK_T("The hardware version the OLT reads. Where to find it: on the web page of the operator's ONT, under Device"
		  " Information. Up to 14 characters; switched off, the model's value is sent.\n\"\\xHH\" writes a byte"
		  " that cannot be typed; \"\\0\" pads at the end."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row ont_version (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	/*@ (W1189 §2 G4: the switch of the two software versions is retired — a version typed applies; THE
	 *  migration table deletes the switch, and a version stored while it was off, from a kept configuration) */
	{ .key = "gpon.onu.omcid_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the OLT reads for image 0 (ME 7, 14 bytes), and for image 1 when omcid_version2 is empty; with a value image 0 is also presented as the running and committed one, whichever slot this module runs; empty = the presented ONT model's, else omcid's own"),
	  .detail = GK_T("The software version the OLT reads; some OLTs accept only their own ONTs' versions. Where to find it: on the"
		  " web page of the operator's ONT, next to \"Software version\", for example V5R019C10S125. Up to 14"
		  " characters; switched off, the model's value is sent.\n\"\\xHH\" writes a byte that cannot be typed; \"\\0\""
		  " pads at the end."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row sw_version_0 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	{ .key = "gpon.onu.omcid_version2", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the OLT reads for image 1 (ME 7, 14 bytes); empty = omcid_version, else the presented ONT model's"),
	  .detail = GK_T("Some operators also check the second software image. Enter the second version the operator's ONT reports;"
		  " switched off, the model's value is sent.\n\"\\xHH\" writes a byte that cannot be typed; \"\\0\" pads at the"
		  " end."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row sw_version_1 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	/*@ (W1334 §5.6 step 6, part O2: gpon.onu.tm_option and gpon.onu.ident_pad are read no more — the traffic management option is
	 * the custom profile's cell 256.4, and a value is typed with its own padding: the model's padding applies to what it leaves
	 * unfilled. Removing them from a kept configuration is the first-boot cleaner's, gpon_config_migrate) */
	/*@ W1153 (the user, 2026-11-07: the persona "must always be visible and overridable in Expert mode"): the stock ONT the module
	 * answers the OLT as — empty / auto = the identity's device (else the serial maker's stack), generic = no device, a device
	 * name of the installed persona library (shipped, or a local profile x_…) = that device. omcid reads it at every load; a
	 * change re-registers when the device in force moves (omcid_reload.c, by effect), like the identity options it stands beside.
	 * IN A REPORT (W1334 part G1b, COLUMNS `report`) its class is the VALUE's: a custom profile's name (u_NAME, made from the
	 * owner's label) is personal — masked without consent wherever it stands, whether or not its section exists —, a library
	 * model's name, auto and generic diagnostic */
	{ .key = "gpon.onu.persona", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_PERSONA, .lo = 1u, .side = GKS_OLT,
	  .meaning = GK_T("The stock ONT the module answers the OLT as: empty or auto = the device the vendor id and equipment id name (none named: the answers of the serial's maker), generic = no device (the serial maker's answers only), a device of the persona library (a shipped one, or an imported profile named x_…), or a custom profile of this unit (a section u_NAME: the model it is made on, with its values over that model's)"),
	  .detail = GK_T("Automatic chooses the model from the Vendor ID and Equipment ID, and the module answers the OLT as that"
		  " model does. Choose another only if the OLT refuses the module with the automatic choice.\nA model whose"
		  " IDs differ from the ones on this tab may itself be refused."),
	  .when = GK_T("the OLT refuses the module with the automatic choice (doc:olt_asked refusals, omci.reset_loop), or get profile: "
		  "base.identity_match is false"),
	  .verify = GK_T("get profile: base (name, by) and base.identity_match; doc:olt_asked refusals fall after the re-registration"),
	  .risk = GK_T("re-registration (an attempt); a device whose vendor id and equipment id are not the configured ones may make the OLT "
		  "refuse the module"),
	  /*@ (W1334 K2c: the label, the one row that has one — the first-boot notice names this option as the place its old setting
	   * moved to; ONU Configuration's field is titled so) */
	  .label = GK_T("The operator's ONT model") },
	/*@ W1446 ED1 (4), ED3 (TASKS #871): THE UNIT'S OWN CARD VALUES — the card identity a stock ONT holds PER UNIT (its cardholders'
	 * equipment ids, its circuit packs' serial, version, vendor id and equipment id). Its ONE home is this option of the unit's own
	 * section — never a custom profile's, never in an exported document (the profile Share and the export scan search for its values
	 * as for the serial: src/profile/profile.c). omcid reads it at every load and shows each value, at the OMCI boundary, on ANY
	 * instance of its class the model in force presents, over what the model states there (ED3: the six kinds are the definition —
	 * no row's per_unit mark is asked; omcid_present.c THE UNIT'S OWN VALUES); a value whose card is not presented is set aside and
	 * counted (omcid unit_cells: the editor's read). IN A REPORT: personal — the logger learns every item's value and masks it
	 * without consent (gpon-pon-watch pon_watch.c unit_cell_item; a card's vendor id stays, D40). GK_LUCI: the ONT Profile page
	 * writes it (profile.js PROFILE_OPTS: the identity a file of the original ONT shows, and the editor's own rows). No GK_DECL */
	{ .key = "gpon.onu.unit_cell", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_LUCI | GK_OLT, .kind = GKF_UCELL, .hi = 48u, .side = GKS_OLT,
	  .meaning = GK_T("The card identity of the operator's ONT, one value per item: CLASS.INSTANCE.ATTR=VALUE — a cardholder's (5) expected or actual equipment id (4, 5: 20 bytes) or a circuit pack's (6) serial number (3: 8 bytes), version (4: 14), vendor id (5: 4) or equipment id (9: 20), each coordinate at most once, VALUE in the identity grammar (\\0, \\xHH; a blank written \\x20). Shown to the OLT on that card wherever the model in force presents it, over the model's value; a card it does not present: set aside"),
	  .when = GK_T("the OLT reads the cards (ME 5 / ME 6: a Get or the MIB upload) and then refuses the module, and the operator's ONT's "
		  "card values are known"),
	  .verify = GK_T("omcid's log: \"The unit's own card values: K of N shown\" after the re-registration; doc:olt_asked shows the OLT going "
		  "on past the card reads"),
	  .risk = GK_T("re-registration (an attempt); the values are this unit's own and never leave it in an exported profile") },
	/*@ W1334 §5.6 (step 6): THE CUSTOM PROFILE's options — one row per option under the TYPE key gpon.@profile.OPTION, which
	 * gk_row() answers for gpon.u_NAME.OPTION (the section's name alone says what it is: no library, no UCI read). Only the
	 * section gpon.onu.persona names is read, by omcid's resolver (omcid_config.c reads every option; the resolver judges each
	 * item, omcid_profile.c); none is shipped. W1334 §5.6 (step 6, part O3): THE OWNER'S CHANGES over the model in force are
	 * here and nowhere else — the answer policy, the card identity, the IOP mask and Dying Gasp as items of `policy`, the class
	 * set, the class facts and the fixed answers as `class` / `attr` / `answer` (THE row grammar, src/common/omng_prof_rows.h),
	 * the evidence switches as `fact`; the r683 options that said them (gpon.onu.persona_quirk, persona_accept, persona_fact,
	 * persona_class, persona_attr, persona_answer, persona_dying_gasp, cp_hw_ver_sync, omci_iop_mask) are read no more and the
	 * first-boot cleaner removes them. No GK_DECL: a section's name is no fixed key of LuCI's declaration. No GK_LUCI since r695
	 * (W1446 ED2): the ONT Profile page saves a custom profile as its DOCUMENT (luci.gpon profile_doc_put, installed as x_NAME) and
	 * writes no option of a u_NAME section — it reads one (as its resolve) and deletes it when its document is saved */
	{ .key = "gpon.@profile.label", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_TEXT, .hi = 64u, .side = GKS_MODULE,
	  .report = "personal",
	  .meaning = GK_T("The custom profile's name as the pages show it (printable text, up to 64 characters); the OLT never reads it") },
	{ .key = "gpon.@profile.base", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PERSONA, .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The model the custom profile is made on: auto (the model the vendor id and equipment id name), generic (no model) or a device of the persona library; never another custom profile") },
	{ .key = "gpon.@profile.cell", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PCELL, .hi = 32u, .side = GKS_OLT,
	  .report = "cell",
	  .meaning = GK_T("Values the OLT reads that replace the model's, one per item: COORD=VALUE, COORD a cell of the identity that is not set on the unit itself (257.3, 7.0.5), each at most once, VALUE in that cell's form (a blank written \\x20)") },
	{ .key = "gpon.@profile.class", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "class", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Whether the model has a class, one per item: CLASS=absent or CLASS=present") },
	{ .key = "gpon.@profile.attr", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "attr", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The access of one attribute as the model has it, one per item: CLASS.N=r, rw, absent or present") },
	{ .key = "gpon.@profile.answer", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "answer", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Fixed answers, one per item: CLASS.ACTION[.INSTANCE][/MASK]=RESULT answers the OLT's matching request (/MASK: that attribute mask only) with RESULT before anything else, nothing carried out (0 = done)") },
	{ .key = "gpon.@profile.policy", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PPOLICY, .hi = 20u, .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The answer policy and the settings that replace the model's, one per item: NAME=WORD, NAME a row of the answer policy (unknown_class, unsupported, card_identity, iop_mask, dying_gasp, …), each at most once, WORD one of its words or a number in its range") },
	{ .key = "gpon.@profile.fact", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 16u, .arg = "fact", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Evidence switches, one per item: +LAYER.KIND applies what the model or the family holds of a fact kind or a cell, not yet confirmed; -LAYER.KIND sets it aside; LAYER model or family, each pair at most once") },
	/*@ (TASKS #672, W975 — W970 §1.5: the compatibility engine's switches gpon.onu.engine / engine_auto are retired with its
	 *  automatic tier, D11; THE migration table's RETIRED rows delete them from a kept configuration — W1133) */
	/*@ LOID: config_onu persists (EEPROM + env: the #559 anchor, the host's A2 view); omcid reads the option FIRST (DECISIONS D37,
	 * W804: omcid_config.c cred_field — an absent one reads the env, a host-written LOID) and its re-registration plan for the
	 * pair is the daemon's (omcid_main.c plan_loid, what the build presented), so the reader named here stays config_onu (K4
	 * reads omcid_reload.c's plan) */
	{ .key = "gpon.onu.omci_loid", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_SAFE, .hi = 24u, .side = GKS_OLT,
	  .meaning = GK_T("The LOID (logical ONU id) for an OLT that authenticates by LOID: up to 24 letters, digits or . _ @ : + = % , / ^ -"),
	  .detail = GK_T("The Logical ONU ID, used by OLTs that authenticate by LOID instead of (or in addition to) the SN — common with some "
		  "operators in Asia. Copy it from the operator's original ONT or provisioning data.\n"
		  "Leave empty if the operator authenticates by SN or PLOAM password: a LOID set here is always sent to the OLT. Up to 24 "
		  "characters."),
	  .when = GK_T("the OLT refuses the LOID: doc:olt_requests logical_id_check (assistant id.loid)"),
	  .verify = GK_T("doc:olt_requests logical_id_check reports success and services are set up (doc:service_map)"),
	  .risk = GK_T("counts as an attempt; a wrong LOID keeps the services from being set up") },
	{ .key = "gpon.onu.omci_lpwd", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_SAFE, .hi = 12u, .side = GKS_OLT,
	  .meaning = GK_T("The LOID password: up to 12 letters, digits or . _ @ : + = % , / ^ -"),
	  .detail = GK_T("The LOID password (also called check code). Only used together with LOID authentication. Up to 12 characters."),
	  .when = GK_T("the OLT refuses the LOID and its password: doc:olt_requests logical_id_check (assistant id.loid)"),
	  .verify = GK_T("doc:olt_requests logical_id_check reports success"),
	  .risk = GK_T("counts as an attempt; a wrong password keeps the services from being set up") },
	{ .key = "gpon.onu.omci_psk", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_TEXT, .hi = 63u, .side = GKS_OLT,
	  .meaning = GK_T("The G.988 ME 332 pre-shared key: auto, printable ASCII, or 32 hexadecimal digits; empty disables enhanced security control"),
	  .detail = GK_T("Enables the G.988 enhanced security control three-step authentication. auto derives the 16-byte key from LOID, LOID password or serial number; a 32-digit hexadecimal value supplies the key directly. Leave empty unless the OLT requests ME 332."),
	  .when = GK_T("the OLT writes ME 332 during registration"),
	  .verify = GK_T("ME 332 attribute 9 reports authentication success and provisioning continues"),
	  .risk = GK_T("counts as an attempt; a wrong PSK fails mutual authentication and can cause deactivation") },
	/*@ (TASKS #672, W975: gpon.onu.iopmask, the VLAN recipes' switch — "VLAN Rules (Interoperability Mode)" on the page, NOT the
	 *  old name of omci_iop_mask — is retired with the recipe executor; a RETIRED row of THE migration table since W1133) */
	/*@ omcid applies these at once (#620: omcid_dbg_level_set = the pipe's `dls`, 0..4; the log target reopened) */
	{ .key = "gpon.onu.omci_log_level", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_UINT, .hi = 4u, .def = "|3", .side = GKS_MODULE,
	  .meaning = GK_T("omcid's log level: 0 everything, 1 details, 2 warnings and errors, 3 errors only (the default), 4 off"),
	  .detail = GK_T("Detail of the OMCI log: 0 = everything, 3 = errors only (the default), 4 = off. Lower levels fill the log"
		  " in RAM; use 0-1 only while troubleshooting."),
	  .when = GK_T("omcid's own messages are needed to explain a fault (3, the default, logs errors only); the owner sets it on the "
		  "LuCI PON Logger page, card OMCI log (Expert mode)"),
	  .verify = GK_T("doc:omcid log.level; get file:/tmp/log/omcid_debug"),
	  .risk = GK_T("0-1 fill the log in RAM fast: set 3 again after the trouble-shooting") },
	{ .key = "gpon.onu.omci_log_to_console", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = omcid's log also goes to the serial console"),
	  .detail = GK_T("Sends the OMCI log (the GPON service's) to the serial console instead of /tmp/log/omcid_debug. Without a"
		  " serial console the log stays in /tmp/log/omcid_debug and the system log."),
	  .when = GK_T("only with a serial console attached, to read omcid's log there; the owner sets it on the LuCI PON Logger page, card "
		  "OMCI log (shown while the serial console is on)"),
	  .verify = GK_T("doc:omcid log.target"),
	  .risk = GK_T("1 sends the log to the console and none to the file: set 0 or remove the option to undo") },
	/* the boot's recovery window: the PON line held down after the boot's first omcid start (config_onu/co_hold.h) */
	{ .key = "gpon.onu.failsafe_delay", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = "owrt:package/gpon/gpon-stack-config/files/etc/init.d/omcid.sh",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_UINT, .hi = 3600u, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("Seconds the PON line stays down after a start while the LAN, SSH and the web interface work (a recovery window; at least 5)"),
	  .detail = GK_T("The module stays off the operator's network for this many seconds after boot. Use this time to undo a setting on"
		  " this page that caused the OLT to reject or disconnect the module.\nApplies from the next boot."),
	  .when = GK_T("a setting may make the OLT reject or disconnect the module, and a window to undo it at boot is wanted"),
	  .verify = GK_T("get uci:gpon.onu.failsafe_delay; it applies from the next boot"),
	  .risk = GK_T("the module stays off the operator's network for that long after every boot") },
	/*@ the OMCI recording (TASKS #486 P1/P6): omci_ngd re-reads it on SIGHUP */
	/*@ TASKS #632 N2.6: OUR omcid's own log follows it (TASKS #672, W975: read at omcid's start and at every reload — the policy
	 * stage's 2-s look at /etc/config/gpon went with the rules; omci_ngd only shows it) */
	{ .key = "gpon.onu.omci_record", .trigger = "change", .effect = "live", .owner = "omcid", .reader = "omci-utils-ng/src/omcid/omcid_main.c",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "0|1|no|yes|off|on|false|true|disabled|enabled", .def = "|1|yes|on|true|enabled", .side = GKS_MODULE,
	  .meaning = GK_T("Keep the recent OMCI messages in memory (on by default); 0, no, off, false or disabled = off"),
	  .detail = GK_T("Every message exchanged with the OLT is kept in full, with its time, in a 128 KiB log in RAM, lost at"
		  " reboot. The Connection and MIB pages read it.\nReports and recordings \"for sharing\" always leave out the"
		  " serial number, the LOID and the passwords; without consent to personal data, reports also mask identity"
		  " and address values and keep the service structure."),
	  .when = GK_T("an OMCI exchange must be read (trace rc 7 = the recording is off); the owner sets it on the LuCI PON Logger page, "
		  "card OMCI log (Expert mode)"),
	  .verify = GK_T("omng agent trace --last 10 answers"),
	  .risk = GK_T("128 KiB of RAM while on") },
	/*@ (TASKS #672, W975: gpon.onu.olt_vendor — the OLT maker the rules saw before the OLT named itself — is retired with the
	 *  rules engine) */
	/* config_onu reconciles network.mgmt on every apply + at boot; netifd applies it */ /*@ TASKS #604 (W779) */
	{ .key = "gpon.onu.mgmt_vlan", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .rescue = true, .stage = "service", .label = GK_T("Management VLAN"),
	  .helps = GK_T("The line is registered, but no service starts until the module itself has an address on a management VLAN."),
	  .tech = GK_T("Terminates the given VLAN on the module with a DHCP client of its own, apart from the router's traffic."),
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_MGMT, .side = GKS_OLT,
	  .meaning = GK_T("The management VLAN the module terminates itself (1-4094, an interface with a DHCP client); empty = none"),
	  .detail = GK_T("Some operators run a separate management VLAN on the line and give internet service only once the module"
		  " has an address on it. Enter that VLAN here (not the internet VLAN): the module requests an address on it"
		  " itself, and the router's traffic is not affected.\nSet it here, not under Network › Interfaces (changes"
		  " made there are reverted). Leave empty to turn it off."),
	  .when = GK_T("the operator grants internet only once the module has an address on its management VLAN (assistant mgmt.*; inspect -- "
		  "mgmt_probe --json)"),
	  .verify = GK_T("inspect -- mgmt_probe --json reads working; doc:service_map the management service"),
	  .risk = GK_T("it creates a host-side interface (also=): a wrong VLAN can take traffic away from the router; use --heartbeat"),
	  .also = GK_T("config_onu creates the network interface mgmt (device @host, a DHCP client, firewall zone wan); "
		  "clearing the option removes it") },
	{ .key = "gpon.onu.mgmt_mac", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_MAC, .side = GKS_OLT,
	  .meaning = GK_T("Custom MAC address for the module's management/IP-host interface (synced to network.host_dev.macaddr); empty = keep default") },
	{ .key = "gpon.onu.host_vlans", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_TEXT, .hi = 64u, .side = GKS_OLT,
	  .meaning = GK_T("Comma-separated PON VLAN IDs (1-4094, up to 8, e.g. 41,45) exposed as 802.1Q virtual NICs host.<vid> on the module for local PPPoE/DHCP/TR-069; empty = none") },
	{ .key = "gpon.onu.lct_vlan", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_MGMT, .side = GKS_ROUTER,
	  .meaning = GK_T("Local management (LCT) VLAN ID on the router-side SFP port (1-4094); empty = untagged only") },
	{ .key = "gpon.onu.lct_vlan_mode", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "extra|replace", .def = "|extra", .side = GKS_ROUTER,
	  .meaning = GK_T("How LCT VLAN is attached: extra = add separate lct_vlan interface; replace = hardware tagged-only lct0") },
	{ .key = "gpon.onu.lct_vlan_proto", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "dhcp|static", .def = "|dhcp", .side = GKS_ROUTER,
	  .meaning = GK_T("Addressing protocol for the extra lct_vlan interface: dhcp or static") },
	{ .key = "gpon.onu.lct_vlan_ipaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_IPV4, .lo = 1u, .side = GKS_ROUTER,
	  .meaning = GK_T("Static IPv4 address with optional /prefix for the extra lct_vlan interface") },
	{ .key = "gpon.onu.lct_vlan_gateway", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_IPV4, .side = GKS_ROUTER,
	  .meaning = GK_T("Optional IPv4 gateway for the extra static lct_vlan interface") },
	/*@ the EEPROM monitor (a module of omci_ngd since TASKS #657 C6, W933) re-reads these on an sfp_eeprom commit: omci_ngd's
	 * procd trigger runs `/etc/init.d/omci_ngd sfp_reload` (its old SIGHUP; /etc/init.d/gpon's reload until C6, sfp_eeprom.sh's
	 * until TASKS #657 step B) */
	{ .key = "sfp_eeprom.default.allow_host_boot_env", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFP,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the router may change the module's boot settings through the EEPROM"),
	  .detail = GK_T("A host router can send commands through the module's EEPROM (time of day, serial console). Some of them"
		  " would also change how the module boots.\nOff (default): the module applies the rest, refuses the boot"
		  " changes and logs that it did. On: it applies those too."),
	  .when = GK_T("doc:sfp_i2c env.refused grows: the router sent a time-of-day or serial-console command whose boot loader change "
		  "was refused, and the owner wants it applied"),
	  .verify = GK_T("doc:sfp_i2c policy.allow_host_boot_env; env.refused stops growing"),
	  .risk = GK_T("on: the router can change the boot loader's asc0 / preboot; a console on the SFP pins makes some routers drop the "
		  "port (gpon.onu.asc)") },
	/* IO4: the SFF-8472 A0h vendor fields the HOST reads (the host reads A0h when the module is plugged in) */ /*@ W680 */
	{ .key = "sfp_eeprom.default.a0_vendor_name", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .side = GKS_ROUTER,
	  .meaning = GK_T("The SFP vendor name the router reads (EEPROM A0h, up to 16 printable characters, not starting with a space); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by vendor name (doc:sfp_i2c identity.vendor) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_oui", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 1u, .side = GKS_ROUTER,
	  .meaning = GK_T("The vendor's IEEE company id the router reads (three hex bytes, e.g. 00:E0:4C); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by vendor OUI (doc:sfp_i2c identity.vendor_oui) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor_oui; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_pn", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 2u, .side = GKS_ROUTER,
	  .meaning = GK_T("The part number the router reads (up to 16 printable characters); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by part number (doc:sfp_i2c identity.part_number) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.part_number; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_rev", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 3u, .side = GKS_ROUTER,
	  .meaning = GK_T("The part revision the router reads (up to 4 printable characters); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by part revision (doc:sfp_i2c identity.revision) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.revision; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_sn", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 4u, .side = GKS_ROUTER,
	  .meaning = GK_T("The module serial number the router reads (up to 16 printable characters); empty = keep the module's"),
	  .when = GK_T("the router keys a setting to the module's SFP serial (doc:sfp_i2c identity.vendor_sn), e.g. a replaced module"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor_sn; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_date_code", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 5u, .side = GKS_ROUTER,
	  .meaning = GK_T("The manufacturing date code the router reads: YYMMDD and an optional 1-2 character lot code; empty = keep the module's"),
	  .when = GK_T("the owner's preference; no symptom (doc:sfp_i2c identity.date_code)"),
	  .verify = GK_T("doc:sfp_i2c identity.date_code; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	/* A0h byte 12 — the same SIGHUP re-derives it */ /*@ TASKS #623 (SFP-BR-LANE) */
	{ .key = "sfp_eeprom.default.a0_br_nominal", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Speed shown to the router"),
	  .helps = GK_T("The router links at 1 Gbit/s on a 2.5 Gbit/s port."),
	  .tech = GK_T("Sets the nominal bit rate of EEPROM page A0h (byte 12, in units of 100 Mbit/s), which a router may trust to choose its link speed."),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_BR, .side = GKS_ROUTER,
	  .meaning = GK_T("The bit rate the module tells the router (A0h byte 12, units of 100 Mbit/s): 1-255, factory (the stored value) or empty (follow the host lane)"),
	  .detail = GK_T("The bit rate the module tells the router (EEPROM page A0h, in units of 100 Mbit/s). This module was made saying 1.2 "
		  "Gbit/s although it runs at 2.5 Gbit/s, so a router that trusts that value links at 1 Gbit/s.\n"
		  "Automatic (empty, the default): 2.5 Gbit/s, unless the U-Boot setting sgmii_mode makes the link 1 Gbit/s.\n"
		  "Factory: what the module was made with.\nIf the router does not link after a change, choose Factory."),
	  .when = GK_T("the router links at 1 Gbit/s on a 2.5 Gbit/s port because it trusts the EEPROM's nominal rate"),
	  .verify = GK_T("doc:sfp_i2c host_reads.a0 shows the router read A0h again; the router's own link speed"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); if it then does not link, "
		  "restore the factory value") },
	/* the SDK's EEPROM write protection, put into (or lifted from) the driver at the same SIGHUP */ /*@ TASKS #624 (SFP-WP) */
	{ .key = "sfp_eeprom.default.write_protect", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the router cannot change what the module tells it (EEPROM write protection)"),
	  .detail = GK_T("A router can write into the module's EEPROM and so change the identity and settings it reads back. With"
		  " protection on, the module refuses those writes; the router can still use the user area and switch the"
		  " laser off. The original firmware leaves this off."),
	  .when = GK_T("a router writes into the EEPROM and changes the identity or settings it reads back"),
	  .verify = GK_T("doc:sfp_i2c"),
	  .risk = GK_T("the router reads the new value only at its next read of the module (re-plug, or restart its SFP port)") },
	/*@ W1244 (SFP-A0-SRC): who answers the router at A0h — the census of the router's bus (auto, W1291), the module's own chip, or the
	 * emulation; read by the boot's `sfp_i2c -d yes` and, at once, by the same SIGHUP (sfp_i2c.c sfp_a0_source_live). Guarded by
	 * the census, never by a model name */
	{ .key = "sfp_eeprom.default.a0_source", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Identity source"),
	  .helps = GK_T("The router does not recognise the module, or reads the wrong identity from it."),
	  .tech = GK_T("Chooses what answers the router at EEPROM page A0h, the board's own EEPROM chip or the emulated one, instead of the choice made at start."),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "auto|chip|emulated", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("Who answers the router at EEPROM page A0h (the module's identity): auto (or empty) = what answers on the router's I2C bus at start decides, chip = the module's own EEPROM chip (the emulated A0h off; ignored when nothing else answers there), emulated = the emulated A0h (ignored beside a chip holding valid module data); applied at once"),
	  .detail = GK_T("Automatic (the default): when it starts, before it answers anything, the module asks on the router's own I2C bus "
		  "whether another device answers at A0h. If one does, the router reads the identity from it, unless it is a blank chip "
		  "(every byte 0xFF): the emulated EEPROM then answers through it. If none does, from the emulated EEPROM; if the bus "
		  "gives no clear answer, the emulation waits for the router's first read and answers only if nobody else does.\n"
		  "The module's own EEPROM chip: the emulated identity is switched off and the fields above no longer reach the router. "
		  "Ignored when nothing else answers at A0h, since the router would then get no identity at all.\n"
		  "Emulated: the router reads the emulated identity. Ignored beside a chip that holds valid module data, since both "
		  "would answer at once."),
	  .when = GK_T("the board has an EEPROM chip of its own and the router should (or should not) read the identity from it"),
	  .verify = GK_T("doc:sfp_i2c"),
	  .risk = GK_T("the router reads the identity only at its next read of the module (re-plug, or restart its SFP port)") },
	/* the LCT port omcid's LCT ME sits on (-gN from network.lct.device, else .ifname; DESIGN_NATIVE_CONFIG F12) */
	{ .key = "network.lct.device", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL, .kind = GKF_ENUM, .arg = "lct0|lct1|lct2|lct3|lct8", .side = GKS_OLT,
	  .meaning = GK_T("The LAN port of the local management interface (LCT); omcid puts the LCT ME on it"),
	  .when = GK_T("the LCT should be on another LAN port, or no LCT device is set (doc:omcid lct.device null)"),
	  .verify = GK_T("doc:omcid lct.device, lct.port; status reach.interfaces[]"),
	  .risk = GK_T("re-registration (an attempt: omcid moves the LCT ME); a device netifd does not have cuts LuCI, SSH and this API "
		  "on the LAN: use --heartbeat") },
	/* ==== everything else (not in LuCI's declaration: the page's texts for these are its own) ==== */
	/* the router's access to the EEPROM: mod_sfp_i2c must know it before it asks the router's bus at its start, so the EEPROM monitor
	 * copies it into the U-Boot environment (sfp_i2c_mode, only when it differs) at its start and at the same SIGHUP (sfp_i2c.c
	 * sfp_re_sync) */
	{ .key = "sfp_eeprom.default.router_eeprom", .trigger = "change", .effect = "next_boot", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .flags = GK_DECL | GK_LUCI,
	  .kind = GKF_ENUM, .arg = "full|id|off", .def = "|full", .side = GKS_ROUTER,
	  .meaning = GK_T("The router's access to the module's EEPROM: full (or empty) = normal; id = a hardware block of the module answers with the "
		  "identity alone, no live values, and leaves the bus's other devices alone; off = the module never drives the router's I2C lines and the "
		  "router reads nothing from it"),
	  .detail = GK_T("Every SFP module gives the router a small data page: maker, type, speed and live readings. The router reads it over"
		  " an I2C bus.\nSome routers use the same bus for other parts of their own. If that bus locks up with the module fitted,"
		  " \"Off\" keeps the module away from it. The internet service itself does not use this bus."),
	  .when = GK_T("the router's I2C bus locks up with the module fitted (its log: lost arbitration, timeout waiting for bus ready; seen on UniFi)"),
	  .verify = GK_T("doc:sfp_i2c router_eeprom: stored at once, now after the module's next start"),
	  .risk = GK_T("with off the router may refuse the module or need the port's speed set by hand; a board's own EEPROM chip still answers it") },
	/* the a0_* vendor fields above written into the board's OWN EEPROM chip, where that chip answers the router at A0h — only
	 * with this switch; read by the EEPROM monitor at the same SIGHUP (sfp_daemon.c a0v_live -> sfp_chipw.c) and at every start
	 * (an unfinished write is completed only while it is 1). The switch of ONU Configuration › Module EEPROM, shown only on a
	 * board whose chip can be written; the page draws no apply text of its own for it (no GK_DECL) */ /*@ TASKS #893 b; the LuCI
	 * half is piece 6 */
	{ .key = "sfp_eeprom.default.chip_write", .trigger = "change", .effect = "live", .owner = "sfp_i2c",
	  .reader = "omci-utils-ng/src/sfp_i2c/sfp_chipw.c",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the a0_* vendor fields are written into the board's own EEPROM chip where it answers the router at A0h; 0 or empty = never"),
	  .detail = GK_T("Some boards carry an EEPROM chip of their own that answers the router at A0h; the vendor fields set here"
		  " cannot reach the router there unless they are written into that chip. With this on, the module writes them at"
		  " Save & Apply: only the six vendor fields and the two checksums change, the chip's first content is kept on the"
		  " module, and a write cut short by a power loss is completed at the next start."),
	  .when = GK_T("the router should read other vendor fields from the board's own chip (doc:sfp_i2c chip_write.supported)"),
	  .verify = GK_T("doc:sfp_i2c chip_write.state, .reason"),
	  .risk = GK_T("a lasting change of the chip; its first content stays in /etc/omci-ng/chip_a0.original. A trial's revert "
		  "writes the chip again only with each restored a0_* value set and this switch still 1: an emptied field, or the switch "
		  "back to 0, leaves the chip as written; run -- sfp_i2c --chip-test checks the write path (one unused byte, put back)") },
	/*@ A · PLOAM credentials (W922, TASKS #657 D2: /etc/config/gpon is their ONE canonical store): config_onu persists them — the
	 *     EEPROM image and the U-Boot env anchors nSerial / nPassword (anchors_persist), read back only into a blank configuration;
	 *     the boot hands the CONFIGURED values to the driver (config_onu boot's onu step, co_pure.h co_sn_config / co_pw_config);
	 *     a change is applied LIVE by omcid inside its re-registration (`credentials`, TASKS #465 Phase 2 / #620, the same rule:
	 *     omcid_reload.c omcid_cred_plan — when the configured value differs from the driver's, outside O7).
	 *     W1010: declared (GK_DECL), so the ONU Configuration page's pre-save notice lists them like every other re-registering
	 *     option (the #465 Q3 "after you reboot" texts are wrong since the live credential set) */
	{ .key = "gpon.onu.nSerial", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_CREDENTIAL, .kind = GKF_SERIAL, .side = GKS_OLT,
	  .meaning = GK_T("The GPON serial number the module registers with: 4 letters and 8 hex digits (HWTC1234ABCD) or 16 hex digits"),
	  .detail = GK_T("The serial number the OLT checks to recognise the module. Copy it from the label of the operator's ONT: 4"
		  " letters and 8 hex digits (HWTC1234ABCD), or the 16-digit form (485754431234ABCD), converted"
		  " automatically.\nLeave it empty to keep the serial number stored in the module now. A serial number the"
		  " router writes into the module replaces this setting.\nTwo devices with the same serial number on one fibre"
		  " conflict: disconnect the operator's ONT first."),
	  .when = GK_T("stuck in O3 with no ONU-ID (events --kinds ploam,ploam_msg: O3, no Assign_ONU-ID; assistant reg.no_id / id.serial): the OLT does not know this serial"),
	  .verify = GK_T("events --kinds ploam reaches O5"),
	  .risk = GK_T("counts as an attempt; two ONUs with the same serial on one OLT collide, and an OLT may disable the serial (O7)") },
	/*@ #526 IO7 (#597): the conventions for "no password" */
	{ .key = "gpon.onu.ploam_password", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_PLOAM, .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM password the module registers with (10 bytes): as text (up to 10 printable characters) or as hex (20 hex digits), per ploam_password_fmt"),
	  .detail = GK_T("The registration password (also called SLID or registration ID) some operators check when the module"
		  " connects. Enter it as the operator supplied it; the line under the field shows the 10 bytes sent.\nA"
		  " password the router writes into the module replaces this setting." GK_PART
		  "No password from the operator: leave it empty, and the module sends ten zero bytes. Some OLTs expect ten"
		  " \"0\" characters (0x30, the module's factory value) or ten spaces (0x20) instead: if registration fails"
		  " with an empty password, try those."),
	  .when = GK_T("Request_Password followed by Deactivate_ONU-ID or Disable_Serial_Number (events --kinds ploam_msg; assistant "
		  "id.password)"),
	  .verify = GK_T("events --kinds ploam_msg: no Deactivate after Request_Password; the line reaches O5"),
	  .risk = GK_T("counts as an attempt; a wrong password keeps the line out of O5. With no password from the operator an empty value "
		  "sends ten 0x00 bytes; some OLTs expect ten '0' characters or ten spaces instead") },
	{ .key = "gpon.onu.ploam_password_fmt", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "text|hex", .side = GKS_OLT,
	  .meaning = GK_T("How ploam_password is written: text (or empty) or hex"),
	  .detail = GK_T("Text: the password as typed, up to 10 characters; a shorter one is padded with zero bytes.\nHex: 20 hex"
		  " digits, for a password the operator supplies in hex or one with bytes that cannot be typed. 0x followed by"
		  " fewer digits (for example 0x1234) is padded with zeros.\nSwitching the format keeps the same bytes; the"
		  " line under the password shows the 10 bytes sent."),
	  .when = GK_T("the password the operator gave is in the other notation (text, or the 10 bytes as 20 hex digits)"),
	  .verify = GK_T("as for gpon.onu.ploam_password: the line reaches O5"),
	  .risk = GK_T("changing the format alone changes the bytes sent: convert the password in the same change") },
	/*@ network.lct.ifname, the legacy name of network.lct.device (90-gpon-network no longer writes it — W911; a restored stock2 /
	 * vendor archive still names lct by it): W1036 (R2 #3) — the LCT MAC filter's port is the device netifd uses, and with no
	 * netifd answering, netifd's own rule (device, else ifname's first word: gk_lct_device). omcid's -g LCT port reads it the
	 * same way (W1035: omcid_config.c Phase 4). */
	{ .key = "network.lct.ifname", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_TEXT, .hi = 64u, .side = GKS_ROUTER,
	  .meaning = GK_T("The older name of network.lct.device (a configuration from another firmware): read only when device is absent, its first word"),
	  .when = GK_T("none on this image: read only while network.lct.device is absent (a configuration from another firmware)"),
	  .verify = GK_T("doc:omcid lct.device"),
	  .risk = GK_T("as network.lct.device while device is absent: a wrong port cuts LuCI and SSH on the LAN") },
	/*@ (TASKS #672, W975 — W970 §1.5: E · the rules (gpon.onu.mock_mibs, omci_rules.main.*) and F · the VLAN recipes' options
	 *  (iopmask, mvlan, mvlansource, mtvlan, forceuvlan, forceme309, forcemerule, igmp_version, ds_split, lan_mode) are retired
	 *  with the rules engine and the recipe executor; THE migration table (config_onu files/gpon_config_migrate, its RETIRED
	 *  rows and row 7 for /etc/config/omci_rules and /etc/omci-ng/rules.d) deletes them from a kept or restored configuration,
	 *  one log line each — W1133; gpon_keys_check.py K9: a RETIRED row never names a row of this table) */
	/*@ F · the local VLAN intent (TASKS #672, W970 §1.1 R7, §1.3 (2)): omcid reads it at every load and recompiles the overlay at
	 * once — config_onu's reload is the apply path (`ubus call omcid reload`), no re-registration; declared (GK_DECL), so the ONU
	 * Configuration page says so ("Applied at once on Save & Apply.") */
	{ .key = "gpon.onu.uvlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_UVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("The VLAN the router's untagged frames are sent on to the operator (0-4094), or u (they pass untagged): the service on that VLAN reaches the router untagged, the owner's choice; empty = as the OLT set up the router's port (the module never picks one)"),
	  .detail = GK_T("Frames arriving untagged from the router are tagged with this VLAN towards the operator, and the tag is removed on the "
		  "way back.\nLeave empty and the module decides: it keeps the operator's own rule when that reaches a service, and "
		  "otherwise finds the VLAN itself (the Connection page shows which). Set a value only to override it.\n"
		  "Enter \"u\" to forward them without a tag."),
	  .when = GK_T("services are set up but the router's untagged frames go nowhere or to the wrong service (doc:service_map untagged, "
		  "services[].delivery)"),
	  .verify = GK_T("doc:service_map services[].delivery; state services.list delivered"),
	  .risk = GK_T("a wrong value can cut the router's internet and this API's host link: use --heartbeat") },
	{ .key = "gpon.onu.tvlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .stage = "service", .label = GK_T("VLAN translation"),
	  .helps = GK_T("A service is set up, but nothing it sends reaches the OLT."),
	  .tech = GK_T("Re-marks the service's upstream 802.1p priority (router:operator@priority) to one for which the OLT's 802.1p mapper (ME 130) has a GEM port."),
	  .untested = true, .suggest = "svc.pbit_gap",
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_TVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("VLAN translation pairs router:operator, comma separated, e.g. 2:41,3:43,4:u,5:44@5,x:46 (VLAN 0-4094, operator side also u, @0-8 a priority; at most 16 pairs); a pair R:V is the owner's choice for the service on operator VLAN V: the router gets it on VLAN R (V:V = tagged as the operator sends it); S.V:V = the router gets it double-tagged, inside outer VLAN S (1-4094); R:V.R = the router sends and gets VLAN R (1-4094) alone and the module carries it inside operator VLAN V, adding V towards the operator and removing it towards the router; x:V = the service on operator VLAN V is not delivered"),
	  .detail = GK_T("Maps VLANs on the router side to VLANs on the operator side, as comma-separated pairs \"router:operator\".\n"
		  "Example 2:41,3:43,4:u,5:44@5,x:46 — router VLAN 2 goes out as operator VLAN 41, 3 as 43, 4 untagged, 5 as 44 with"
		  " 802.1p priority 5, and operator VLAN 46 is not delivered to the router.\nVLAN 0-4094, \"u\" = untagged, \"@0-7\" ="
		  " priority, \"@8\" = the router's priority, \"x:V\" = do not deliver operator VLAN V. At most 16 pairs.\n"
		  "\"S.V:V\" (for example 200.41:41) delivers operator VLAN V double-tagged: the router receives V inside an outer"
		  " VLAN S (TPID 0x8100) and sends it the same way; the module removes VLAN S before the operator.\n"
		  "\"R:V.R\" (for example 100:1001.100) is for an operator that expects the router's VLAN R inside its VLAN V when the"
		  " router cannot tag twice: the router sends and receives VLAN R alone; the module adds VLAN V outside it (TPID 0x8100)"
		  " towards the operator and removes it towards the router. A router that tags twice itself needs no pair.\n"
		  "Untagged frames from the router pass unchanged unless a PVID is set."),
	  .when = GK_T("the router uses its own VLANs for services the OLT carries on others, or a service the router does not use should not reach it (doc:service_map services[].delivery, router.vid)"),
	  .verify = GK_T("doc:service_map services[].delivery; state services.list delivered"),
	  .risk = GK_T("a wrong pair can cut the router's internet and this API's host link: use --heartbeat") },
	/* the TV's delivery at the router's port — omcid's TV arm of R7 (omcid_place.h), live like uvlan / tvlan */ /*@ TASKS #740 (W1160) */
	{ .key = "gpon.onu.mc_vlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_TV, .kind = GKF_MCVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("How the router gets the TV (multicast): u = untagged, 0-4094[@0-7][:1-4094] = on that VLAN with optional egress PCP and OLT source VLAN, x = not delivered (the router's channel requests are not passed on); empty = as the OLT set it up"),
	  .when = GK_T("TV is set up (doc:tv services[]) but channels do not play and the router expects TV on another VLAN or untagged, or the router should not get the TV at all"),
	  .verify = GK_T("doc:tv watching.channels and their traffic after the change: the trial's verdict does not watch the TV"),
	  .risk = GK_T("the router's TV stops if it expects the delivery it had") },
	{ .key = "gpon.onu.igmp_version", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "1|2|3", .side = GKS_ROUTER,
	  .meaning = GK_T("Optional IGMP version override (1, 2, or 3) for multicast snooping/proxy; empty = follow the OLT's ME 309") },
	{ .key = "gpon.onu.nto1_vlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "auto|1|0", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("N:1 VLAN mode (shared-VLAN MAC learning): auto = enable when tvlan maps multiple router VLANs to one OLT VLAN; 1 = force on; 0 = off (1:1)") },
	/* config_onu's own debug lines (stock2's [config_onu cmd] syslogs) and the monitor's (its reader: mon_core.c) */
	{ .key = "gpon.onu.host_link", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Link speed to the router"),
	  .helps = GK_T("The link to the router does not come up, or comes up at the wrong speed."),
	  .tech = GK_T("Automatic follows the router: the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds. A fixed speed ends that search and is also the speed the module shows the router in its EEPROM."),
	  .untested = true,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_HOST, .kind = GKF_ENUM, .arg = "auto|1g|2g5", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("auto or empty (the default): follow the router (try 2.5 Gbit/s and 1 Gbit/s until the link holds); 1g = 1000BASE-X only; 2g5 = 2500BASE-X only") },
	{ .key = "sfp_eeprom.default.a0_enh_options", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Status signals shown to the router"),
	  .helps = GK_T("The router intermittently drops its link to the module on its own."),
	  .tech = GK_T("Sets the enhanced options of EEPROM page A0h (byte 93), which tell a router whose SFP cage lacks the TX fault and loss of signal pins to poll those states in page A2h instead."),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0BYTE, .side = GKS_ROUTER,
	  .meaning = GK_T("The enhanced options byte the module tells the router (A0h byte 93: bit 6 soft TX disable, bit 5 soft TX fault, bit 4 soft loss of signal): 0-255 or 0x00-0xff, factory or empty (the module's stored value); emulated EEPROM only") },
	{ .key = "gpon.onu.us_pause", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Hold the router back when the upload queue fills"),
	  .helps = GK_T("Uploads to far servers are much slower than to near ones."),
	  .tech = GK_T("The module's upload queue is short. When the module's packet memory fills, it sends the router Ethernet PAUSE frames, so the router holds the packets instead of the module dropping them."),
	  .flags = GK_LUCI, .judge = GKJ_HOST, .kind = GKF_ENUM, .arg = "auto|on|off", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("auto or empty (the default): the chip sends the router PAUSE frames while more than 6,144 of its 18,432 packet buffers are in use; on = always on; off = disabled") },
	{ .key = "gpon.onu.vlandebug", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = config_onu and the monitor log the commands they run"),
	  .detail = GK_T("For troubleshooting: the commands the settings service runs, and their failures, go to Status › System Log"
		  " each time it runs, and so do the GPON monitor's commands during its first five rounds after start-up."
		  " Leave off otherwise."),
	  .when = GK_T("the commands a Save & Apply or the monitor runs, and their failures, must be read (inspect -- logread)"),
	  .verify = GK_T("inspect -- logread -e config_onu"),
	  .risk = GK_T("more lines in the RAM system log only") },
	/* G · the driver knobs: config_onu's driver-knob phase, ONE owner, at boot and at every Save & Apply (co_knobs.c) */ /*@ F9 */
	{ .key = "gpon.onu.disable_rx_los_status", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .arg = "1", .def = "1", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the LAN link stays up whatever the fibre does (the shipped default); remove the option to report loss of signal to the router (never 0)"),
	  .detail = GK_T("On (default): the module always reports the signal present to the router, so the LAN link and this page"
		  " stay reachable without fibre.\nOff: it reports loss of signal while the fibre is down, as the original"
		  " firmware did; many routers then take the port down.\nApplied immediately on Save & Apply."),
	  .when = GK_T("the router should drop its port while the fibre is down (a failover set-up); registration never needs it"),
	  .verify = GK_T("doc:sfp_i2c a2_110.rx_los follows the fibre"),
	  .risk = GK_T("removing it makes RX_LOS follow the fibre: many routers then drop the port, and this API's host link, while the fibre "
		  "is down; use --heartbeat") },
	{ .key = "gpon.onu.ignore_rx_loss", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Ignore PLOAM receive losses"),
	  .helps = GK_T("The line drops for a moment again and again, and the system log shows lost PLOAM messages."),
	  .tech = GK_T("Makes the driver ignore events of lost PLOAM messages instead of restarting the link."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = the driver ignores short PLOAM receive losses"),
	  .detail = GK_T("Tells the driver to ignore \"PLOAM Rx - message lost\" events instead of restarting the link. Switch it on"
		  " only if the system log shows that message together with short disconnections, and off again if the"
		  " disconnections do not stop."),
	  .when = GK_T("only when inspect -- the system log has 'PLOAM Rx - message lost' lines together with short drops (doc:drops)"),
	  .verify = GK_T("doc:drops: no new records; state pon.o5_losses stays"),
	  .risk = GK_T("a real loss of the PLOAM channel no longer restarts the link") },
	{ .key = "gpon.onu.o1_watchdog", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Reboot when light is present but unsynchronised"),
	  .helps = GK_T("Light is present, but the module does not start registering until it is restarted."),
	  .tech = GK_T("Reboots the module after about 2 minutes in O1 (no downstream synchronisation) while light is present."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when light is present but the ONU stays in O1 for about 2 minutes"),
	  .detail = GK_T("Arms the ONU driver's \"stuck in O1\" watchdog. It fires when an optical signal is present but the ONU stays in the O1 "
		  "(initial) state — it cannot lock onto the OLT's downstream signal — for about 2 minutes. The module then logs \"Reboot "
		  "forced due GTC stuck in O1\" and reboots cleanly.\nIt does not fire on a plain fibre loss (no light), nor while the ONU"
		  " is registering or registered (O2-O5).\nOff by default: if the cause persists after the restart (for example a degraded"
		  " or incompatible fibre signal), the module keeps rebooting every few minutes. Only calibrated modules can arm it. "
		  "Applied immediately on Save & Apply."),
	  .when = GK_T("the line sits in O1 with light present (state pon.los false) and only a reboot recovers it"),
	  .verify = GK_T("get doc:boot / get env:rebootcause after a trip"),
	  .risk = GK_T("if the cause persists the module reboots every few minutes") },
	{ .key = "gpon.onu.lan_watchdog", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Reboot when LAN upstream is stuck"),
	  .helps = GK_T("Traffic from the router stops after receive errors, and only a restart brings it back."),
	  .tech = GK_T("Reboots the module once when the driver finds the LAN upstream path stuck after receive errors."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the driver finds the LAN upstream path stuck; 0 = only log it"),
	  .detail = GK_T("The module always watches the LAN port and logs \"LAN upstream traffic stuck!\" when upstream traffic stops"
		  " right after receive errors.\nOn: it then reboots once.\nOff (default): it only logs it, at most once a"
		  " minute (the original firmware froze until the hardware watchdog reset it). A burst of bad frames followed"
		  " by one quiet second can trip the check, and a reboot would drop a working link. Applied immediately on"
		  " Save & Apply."),
	  .when = GK_T("the LAN upstream stops passing frames after receive errors and only a reboot recovers it"),
	  .verify = GK_T("get doc:boot / get env:rebootcause after a trip"),
	  .risk = GK_T("it can trip on a burst of bad frames followed by one quiet second: a reboot then takes a working link down") },
	{ .key = "gpon.onu.lan_policer", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = police what the LAN sends to the module itself at lan_policer_cir / lan_policer_cbs"),
	  .detail = GK_T("Limits the traffic from the LAN to the module itself (this web page, SSH). The original firmware limited it to about "
		  "1,000 frames per second, which can make pages stall.\nOff (default): no limit.\n"
		  "On: the two values below apply.\nThe router's internet traffic never takes this path. Applied immediately on Save & "
		  "Apply."),
	  .when = GK_T("the router floods the module's own address (its pages, SSH)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer reads the rate,burst pair, or off"),
	  .risk = GK_T("on: the module's own pages and SSH can stall under load; the router's internet traffic never takes this path") },
	{ .key = "gpon.onu.lan_policer_cir", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 3u, .hi = 312500000u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LAN policer's committed rate in the meter's units; empty = 8000000"),
	  .detail = GK_T("The sustained rate of the limit, in the packet engine's own unit (not bit/s). Empty = 8000000, the original"
		  " firmware's value (about 1,000 frames per second whatever their size); higher lets more through. From 3 to"
		  " 312500000."),
	  .when = GK_T("lan_policer is on and the module's pages or SSH stall under the limit (raise it), or the router still floods them "
		  "(lower it)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer"),
	  .risk = GK_T("only while lan_policer is 1; the packet engine's meter unit, not bit/s; a value the driver refuses is logged and "
		  "not applied") },
	{ .key = "gpon.onu.lan_policer_cbs", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1048575u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LAN policer's burst size in the meter's units; empty = 240000"),
	  .detail = GK_T("How much may arrive at once above the rate before frames are dropped, in the packet engine's own unit."
		  " Empty = 240000, the original firmware's value. From 1 to 1048575."),
	  .when = GK_T("lan_policer is on and short bursts to the module's pages are dropped (raise it)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer"),
	  .risk = GK_T("only while lan_policer is 1; the packet engine's meter unit; a value the driver refuses is logged and not applied") },
	/*@ TASKS #605 (W872): mod_onu's sn_power_cycling (discovery power stepping, DEVIATIONS B51); the assistant offers it */
	{ .key = "gpon.onu.sn_power_cycling", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Discovery power stepping"),
	  .helps = GK_T("The line never gets past Registered: the OLT asks for the serial number but never accepts the module."),
	  .tech = GK_T("Until an ONU-ID is assigned, steps the launch power full, -3 dB and -6 dB every 10 serial number responses."),
	  .untested = true, .suggest = "reg.power_stepping",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = until the OLT assigns an ONU-ID, step the launch power full, -3 dB, -6 dB (discovery power stepping)"),
	  .detail = GK_T("For an OLT that requests serial numbers but never registers the module: the transmit power may reach it too"
		  " weak or too strong.\nOn: until the module is registered, it steps its power (full, −3 dB, −6 dB, full"
		  " again) every 10 serial number responses, starting from the level the OLT requested. The OLT's later power"
		  " commands are obeyed as usual.\nOff (default): the power stays at the level the OLT requested, as in the"
		  " original firmware. On an OLT that already receives the module, stepping only slows registration. Applied"
		  " immediately on Save & Apply."),
	  .when = GK_T("the OLT requests serial numbers but never assigns an ONU-ID (stuck in O3, no Assign_ONU-ID in events --kinds ploam_msg; assistant reg.power_stepping)"),
	  .verify = GK_T("events --kinds ploam reaches O4 / O5"),
	  .risk = GK_T("on an OLT that already receives the module it only slows registration") },
	{ .key = "gpon.onu.power_level", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "olt|normal", .def = "|olt", .side = GKS_OLT,
	  .meaning = GK_T("olt or empty (the default): the OLT's power-level requests (Upstream_Overhead power bits, "
		  "Change_Power_Level) set the launch power, as in the original firmware; normal: not applied, the laser stays at "
		  "full power (and no discovery power stepping)"),
	  .detail = GK_T("The OLT can ask the module to transmit at a lower power. Switch this on to keep normal power. Off by"
		  " default.")
 },
	{ .key = "gpon.onu.start_offset", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "traffic", .label = GK_T("Upstream grant timing"),
	  .helps = GK_T("The upload is far below the plan, and the line does not drop."),
	  .tech = GK_T("Forces the BW-map start offset scheme (with the header offset, without an offset, or changed only on deactivation) instead of the automatic one."),
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "off|auto|header|zero", .def = "|auto", .side = GKS_OLT,
	  .meaning = GK_T("the upstream start offset (the OLT's BW-map scheme): auto = also changed in service when the OLT's grants are "
		  "refused for 3 s; off = only when the OLT deactivates the module (the original firmware); header / zero = forced; "
		  "empty = auto"),
	  .when = GK_T("upload far below the service on an OLT that never deactivates the module, with refused grants (us_grant "
		  "load refused; get file:/proc/driver/onu/gtc_alarm allocations_lost climbing, bwm_early_prev / bwm_early_cur > 0); "
		  "header or zero only to force a scheme auto does not reach"),
	  .verify = GK_T("get file:/proc/driver/onu/gtc_alarm: start_offset_mode, start_offset_bytes, start_offset_last_* (the "
		  "change made, its evidence); allocations_lost stops climbing during an upload"),
	  .risk = GK_T("a forced value the OLT does not use makes the module refuse its grants (upload falls) until it is changed; "
		  "auto changes the offset at most once each way per module start, with no interruption of the service"),
	  .detail = GK_T("Operators' equipment places this module's upstream data in one of two ways.\nAutomatic (default): when the"
		  " OLT's grants are being refused, the module adapts its upstream timing by itself.\nAs the original firmware:"
		  " only when the OLT restarts the module's registration.\nAlways with the header offset / Always without an offset:"
		  " force one timing; use one only if Automatic does not find the right timing by itself.\nApplied immediately"
		  " on Save & Apply.") },
	/* the upstream grant scheme's STARTING POINT (common/omng_soe.h) — what worked last with this OLT, and its
	 * maker's usual scheme, applied at boot before ranging and then `auto`; this one switch backs both out */ /*@ W1447 part USO */
	{ .key = "gpon.onu.start_offset_learn", .trigger = "change", .effect = "next_boot", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|1", .side = GKS_OLT,
	  .meaning = GK_T("1 (the default) = start each boot with the upstream timing that worked last with this OLT (else its maker's "
		  "usual one), then automatic; 0 = always start automatic from the original firmware's own starting point. Only "
		  "while gpon.onu.start_offset is not set"),
	  .when = GK_T("a line whose upload is slow for the first seconds after each start (0 is not needed: a wrong remembered timing "
		  "is dropped by itself when the OLT changes or keeps refusing the module's upstream)"),
	  .verify = GK_T("doc:omcid start_offset (source, why); get file:/etc/omci-ng/start_offset_hint"),
	  .risk = GK_T("off: every start begins as the original firmware does, and the module finds the timing again only once upstream "
		  "grants are refused"),
	  .detail = GK_T("The module remembers the upstream timing that worked with this OLT and starts with it at the next start; "
		  "it then keeps checking and changes it by itself if the OLT needs another.\nOff: every start begins as the "
		  "original firmware does.\nTaken at the next start.") },
	/* mod_onu's pon_load_sweep (the whole-fibre downstream sweep); a sweep its safety check switched off is never switched
	 * on again by the knob — only by the owner's off and on (co_knobs.c co_knob_pon_load_sweep) */ /*@ W1436 */
	{ .key = "gpon.onu.pon_load_sweep", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = measure how busy the whole fibre's downstream is, all homes on it together; empty or 0 = off"),
	  .detail = GK_T("The fibre to this home is shared with other homes.\nOn: the module measures how busy the whole fibre is"
		  " downstream. To do it, its chip briefly accepts the other homes' traffic as well, a small part at a time,"
		  " counts it and discards it at once: that traffic is never read, kept or passed on, and only one total"
		  " figure remains. A safety check watches the measurement and switches it off by itself at the first sign"
		  " that it could disturb this home's own service; it then stays off until the option is switched off and on"
		  " again or the module restarts.\nOff (default): this module's own traffic, the shared TV and the upstream are still"
		  " measured. Applied immediately on Save & Apply."),
	  .when = GK_T("you want the whole fibre's downstream load (live pon.tree_ds_pm), not only this module's own (pon.own_ds_kbps)"),
	  .verify = GK_T("live pon.sweep_state reads 1 and pon.tree_ds_pm gets values; 2 = its safety check switched it off"),
	  .risk = GK_T("the chip briefly accepts other homes' frames to count them (discarded at once, never read); its safety check "
		  "switches it off by itself, and it stays off until the option is switched off and on again or the module restarts") },
	/* mod_onu's us_pause, the upstream pause (the chip's own PAUSE frames to the router while its packet memory
	 * fills), and the router lane's flow word (omng_host_lane.h: the page that asks the router to accept them) — co_knobs.c
	 * co_knob_us_pause, the boot's lan step and co_knob_host_link */
	{ .key = "gpon.onu.us_pause", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Hold the router back when the upload queue fills"),
	  .helps = GK_T("Uploads to far servers are much slower than to near ones."),
	  .tech = GK_T("The module's upload queue is short. When the module's packet memory fills, it sends the router Ethernet PAUSE frames, so the router holds the packets instead of the module dropping them."),
	  .flags = GK_LUCI, .judge = GKJ_HOST, .kind = GKF_ENUM, .arg = "auto|on|off", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("auto or empty (the default): the chip sends the router PAUSE frames while more than 6,144 of its 18,432 "
		  "packet-memory segments are in use (9,728 while the link to the router runs at 1 Gbit/s); on: the same; off: "
		  "never. auto and on also ask for PAUSE in the link page (flow word 2: both pause bits offered, PAUSE sent when the "
		  "router's page has the PAUSE bit, never obeyed; off: 4) and send it unasked on a link with no page"),
	  .detail = GK_T("Automatic and On both hold the router back. This has an effect when the router accepts"
		  " PAUSE frames (flow control) on the port the module is in. The module asks for that when the link is negotiated, and"
		  " a router that offers it switches it on by itself. Where the router declines, or the link is not negotiated and the"
		  " router ignores the frames, PAUSE reception has to be switched on at the router.\nChoose Off if the router's link becomes unstable."),
	  .also = GK_T("the router lane's flow word (co_knobs.c co_knob_host_link): the link to the router goes down and up once") },
	{ .key = "gpon.onu.line", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "on|off", .def = "|on", .side = GKS_OLT,
	  .meaning = GK_T("on or empty (the default): the module is on the PON line; off: the line is taken down as if the fibre were "
		  "unplugged (PLOAM O0, no upstream, no service) and stays down, across restarts, until it is on again"),
	  .detail = GK_T("The module leaves the PON as if the fibre were unplugged: the laser is off and there is no service until this"
		  " switch is turned off.")
 },
	{ .key = "gpon.onu.host_shaper", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = limit what the OLT sends the module's own IP host (its management VLAN, DHCP, TR-069) to host_shaper_rate / host_shaper_burst; empty or 0 = no limit"),
	  .detail = GK_T("The operator can reach the module itself over the fibre on a management VLAN (for example for TR-069). The"
		  " original firmware limited that path to 512 kbit/s; this module does not by default.\nOn: the two values"
		  " below limit it.\nThe router's internet, TV and voice never take this path, nor do this page and SSH from"
		  " the router. Applied immediately on Save & Apply."),
	  .when = GK_T("the operator's own traffic to the module (management, TR-069) should be limited as the original firmware did"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper reads rate,burst in bytes/s and bytes, or off"),
	  .risk = GK_T("too low a rate slows the operator's management of the module; the router's internet traffic never takes this path") },
	{ .key = "gpon.onu.host_shaper_rate", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 20u, .hi = 2500000u, .side = GKS_OLT,
	  .meaning = GK_T("The host path limit's rate in kbit/s; empty = 512"),
	  .detail = GK_T("The sustained rate of the limit, in kbit/s. From 20 to 2500000."),
	  .when = GK_T("host_shaper is on and the operator's management of the module is too slow (inspect -- mgmt_probe)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper (bytes/s = kbit/s x 125)"),
	  .risk = GK_T("only while host_shaper is 1; too low slows the operator's management; the router's traffic never takes this path") },
	{ .key = "gpon.onu.host_shaper_burst", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 16777215u, .side = GKS_OLT,
	  .meaning = GK_T("The host path limit's burst size in bytes; empty = 2048"),
	  .detail = GK_T("How many bytes may arrive at once above the rate before the limit holds them back. From 1 to 16777215."),
	  .when = GK_T("host_shaper is on and bursts to the module's own IP host are held back"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper"),
	  .risk = GK_T("only while host_shaper is 1; too small delays the operator's management traffic") },
	{ .key = "sfp_pins.los.pin", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .hi = 999999999u, .side = GKS_ROUTER,
	  .meaning = GK_T("The SoC GPIO that carries RX_LOS to the router (bank x 32 + offset); 255 = none"),
	  .when = GK_T("only on a board whose RX_LOS line is wired to another SoC pin than the shipped 5"),
	  .verify = GK_T("doc:sfp_i2c a2_110.rx_los; inspect -- logread -e pin_cfg"),
	  .risk = GK_T("a wrong pin drives another SoC line in place of RX_LOS: the router's RX_LOS then follows nothing the module sets") },
	{ .key = "sfp_pins.tx_disable.pin", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .hi = 999999999u, .side = GKS_ROUTER,
	  .meaning = GK_T("The SoC GPIO the router's TX_DISABLE arrives on (bank x 32 + offset); 255 = none"),
	  .when = GK_T("only on a board whose TX_DISABLE line from the router reaches a SoC pin (shipped 255 = none)"),
	  .verify = GK_T("doc:sfp_i2c a2_110.tx_disable_state follows the router; inspect -- logread -e pin_cfg"),
	  .risk = GK_T("a wrong pin makes the laser follow another line: it can stay off (no registration) or ignore the router") },
	/*@ (W908: sfp_pins.tx_fault / mod_def — read by nothing since stock2 — left the shipped config with W911, and their rows;
	 *  THE migration table's row 7 deletes the two sections from a kept sfp_pins — W1133) */
	/*@ H · boot-only driver initialisation (config_onu boot's onu step; no live path: a hardware re-init, REBOOT_ON_CONFIG_REPORT §2).
	 *     #CLONE-DELTA(7.5.1 option names) W927 (TASKS #657 D3): each named after the 7.5.1 parameter it becomes (mod_onu's CLI
	 *     help: gtc_cfg_set, gtc_init, psm_cfg_set's mode, gpe_init — uni_port_enable0..3 feed its ictrll[i] AND octrll[i] —,
	 *     gpe_tod_nmea_cfg_set, lan_synce_cfg_set); stock2's names (nT01, bDlosEnable, nPeNumber, nSyncE_Mode, …) are renamed in a
	 *     kept or restored configuration by THE migration table, config_onu files/gpon_config_migrate (its RENAMES block) — the
	 *     ONE place an old name may appear: gpon_keys_check.py K6 fails a reader that names one */
	{ .key = "gpon.ploam.ploam_timeout_1", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "11000|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM ranging timer TO1 in milliseconds (gtc_cfg_set ploam_timeout_1)"),
	  .when = GK_T("no symptom calls for it: 11000 ms is the shipped ranging timer (TO1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam"),
	  .risk = GK_T("too short aborts ranging before the OLT completes it (O3/O4 back to O2); too long slows recovery from a failed "
		  "ranging") },
	{ .key = "gpon.ploam.ploam_timeout_2", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "100|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM POPUP timer TO2 in milliseconds (gtc_cfg_set ploam_timeout_2)"),
	  .when = GK_T("no symptom calls for it: 100 ms is the shipped POPUP timer (TO2)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam"),
	  .risk = GK_T("it bounds the wait in O6 before the module starts over from O1: a wrong value slows recovery after a short loss") },
	{ .key = "gpon.ploam.rogue_msg_id_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 255u, .def = "255|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM message id that resets the upstream of a rogue ONU (an 8-bit register field)"),
	  .when = GK_T("no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("with rogue_msg_enable 1, an OLT message of that id resets the module's upstream") },
	{ .key = "gpon.ploam.rogue_msg_repeat_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|", .side = GKS_OLT,
	  .meaning = GK_T("How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)"),
	  .when = GK_T("no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead") },
	{ .key = "gpon.ploam.rogue_msg_id_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 255u, .def = "255|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM message id that resets a rogue ONU (an 8-bit register field)"),
	  .when = GK_T("no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("with rogue_msg_enable 1, an OLT message of that id resets the module") },
	{ .key = "gpon.ploam.rogue_msg_repeat_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|", .side = GKS_OLT,
	  .meaning = GK_T("How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)"),
	  .when = GK_T("no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead") },
	{ .key = "gpon.ploam.rogue_msg_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the rogue-ONU reset messages are acted on"),
	  .when = GK_T("only when the operator's OLT uses the rogue-ONU reset messages and expects them obeyed; no symptom shows it"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("on: the OLT's messages of the two ids reset the module's upstream or the module") },
	{ .key = "gpon.gtc.dlos_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the downstream loss-of-signal detector is on (gtc_init dlos_enable)"),
	  .when = GK_T("no symptom calls for it: off as shipped; light loss is seen by the optics (state pon.los)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("on, with a window or threshold that does not fit the line, it can declare loss of signal with light present: the "
		  "line drops") },
	{ .key = "gpon.gtc.dlos_inversion", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the downstream loss-of-signal input is inverted (gtc_init dlos_inversion)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("inverted, the detector takes light for its loss: the line drops while the fibre is fine") },
	{ .key = "gpon.gtc.dlos_window_size", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The downstream loss-of-signal window (gtc_init dlos_window_size)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong window reports loss of signal too early or too late") },
	{ .key = "gpon.gtc.dlos_trigger_threshold", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The downstream loss-of-signal trigger threshold (gtc_init dlos_trigger_threshold)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong threshold reports loss of signal too early or too late") },
	{ .key = "gpon.gtc.psm_mode", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The power saving mode handed to psm_cfg_set (0 = off)"),
	  .when = GK_T("no symptom calls for it: 0 = power saving off, as shipped; only for an OLT that grants ONU power saving"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; doc:monitor tx_guard"),
	  .risk = GK_T("non-zero lets the module enter power-saving states with the laser off; an OLT that does not expect it can take "
		  "the module for lost") },
	{ .key = "gpon.gtc.laser_gap", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser gap (gtc_init laser_gap)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_offset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser offset (gtc_init laser_offset)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_en_end_ext", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser enable end extension (gtc_init laser_en_end_ext)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_en_start_ext", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser enable start extension (gtc_init laser_en_start_ext)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.ethernet.uni_port_enable0", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 0 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: port 0 is the module's lane to the router (lct0)"),
	  .verify = GK_T("get doc:boot after the reboot; status reach"),
	  .risk = GK_T("0 cuts the router lane from the next boot, and with it LuCI, SSH and this API") },
	{ .key = "gpon.ethernet.uni_port_enable1", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 1 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 1 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.ethernet.uni_port_enable2", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 2 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 2 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.ethernet.uni_port_enable3", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 3 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 3 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.gpe.num_pe", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 6u, .def = "6|", .side = GKS_MODULE,
	  .meaning = GK_T("How many of the GPE's packet engines run (gpe_init num_pe, 1-6; 6 shipped)"),
	  .when = GK_T("no symptom calls for it: 6, every packet engine, is shipped"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("fewer engines can lower the packet engine's forwarding capacity (the original firmware ran 4)") },
	/*@ /etc/config/nmea, not gpon (W883 F-H, 2026-10-24: onu.sh read them after `config_load nmea`; cb_steps.c nmea_config) */
	{ .key = "nmea.message.format", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_ENUM, .arg = "0|1", .def = "1|", .side = GKS_MODULE,
	  .meaning = GK_T("The NMEA time message (gpe_tod_nmea_cfg_set format): 0 GPZDA, 1 GPZDG"),
	  .when = GK_T("only for a router that reads the module's NMEA time messages (doc:sfp_i2c tod.enabled) and expects the other "
		  "sentence (0 GPZDA, 1 GPZDG shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a sentence the router does not parse leaves it without the module's time; nothing else") },   /* gpe_tod_nmea_cfg_set */
	{ .key = "nmea.message.time_offset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .def = "19|", .side = GKS_MODULE,
	  .meaning = GK_T("The NMEA time offset (gpe_tod_nmea_cfg_set time_offset)"),
	  .when = GK_T("only with nmea.message.format 0 (GPZDA): the shipped configuration notes it is ignored with GPZDG"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong offset shifts the time the router reads; nothing else") },
	/*@ /etc/config/synce + synce_pins: the boot's lan step (lan.sh's synce_config), at boot only (lan_synce_pin_cfg_set / lan_synce_cfg_set after lani;
	 * W884 K2 — these had no row). synce_pins: the `pin` sections read BY NAME, as sfp_pins (their names are VALUES of
	 * `option name` — stock2's nGPIO_ExtPLL_LD / _CF, not renamed: W927) */
	{ .key = "synce.ethernet.synce_mode", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The SyncE mode (lan_synce_cfg_set synce_mode; 255 = the default)"),
	  .when = GK_T("only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the modes are the driver's (255 = its default); a wrong mode changes how the router lane is clocked") },
	{ .key = "synce.ethernet.sgmii_squelch_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The SyncE SGMII squelch switch (lan_synce_cfg_set sgmii_squelch_enable)"),
	  .when = GK_T("only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the driver's SyncE squelch switch for the router lane; what it changes on the lane is not decoded") },
	{ .key = "synce_pins.nGPIO_ExtPLL_LD.pin", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_MODULE,
	  .meaning = GK_T("The SoC GPIO of the external PLL's lock-detect line (lan_synce_pin_cfg_set); -1 = none"),
	  .when = GK_T("only on a board with an external PLL for SyncE (none shipped: -1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a wrong pin makes the driver read another SoC line as the PLL's lock detect") },
	{ .key = "synce_pins.nGPIO_ExtPLL_CF.pin", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_MODULE,
	  .meaning = GK_T("The SoC GPIO of the external PLL's control line (lan_synce_pin_cfg_set); -1 = none"),
	  .when = GK_T("only on a board with an external PLL for SyncE (none shipped: -1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a wrong pin makes the driver drive another SoC line as the PLL's control") },
	/*@ (gpon.onu.mib_customized, the drop-in library's switch, has no reader (a RETIRED row of THE migration table, W1133): config_onu's pre-D17 migration went in W908 and
	 * omcid's old-format test in W906 — #658 D2, a file is applied as it is; omci_ngd's gpon parse clears it at once
	 * (ngd_cfg_identity_clear: ngd.json's cfg.mib_customized is always false), and no shipped rule tests it since W907) */
	{ .key = "gpon.default.olt_type", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_OLT,
	  .meaning = GK_T("The OLT type the boot uses when the U-Boot environment names none"),
	  .when = GK_T("practically never: the boot reads omcid's learned /etc/omci-ng/olt_type first, then the boot loader's olt_type; "
		  "this counts only when both are missing"),
	  .verify = GK_T("get file:/etc/omci-ng/olt_type; get env:olt_type"),
	  .risk = GK_T("a wrong type sets the packet engine up for another OLT family at boot until omcid's learned value takes over") },   /* falcon_olt_type_get's last resort */
	{ .key = "sfp_eeprom.default.eeprom", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The EEPROM emulation's start mode at boot (1 = the shipped default)"),
	  .when = GK_T("no symptom calls for it: 1 (A2h) is the shipped EEPROM instance the start-up selects"),
	  .verify = GK_T("get doc:boot steps[] (the EEPROM steps' result); doc:sfp_i2c"),
	  .risk = GK_T("it changes the driver's current EEPROM instance at boot (0 A0h, 1 A2h); the effect of 0 on the router's reads is "
		  "not decoded") },
	/* I · network <-> the U-Boot env, and the LCT port's two GPE settings (config_onu at every Save & Apply) */
	{ .key = "network.lct.ipaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .lo = 1u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT (local management) address, an IPv4 address, optionally with /prefix"),
	  .when = GK_T("the owner wants the module at another address on the router side (LuCI, SSH, this API)"),
	  .verify = GK_T("status reach; get env:ipaddr (config_onu copies it)"),
	  .risk = GK_T("a wrong address loses LuCI, SSH and this API's host link: use --heartbeat; it also changes the boot loader's "
		  "ipaddr"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (ipaddr)") },
	{ .key = "network.lct.netmask", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's netmask (IPv4)"),
	  .when = GK_T("the LCT's subnet must match the router's LAN"),
	  .verify = GK_T("status reach; get env:netmask"),
	  .risk = GK_T("a wrong mask can cut the module off from the router's hosts: use --heartbeat; it also changes the boot loader's "
		  "netmask"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (netmask)") },
	{ .key = "network.lct.gateway", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's gateway (IPv4)"),
	  .when = GK_T("the module must reach hosts outside the LCT subnet through the router"),
	  .verify = GK_T("get env:gatewayip"),
	  .risk = GK_T("a gateway outside the LCT subnet is not used (logged) and is removed from the boot loader's environment"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (gatewayip)") },
	/* THE MACs' ONE HOME (N3: the r682 tester note "network.@device[0].macaddr wins over network.lct.macaddr" and its second
	 * reader; src/common/omng_mac_home.h): the `config device` section of each interface's netdev, named `<netdev>_dev` by the
	 * migration table (config_onu co_pure.h co_mac_home_plan) — what netifd puts on the netdev and LuCI's Network › Interfaces ›
	 * Devices edits. Every reader asks the one resolver. */
	{ .key = "network.host_dev.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_OLT,
	  .meaning = GK_T("The MAC address of the host interface, the module's IP host toward the OLT (six hex pairs), set on its port host"),
	  /* (r684 part IM1: the help of ONU Configuration › What the OLT sees' row "IP host MAC address", profile_fields.h
	   * hardware.iphost_mac — the row shows the address read-only; this option is its one home) */
	  .detail = GK_T("The MAC address of the module's own IP host, which the OLT reads. It is the address of the host interface: "
		  "change it on Network › Interfaces › Devices."),
	  .when = GK_T("the operator's network must see the module's IP host at another MAC (the boot loader's ethaddr follows it)"),
	  .verify = GK_T("get file:/sys/class/net/host/address; get env:ethaddr (config_onu copies it)"),
	  .risk = GK_T("it rewrites the boot loader's ethaddr, this unit's own MAC (an unusable one is refused and logged); the IP host's "
		  "MAC filter follows it at once"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (ethaddr)") },
	{ .key = "network.lct0_dev.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's MAC address (six hex pairs), set on its port lct0; the LAN port's MAC filter follows it"),
	  .when = GK_T("the LCT must answer from another MAC (the LAN port's MAC filter follows it)"),
	  .verify = GK_T("get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device)"),
	  .risk = GK_T("a MAC the router does not reach cuts LuCI, SSH and this API on the LAN: use --heartbeat") },
	/* the interfaces' own macaddr: netifd's fallback, read (by netifd and by the resolver alike) only while NO `config device`
	 * names the interface's netdev — a configuration where LuCI's Devices tab removed the section, or one older than r604. As
	 * network.lct.ifname: listed so that its readers are declared. */
	{ .key = "network.host.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_OLT,
	  .meaning = GK_T("The host interface's MAC where no device section names host (read only then; else network.host_dev.macaddr)"),
	  .when = GK_T("only on a configuration without a device section for host (LuCI's Devices tab can remove it): "
		  "else set network.host_dev.macaddr"),
	  .verify = GK_T("get file:/sys/class/net/host/address; get env:ethaddr"),
	  .risk = GK_T("no effect while a device section names host; without one it is the host MAC, with network.host_dev.macaddr's "
		  "effects") },
	{ .key = "network.lct.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's MAC where no device section names lct0 (read only then; else network.lct0_dev.macaddr)"),
	  .when = GK_T("only on a configuration without a device section for lct0 (LuCI's Devices tab can remove it): "
		  "else set network.lct0_dev.macaddr"),
	  .verify = GK_T("get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device)"),
	  .risk = GK_T("no effect while a device section names lct0; without one it is the LCT's MAC: a MAC the router does not reach "
		  "cuts LuCI, SSH and this API on the LAN") },
	{ .key = "network.lct.vlan", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the LCT is reached on VLAN vlan_id"),
	  .when = GK_T("the router reaches the module's LAN interface on a VLAN (tagged)"),
	  .verify = GK_T("status reach; inspect -- logread -e LCT"),
	  .risk = GK_T("on while the router does not tag, or off while it tags, cuts LuCI, SSH and this API: use --heartbeat") },   /* F6: applied at boot too (the lct step) */
	{ .key = "network.lct.vlan_id", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .lo = 1u, .hi = 4094u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's VLAN id (1-4094), used when vlan is 1"),
	  .when = GK_T("network.lct.vlan is 1 and the router tags another VLAN"),
	  .verify = GK_T("status reach; inspect -- logread -e LCT"),
	  .risk = GK_T("only with network.lct.vlan 1; a VLAN the router does not tag cuts LuCI, SSH and this API: use --heartbeat") },
	/* netifd applies it; the boot's lct step reads it (lct.sh's F7 line: a log line and a commit when it is not static) */
	{ .key = "network.lct.proto", .trigger = "change", .effect = "live", .owner = "netifd", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("netifd's protocol of the LCT (static by default)"),
	  .when = GK_T("none: the LCT is static by design"),
	  .verify = GK_T("get uci:network.lct.proto reads static"),
	  .risk = GK_T("anything but static loses the LCT's static address (LuCI, SSH, this API); the boot only logs that it sets it back") },
	/* the module's LLDP / MNDP announcements on its host link, transmit only (src/lldp_mndp/lm.h). The service
	 * /etc/init.d/lldp_mndp is the option's one reader: an instance only while it is 1 — off, no process, no socket, no timer */ /*@ TASKS #789 (W1337) */
	{ .key = "gpon.onu.lldp_mndp", .trigger = "change", .effect = "live", .owner = "lldp_mndp",
	  .reader = "omci-utils-ng/src/lldp_mndp/files/lldp_mndp.init",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = announce the module to the router every 30 s with LLDP and MikroTik's MNDP (hostname, model, firmware version, the LCT address and MAC); 0 or empty = nothing is sent"),
	  .detail = GK_T("Announces the module to the router every 30 seconds with LLDP (IEEE 802.1AB) and MNDP (MikroTik"
		  " neighbour discovery), so it appears in the router's neighbour list: its hostname, model, firmware version"
		  " and the address and MAC of this management interface. Nothing about the fibre line, the operator or the"
		  " GPON credentials is sent, and nothing is ever sent toward the fibre.\nTurn it on to find the module's"
		  " address from the router (for example MikroTik IP › Neighbors) or to document the network. Off (default):"
		  " nothing is sent. Applied immediately on Save & Apply."),
	  .when = GK_T("the owner wants the module listed in the router's neighbour table (LLDP / MikroTik MNDP), e.g. to find its management address"),
	  .verify = GK_T("inspect -- logread -e lldp_mndp (it says when it starts announcing and why a round sends nothing)"),
	  .risk = GK_T("none on the line: frames go only to the router on the LCT interface; the router learns the hostname, model, firmware version and the LCT address") },
	/* K · U-Boot / actions / calibration */
	{ .key = "gpon.onu.asc", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the serial console (ASC0) is on at the next boot (U-Boot)"),
	  .detail = GK_T("The module's serial console on the SFP edge pins (3.3 V UART). Which SFP signals those pins carry depends on"
		  " the board: on the Huawei MA5671A family a host may read them as a transmitter fault (TX_FAULT); on the Nokia"
		  " G-010S-A they are the module-present and TX_DISABLE pins, so while the console is on a router that checks"
		  " module-present does not see the module at all.\nWhere the module can switch these pins itself (the G-010S-A), a Save"
		  " & Apply moves them at once; otherwise the change applies at the next start. The module keeps the console as set"
		  " here, so it can serve as the recovery console."),
	  .when = GK_T("only when the serial console on the SFP edge pins is needed"),
	  .verify = GK_T("get env:asc0; it applies at the next boot"),
	  .risk = GK_T("on the MA5671A family some routers read the console pins as TX_FAULT and drop the port after the reboot; on the "
		  "G-010S-A the console holds module-present and TX_DISABLE, and a router that checks module-present sees no module. "
		  "The module then cannot be reached until the owner re-plugs it. Ask the owner first") },
	{ .key = "gpon.onu.rebootdirect", .trigger = "change", .effect = "action", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .judge = GKJ_REBOOT, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = Save & Apply reboots the module once, after rebootwait seconds"),
	  .detail = GK_T("A one-shot action: when a delay is set below, Save & Apply reboots the module after that many seconds; without a delay "
		  "nothing happens. The setting clears itself at the next boot."),
	  .when = GK_T("the owner's one-shot delayed reboot; an agent reboots with omng agent do reboot instead"),
	  .verify = GK_T("get env:rebootcause; get doc:boot after the reboot"),
	  .risk = GK_T("never try it: a reboot is an outage and the line registers again; without rebootwait nothing happens") },
	{ .key = "gpon.onu.rebootwait", .trigger = "change", .effect = "action", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 86400u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds before the one-time reboot of rebootdirect"),
	  .detail = GK_T("Seconds to wait before the one-shot reboot. 60-300 is recommended."),
	  .when = GK_T("with rebootdirect 1: the delay before that one reboot"),
	  .verify = GK_T("inspect -- logread -e Reboot"),
	  .risk = GK_T("a value that is not a number or out of range schedules nothing (logged)") },
	{ .key = "gpon.goi.overwrite", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the next boot writes goivalue over the module's optic calibration (U-Boot goi_config)"),
	  .when = GK_T("only to restore this unit's own calibration from its backup, when inspect -- goi_decode shows goi_config damaged "
		  "or missing"),
	  .verify = GK_T("inspect -- logread -e goi_config (read back identical); inspect -- goi_decode; both options removed after the "
		  "write"),
	  .risk = GK_T("door goi_config; the calibration is per unit: another unit's or a damaged value can keep the laser from working "
		  "(no registration); a refused value is logged and both options stay") },
	{ .key = "gpon.goi.goivalue", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_TEXT, .hi = 65535u, .side = GKS_MODULE,
	  .meaning = GK_T("The optic calibration text written when overwrite is 1"),
	  .when = GK_T("with gpon.goi.overwrite 1: the calibration text to write, this unit's own backup only"),
	  .verify = GK_T("inspect -- logread -e goi_config; inspect -- goi_decode"),
	  .risk = GK_T("door goi_config; a value that drops a key of the current one is refused; another unit's values can keep the laser "
		  "from working") },
	/* L · maintenance: the monitor re-reads them at its HUP (its own procd trigger) */
	{ .key = "gpon.onu.tryreboot", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "registered", .label = GK_T("Reboot when not registered"),
	  .helps = GK_T("The line stays unregistered for long periods after the fibre is connected, and a restart brings it back."),
	  .tech = GK_T("Reboots the module when it stays out of O5 with the fibre connected, up to the number of attempts set on ONU Configuration."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the ONU stays out of O5 after the fibre is connected"),
	  .detail = GK_T("Reboots the module when it stays unregistered (out of O5, the operation state) after the fibre is"
		  " connected, up to the attempt limit below. Off by default."),
	  .when = GK_T("the line stays out of O5 for long periods after the fibre is connected and a reboot recovers it"),
	  .verify = GK_T("get doc:boot; get env:rebootcause"),
	  .risk = GK_T("up to totalreboottry reboots while the line is out of O5; each one is an outage") },
	{ .key = "gpon.onu.totalrebootwait", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Checks before such a reboot"),
	  .detail = GK_T("How many consecutive checks must find the ONU out of O5 before it reboots. 5-10 is recommended."),
	  .when = GK_T("tryreboot is on and the module reboots too soon or too late after the line leaves O5 with light present (one "
		  "check every 5-10 s)"),
	  .verify = GK_T("get doc:monitor reboot.waitnum, reboot.trynum"),
	  .risk = GK_T("only with tryreboot on and totalreboottry set; too low reboots on a short outage (each reboot is an outage)") },
	{ .key = "gpon.onu.totalreboottry", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Reboot attempts before the monitor gives up"),
	  .detail = GK_T("Maximum number of automatic reboots while the ONU cannot reach O5, after which it stops trying. 5-10 is recommended."),
	  .when = GK_T("tryreboot is on and the module keeps rebooting without reaching O5 (doc:monitor reboot.trynum)"),
	  .verify = GK_T("get doc:monitor reboot.trynum; get env:reboottry"),
	  .risk = GK_T("only with tryreboot on; each try is a reboot (an outage); the count is kept in the boot loader's reboottry") },
	{ .key = "gpon.onu.lct_restart_try", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "router", .label = GK_T("Restart LAN port when unreachable"),
	  .helps = GK_T("The link to the router stops passing traffic, and only a link restart brings it back."),
	  .tech = GK_T("Switches the LAN port off for 5 seconds and on again when both track addresses set on ONU Configuration stop answering."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = restart the LCT port when both track IPs stop answering"),
	  .detail = GK_T("When both addresses below stop answering, switches the module's LAN port (its link to the router) off for 5"
		  " seconds and on again. Needs both addresses, and \"Checks Before LAN Port Restart\" and \"LAN Port Restart"
		  " Attempts\" of at least 1. Off by default."),
	  .when = GK_T("the module's link to the router stops passing traffic and only a link restart recovers it (both track IPs stop "
		  "answering)"),
	  .verify = GK_T("get doc:monitor lct_restarts, lct_port_off"),
	  .risk = GK_T("needs trackip1, trackip2, total_lct_wait and total_lct_try; each restart takes the router link, and this API, "
		  "down for 5 s; a wrong track IP causes restarts") },
	{ .key = "gpon.onu.total_lct_try", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("LCT restart attempts"),
	  .detail = GK_T("Maximum number of LAN port restarts until the monitor itself restarts; after that the failures are only logged. 0 or "
		  "empty: never restarted. 5-10 is recommended."),
	  .when = GK_T("lct_restart_try is on and the restarts should stop after this many (doc:monitor lct_restarts)"),
	  .verify = GK_T("get doc:monitor lct_restarts"),
	  .risk = GK_T("0 or empty: no restart at all; each restart takes the router link down for 5 s") },
	{ .key = "gpon.onu.total_lct_wait", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Checks before an LCT restart"),
	  .detail = GK_T("How many consecutive failed checks are tolerated; the next one restarts the LAN port. 0 or empty switches the check "
		  "off. 5-10 is recommended."),
	  .when = GK_T("lct_restart_try is on and the port restarts on short losses of the track IPs (raise it; one check every 15-30 s)"),
	  .verify = GK_T("get doc:monitor lct_restarts"),
	  .risk = GK_T("0 or empty switches the check off; too low restarts the router link on a short ping loss") },
	{ .key = "gpon.onu.trackip1", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_IPV4, .side = GKS_MODULE,
	  .meaning = GK_T("An always-reachable LAN address the monitor pings (the router)"),
	  .detail = GK_T("An IPv4 address to ping — use one that is always reachable, such as the router's LAN address. If both track IPs are "
		  "unreachable the LAN port is restarted, so a wrong address causes restarts. Without leading zeros: the monitor skips the"
		  " check for an address such as 010.0.0.1."),
	  .when = GK_T("lct_restart_try is on: an address that always answers on the LAN (the router's)"),
	  .verify = GK_T("get doc:monitor lct_restarts stays while the router answers"),
	  .risk = GK_T("a wrong or silent address, with trackip2 silent too, restarts the router link; one with leading zeros is skipped") },
	{ .key = "gpon.onu.trackip2", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_IPV4, .side = GKS_MODULE,
	  .meaning = GK_T("A second always-reachable LAN address"),
	  .detail = GK_T("A second IPv4 address to ping. The LAN port is restarted only when BOTH track IPs fail."),
	  .when = GK_T("lct_restart_try is on: a second address that always answers; restarts need both silent"),
	  .verify = GK_T("get doc:monitor lct_restarts stays while the router answers"),
	  .risk = GK_T("a wrong or silent address, with trackip1 silent too, restarts the router link") },
	{ .key = "gpon.onu.disable_sigstatus", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the loss-of-signal check and the reset it can trigger are off"),
	  .detail = GK_T("Switches off the fibre-loss check, and with it \"Restore Defaults After 5 Signal Losses\"; switching it off"
		  " also cancels a restore that is waiting. Off by default (the check runs)."),
	  .when = GK_T("the owner wants no fibre-loss check and no los_restore; no other symptom calls for it"),
	  .verify = GK_T("get doc:monitor checks.sigstatus reads false"),
	  .risk = GK_T("1 switches the check off (0 or no option switches it on); it cancels a pending los_restore") },
	{ .key = "gpon.onu.los_restore", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = restore the default settings and reboot after 5 fibre losses within los_restore_window"),
	  .detail = GK_T("After 5 fibre signal losses within the window below, the signal must return for 10 seconds. The module then"
		  " restores the defaults and reboots. Another loss during those 10 seconds or disabling the fibre-loss check"
		  " cancels the restore. The module's address and netmask return to the defaults, and its gateway is removed. The"
		  " root password is removed. The module keeps its MAC address. Off by default."),
	  .when = GK_T("never for a test: an owner's switch for a module that must return to defaults after repeated fibre losses"),
	  .verify = GK_T("get uci:gpon.onu.los_restore"),
	  .risk = GK_T("the restore resets the LCT address (network.lct and the U-Boot ipaddr, netmask, gatewayip: doc:monitor"
		  " los.restore_address) and removes the root password, then reboots;"
		  " kept after a trial, it can fire long after the trial ended") },
	{ .key = "gpon.onu.los_restore_window", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 10u, .hi = 86400u, .def = "|600", .side = GKS_MODULE,
	  .meaning = GK_T("Seconds of the loss-of-signal window (default 600)"),
	  .detail = GK_T("The 5 losses must fall within this many seconds, and the signal must be back before this time, counted from the first "
		  "of them, has passed. 10-86400; default 600 (10 minutes). Read by the monitor service."),
	  .when = GK_T("los_restore is on and the owner's gesture (5 fibre losses) needs a longer or shorter window"),
	  .verify = GK_T("get doc:monitor los.window_s"),
	  .risk = GK_T("only with los_restore on; a long window lets ordinary losses add up to a restore (addresses and root password "
		  "reset, then a reboot)") },
	{ .key = "gpon.onu.cop_reboot", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "traffic", .label = GK_T("Reboot on COP error"),
	  .helps = GK_T("Traffic stops while the packet engine keeps reporting a self-check error."),
	  .tech = GK_T("Reboots the module when the packet engine's COP check reports an error, instead of only logging it."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the packet engine's COP check reports an error"),
	  .detail = GK_T("Reboots the module when the packet engine's self-check reports an error. Off by default: the error is only"
		  " logged."),
	  .when = GK_T("the packet engine's self-check keeps reporting an error (doc:monitor cop_errorcode below -4000) and only a reboot "
		  "clears it"),
	  .verify = GK_T("get doc:monitor checks.cop_reboot; inspect -- logread -e copreboot"),
	  .risk = GK_T("an error that persists reboots the module again after every boot; each reboot is an outage") },
	{ .key = "gpon.onu.fifo_overflow_action", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "olt", .label = GK_T("On event queue overflow"),
	  .helps = GK_T("The module keeps losing the OLT while the system log shows event queue overflows."),
	  .tech = GK_T("Chooses what follows an overflow of the driver's event queue (FIFO overflow): restart the GPON service, reboot the module, or only log it."),
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "restart|reboot|log", .def = "|restart", .side = GKS_MODULE,
	  .meaning = GK_T("What the monitor does when omcid stops reading the ONU driver's event queue: restart omcid (the default), reboot, or only log it"),
	  .detail = GK_T("When the GPON service stops reading the driver's events (PLOAM, alarms, link changes), its queue overflows"
		  " and the kernel log shows \"FIFO[device] overflow\". This decides what happens after more than 25 new such"
		  " lines.\nRestart the GPON service (default): the module registers with the OLT again, at most once every 5"
		  " minutes.\nReboot the module: the whole module restarts (about 75 seconds), as the original firmware"
		  " did.\nOnly log it: one log line per episode, nothing else.\nApplied within a second on Save & Apply."),
	  .when = GK_T("the kernel log shows 'FIFO[device] overflow' (inspect -- logread)"),
	  .verify = GK_T("inspect -- logread -e omcid"),
	  .risk = GK_T("restart = omcid restarts and the line re-registers (an attempt)") },
	{ .key = "gpon.onu.enable_txstatus", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "registered", .label = GK_T("Laser auto re-enable"),
	  .helps = GK_T("The line does not come back after the OLT stopped the module, because the laser stays off."),
	  .tech = GK_T("The monitor switches the laser back on when it finds it off after an emergency stop (O7) or power saving."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the monitor switches the laser back on when it finds it off"),
	  .detail = GK_T("When the laser stays off after an emergency stop from the OLT (O7) or after power saving, the monitor"
		  " switches it back on; a laser switched off on purpose, or already off when the monitor started, stays off."
		  " Leave this off unless the laser is known to stay off by itself: it emits invisible infrared light."),
	  .when = GK_T("the laser is known to stay off after an emergency stop (O7) or power saving ended"),
	  .verify = GK_T("state pon reaches O5 again after such a stop"),
	  .risk = GK_T("the monitor switches the laser back on by itself (invisible infrared light); leave it off unless the laser is known to "
		  "stay off") },
	{ .key = "gpon.onu.rebootlog", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = keep a debug log in /root across automatic reboots"),
	  .detail = GK_T("Saves a debug log to /root/ before an automatic reboot, so the cause can be read afterwards. It is written to flash, so"
		  " enable it only while investigating."),
	  .when = GK_T("the cause of the monitor's automatic reboots must be read after them"),
	  .verify = GK_T("after an automatic reboot: get file:/root/one_click"),
	  .risk = GK_T("each automatic reboot writes the log to flash: leave it off otherwise") },
	/* the OLT firmware guard: read per call by omcid's PATH wrappers */ /*@ #485, D36 */
	{ .key = "gpon.onu.olt_fw_guard", .trigger = "change", .effect = "live", .owner = "fwguard", .reader = "omci-utils-ng/src/fwguard/files/common.sh",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|1", .side = GKS_MODULE,
	  .meaning = GK_T("1 (the default) = omcid's firmware guard is on: no flash write or env write from an OLT download; 0 = off"),
	  .detail = GK_T("This firmware never installs the operator's firmware, with or without the safety net. The safety net is a second "
		  "line of defence: it stops the GPON service from writing firmware to flash or choosing which firmware starts."
		  "" GK_PART "On: the GPON service cannot write firmware to flash or choose which firmware starts." GK_PART "Off:"
		  " only the safety net is off. The module still never installs the operator's firmware."),
	  .when = GK_T("not needed with this firmware: its GPON service never writes the operator's firmware to flash"),
	  .verify = GK_T("doc:olt_requests sw_download"),
	  .risk = GK_T("off removes the second line of defence against firmware written to flash; omcid never installs the operator's firmware "
		  "either way") },
	/* M · LuCI's own state and the logger */
	{ .key = "gpon.ui.expert", .trigger = "change", .effect = "ui", .owner = "luci", .reader = GK_LUCI_RPC,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = LuCI shows the Expert pages and fields"),
	  .when = GK_T("the owner's preference (LuCI's Simple / Expert switch); no symptom"),
	  .verify = GK_T("get uci:gpon.ui.expert"),
	  .risk = GK_T("try changes only the option; LuCI's own switch also swaps the menu (help actions: luci.gpon.ui_mode_set)") },
	{ .key = "pon_watch.main.enabled", .trigger = "change", .effect = "live", .owner = "pon_watch", .reader = "owrt:package/gpon/gpon-pon-watch/files/pon_watch.init",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "1|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the logger runs"),
	  .when = GK_T("a report is needed and state logger.running is false, or the owner wants no logging"),
	  .verify = GK_T("state logger.running; omng agent report"),
	  .risk = GK_T("0 stops every report (report rc 7) and the history a later diagnosis reads; even a manual start is refused") },
	{ .key = "pon_watch.main.collect_personal", .trigger = "change", .effect = "live", .owner = "pon_watch", .reader = "owrt:package/gpon/gpon-pon-watch/src/pon_watch.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the logger's reports keep personal data (never the cloning credentials)"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the owner's consent, on the PON Logger page"),
	  .verify = GK_T("get uci:pon_watch.main.collect_personal; state logger.personal_data"),
	  .risk = GK_T("1 = the logger's reports keep personal data (never the serial, PLOAM password or LOID pair)") },
	/*@ N · the agent API (TASKS #669, W947): its switch (read at every call; switching it off reverts an open trial —
	 * src/agent/files/omci_agent.init) and the trials' default / longest time. The PON Logger page writes the switch and the
	 * monitoring key's (D39: form fields; GK_LUCI — gpon_keys_check.py K10, W1231); the agent itself never writes either */
	{ .key = "omci_agent.main.enabled", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the agent API is on"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the API's switch, on the PON Logger page; off, every verb but status and help "
		  "answers rc 5"),
	  .verify = GK_T("omng agent status enabled"),
	  .risk = GK_T("an agent never switches its own access") },
	{ .key = "omci_agent.main.revert_after", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.uc",
	  .flags = GK_OWNER, .kind = GKF_UINT, .lo = 1u, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds after which an agent's change is reverted unless confirmed (the default trial time)"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the trial time of a try without --revert-after"),
	  .verify = GK_T("get uci:omci_agent.main.revert_after; try --dry-run trial.revert_in_s"),
	  .risk = GK_T("a long default keeps a bad change in force longer before it reverts") },
	{ .key = "omci_agent.main.max_revert_after", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.uc",
	  .flags = GK_OWNER, .kind = GKF_UINT, .lo = 1u, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("The longest trial time an agent may ask for, in seconds"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the longest --revert-after or --heartbeat a try may ask"),
	  .verify = GK_T("get uci:omci_agent.main.max_revert_after"),
	  .risk = GK_T("it bounds every trial and heartbeat") },
	/* the switch-off after this many seconds with no agent call (the idle instance re-reads it every tick) and the
	 * issue page `omng agent issue` points the owner to (read at each call) */ /*@ W1007 */
	{ .key = "omci_agent.main.idle_off", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/ag_auth.c",
	  .flags = GK_OWNER, .kind = GKF_UINT, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds with no agent call after which the agent API switches itself off; 0 = never"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the API switches itself off after this many seconds without a call; 0 = never"),
	  .verify = GK_T("omng agent status login.idle_off_s, login.off_in_s"),
	  .risk = GK_T("0 leaves the API and its HTTP login on until the owner switches them off") },
	/*@ TASKS #739 item 7: the read-only monitoring key's switch — the login omci-monitor made / removed by `omng agent auth` at the
	 * service's reload (the reload trigger on omci_agent) and by the owner's `omng agent monitor_key` */
	{ .key = "omci_agent.main.monitor", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/ag_auth.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the read-only monitoring key is on: an HTTP login that can read the telemetry snapshot and nothing else"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the read-only telemetry login for a monitoring system, on the PON Logger page"),
	  .verify = GK_T("omng agent status monitor.enabled, monitor.ready"),
	  .risk = GK_T("on, that login reads the telemetry snapshot only (no credential, no write)") },
};
const unsigned GPON_KEYS_N = sizeof GPON_KEYS / sizeof GPON_KEYS[0];
/*@ THE BITS OF THE IOP MASK (W1265; W1334 §5.6, step 6: the policy row iop_mask of common/profile_fields.h PROFILE_POLICY — an
 * item `iop_mask=N` of the custom profile's `list policy` — since its option gpon.onu.omci_iop_mask left the registry with part
 * O3): one row per bit omcid tests with omcid_iop_isset, ended by a row with bit 0 (gpon_keys_tsv.c prints them as the `bit`
 * rows of the cell row iop_mask) */
const struct gpon_key_bit GK_IOP_BITS[] = {
		{ .bit = 0x01u, .word = "multicast", .known = true, .src = "omcid_mcc.c omcid_me_mcast.c",
		  .stage = "service", .helps = GK_T("TV is set up, but the channels the router asks for do not play."),
		  .tech = GK_T("Forwards multicast without regard to its VLAN and carries channel requests the multicast profile marks unauthorised."),
		  /*@ (W1461 LR2: tested — TV played with the bit set on the line filed as 2026-11-10_r679_notjones_ptin_tv, W1260) */
		  .label = GK_T("TV: pass channel requests the OLT has not authorised, and forward TV whatever VLAN it arrives on"),
		  .detail = GK_T("TV is forwarded VLAN-unaware even where the OLT has named a VLAN for the channels (without the bit that happens only for"
		    " an OLT whose vendor id is ALCL, or while the OLT has named none), and channel requests the profile marks unauthorised are"
		    " carried instead of dropped (only with the bit, on ALCL too)"),
		  .when = GK_T("TV is set up (doc:tv services[]) but the channels the router asks for do not play"),
		  .verify = GK_T("doc:tv watching.channels and their traffic"),
		  .risk = GK_T("channels the OLT did not authorise are passed on") },
		{ .bit = 0x02u, .word = "tcont_keep", .known = true, .src = "omcid_me_datapath.c",
		  .stage = "traffic", .helps = GK_T("The upload stops after a while although the line stays registered."),
		  .tech = GK_T("Keeps a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF instead of deleting it."),
		  .untested = true,
		  .label = GK_T("Keep an upstream channel (T-CONT) when the OLT releases it"),
		  .detail = GK_T("a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF (de-allocation) is kept instead of deleted"),
		  .when = GK_T("upstream stops after the OLT resets a T-CONT while the line stays in O5 (inspect -- qos_hw: the T-CONT gone; inspect --"
		    " us_grant: no grant)"),
		  .verify = GK_T("inspect -- qos_hw keeps the T-CONT across the OLT's reset"),
		  .risk = GK_T("upstream bandwidth stays held for a T-CONT the OLT meant to free") },
		{ .bit = 0x04u, .word = "ds_discard", .known = true, .src = "omcid_me_vlan.c",
		  .stage = "service", .helps = GK_T("The router receives traffic of VLANs no service uses."),
		  .tech = GK_T("Makes every downstream default rule of the extended VLAN tagging (ME 171) discard once an upstream rule changes tags, except on Huawei and Alcatel-Lucent OLTs."),
		  .untested = true,
		  .label = GK_T("Once a VLAN rule changes upstream tags, drop downstream traffic no rule matches (not on Huawei or Alcatel-Lucent "
		    "OLTs)"),
		  .detail = GK_T("only for an OLT that is neither Huawei (HWTC) nor Alcatel-Lucent (ALCL): when any extended-VLAN row's upstream action "
		    "is not the default one, every downstream default rule discards, so downstream frames no specific rule matches are "
		    "dropped"),
		  .when = GK_T("the router receives downstream frames of VLANs no service needs (inspect -- vlan_hw: the default downstream rules pass)"),
		  .verify = GK_T("inspect -- vlan_hw: the default downstream rules discard"),
		  .risk = GK_T("downstream traffic that only a default rule carried stops") },
		{ .bit = 0x08u, .word = "ds_no_prio", .known = true, .src = "omcid_me_vlan.c",
		  .stage = "traffic", .helps = GK_T("Some downstream traffic does not reach the router while the rest does."),
		  .tech = GK_T("Clears the priority match of every downstream extended VLAN rule (ME 171), so the rules no longer match on 802.1p."),
		  .untested = true,
		  .label = GK_T("Downstream VLAN rules ignore the priority bits (802.1p) when matching"),
		  .detail = GK_T("every downstream extended-VLAN rule's two priority-match enables (outer and inner tag) are cleared: the rules stop "
		    "matching on the 802.1p priority"),
		  .when = GK_T("downstream frames of one priority miss the rule meant for them (inspect -- vlan_hw)"),
		  .verify = GK_T("inspect -- vlan_hw: the downstream rules no longer match on priority"),
		  .risk = GK_T("rules that separate traffic by priority no longer do") },
		{ .bit = 0x10u, .word = "rate_x125", .known = true, .src = "omcid_me_qos.c",
		  .stage = "traffic", .helps = GK_T("A service runs at a small fraction of the plan, about 1/125 of it."),
		  .tech = GK_T("Reads the GEM traffic descriptor's CIR and PIR (ME 280) as kbit/s instead of bytes/s, multiplying them by 125."),
		  .label = GK_T("The OLT's speed limits are in kbit/s: multiply them by 125"),
		  .detail = GK_T("a GEM traffic descriptor's CIR and PIR are multiplied by 125: the OLT's numbers are read as kbit/s instead of G.988's "
		    "bytes/s. Off, the module decides: kbit/s from a Huawei OLT to an ONT presented as HWTC at OMCC 0x80, bytes/s otherwise "
		    "(doc:service_map td_unit says which and why)"),
		  .when = GK_T("a service is limited to about 1/125 of the plan while doc:service_map td_unit reads bytes (doc:qos_prov rates; "
		    "inspect -- qos_hw shaper rates)"),
		  .verify = GK_T("doc:service_map td_unit: unit kbit, by owner; inspect -- qos_hw: the meter rates are 125 times the descriptor's"),
		  .risk = GK_T("on an OLT that sends bytes/s the limits become 125 times too high (no effective limit)") },
		{ .bit = 0x20u, .word = "common_ip", .known = false, .src = "omcid_me_vlan.c",
		  .label = GK_T("Common IP handling for VLAN rules, with Layer 2 metering only"),
		  .detail = GK_T("at each extended-VLAN set-up the packet engine's common IP handling and Layer 2-only metering are switched on; what "
		    "this changes in the traffic is not decoded"),
		  .risk = GK_T("unknown: the effect on traffic is not decoded, and no line is known to need it") },
		{ .bit = 0 } };
#endif

/* THE LOOKUPS (gpon_keys_table.c: no other dependency, so a reader that only needs a flag links the table alone) */
/* the row of key, or NULL */
const struct gpon_key *gk_row(const char *key);
/*@ THE truth of a flag option (W1280, TASKS #777 R3: one rule for every C reader — until then each reader had its own spelling:
 * str_eq(v, "1"), the monitor's is_one, omcid's gk_check + str_eq, sfp_i2c's 1/true/on/yes): value is the stored text (NULL = the
 * option absent), blanks at either end dropped (BLANKS). ON exactly when it is "1"; empty or absent = the option's default — ON
 * only when the def column counts the absent option and "1" alike (gpon.onu.olt_fw_guard), else OFF; any other text (0, a refused
 * word) = OFF. false for a key whose row is no GKF_FLAG (port_scoping/scripts/gpon_keys_check.py K11: every gk_flag() call with a
 * literal key names a GKF_FLAG row) */
bool gk_flag(const char *key, const char *value);
/* is value (NULL or "" = the option absent) one of the stored forms of the def column (the default)? NULL = the option absent only */
bool gk_def_has(const struct gpon_key *k, const char *value);
/*@ the default VALUE: the def column's first non-empty item into out ("" and false when there is none or it does not fit cap) —
 * the bring-up's value for an empty or refused driver argument, the agent's `default` */
bool gk_def_value(const struct gpon_key *k, char *out, size_t cap);
/* the words of a column: a side ("olt", "router", "module"), a judge class ("line", "credential", "router", "tv", "reboot"), a
 * kind ("uint", "num", "enum", "flag", "word", …: the GKF_ name in lower case) — "?" for a value without a word */
const char *gk_side_name(enum gk_side side);
const char *gk_judge_name(enum gk_judge judge);
const char *gk_kind_name(enum gk_kind kind);
/* the flags as `config_onu keys` prints them: decl, secret, luci, olt, owner joined by ',' ("" for none) */
void gk_flags_text(unsigned flags, char *out, size_t cap);

/*@ THE KEY TABLE AS TEXT (gpon_keys_tsv.c, W1280): what `config_onu keys` prints — the header "omng-keys 5", then one TSV row per
 * option, in the table's order: key, trigger, effect, owner, reader, flags (gk_flags_text, "-" = none), form (gk_form_spec),
 * format (gk_format_text), meaning, side, detail, when, verify, risk, kind (gk_kind_name), def (the column as it is, "-" = NULL),
 * judge (gk_judge_name), also, label (W1334 K2c: the option's own label, "-" = none), and W1461 LR1's last-resort members:
 * rescue (1/0), stage ("-" = none), helps, tech, untested (1/0), suggest ("-" = none); then one `bit` row per bit of a bit option:
 * bit, key, 0xNN, word, known (1/0), src, label, detail, when, verify, risk, stage, helps, tech, untested (1/0), suggest — its key
 * field the id of the cell row whose home the option is (iop_mask), else the option's key. Then
 * W1334 §5.5 THE TABLES (common/profile_fields.h; a row whose first field holds no dot is a row KIND, and a reader refuses a kind
 * it does not know): `group` id · title · lead; `cell` id · kind (attribute | shape | policy) · cell (the coordinate | -) · name ·
 * group · form · common (1 | 0) · store (unit | profile) · home (the option's path, or cell:COORD) · help; `word` the cell row's
 * id · word · label, one per word of a policy row, in order; `fact` kind · name · help. The texts are escaped (gpon_keys.c
 * gk_tsv_text: \\ \n \f \t \r, "-" = none; meaning is printed as it is: it has no tab or line break, keys_test.c R). W1280
 * appended kind, def, judge and also at the END of an option row, W1334 K2c label after them (rpcd luci.gpon key_forms reads the
 * first 14 by position).
 * out NUL-terminated; false when it does not fit cap
 * (a table cut short is never printed). The form of gpon.onu.persona names the library the program set
 * (gk_persona_devices_set: config_onu asks omcid first; the host printer knows none). */
bool gk_keys_tsv(char *out, size_t cap, size_t *len);

/* THE VALIDATOR (gpon_keys.c). get(u, key) answers a related option's value as the caller sees it (the staged one where a
 * change is being made; NULL = absent); get may be NULL (every related option absent). Returns GK_OK, GK_REFUSED (why = the
 * plain reason, without the value when the option is a credential) or GK_UNKNOWN (no row: why says so). */
#define GK_OK 0
#define GK_REFUSED 1
#define GK_UNKNOWN 2
typedef const char *(*gk_get_fn)(void *u, const char *key);
/* THE VALIDATOR BY FORM: value against a form in gk_form_spec's grammar — the form a cell row's `form` gives (a
 * PROFILE_FIELDS cell: `config_onu key_check`'s cell:COORD lines), so the page's validator by kind and this one are the pair the
 * shared vectors prove. The kinds a cell's form has: uint, num, enum, ident, omcc, hex. name = what a refusal names (the cell
 * row's home). Returns GK_OK, GK_REFUSED (why) or GK_UNKNOWN (a form of another kind, or none: why says so) */ /*@ W1334 §5.5 */
int gk_form_check(const char *name, const char *form, const char *value, char *why, size_t cap);
/*@ W1334 §5.6 (part O2): a form in plain words, as gk_format_text gives a row's ("a number from 0 to 65535 …") — what a status
 * document says a refused value is not, never the value itself (STATUS_SCHEMA §24.1 changes[].why); "" = no form a cell has */
void gk_form_text(const char *form, char *out, size_t cap);
/*@ a text of the table as one TSV field (`config_onu keys`, W1265): \\ \n \f \t \r escaped as two characters each (rpcd
 * luci.gpon key_forms and the gates undo it); NULL or "" = "-". The length written (out NUL-terminated), or 0 when it does not
 * fit cap */
size_t gk_tsv_text(const char *s, char *out, size_t cap);
int gk_check(const char *key, const char *value, gk_get_fn get, void *u, char *why, size_t cap);
/* THE validator ITEM BY ITEM — a list option's value (gk_list_max > 0: a row list, a custom profile's cells or
 * policy) judged as gk_check judges it, each item reported in its order: cb(u, item, len, GK_OK | GK_REFUSED, why) — item points
 * into value (len bytes, no NUL), why = gk_check's own words for that item (NULL when taken). An item its grammar refuses names
 * no COORD / NAME / LAYER.KIND; the LATER of two items naming one is refused. A fault of the value as a whole (a blank at either
 * end, an empty item, a kind the validator does not know: the walk ends there) and more items than the list holds are reported
 * with item NULL. Returns what gk_check returns for the same value (GK_OK = every report taken; "" = GK_OK, nothing reported);
 * GK_UNKNOWN for a key that is no list option (nothing reported). omcid's profile_resolve answers checks[] with it */ /*@ W1334 §5.6 (part O5b) */
typedef void (*gk_item_fn)(void *u, const char *item, size_t len, int verdict, const char *why);
int gk_check_items(const char *key, const char *value, gk_item_fn cb, void *u);
/* the format as plain words ("a number from 1 to 3", "one of: pptp, veip", …), for the reference and the key table */
void gk_format_text(const struct gpon_key *f, char *out, size_t cap);
/* THE validator's words for a text of key it refuses — "it is not " and the row's format text — never the
 * text itself (a refused text may be anything: owner.json's why, omcid.json's omcc_version.rejected / log.level_rejected) */ /*@ W1334 part O5c */
void gk_refused_words(const char *key, char *out, size_t cap);
/* the word of a GKF_ENUM row's list that value names — the row's own spelling (a row of lo 1 is read in any
 * case) — into out (cap bytes): true; false when THE validator does not take value as one of them (or key is no enum) */ /*@ W1334 part O5c */
bool gk_enum_word(const char *key, const char *value, char *out, size_t cap);
/*@ THE number grammar of GKF_NUM (W1036, R2 #2): "0x"/"0X" and 1-8 hex digits, or decimal digits (a leading 0 is decimal); no
 * sign, no blank; at most 4294967295. omcid reads gpon.onu.omci_iop_mask and gpon.onu.pon_slot with it — the validator and the
 * reader are this one function. true + *out (may be NULL) = a number. */
bool gk_num(const char *s, unsigned *out);
/*@ THE LCT device rule (W1036 R2 #3, W1035: config_onu's LAN_PORT filter and omcid's -g LCT port read the same): the interface's
 * device as netifd uses it — netifd's own answer (`network.interface.lct status` "device") when it gave one, else netifd's
 * precedence over the configuration (interface.c: a `device` option, even an empty one, beats `ifname`): network.lct.device
 * when the option exists, else the first word of the legacy network.lct.ifname (a restored stock2 / 19.07 / vendor archive names
 * lct by ifname only). netifd_dev NULL or "" = no answer; device / ifname NULL = the option does not exist. out "" = no device.
 * How a program asks netifd is its own (config_onu: the ubus CLI, co_knobs.c co_lct_device; omcid: its libubus glue) */
void gk_lct_device(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname);
/*@ the format for a program (W1025: `config_onu keys`' form column, which rpcd luci.gpon key_forms hands to LuCI's validators,
 * gpon.js KEYS-PURE): KIND[:ARG…], every bound the C validator applies — uint:LO:HI · num:LO:HI · enum:A|B (a GKF_FLAG too) ·
 * enumi:A|B (W1334 part O5c: one of the words in any case — GKF_ENUM lo 1) · word ·
 * text:N · safe:N · file:N · ident:N (bytes) · serial · ploam:N (bytes) · omcc:V,V,… · uvlan:VLO:VHI · tvlan:VLO:VHI:PMAX:PAIRS ·
 * mgmt:VLO:VHI · ipv4 · ipv4:prefix · mac · a0:text:N | a0:oui:N | a0:date:N (the field's bytes) · br:LO:HI ·
 * prow:KIND:MAX[:W|W…] (W1189: a row list of at most MAX items,
 * KIND quirk / answer / attr / class / fact; the words of omng_prof_rows.h a row of that kind may name — quirk: the quirk words,
 * answer: the actions, fact: the fact names; attr / class have none) · W1334 §5.6: ident:N:1 (C2: never zero bytes only) ·
 * prow:fact:MAX:KINDS:LAYERS (the custom profile's switches: the KINDs a switch names, then model|family) ·
 * pcell:MAX:COORD=FORM;COORD=FORM… (every cell a custom profile may hold, with the form of its value) ·
 * ppolicy:MAX:NAME=FORM;NAME=FORM… (every row of the answer policy, enum:WORDS or its form) ·
 * ucell:MAX:CLASS.ATTR=ident:N;… (W1446 ED1: the unit's own card values — every coordinate kind, the width of its field). "" without a row, or when it does
 * not fit cap. */
void gk_form_spec(const struct gpon_key *f, char *out, size_t cap);
/* the most items of a list (GKF_PROW, GKF_PCELL, GKF_PPOLICY, GKF_UCELL: hi), 0 for an option that is no list */
unsigned gk_list_max(const struct gpon_key *f);
/* the longest ITEM a list takes, in bytes: a row of the row grammar (longer is no row of any kind), a custom profile's cell
 * (COORD=VALUE: 7.0.5 with every byte of its 25 written \xHH is 106) */
#define GK_PROW_ITEM_MAX 95u
#define GK_PCELL_ITEM_MAX 127u
/*@ W1446 ED1 (4), TASKS #871: THE UNIT'S OWN CARD VALUES (gpon.onu.unit_cell, GKF_UCELL) — one item CLASS.INSTANCE.ATTR=VALUE:
 * CLASS.ATTR one of the card identity's per-unit attributes (gk_ucell_width: 5.4 / 5.5 cardholder expected / actual equipment id,
 * 20 bytes; 6.3 circuit pack serial number 8, 6.4 version 14, 6.5 vendor id 4, 6.9 equipment id 20 — G.988 9.1.5 / 9.1.6, the
 * widths of omcid's own class tables, omcid_me_equip.c), INSTANCE a decimal 0-65535, VALUE in the identity grammar (omng_ident.h:
 * \0, \xHH, a blank written \x20; a zero byte anywhere — a card's serial is bytes), never empty, at most the field's width (a
 * shorter value is padded with 0x00). gk_ucell_width: the width, 0 = no such coordinate kind. gk_ucell_parse: one item into *out
 * (its bytes padded to len = the width): true, or false + why (plain words, never the value) */
struct gk_ucell { unsigned short cls, inst; unsigned char attr, len; unsigned char b[20]; };
#define GK_UCELL_KINDS 6u
unsigned gk_ucell_width(unsigned cls, unsigned attr);
bool gk_ucell_kind(unsigned i, unsigned *cls, unsigned *attr, unsigned *width);   /* the i-th coordinate kind (0..GK_UCELL_KINDS) */
bool gk_ucell_parse(const char *item, struct gk_ucell *out, char *why, size_t cap);
/*@ W1446 IDR (TASKS #871): WHERE AN ORIGINAL ONT TAKES A CARD-IDENTITY VALUE FROM — the ONE statement a model makes of a derived card
 * value, per kind of the six above (its member `cp_hw_ver_sync`: an object {"KIND": SOURCE}, or one of the owner's three presets
 * 0 | 1 | all; omcid_library.c, omcid_config.c card_resolve). The sources: serial (the unit's GPON serial as the OLT reads it, 8
 * bytes: 6.3 alone) · serial_vendor (its 4-letter vendor code) · ont_version (256.2 in force) · equipment_id (257.1 in force) ·
 * vendor_id (256.1 in force) · mac (the unit's MAC, 6 bytes) · empty (zero bytes). A text source is laid by the padding in force,
 * a shorter value padded. gk_card_src_word: the word of a source (NULL: none); gk_card_src_of: a word's source (-1: none);
 * gk_card_src_fits: the source can fill a field of that width (serial 8 only; mac 6, serial_vendor 4 or wider; a text any);
 * gk_ucell_kind_of: the index of a kind (gk_ucell_kind), -1 = not one */
enum gk_card_src { GK_CS_NONE = 0, GK_CS_SERIAL, GK_CS_SERIAL_VENDOR, GK_CS_ONT_VERSION, GK_CS_EQUIPMENT_ID, GK_CS_VENDOR_ID,
		   GK_CS_MAC, GK_CS_EMPTY, GK_CS__N };
const char *gk_card_src_word(unsigned s);
int gk_card_src_of(const char *w);
bool gk_card_src_fits(unsigned s, unsigned width);
int gk_ucell_kind_of(unsigned cls, unsigned attr);
/* what a list names AT MOST ONCE — a custom profile's cell (its COORD), policy item (its NAME) or switch (its
 * LAYER.KIND) — of one item of f into id (cap bytes): true; false for an item of a list without the rule, or no such item */ /*@ W1334 §5.6 */
bool gk_list_item_id(const struct gpon_key *f, const char *item, char *id, size_t cap);
/* the form of cell COORD's value (PROFILE_FIELDS: its own form, else its option's — gk_form_spec) into out, and
 * whether the cell is one of the six common ones (*common, may be NULL): true; false = not a cell of the identity */ /*@ W1334 §5.6 */
bool gk_cell_form(const char *coord, char *out, size_t cap, bool *common);
#define GK_CELL_FORM_MAX 128u
/* a custom profile section's name — u_ + 1 to 22 of a-z 0-9 _ (the prefix reserved: no fixed section starts so) */ /*@ W1334 §5.6 */
bool gk_profile_section(const char *name, size_t n);
/* key gpon.u_NAME.OPTION -> OPTION (a pointer into key), NAME into section (cap bytes, may be NULL); NULL for any other key */
const char *gk_profile_option(const char *key, char *section, size_t cap);

/*@ W1334 §5.6 THE COMPARISON behind persona.overrides[] (C3) — ONE pure function for its three producers (the status, omcid's
 * profile_resolve, the import plan). A side is what a cells[] row carries of it: value (the text an owner would type, in the
 * row's form) and hex (the bytes the OLT reads, as hex digits; NULL where the row is no attribute); a side that states nothing
 * (the owner: no item / option; the model: state per unit or not known) is NULL or has neither.
 *   GK_CMP_NONE     the owner states nothing: no `owner`, no `same`, never in overrides[]
 *   GK_CMP_SAME     equal by MEANING (C3: kept, shown `same: true`, not in overrides[]) — the bytes when both sides have them,
 *                   else the values by the row's form (gk_form_same)
 *   GK_CMP_DIFFERS  the owner's value replaces the model's: a row of overrides[] — also when the model states nothing */
struct gk_cmp_side { const char *value, *hex; };
enum { GK_CMP_NONE = 0, GK_CMP_SAME, GK_CMP_DIFFERS };
int gk_compare(const char *form, const struct gk_cmp_side *owner, const struct gk_cmp_side *model);
/* two values of one form, equal by MEANING, not spelling: num (decimal or 0x hex: 16 = 0x10 = 016), uint / omcc (decimal: 016 =
 * 16), hex (the digits' case), ident:N (the N bytes the field holds: \x41 = A, a trailing \0 = the padding the grammar adds),
 * enumi (the word in any case: VEIP = veip); every other form (enum, text, file …) by its spelling. A value its form refuses
 * compares by its spelling */
bool gk_form_same(const char *form, const char *a, const char *b);
/* the items a value of a row list holds (blank-separated words; "" = 0) */
unsigned gk_list_items(const char *value);
/* GKF_PERSONA: the device names of the INSTALLED persona library, '|' separated ("fgw6|ma5671a_own|…"), as the program
 * learned them — omcid from the library it loaded (omcid_library.h), config_onu by asking omcid (`omcid --library-names`: THE
 * loader, the shipped library + the local profiles; gk_library_names_set below). NULL = none known: gk_check then takes only
 * auto and generic for gpon.onu.persona (the form "enum:auto|generic") — a writer never accepts a name the reader would not
 * find. The copy is kept in a static buffer (the library's own caps: 192 devices + the local profiles, a name of at most 24
 * characters); false = it did not fit or a name is not a library name (a-z first, then a-z 0-9 _, at most 24; never auto or
 * generic): nothing is kept */ /*@ W1153 */
#define GK_PERSONA_LIST_MAX 4992u      /* 192 x 26 */
bool gk_persona_devices_set(const char *list);
const char *gk_persona_devices(void);   /* the list kept (NULL = none known) */
/* the former names of the library's devices, "OLD=NEW|…" (a device's `was`): a stored choice of OLD is the device NEW. gk_check takes OLD
 * too; the forms and the texts name the present names alone. NULL = none */
bool gk_persona_former_set(const char *list);
const char *gk_persona_now(const char *name);   /* the present name of a former one; any other name itself */
bool gk_persona_name_ok(const char *s);  /* a device name by the library's rule (omcid_library.c name_ok) */
/* the answer of `omcid --library-names` (one line per name: "d DEVICE", and "w OLD NEW" per former name) -> the lists above. NULL, or a line of another shape, or a
 * name the rule refuses, or a list that does not fit: the list set to NULL (none known), false */
#define GK_LIBRARY_NAMES_MAX 8192u     /* the most bytes that answer holds: (2 + 24 + 1) x (196 devices + 64 stacks) = 7020 */
bool gk_library_names_set(const char *text);
/*@ W1419 S4 (part O5b): does THE validator need the library's names (above) to judge value under key? Every line whose row is of
 * the persona kind (GKF_PERSONA: gpon.onu.persona, a custom profile's base — never by the key's name) and whose value is not
 * empty, auto or generic. `config_onu key_check` asks omcid once for the names when a line of its batch does */
bool gk_needs_library(const char *key, const char *value);

#endif
