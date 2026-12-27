/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pf.h — `omng profile`: the owner's ONT profile (the identity, "persona") taken out of one module and into another (TASKS #734;
 * the build spec port_scoping/a4_specs/W1189_identity_build_spec.md §1.7 export / import / intake, §1.8 the applet).
 *
 * THE APPLET (profile.c, SYS):
 *   export [--out FILE] [--operator T] [--country CC] [--json]
 *       omcid's resolve of the configuration it APPLIED (ubus `omcid profile_export`), written by the ALLOW-LIST writer below,
 *       with the line it ran on and a verdict taken from the status documents, then the CREDENTIAL SCAN over the result: a hit
 *       REFUSES the export (rc 4) and names the FIELD, never the value. Nothing is masked.
 *   scan FILE [--json]            the same scan over any file (an export, a template): rc 0 clean, 4 refused
 *   import FILE [--plan | --install-only] [--json]
 *       an export (or any model document) -> the credential scan of the file as it came, FIRST (no refusal of the reader or the
 *       loader, which may name a member or quote a line, is said before it) -> the caps -> the device normalised (name x_<slug>, evidence provisional; its
 *       template and rows stay inline) -> THE ONE LOADER (`omcid --check-profile` on the very file that gets installed) -> the
 *       PLAN (pf_plan: THE resolver's answer about the candidate, the loader's one-shot). --plan stops
 *       there; --install-only
 *       installs ONE file /etc/omci-ng/models/x_<name>.json; neither = the TRIAL: the agent API's journal (agent.uc `try
 *       profile:FILE --keep-if-held --note import`), which installs through --install-only and tries gpon.onu.persona = the
 *       name — the ONE write (W1334 §5.6 "Writers": an import types no owner option, W1418) —, reverts by itself unless the line
 *       then holds, and removes the file at a revert
 *   list [--json]            the installed model documents: name, label, grade, what names each (gpon.onu.persona, a custom
 *                            profile's base) and whether omcid loads it
 *   remove NAME              refused while gpon.onu.persona or a custom profile's base names it (the answer says which);
 *                            removing an absent one is no error: a revert repeats it
 *   try FILE [--dry-run] [--i-understand] [--json]   a draft (src/common/omng_draft.h) tried through the journal
 *   rc 0 ok · 1 failed (a file or an answer that cannot be read or written) · 2 usage · 3 refused by the loader's rules (the
 *       file, the caps, at most PF_LOCAL_MAX profiles; remove: a setting names it; try: the draft) · 4 refused by the
 *       credential scan · 5 the trial could not start · 6 omcid is not running (export)
 *
 * THE PURE PART (pf_scan.c, pf_doc.c — host-tested by test/pf_test.c):
 *   the scan     needles (this unit's own values, KNOWN BY THEIR BYTES: each searched in every string of a JSON document — as
 *                JSON decodes it, as its bytes, as the identity grammar decodes each of those and, in a template's text, as the
 *                template loader decodes it (omng_mibtok.h); a string holding a JSON document, its members too — as text, as hex
 *                in any notation and as base64 at every alignment) and SHAPES
 *                (another unit's values: a serial, a MAC, a long base64 run) over every string by its path, and over the raw
 *                bytes
 *   the writer   the export document from omcid's answer: ONLY the device fields PROFILE_FIELDS exports (pf_device_key_ok), no
 *                provenance text at any depth, the line and the verdict from the status documents
 *   the import   an export document -> the local profile's one file, and the plan (the unit's values against its model)
 */
#ifndef PF_H
#define PF_H

#include "base/base.h"
#include "str/str.h"
#include "json/json.h"

#define PF_LOCAL_MAX 4u                /* local profiles installed at most */
#define PF_DEVICE_MAX (256u * 1024u)
#define PF_FILE_MAX (288u * 1024u)     /* an export document, at most: PF_DEVICE_MAX + 32 KiB (the device + the rest: based_on,
                                          changes, line, verdict, the provenance texts the import leaves out; pf_doc.c asserts) */
#define PF_NAME_MAX 40u                /* x_ + 1..38 of [a-z0-9_] */
#define PF_TEXT_MAX 40u                /* the owner's operator text */

/* ------------------------------------------------------------------------------------------------------------- the scan */
#define PF_NEEDLE_MIN 6u               /* a value shorter than this is reported as not scannable, never searched */
#define PF_NEEDLE_BYTES 64u
#define PF_NEEDLE_N 128u              /*@ (W1446 ED1: 64 until the unit's own card values joined — up to 48 of them) */
enum pf_vkind {
	PF_V_TEXT,                     /* the value as typed (a LOID, a LOID password, the A0h serial) */
	PF_V_SERIAL,                   /* a GPON serial: its text, its 8-hex tail and its 8 bytes */
	PF_V_SECRET,                   /* a password: hex in any notation is decoded to its bytes (env nPassword), else its text */
	PF_V_MAC,                      /* a MAC in any notation: its 6 bytes, and its EUI-64 interface id */
	PF_V_ADDR,                     /* an address, as text */
};
/* text: printable, searched as text; word: text of ordinary text's shape — letters only or digits only — searched, in a member
 * the owner does not write, as a whole token of its exact bytes (pf_scan.c "THE ORDINARY-WORD RULE") */
struct pf_needle { const char *name; u8 b[PF_NEEDLE_BYTES]; u32 n; bool text, word; };
struct pf_skip { const char *name; const char *why; };
struct pf_needles {
	struct pf_needle nd[PF_NEEDLE_N];
	u32 n;
	struct pf_skip sk[PF_NEEDLE_N];
	u32 nsk;
};
void pf_needles_init(struct pf_needles *s);
/* one value of this unit (name: plain words, e.g. "the GPON serial") -> its needles; a value too short, or one byte repeated (the
 * vendor default PLOAM password), becomes a pf_skip — said, never silently dropped. The name is kept by pointer (a literal). */
void pf_needle_add(struct pf_needles *s, const char *name, enum pf_vkind kind, const char *value);
/*@ W1446 ED1 (4): one value of this unit given as BYTES (b[0..n): a card value of gpon.onu.unit_cell, zero bytes inside it kept) — its
 * trailing zero padding dropped, then as pf_needle_add's text kind (its forms: the bytes, as hex, as base64) */
void pf_needle_add_bytes(struct pf_needles *s, const char *name, const u8 *b, u32 n);

/* a hit: where (a document path, e.g. "model.cells.257.1.text"; a template: "a line of a MIB file"; a document inside a
 * string: "model.mib_rows_text.texts.provisional line 4"), why (plain words naming WHAT was found, never the value) and what the
 * owner can do (plain words) */
struct pf_hit { char field[192]; const char *what, *advice; };
/* the scan of a JSON text: every key and every string value (decoded: pf_scan.c "THE VIEWS") by its path — a string that is
 * itself a JSON document walked as one —, then the raw bytes. The shapes are applied to the strings. true = clean; false =
 * *hit says where */
bool pf_scan_json(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit);
/* the scan of a text that is no JSON (a template file): its lines; field = the name shown */
bool pf_scan_text(const struct pf_needles *s, const char *field, const char *text, u32 n, struct pf_hit *hit);
/* THE ONE READING OF A FILE (export, `scan FILE` and import alike): a text that is exactly one JSON object or array by RFC 8259,
 * nested at most 32 deep (lib/json jv_strict), is scanned as a document (pf_scan_json); any other text as a text (pf_scan_text:
 * a template's views and its JSON-escape view) */
bool pf_scan_file(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit);
/* the shape detectors alone over one string: the plain words of what it looks like, else NULL */
const char *pf_shape(const u8 *b, u32 n);

/* ------------------------------------------------------------------------------------------------------------ the writer */
/* true = a key a device entry of an export carries: the first component of every `lib_device` path of an exported
 * PROFILE_FIELDS row, and name, label, evidence, mib_text (the template carried inline). Never `mib` (a file's name: a profile
 * document carries its template), oem, match, lines, operators (no field: profile_fields_check.py NO_FIELD_DEV) */
bool pf_device_key_ok(const char *key, u32 n);
/* a provenance text the loader ignores (about, note, src, <field>_src): never written, at any depth */
bool pf_is_text_key(const char *key, u32 n);

struct pf_export_in {
	struct jv answer;              /* omcid's profile_export answer: {device, model, based_on, changes} */
	const char *op, *country;      /* the owner's two texts (NULL = none), already checked: pf_operator_ok / pf_country_ok */
	struct jv omcid;               /* omcid.json (n 0 = absent): the OLT's identity, the PLOAM state */
	struct jv stats;               /* omci_stats.json: the MIB uploads and resets */
	struct jv svc;                 /* service_map.json: the services and whether each reaches the router */
	u64 now_ms;                    /* CLOCK_MONOTONIC, the clock of those documents */
	const char *made_with;         /* the image's revision (NULL = unknown) */
};
/* the export document (one line of JSON) into out; 0, or -1 and why (plain words) — an answer that is not one the writer can
 * read whole is refused, never written in part */
int pf_export_write(const struct pf_export_in *in, strbuf *out, char *why, u32 cap);
bool pf_operator_ok(const char *s);    /* 1..40 bytes of letters, digits, blanks and . , - & ( ) ' / + */
bool pf_country_ok(const char *s);     /* two capital letters */

/* ------------------------------------------------------------------------------------------------------------ the import */
struct pf_imp {
	char name[PF_NAME_MAX + 1];     /* x_<slug> */
	struct jv device, model, based_on;   /* spans of the export's text (library format 4: the device's entry and its model):
					      * the plan's base is based_on's name */
	char old_base[PF_NAME_MAX + 1]; /* "" , or: the file is of a model that carried its MIB as a text (an earlier firmware's
					 * form, which nothing reads any more) — the name of the shipped model it was made on:
					 * dev is empty, pf_import_renew makes the profile */
	u32 dropped_texts;              /* provenance texts left out of the installed file */
};
/* an export document -> the local profile's ONE file dev (the installed device file {"format":4,"device":{…},"model":{…}},
 * its template and rows inline as the export carried them). 0, or -1 and why */
int pf_import_read(const char *text, u32 n, struct pf_imp *imp, strbuf *dev, char *why, u32 cap);
/* THE OLD MODELS (imp->old_base set): the text and what stood on it — the rows beside it, the class layouts and modes it was
 * written in, its ports and stored-only classes — is left out; everything else the file states is laid over the shipped model of
 * that name (cells, answer rules and behaviours one by one, any other member whole). library = the shipped library's document (the
 * index), rows = that model's compiled rows document (pf_library_model names it; NULL = it has none). 0, or -1 and why */
bool pf_library_model(struct jv library, const char *name, struct jv *entry, struct jv *model);
int pf_import_renew(const struct pf_imp *imp, struct jv library, const char *rows, strbuf *dev, char *why, u32 cap);
#define PF_RENEWED "The model this profile was made for has been replaced by a newer one: the profile's own values are used on the " \
		   "new model, its old entity list is left out."

/*@ THE PLAN (W1334 §5.6 "Writers", "`overrides[]` — THE IMPORT PLAN'S ALONE"; W1419; W1432 §5, part P1b): what an upload names
 * before anything is installed — THE RESOLVER's answer about the candidate, projected. `omcid --check-profile STAGED --resolve`
 * (the loader's one-shot, the same with omcid running or stopped) resolves the unit's saved configuration with the candidate as
 * the installed document of its name and gpon.onu.persona = that name laid over it, and answers `persona` and `owner` as the
 * status documents would hold them after the import and its trial. The applet compares NOTHING (gk_compare has one caller, the
 * cell loop); the plan is
 *   {"ok":true, "name", "label" (the device's, else null), "base" (the file's based_on name, else null), "grade"
 *    ("provisional": what the install makes it), "checks":[{uci, item, ok, why}] (one per row of the answer's owner.changes[]:
 *    item the list item's text where the row is one — null for an option or a text THE validator refused —, ok false where the
 *    row is refused, why its words), "overrides":[{id, owner, model}] (one per row of the answer's persona.cells[] whose `same`
 *    is false, its `owner` and `model` objects AS RENDERED — common and shape rows alike; `store: unit` by construction: no
 *    custom profile is in force under the model the draft names)}
 * ans = the loader's answer line (one JSON object). 0, or -1 and why (the answer holds no resolve, or the plan does not fit) */
int pf_plan(const struct pf_imp *imp, struct jv ans, strbuf *out, char *why, u32 cap);

/* a local profile's name: x_ and 1..38 of [a-z0-9_] */
bool pf_name_ok(const char *s);

#endif
