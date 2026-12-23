#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""lib_dist.py — THE PERSONA LIBRARY compiled from its SOURCE (W1334 step 1, the identity architecture W1333 §4; W1189 §1.2,
package D): the files people and tools edit — each stock ONT described WHOLE, once — turned into the ONE file the unit reads
(library format 4), without the provenance nothing on the unit reads (as src/kb/kb_dist.py does for kb.json).

THE SOURCE (src/presets/; any object may carry the texts `about`, `note`, `src` and `<field>_src` — read by people, never by
omcid; the loader's own rule, omcid_library.c is_text_key):
  models/ID.json       ONE OEM MODEL DOCUMENT per OEM firmware (or recording): what that stock ONT IS. {"format":
                       "oem-model-1", "id": ID (the file's name), then its SECTIONS —
                         engine         {"family": an engine of engines.json, "takes": [the family facts this model's OWN
                                        evidence confirms: a policy slot the family states (unknown_class, absent_instance,
                                        get_undefined, table_with_others), behaviours, known_classes, answers], src} — a family
                                        fact is held ONCE, in the engine, and a model names it instead of copying it (a taken
                                        slot joins the model's own `policy`; `answers` is its `unsupported`: strict -> refuse,
                                        promiscuous -> success). A fact it takes is the MODEL's statement, at the model's
                                        evidence; one it does not take is no part of the model (W1334 §5.5 THE COMPILE RULE: on
                                        the unit the family is a layer of its own). A take K needs the model's `<K>_src`: ITS
                                        evidence that the family's fact holds for it — the compiled fact carries that text and no
                                        other (W1334 §5.1 C1). A fact is held ONCE: a slot, the behaviours, the answers or the
                                        class set equal to the family's are taken, never restated; a model that does not take
                                        the behaviours may list a PROPER part of them (C2); "leaves": [KIND…] with
                                        "leaves_src" (W1334 §5.6, part O4b) — the facts of its family the model's own
                                        evidence shows do NOT hold for it: each a fact kind (LEAVES_KINDS) its family states
                                        and the model does not take; compiled to the model's `leaves`, the unit sets the
                                        family's statement of each aside (facts[].why `the model leaves it`)
                         identity       the CELLS, by the coordinate the OLT reads (ident_cells.py: 256.1 vendor id, 256.2
                                        version, 256.4 TM option, 257.1 equipment id, 257.2 OMCC, 257.3 vendor product code,
                                        7.I.1-6 the software images — W1342: 7.I.5 / 7.I.6 the product code and image hash a
                                        derived ME 7 presents), each a value, PER UNIT or NOT KNOWN; every coordinate of
                                        ident_cells.CORE is stated; the section's own `src`
                         service_point  THE UNI the OLT provisions services on: {"class": 11 | 329, src} or {"not_known":
                                        what would settle it} — ONE fact for every model (it compiles to `router_point` for
                                        a model with its own MIB text, to `uni_type` for one on the module's)
                         mib            {"not_decoded": WORDS, src} ALONE: the module presents its own; or ONE SHAPE (W1334
                                        §5.3 THE SHAPE, W1416), mib_rows.py's beside this file (its check() the ONE checker,
                                        mib_form()): "file" (a MIB text of persona/, the template loader's line syntax; W1344: its
                                        `[common]` / `[mode A B]` sections name the model's modes) and / or ROWS (`classes`
                                        [ROW…], not_created, not_decoded [class…], values_not_decoded) — the instances the OEM
                                        creates —, configuration + builds (what the model IS: together, required with rows),
                                        evidence (with rows only), "modes": {mode: {"not_known": what would settle it}} (a mode
                                        whose MIB the decode did not read: what names no mode loads in it as it is — compiled
                                        to the device's `mib_not_known`, with a text or rows alone), src. A model HAS ROWS
                                        (has_rows: classes, not_created or a not_decoded list) and only then are they compiled:
                                        rows_compile()'s joins (THE COMPILED ROWS, below); a text alone compiles as a text,
                                        whatever else it states
                         modes          W1344 (W1334 step 4): [{name, when, src}, ..., {name, src}] — what the stock ONT does
                                        per OLT maker: the first whose `when` holds on the OLT the module KEPT, the last
                                        unconditional (gen_oem_classes.check_modes); a model whose table document states two
                                        or more takes those (one carrier: never both)
                         identify       W1334 §5.4.1 (part I1): [{on: {set: CLASS} | {create: CLASS}, while: "unidentified",
                                        as: {vendor: 4 characters | ""}, src}, …] — the requests beside OLT-G that identify the
                                        OLT as the stock ONT does (1-8 rules, each request once; OLT-G's own Set, every model's
                                        rule at any time, as {on: {set: 131}, while: "unidentified"} alone), BESIDE the modes
                                        of the document that states them: a model's own beside its own `modes`, a table
                                        document's beside its (identify_ok); an engine states its own
                         tables         {"document": a table document of oem_tables/ (format oem-tables-1: the OUTPUT of the
                                        firmware's front end, checked by that tool), src}: its class set and class layouts
                                        (gen_oem_classes.py)
                       and the model facts not yet a section, under their library names: unsupported (refuse | success |
                       default), dying_gasp, policy (the model's OWN slots and behaviours: the vocabulary of common/profile_fields.h PROFILE_POLICY), ident_pad, cp_hw_ver_sync, iop_mask, sink_classes, me_types, test_readings, classes,
                       known_classes, success_classes, absent_classes, refusals, fixed_answers, ext_lengths, module_mib,
                       veip_layout, pon_slot, ip_hosts
  devices.d/NAME.json  one DEVICE ENTRY each: who the model is to the owner and the OLT — name (the file's), label, oem,
                       evidence, evidence_from, match, model (a document of models/), lines, operators, router_advice, and (W1462
                       FV2) builds: its firmware builds, each variant a device of its own whose model is a DELTA DOCUMENT of
                       this one's (THE BUILDS OF ONE DEVICE, above source()). Nothing the OLT reads is stated here
  engines.json         {"about", "engines": [ENGINE…]} — the OMCI software FAMILIES, in the order the library lists them: name,
                       maker, software, maker_codes (the 4-letter serial maker codes that name the family where the model
                       names none), its identity cells (257.2: the OMCC version the maker's ONTs present) and its facts {v,
                       evidence, src}: answers (SHOWN: what the OEM's dispatcher does with what the OEM ONT lacks — never a
                       rule; a model takes it as its `unsupported`), policy, known_classes, success_classes, absent_classes,
                       refusals, fixed_answers, classes, ext_lengths. What only a model states (MODEL_ONLY: unsupported, a
                       service point, a MIB, …) is refused by name
  labels.json          {"about", "devices": [LABEL DEVICE…]} — the identity texts of the operators' boxes (evidence
                       provisional, no match, chosen only by name): name, label, evidence, engine, identity (cells: the values
                       its public source gives), service_point, operators — written ONLY by gen_labels.py
  persona/*.ini        the MIB texts the models name; every file named by one model, every name a file
  oem_tables/*.json    the table documents the models name (written by cig_mib_tables.py / nokia_oem_tables.py /
                       realtek_oem_tables.py / mos_oem_tables.py --oem-tables); every document named, by the models of ONE
                       build (W1334 §5.3: a table document is one per build — two models of it state a shared mib.builds)
THE OUTPUT (library format 4, omcid_library.h; W1334 §5.5): the INDEX {"format": 4, "devices": [ENTRIES: devices.d by file name,
then labels.json's — each names its "model"], "models": [each device's MODEL: its id, its `family` (absent: it names none —
on the unit the serial's maker code then decides) and ITS OWN statements, at its entry's evidence], "families": [the engines:
their own statements, each at its stated evidence], "oem_tables": [{id, sha256, label} of each table document the models
name]} + ONE DOCUMENT PER OEM TABLE, oem_tables/<sha256>.json beside it (W1303: omcid reads only the table of the persona in
force) — merge() is the host tools' form (provenance kept under the library's own `<field>_src` names, a taken slot's text
inside its `policy`), views() its one-dict-per-device view, installed() / installed_files() the unit's.
THE COMPILED ROWS (W1334 §5.3 3b; the form's ONE description, member by member, is the head of src/omcid/omcid_library.h — the
loader's contract): a model with rows gets `"mib_rows": true` in the index and ONE document mib_rows/<model id>.json beside
it — {"format": "model-instances-1", "id", "texts": {EVIDENCE: TEXT} (the rows that hold from the start as template lines in the
loader's own grammar: [common] / [mode …] sections from `modes`, `?` from not_uploaded / not_uploaded_in, a line's image the
row's values and the cells' FILLER at every coordinate — ident_cells.cell_field —, never the class's defaults: those are the
class's initial image, laid on the unit at the attributes a row does not name; one text per evidence word, model / provisional,
each only when it holds a line), "instances": {"rows": [{class, evidence, ids | parents, modes, on a parent row values, WHAT THE
ROW NAMES — named [attr…] (its values and per_unit), unit [attr…] (its per_unit alone: W1334 part M10, W1420 L1d — the row states
no value there, so a row's instance takes the class's default at them; a companion the module's own code makes keeps them) and on
a list row named_by_id {ID: [attr…]} (that id's values_by_id): a stated zero and an attribute it does not name are one token in a
line —, on a parent row not_uploaded / not_uploaded_in, and on a list row of a class in its ids alone not_uploaded (true) /
not_uploaded_in (W1435 §3.2, part M32 (3): its instances have no line to carry a `?`) and id_common {ATTR: hex} + id_values {ID:
{ATTR: hex}} (W1440 S3: the row's values at an id — its `values` under that id's values_by_id —: what a SHOWN-ONLY instance at
an id the module does not hold presents, omcid_present.c; W1441 CR: the values equal at every id of the row once in id_common,
id_values per id only the others, mib_rows.id_values_compiled)}],
"not_created": [class…], "not_decoded": [class…], "ids_alone": [class…], "value_unknown": N (W1440 S3J: the bytes of its shown
instances no row value or class default gives — the zeros the daemon counts, shown_value_unknown; absent = none),
"values_not_decoded": WORDS, "beside_text": true}[,
"upload": [{"modes": [name…], "evidence", "unknown": N, "records": HEX}…]]} — `upload` only where the model states mib.upload
(W1440 part S2, upload_compile: THE UPLOAD PLAN, its records packed 8 bytes + body each, as hex).
WHETHER THE ROWS ARE THE MODEL'S WHOLE STATEMENT (W1431 §1.2): "beside_text": true where the model's `mib` states a `file` beside
its rows — they are then NOT its whole statement of instances (its text states the rest where it is the shape in force, the
template in force where it is not: a copy without the text says so too); absent = the rows are the whole statement. Beside a
text a class is stated by ONE of the two — but a T-CONT / queue / scheduler row (ENGINE_VALUED; W1441 part TX) or a UNI / VEIP
row (SHOWN_OVER_OWNED; W1443 part ND3, compiled with no line there): it stands beside the text's own lines of its class, the text
what the module RUNS, the row what the OLT is SHOWN (omcid_present.c THE BINDING RULE, THE SHOWN VALUES); an upload plan's record
may then name an instance of the text. A class DECODED IN
ITS IDS ALONE (ids_alone(), W1334 part M9: under values_not_decoded, a class one of whose rows leaves at one of its ids an
attribute the class tables upload neither stated, defaulted nor per unit — values_left(), the one predicate; what the class
IN FORCE uploads, W1428 F1: under a table document whose lists are not whole, a not-read attribute omcid's class uploads too) is
listed in
`ids_alone`, ascending, and compiles no line and nothing its rows name: its rows keep their ids (a parent row its parents) as an
engine-owned class's do, and (W1440 S3) a list row its values per id (id_values) for the shown-only instance at an id the module
does not hold. Neither is in the index: both are read for the persona in force alone. THE JOINS rows_compile() refuses beside mib_rows.check: a class or parent class with no layout
(omcid's own — read from src/omcid/me_desc, the daemon's generator inputs —, a record in the model's class tables, or, where
those hold none, the model's own class entry with its attributes: W1334 part M11, the layout the loader registers); an
attribute a row names (values, values_by_id, per_unit) that its class does not PRESENT under the model — defined in a record of
the class in its table document, omcid's own where the tables hold none (W1408) — one its table document did not read (its lists
not whole: the compiled entry's not_read) said so (W1428 F1); a value at a table attribute; a value that is
not the attribute's bytes, or an attribute the class lacks; a line the loader cannot hold (a table attribute, or a number of a
size it cannot store, at or before the last attribute written; a layout differing by mode or release; a token over 254 bytes;
a line over 1022); under values_not_decoded a `model` row leaving an attribute the class tables upload unsaid; WITHOUT it a row
leaving a not-read attribute the class uploads (W1428 F1: the model says its decode read the whole object, beside a list that is
not whole); a class stated by
the text and by a row; (W1334 part M12, W1420 L1c) a row's instance of a cardholder (5.1, 5.2) or circuit pack (6.1) whose plug-in
type — its value, else a default its class's table states — is outside the module's ONE list (mib_rows.PLUGIN_TYPES, equal to
omcid_me_equip.c's) while the model's policy lacks cp_type_any, naming the word (plugin_type_ok; a class in its ids alone lays no
image and is not checked); (W1334 part M6 (i)) a `parent` row of a class the module's own code makes (mib_rows.MODULE_MADE) with a
value at an attribute the OLT can WRITE — its record in the table document says `write`, omcid's class where it has none
(olt_writes; omcid_model, the one reader of the module's classes): the model's byte would reach the class's update at the OLT's
next Set; and (part M6 (ii), in mandatory_missing) beside a MIB text an instance the module's own code needs given by a row
instead of a line of the text — rows can be set aside or held, a text cannot; and (part M10 (b), W1421 D3) beside a MIB text a
class decoded in its ids alone — under its own text the module's template is not loaded, so nothing would give its bytes;
(W1334 part M15, W1422 P3 / P7 / L10) a row's value at another width than the module's class of a class THE MODULE KEEPS
(mib_rows.keeps: its row is laid on the module's layout); a model without a text whose own class entry states `attrs` of a kept
class; a model's own entry with `attrs` beside a record of its class in its table document (the record states the class); a
confirmed row of a class whose only layout is a provisional entry of the model's own (rows_above_entry: the entry held, the row
in force); a MIB text's cardholder / circuit pack line of a plug-in type outside the module's list without cp_type_any
(text_plugin_ok) — and, in gen_oem_classes, an empty attribute list on a kept class and a PM class against the loader's rule.

THE ID GRAMMAR (W1334 part M12, W1420 L4): a model's id, the model a device names and a table document's id are 1-40 of A-Z a-z
0-9 _ (ID_RE, id_ok) — the loader's, which refuses the WHOLE library otherwise; the selftest proves the two equal at the boundary
through the host loader. THE LOADER'S BOUNDS the compiler checks too, each READ from the loader (never typed here): every text of the index, of a table
document or of a rows document that the loader copies into a FIXED buffer (LOADER_TEXTS: device label / oem / equipment id
prefix / a line's operator and image / operators / an advice's text, a model's MIB file name and modes not known, a class's and
an attribute's name, a family's label / maker / software, a table's label; a rows document's texts and words) at most
loader_text_max() bytes — the call's maxlen under vstr()'s buffer, a fixed buffer's size minus 1, or omcid_library.h's define
(a label, a name, a model's `mib`: the bounds the loader's reasons are sized from, part M17) —,
each document and each MIB text within its read buffer (LOADER_DOCS), and a cell's words at most cell_words_max() bytes (the
same reading, part M1c): a longer text fails the WHOLE library on the unit in the index (W1416's trap, M5's 277-character
7.1.5), that document in a table or rows document (W1334 part M6 (iii), W1418 D4; loader_texts_check, run by every merge()).
THE TEXT RULE beside each of those bounds (W1334 part M7 (a), W1419 P1 (ii)): every such text — and a match's vendor id, a
line's OLT vendor, a family's maker codes, a cell's words — is TEXT: well-formed UTF-8 with no control character (text_offence;
the loader's own test, omcid_library.c text_rule), so the status documents spend at most three bytes a byte on it. A rows
document's MIB texts (lines of the template grammar, never shown) are outside it.

THE JOINS the compiler checks (Refused, rc 1): one name per entry across devices, label devices and engines, none starting x_
(the owner's local profiles' prefix, W1189 §1.2); a device names a model document, every model is named by a device, a model's
id is its file's name; one device names a model (its statements take that entry's evidence); a model's and a label device's
engine is an engine; a fact a model `takes` is one its engine holds and the model does not state itself; a policy speaks the
vocabulary; one row key, one evidence per layer; every CORE cell of a model is stated; a model's MIB text holds the FILLER in the
identity's fields of its 256 / 257 lines (ident_cells.check_filler: the cells are the one carrier, the cell loop lays them over
the MIB) and has a line of its service point's class; a label device is never the box a device already is (vendor
id + equipment id); every MIB text and table document named is a file and every file is named; a key outside an entry's own
list (nothing the OLT reads in a device entry: one home per fact); a family lists a serial maker code only while every device
whose `match` names that vendor id is a model of that family (maker_codes_ok, W1334 §5.5: a maker code names one family — a
model naming none takes the serial's on the unit).

    lib_dist.py --out FILE                 write the library, provenance dropped, compact (`make library` -> build/personas.json
                                           + build/oem_tables/<sha256>.json + build/mib_rows/<model id>.json; a stale document
                                           there is removed; BOTH directories always written, empty when nothing is in one —
                                           the package copies each whole)
    lib_dist.py --check FILE               FILE and its oem_tables/ and mib_rows/ == what the source gives, byte for byte, no
                                           other document, neither directory missing
    lib_dist.py --view NAME                one device as the library holds it (the compiled entry, provenance kept), JSON
    lib_dist.py --source DIR …             --out / --check / --view on another source tree (test/lib_rows: the synthetic
                                           library; test/compiled holds what it compiles to — make test-library --check's it)
lift(entry, model, why, mib_text=TEXT) is importable too: one device in library form (a contributor's exported profile) as a device
entry + a model document of the source + its MIB text with the FILLER in the identity's fields (tools/corpus/profile_intake.py)
— lower_device's inverse, a family's facts lifted as takes, the facts it leaves as its `leaves`; a model with rows refused.
    lib_dist.py --selftest                 the compiler's refusals and the stripping on planted copies; the rows compile on
                                           the synthetic library (rows_selftest: every rule's refusal and control, the known
                                           texts and instances, every line read back as its image, the fixture, its mutants)
rc 0 ok · 1 a check found a difference / a refusal · 2 usage or unreadable input

merge() is importable: the host tools that read the provenance (tools/corpus/oem_answer_diff.py, persona_evidence.py) call it
instead of reading one file.

LIMITS. The compiler checks what joins the source; every field's type and bound is the loader's (src/omcid/omcid_library.c:
make test-omcid-persona loads build/personas.json before any test). labels.json's own checks (shape, OMCI widths, no serial /
MAC / key shape, name stability) are test_library.py's. A table document is its front end's output: the model names it and its
other sections are transcriptions with their `src` — one document per firmware once the front ends write the sections they
decode (W1333 §4.3). The family facts a model does not take stay the engine's alone: they reach a unit as the FAMILY layer's
own (omcid_profile.h (A)-(C): held while provisional, in force under the model's statements where the model states none).
THE ROWS: omcid's loader reads them for the persona in force alone and builds the MIB from the rows in force (W1334 §5.8 part
M2; the companions a `parent` row makes beside each parent: part M3a, and the row's bytes in the module's own: part M3b —
omcid_persona.c; the class's initial image part M4); no shipped model has rows. WHAT A MODEL GIVES
(template_of, table_templates — part M2): its text's every class, or its rows' and not_created classes but those THE MODULE
KEEPS (part M15: mib_rows.keeps — engine-owned, module-made, a handler group's: never given a layout by a model) and those
decoded in their ids alone (part M10 (b), W1421 D1: the module gives their bytes, so no entry of theirs is compiled); a table
document carries, for the classes the models naming it give, the OEM's class of another layout (`replaces`) and, for the
classes their rows give, the record on a known-false entry — its own layout (the MIB alone), or a kept class's restatement of
the module's class (part M15: its defaults for the row's instance in a mode whose tables lack the class) — one document
per build, so its entries are what every model naming it gives, together. The joins read the layouts the loader gives
(omcid's generator inputs and the model's table document through gen_oem_classes: a class of its own, `replaces` or the MIB
alone, stores each attribute by its size, as the loader does); an attribute omcid's
class leaves out at the OMCC version in force stops a line there, as in any text, and the compile cannot see the version. A
row's `values` are the row's alone, in a line and in a parent row: the class's defaults are laid at run time (W1334 §5.3 THE
BINDING, part M4) at the attributes a row does not name (`named`, `named_by_id`) and, on a row's instance, at its per-unit ones
(`unit`, part M10). A model with rows
is not lifted (lift() refuses it by name — W1334 §5.8 part M13, W1410 H: its source is its decode's documents, never an
export; the selftest asserts the refusal for every rows device, shipped and synthetic). mib_rows.py, the one checker
of the shape, is beside this file (W1334 §5.8 part T4): the package's own build, which copies omci-utils-ng alone, compiles a
row model as this tree does.
"""
import copy
import json
import os
import re
import shutil
import sys
import tempfile
import threading
import types
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import ident_cells  # noqa: E402
import profile_fields_src  # noqa: E402  (THE reader of the policy vocabulary's one home, common/profile_fields.h)

FORMAT = 4
MODEL_FORMAT = "oem-model-1"

# an entry's own keys (a `<key>_src` / src / note / about text beside any of them)
DEVICE_KEYS = ("name", "label", "oem", "evidence", "evidence_from", "match", "model", "lines", "operators", "router_advice",
               "provisional_in_force", "builds")
# W1443 part PF (TASKS #865; the owner, 2026-12-02: "we change de decision just for now. We update the profiles and write that
# explicitly on the changelog"): THE OWNER'S CONSENT IN DATA — a device entry's `provisional_in_force` = {"by": "owner", "date":
# "YYYY-MM-DD", "src": WORDS (his words, verbatim)} puts its model's PROVISIONAL statements in force although the device is
# automatic (omcid_profile.c, the one consent function: consent = not automatic, or the entry states this member). Only a
# device entry carries it, and only an AUTOMATIC one (match list, evidence not provisional): on a device only a name chooses it
# would say nothing. A local / imported profile never carries it (an owner's own profile consents by being his).
PIF_KEYS = ("by", "date", "src")
PIF_DATE = re.compile(r"\d{4}-\d{2}-\d{2}\Z")


def automatic(d):
    """THE one reading of "the device is automatic" here (omcid_persona.c omcid_persona_automatic): a match list, evidence not
    provisional"""
    return bool(d.get("match")) and d.get("evidence") != "provisional"


def provisional_in_force_ok(d):
    """W1443 part PF: the member's form, and refused on a device that is not automatic -> its value or None"""
    v = d.get("provisional_in_force")
    if v is None:
        return None
    where = "device %s: provisional_in_force" % d.get("name")
    if not isinstance(v, dict) or sorted(v) != sorted(PIF_KEYS) or v.get("by") != "owner" or \
            not isinstance(v.get("date"), str) or not PIF_DATE.match(v["date"]) or not isinstance(v.get("src"), str) or \
            not v["src"].strip():
        raise Refused("%s is {\"by\": \"owner\", \"date\": \"YYYY-MM-DD\", \"src\": his words}" % where)
    if not automatic(d):
        raise Refused("%s on a device that is not automatic (no match list, or its evidence provisional): only a name chooses "
                      "it, and a model only a name chooses has its provisional statements in force already" % where)
    return v


def provisional_held(d):
    """THE compiler's reading of omcid_persona_consents' complement: a provisional statement of the device's model is HELD — the
    device is automatic and its entry states no provisional_in_force (W1443 PF)"""
    return automatic(d) and not d.get("provisional_in_force")


MODEL_SECTIONS = ("engine", "identity", "service_point", "mib", "tables", "modes", "identify")
MODEL_FACTS = ("unsupported", "dying_gasp", "policy", "ident_pad", "cp_hw_ver_sync", "iop_mask", "sink_classes", "me_types",
               "test_readings", "classes", "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers",
               "ext_lengths", "module_mib", "veip_layout", "pon_slot", "ip_hosts")
MODEL_KEYS = ("format", "id", "label") + MODEL_SECTIONS + MODEL_FACTS
LABEL_KEYS = ("name", "label", "evidence", "engine", "identity", "service_point", "operators")
ENGINE_KEYS = ("name", "label", "maker", "software", "maker_codes", "modes", "identify", "evidence", "identity", "answers", "start_offset", "policy",
               "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers", "classes", "ext_lengths")
# W1334 §5.5 (B), §5.5.2 F6: what only a model (or the owner) states IS what a model's key list holds and an engine's lacks —
# a family stating one is refused by name
MODEL_ONLY = tuple(k for k in MODEL_KEYS if k not in ENGINE_KEYS)
# THE TYPED ANSWER POLICY (W1334 §5.5, §5.5.2 F1): its vocabulary is READ from its one home, common/profile_fields.h
# PROFILE_POLICY — the slots and the words of each (the first the module's own answer), the five behaviours, a model's
# `unsupported` words — through tools/profile_fields_src.py; no list of its own here
VOCAB = profile_fields_src.vocabulary()
SLOTS = tuple(VOCAB["slots"])   # [(slot, (words…))]
ANSWERS_AS = {"strict": "refuse", "promiscuous": "success"}   # a family's shown `answers` as the model's `unsupported` it takes
# the family facts a model may take: each policy slot the family states, its behaviours, its class set, its answers (W1334 §5.5:
# "a model that takes a slot states <slot>_src")
TAKES = tuple(s for s, _ in SLOTS) + ("behaviours", "known_classes", "answers")
# W1334 §5.6 (part O4b): the fact kinds a model may LEAVE — the switch kinds of PROFILE_FACTS (its one home, read through
# tools/profile_fields_src.py) that a family states (an engine's own key); and the kind each take is a part of
LEAVES_KINDS = tuple(r["kind"] for r in profile_fields_src.facts() if r["sw"] and r["kind"] in ENGINE_KEYS)
TAKE_KIND = dict({s: "policy" for s, _ in SLOTS}, behaviours="policy", known_classes="known_classes")
ROW_KEYS = {"refusals": lambda r: (r.get("class"), tuple(sorted(r.get("actions") or []))),
            "fixed_answers": lambda r: (r.get("class"), r.get("action"), r.get("instance"), r.get("mask")),
            "classes": lambda r: (r.get("class"),)}
# the order a compiled entry / model / family lists its members in (the loader's ENTRY_KEYS / MODEL_KEYS / FAM_KEYS; the texts
# follow their member)
ENTRY_ORDER = ("name", "label", "oem", "evidence", "evidence_from", "match", "model", "builds", "build_of", "build", "lines",
               "operators", "router_advice", "provisional_in_force", "fidelity")
MODEL_ORDER = ("id", "family", "leaves", "cells", "modes", "identify", "mib", "mib_values", "mib_not_known", "mib_rows", "module_mib",
               "uni_type",
               "veip_layout", "pon_slot", "ip_hosts", "ident_pad", "cp_hw_ver_sync", "iop_mask",
               "router_point", "unsupported", "dying_gasp", "sink_classes", "me_types", "test_readings", "policy", "oem_tables",
               "classes", "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers", "ext_lengths")
UNI_OF_CLASS = {11: "pptp", 329: "veip"}
ROWS_DIR = "mib_rows"                 # the compiled rows of a model: <library dir>/mib_rows/<model id>.json
ROWS_FORMAT = "model-instances-1"
LINE_MAX = 1022                       # the template loader reads 1023 bytes a line (fgets 1024: the line and its newline)
TOKEN_MAX = 254                       # a decoded token reaching 255 bytes fails the load (common/omng_mibtok.h omng_mibtok_decode)
NUM_SIZES = (1, 2, 4, 8)              # a number attribute the loader can store (any other size fails the load)
# W1334 part M12 (W1420 ruling L4): THE ID GRAMMAR — a table document's id, a model's id and the model a device names: 1-40 of
# A-Z a-z 0-9 _, the loader's (omcid_library.c tab_id_ok, model_id_ok: an id it refuses loses the WHOLE library on the unit);
# checked equal to the loader by the selftest (selftest_m12: a boundary library through the host loader)
ID_RE = re.compile(r"[A-Za-z0-9_]{1,40}\Z")
ID_WORDS = "1-40 of A-Z, a-z, 0-9, _"


def id_ok(where, what, s):
    """s is an id the loader takes (ID_RE) — Refused otherwise, naming it"""
    if not isinstance(s, str) or not ID_RE.match(s):
        raise Refused("%s: %s %r is not %s — the module's loader refuses it, and with it the WHOLE library" % (
            where, what, s, ID_WORDS))


class Refused(Exception):
    pass


def is_text(k):
    """a provenance text: the loader's own rule (omcid_library.c is_text_key)"""
    return k in ("about", "note", "src") or (len(k) > 4 and k.endswith("_src"))


def _load(path, pr):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as e:
        raise Refused("%s: %s" % (os.path.relpath(path, pr), e))


def _keys_ok(what, obj, keys):
    extra = sorted(k for k in obj if k not in keys and not is_text(k))
    if extra:
        raise Refused("%s: %s — not a member of it (one home per fact: %s)" % (what, ", ".join(extra), ", ".join(keys)))


def _dir_json(pr, sub, what):
    out = []
    dd = os.path.join(pr, sub)
    for fn in sorted(os.listdir(dd)) if os.path.isdir(dd) else []:
        if not fn.endswith(".json"):
            raise Refused("%s/%s: not a .json file" % (sub, fn))
        d = _load(os.path.join(dd, fn), pr)
        if not isinstance(d, dict):
            raise Refused("%s/%s: one %s object" % (sub, fn, what))
        out.append((fn[:-5], d))
    return out


# W1462 FV2 (TASKS: the owner's "we try to be indistinguishable"; the plan of W1462_parts/FV.md §3.3, approved): THE BUILDS OF ONE
# DEVICE. A device is ONE entry; the firmware builds of it are its VARIANTS — `builds` {"default": BUILD (the build its `model`
# is: the one its lines ran), "variants": [{"build": BUILD, "name": NAME, "model": a DELTA model, "label", "oem", "evidence",
# "evidence_from", "lines", texts}]} — each compiled as a device of its own under its own name (an owner's
# gpon.onu.persona=NAME keeps choosing exactly it), never chosen by the identity: the base carries `builds` [{build, name}…]
# (default first), a variant `build_of` (the base's name) and `build`; the unit picks the variant whose build the presented
# active image names (omcid_profile.c THE BUILD RULE). A variant's model is a DELTA DOCUMENT: {"format", "id", "label", "base": the
# device's model, "delta": {DELTA_KEYS}} — only what the build changes, flattened here into a whole model (the base's statements
# with the delta laid over): `tables` (the build's own table document), `identity` (the cells it changes: 7.0.1 at least),
# `builds` (its mib.builds), `evidence` (its rows' and upload plans' word), `rows` (instances of classes the base states none of)
# and `text_values` [{class, id, attr, hex | per_unit, src}] — a value of the base's MIB TEXT line (class, id) the build changes
# (compiled to the model's `mib_values` [{class, id, attr, written}] — the value as the template writes it —, laid over that line by the loader: omcid_library.c
# mib_values_lay), or `per_unit` words for an attribute the build's class adds and the unit fills. THE REFUSALS: (i) a delta value
# equal to the base's — the build does not differ there; (ii) a delta that changes nothing but the 7.x.1 cells (its tables
# member-equal, no value, no row) — a version-only build is listed in the base's mib.builds, never a model of its own; (iii) two
# models of one device whose COMPILED statements differ only in the 7.x.1 cells (merge(): the same test after the compile); (iv) a
# base that is itself a delta, a delta naming a base that is not its device's model, a delta model a device names directly; (v) a
# build twice in one device, a default not in its model's mib.builds
BUILDS_KEYS = ("default", "variants")
VARIANT_KEYS = ("build", "name", "label", "oem", "evidence", "evidence_from", "model", "lines")
DELTA_DOC_KEYS = ("format", "id", "label", "base", "delta")
DELTA_KEYS = ("tables", "identity", "builds", "evidence", "rows", "text_values")
VERSION_CELLS = ("7.0.1", "7.1.1")
BUILD_MAX = 14                        # an ME 7 version: 14 bytes (omcid_library.c, a build's text)
_TLS = threading.local()              # (the host tools compile in threads: each thread its own registry, never a shared one)


def _deltas():
    """THIS THREAD's registry of the last source(): a flattened model's id -> {"base", "values": [compiled text values]} — read by
    the joins and lower_model in the same thread (a module-level dict raced: decision_values --all's threads, 2026-12-07)"""
    if not hasattr(_TLS, "d"):
        _TLS.d = {}
    return _TLS.d


def _text_tokens(line):
    """the template loader's TOKENS of one text line (common/omng_mibtok.h: blank-separated, a token opening with ' or " runs to
    the same quote, '#' ends the line) -> [token…] without the quotes"""
    out, k, s = [], 0, line.split("#", 1)[0].rstrip("\r\n")
    while k < len(s):
        if s[k] == " ":
            k += 1
            continue
        if s[k] in "'\"":
            e = s.find(s[k], k + 1)
            e = len(s) if e < 0 else e
            out.append(s[k + 1:e])
            k = e + 1
        else:
            e = s.find(" ", k)
            e = len(s) if e < 0 else e
            out.append(s[k:e])
            k = e
    return out


def _text_line_tokens(text, cls, inst):
    """the attribute tokens [token for attribute 1…] of the line (cls, inst) of a MIB text, or None (no such line; '?' / '*' a
    flag token of its own, as the loader consumes it)"""
    for ln in text.splitlines():
        if ln.lstrip().startswith(("[", "#")):
            continue
        t = _text_tokens(ln)
        if t and t[0][:1] in ("?", "*"):
            t = t[1:]
        try:
            if len(t) >= 2 and int(t[0], 0) == cls and int(t[1], 0) == inst:
                return t[2:]
        except ValueError:
            continue
    return None


def lay_values(text, values):
    """THE LOADER'S LAYING of a build variant's compiled `mib_values` over its base's text, in Python (omcid_library.c
    mib_value_lay: the token of attribute `attr` of the line class / id replaced by `written`, every other byte kept) — the host
    tools' one reading of a variant's text IN FORCE (profile_roundtrip.py's template digest, the profile round trip's export)"""
    lines = text.split("\n")
    for v in values or []:
        for k, ln in enumerate(lines):
            body, spans, i = ln.split("#", 1)[0], [], 0
            while i < len(body):
                if body[i] == " ":
                    i += 1
                    continue
                if body[i] in "'\"":
                    e = body.find(body[i], i + 1)
                    j = len(body) if e < 0 else e + 1
                else:
                    e = body.find(" ", i)
                    j = len(body) if e < 0 else e
                spans.append((i, j))
                i = j
            if spans and body[spans[0][0]] in "?*":
                spans = spans[1:]
            toks = [body[x:y] for x, y in spans]
            try:
                hit = len(toks) > 1 + v["attr"] and int(toks[0], 0) == v["class"] and int(toks[1], 0) == v["id"]
            except ValueError:
                hit = False
            if hit:
                x, y = spans[1 + v["attr"]]
                lines[k] = ln[:x] + v["written"] + ln[y:]
                break
    return "\n".join(lines)


def _expand_builds(devs, models):
    """the source's devices with every build variant expanded into a device of its own (its `build_of`, `build`) and the base
    given its `builds` [(build, name)…] — refusals (iv) and (v)"""
    out = []
    for d in devs:
        b = d.get("builds")
        if b is None:
            out.append(d)
            continue
        where = "device %s: builds" % d["name"]
        if not isinstance(b, dict) or not isinstance(b.get("variants"), list) or not b["variants"]:
            raise Refused("%s is {\"default\": BUILD, \"variants\": [VARIANT…]}" % where)
        _keys_ok(where, b, BUILDS_KEYS)
        base_m = models.get(d.get("model")) or {}
        seen = [b.get("default")]
        if not isinstance(b.get("default"), str) or b["default"] not in ((base_m.get("mib") or {}).get("builds") or []):
            raise Refused("%s: default %r is not a build its model %s states (mib.builds) — (v)" % (
                where, b.get("default"), d.get("model")))
        base = dict(d)
        base["builds"] = [(b["default"], d["name"])]
        variants = []
        for v in b["variants"]:
            if not isinstance(v, dict):
                raise Refused("%s: a variant is an object" % where)
            _keys_ok("%s: variant %s" % (where, v.get("name")), v, VARIANT_KEYS)
            bv = v.get("build")
            if not isinstance(bv, str) or not 0 < len(bv) <= BUILD_MAX:
                raise Refused("%s: a variant's build is an ME 7 version of 1-%d characters (got %r)" % (where, BUILD_MAX, bv))
            if bv in seen:
                raise Refused("%s: build %s twice — one variant per build, the default included (v)" % (where, bv))
            seen.append(bv)
            vm = models.get(v.get("model")) or {}
            if vm.get("base") != d.get("model"):
                raise Refused("%s: variant %s names model %r, which is no delta of the device's model %s (iv)" % (
                    where, v.get("name"), v.get("model"), d.get("model")))
            if bv not in ((vm.get("delta") or {}).get("builds") or []):
                raise Refused("%s: variant %s is build %s, which its model %s does not state (delta.builds)" % (
                    where, v.get("name"), bv, v.get("model")))
            e = {k: v[k] for k in v if k != "build"}
            e["build_of"], e["build"] = d["name"], bv
            variants.append(e)
            base["builds"].append((bv, v.get("name")))
        out.append(base)
        out.extend(variants)
    for d in out:
        if "build_of" not in d and "base" in (models.get(d.get("model")) or {}):
            raise Refused("device %s names the delta model %s: a delta is a build variant of its base's device, listed in "
                          "that device's builds (iv)" % (d["name"], d["model"]))
    return out


def _tables_core(doc):
    """a table document's members an OLT reads (its tables, defined options, modes) — the header's image / sha256 / addresses
    are the build's, not a difference of shape"""
    return {k: doc.get(k) for k in ("tables", "defined_options", "modes", "attrs_whole", "classes_whole", "std_types")}


def _flatten(models, pr):
    """the source's models with every DELTA DOCUMENT flattened into a whole model (its base's statements, the delta laid over) —
    refusals (i), (ii), (iv); _deltas() records each one's base and compiled text values"""
    import gen_oem_classes
    _deltas().clear()
    out = dict(models)
    for mid, m in sorted(models.items()):
        if "base" not in m and "delta" not in m:
            continue
        where = "model %s" % mid
        _keys_ok(where, m, DELTA_DOC_KEYS)
        bid, d = m.get("base"), m.get("delta")
        if bid not in models:
            raise Refused("%s: base %r is not a document of models/" % (where, bid))
        if "base" in models[bid] or "delta" in models[bid]:
            raise Refused("%s: its base %s is itself a delta — one level: a build is a delta of the device's model (iv)" % (
                where, bid))
        if not isinstance(d, dict) or not d:
            raise Refused("%s: delta is an object of %s" % (where, ", ".join(DELTA_KEYS)))
        _keys_ok(where + ": delta", d, DELTA_KEYS)
        if not isinstance(m.get("label"), str) or not m["label"]:
            raise Refused("%s: a delta document states its label" % where)
        base = models[bid]
        f = copy.deepcopy(base)
        f["id"], f["label"] = mid, m["label"]
        for k in m:
            if is_text(k):
                f[k] = m[k]
        changed = set()
        mib = f.setdefault("mib", {})
        if "builds" in d:
            bl = d["builds"]
            if not isinstance(bl, list) or not bl or set(bl) & set(mib.get("builds") or []):
                raise Refused("%s: delta.builds is a non-empty list of builds the base does not state" % where)
            mib["builds"] = list(bl)
        else:
            raise Refused("%s: delta.builds names the build(s) the delta is" % where)
        if "tables" in d:
            t = d["tables"]
            if not isinstance(t, dict) or not t.get("document"):
                raise Refused("%s: delta.tables is {document, src}" % where)
            try:
                a = gen_oem_classes.load_tables((base.get("tables") or {}).get("document"), pr) if base.get("tables") else {}
                b = gen_oem_classes.load_tables(t["document"], pr)
            except gen_oem_classes.Bad as e:
                raise Refused("%s: %s" % (where, e))
            if base.get("tables", {}).get("document") == t["document"]:
                raise Refused("%s: delta.tables names the base's own table document (i)" % where)
            if _tables_core(a) != _tables_core(b):
                changed.add("tables")
            f["tables"] = dict(t)
        for c, cell in sorted((d.get("identity") or {}).items()):
            old = (base.get("identity") or {}).get(c)
            strip = lambda x: {k: v for k, v in (x or {}).items() if not is_text(k)}   # noqa: E731
            if old is not None and strip(old) == strip(cell):
                raise Refused("%s: delta.identity %s states the base's own value — the build does not differ there (i)" % (
                    where, c))
            f.setdefault("identity", {})[c] = cell
            changed.add("cell " + c)
        if "evidence" in d:
            ev = d["evidence"]
            if ev not in ("model", "provisional") or ev == mib.get("evidence"):
                raise Refused("%s: delta.evidence %r — model or provisional, other than the base's (i)" % (where, ev))
            mib["evidence"] = ev
            for r in mib.get("classes") or []:
                if r.get("evidence") and r["evidence"] != ev:
                    r["evidence"] = ev
            for u in mib.get("upload") or []:
                if u.get("evidence") and u["evidence"] != ev:
                    u["evidence"] = ev
        text = None
        if mib.get("file"):
            try:
                text = open(os.path.join(pr, "persona", mib["file"]), encoding="utf-8").read()
            except OSError as e:
                raise Refused("%s: its base's text %s: %s" % (where, mib["file"], e))
        if d.get("rows"):
            if not isinstance(d["rows"], list):
                raise Refused("%s: delta.rows is a list of rows" % where)
            stated = {r.get("class") for r in mib.get("classes") or []} | (_text_classes(text) if text else set())
            for r in d["rows"]:
                if not isinstance(r, dict) or r.get("class") in stated:
                    raise Refused("%s: delta.rows: class %r is stated by the base (its text or its rows) — a value of it is a "
                                  "text value, a row of a class the base states none of (i)" % (
                                      where, (r or {}).get("class") if isinstance(r, dict) else r))
                mib.setdefault("classes", []).append(copy.deepcopy(r))
                changed.add("row %s" % r["class"])
        values = []
        if d.get("text_values"):
            if not text:
                raise Refused("%s: delta.text_values over a base without a MIB text" % where)
            ctx = _rows_ctx(f, pr)
            seen = set()
            for tv in d["text_values"]:
                w = "%s: delta.text_values %s.%s@%s" % (where, (tv or {}).get("class"), (tv or {}).get("attr"),
                                                        (tv or {}).get("id"))
                if not isinstance(tv, dict) or not all(isinstance(tv.get(k), int) for k in ("class", "id", "attr")) or \
                        ("hex" in tv) == ("per_unit" in tv) or not 1 <= tv["attr"] <= 16:
                    raise Refused("%s: {class, id, attr 1-16, hex | per_unit, src}" % w)
                key = (tv["class"], tv["id"], tv["attr"])
                if key in seen:
                    raise Refused("%s: stated twice" % w)
                seen.add(key)
                toks = _text_line_tokens(text, tv["class"], tv["id"])
                if toks is None:
                    raise Refused("%s: the base's text has no line of that instance" % w)
                size, kind = _attr_of(_class_info(tv["class"], ctx, w), tv["attr"], w)
                if "per_unit" in tv:
                    if not isinstance(tv["per_unit"], str) or not tv["per_unit"].strip():
                        raise Refused("%s: per_unit is words" % w)
                    if len(toks) >= tv["attr"]:
                        raise Refused("%s: per_unit where the base's line states a value — the unit's own replaces no value "
                                      "of the text (i)" % w)
                    changed.add("per_unit %s.%s" % (tv["class"], tv["attr"]))
                    continue
                try:
                    b = bytes.fromhex(tv["hex"])
                except (TypeError, ValueError):
                    raise Refused("%s: hex is the attribute's bytes as hex" % w)
                if len(b) != size or kind not in ("num", "str"):
                    raise Refused("%s: the attribute holds %d bytes (%s), the value %d" % (w, size, kind, len(b)))
                if len(toks) >= tv["attr"]:
                    old = toks[tv["attr"] - 1]
                    try:
                        ob = int(old, 0).to_bytes(size, "big") if kind == "num" else \
                            _token_bytes(old)[:size].ljust(size, b"\0")
                    except (ValueError, OverflowError):
                        ob = None
                    if ob == b:
                        raise Refused("%s: the base's text states this very value — the build does not differ there (i)" % w)
                tok = "0x" + b.hex() if kind == "num" else _str_token(b)[0]
                values.append({"class": tv["class"], "id": tv["id"], "attr": tv["attr"], "written": tok})
                changed.add("value %s.%s" % (tv["class"], tv["attr"]))
        if not changed - {"cell " + c for c in VERSION_CELLS}:
            raise Refused("%s: the delta changes nothing but the version cells (%s) — a version-only build is listed in its base "
                          "%s's mib.builds, never a model of its own (ii)" % (where, ", ".join(VERSION_CELLS), bid))
        _deltas()[mid] = {"base": bid, "values": values}
        out[mid] = f
    return out


def source_device(name, pr=HERE):
    """W1462 FV2: ONE device of the source as the compiler holds it — a build variant expanded, provenance kept (the host tools'
    reading: never devices.d/<name>.json, which a variant has none of) -> (entry, its model, flattened)"""
    devs, models, _l, _e = source(pr, labels=False)
    for d in devs:
        if d.get("name") == name:
            return d, models[d["model"]]
    raise Refused("no device %s in the source" % name)


def source(pr=HERE, labels=True):
    """(device entries, {id: model}, label devices, engines) as the source holds them — Refused on a part that does not join.
    labels False: without labels.json (gen_labels.py writes that file FROM the devices: its view must not need it).
    W1462 FV2: a device's build variants are expanded and every delta model flattened (_expand_builds, _flatten)"""
    eg = _load(os.path.join(pr, "engines.json"), pr)
    if not isinstance(eg, dict) or set(eg) - {"about", "engines"} or not isinstance(eg.get("engines"), list):
        raise Refused("engines.json: expected {\"about\", \"engines\": [...]}")
    lb = _load(os.path.join(pr, "labels.json"), pr) if labels else {"devices": []}
    if not isinstance(lb, dict) or set(lb) - {"about", "devices"} or not isinstance(lb.get("devices"), list):
        raise Refused("labels.json: expected {\"about\", \"devices\": [...]} (gen_labels.py writes it)")
    devs, models = [], {}
    for name, d in _dir_json(pr, "devices.d", "device"):
        if d.get("name") != name:
            raise Refused("devices.d/%s.json: one device object whose name is the file's (%s)" % (name, name))
        _keys_ok("device %s" % name, d, DEVICE_KEYS)
        provisional_in_force_ok(d)   # (W1443 part PF)
        devs.append(d)
    for mid, m in _dir_json(pr, "models", "model"):
        if m.get("format") != MODEL_FORMAT or m.get("id") != mid:
            raise Refused("models/%s.json: an %s document whose id is the file's name" % (mid, MODEL_FORMAT))
        id_ok("models/%s.json" % mid, "the model's id", mid)   # (lib_dist-mutant: id_model)
        if "base" not in m and "delta" not in m:
            _keys_ok("model %s" % mid, m, MODEL_KEYS)
        models[mid] = m
    devs = _expand_builds(devs, models)   # (W1462 FV2: before the names are joined — a variant's name is a name)
    models = _flatten(models, pr)
    names = {}
    for kind, lst in (("device", devs), ("label device", lb["devices"]), ("engine", eg["engines"])):
        for e in lst:
            n = e.get("name") if isinstance(e, dict) else None
            if not isinstance(n, str) or not n:
                raise Refused("a %s without a name" % kind)
            if n.startswith("x_"):
                raise Refused("%s %s: the prefix x_ is the owner's local profiles' (W1189 §1.2)" % (kind, n))
            if n in names:
                raise Refused("%s %s: the name is also a %s's" % (kind, n, names[n]))
            names[n] = kind
    for e in eg["engines"]:
        # W1334 §5.5 (B): a family states what a family may state — what only a model states is refused by name
        for k in MODEL_ONLY:
            if k in e:
                raise Refused("engine %s: %s — only a model states it (a family never does)" % (e["name"], k))
        _keys_ok("engine %s" % e["name"], e, ENGINE_KEYS)
        if "policy" in e:
            if not isinstance(e["policy"], dict) or "v" not in e["policy"]:
                raise Refused("engine %s: policy is a fact {v: {slot: word, behaviours}, evidence, src}" % e["name"])
            policy_ok("engine %s" % e["name"], e["policy"]["v"])
        rows_one_ev("engine %s" % e["name"], e, e.get("evidence", "provisional"))
    for d in lb["devices"]:
        _keys_ok("label device %s" % d["name"], d, LABEL_KEYS)
    engines = {e["name"]: e for e in eg["engines"]}
    used = {}
    for d in devs:
        mid = d.get("model")
        id_ok("device %s" % d["name"], "the model it names", mid)
        if mid not in models:
            raise Refused("device %s: model %r is not a document of models/" % (d["name"], mid))
        used.setdefault(mid, []).append(d["name"])
        if len(used[mid]) > 1:
            raise Refused("model %s is named by devices %s: a model's statements take its ONE entry's evidence" % (
                mid, " and ".join(used[mid])))
        rows_one_ev("model %s" % mid, models[mid], d.get("evidence", "model"))
        rows_above_entry("model %s" % mid, models[mid], d.get("evidence", "model"))
    idle = sorted(set(models) - set(used))
    if idle:
        raise Refused("models/%s.json is named by no device" % idle[0])
    for mid, m in sorted(models.items()):
        _model_ok(mid, m, engines, pr)
    for d in lb["devices"]:
        if "engine" in d and d["engine"] not in engines:
            raise Refused("label device %s: engine %r is not an engine of engines.json" % (d["name"], d["engine"]))
    maker_codes_ok(devs, models, eg["engines"])   # (W1334 §5.5: a maker code names one family)
    boxes = {}
    for d in devs:
        k = _box(models[d["model"]].get("identity"))
        if k:
            boxes[k] = d["name"]
    for d in lb["devices"]:
        k = _box(d.get("identity"))
        if k in boxes:
            raise Refused("label device %s is the box device %s already is (%s / %s): one entry per box" % (
                d["name"], boxes[k], k[0], k[1]))
    for sub, ext, member, key in (("persona", ".ini", "mib", "file"), ("oem_tables", ".json", "tables", "document")):
        ddir = os.path.join(pr, sub)
        have = sorted(f for f in os.listdir(ddir) if f.endswith(ext)) if os.path.isdir(ddir) else []
        named = {}
        for mid, m in sorted(models.items()):
            f = (m.get(member) or {}).get(key)
            if f is None:
                continue
            f = f if ext == ".ini" else f + ext
            variant_text = ext == ".ini" and f in named and (_deltas().get(mid) or {}).get("base") == named[f]
            if f in named and ext == ".ini" and not variant_text:
                # (W1462 FV2: a build variant is its base's text with its values laid over — the one text, never a copy)
                raise Refused("%s/%s is named by two models (%s, %s): one text per model" % (sub, f, named[f], mid))
            if f in named and not variant_text and not same_build(models[named[f]], m):
                # W1334 §5.3 THE SHAPE: a table document is one per BUILD and may be named by every model of that build (a
                # build under another configuration is another model) — never by a model of another build
                raise Refused("%s/%s is named by a model of another build (%s, %s): one table document per build — a model "
                              "of the same build states it in mib.builds" % (sub, f, named[f], mid))
            named.setdefault(f, mid)
        bad = ["model %s: %s/%s is not a file" % (named[f], sub, f) for f in sorted(named) if f not in have]
        bad += ["%s/%s is named by no model" % (sub, f) for f in have if f not in named]
        if bad:
            raise Refused("; ".join(bad))
    return devs, models, lb["devices"], eg["engines"]


def _box(identity):
    """(vendor id, equipment id) when both cells are text values, else None"""
    identity = identity or {}
    v = [(identity.get(c) or {}).get("text") for c in ("256.1", "257.1")]
    return tuple(v) if all(v) else None


def fam_policy(fam):
    """a family's policy statement {slot: word, behaviours: [...]} ({} = none)"""
    return (fam.get("policy") or {}).get("v") or {}


def taken(fam, k):
    """the value of family fact k a model takes (a slot's word, the behaviours, the class set, the answers), None = not held"""
    if k in dict(SLOTS) or k == "behaviours":
        v = fam_policy(fam).get(k)
        return v if v else None
    return (fam.get(k) or {}).get("v") if k in fam else None


def policy_ok(what, pol):
    """W1334 §5.5: a `policy` holds the slots by their words and the behaviours (none twice) — Refused otherwise"""
    if not isinstance(pol, dict):
        raise Refused("%s: policy is an object {slot: word, behaviours: [...]}" % what)
    words = dict(SLOTS)
    for k, v in pol.items():
        if is_text(k):
            continue
        if k == "behaviours":
            if not isinstance(v, list) or any(b not in VOCAB["behaviours"] for b in v) or len(set(v)) != len(v):
                raise Refused("%s: policy.behaviours is a list of the behaviours (%s), each once" % (what, ", ".join(VOCAB["behaviours"])))
        elif k not in words:
            raise Refused("%s: policy.%s is not a slot (%s, behaviours)" % (what, k, ", ".join(words)))
        elif v not in words[k]:
            raise Refused("%s: policy.%s %r is not one of its words (%s)" % (what, k, v, " | ".join(words[k])))


def rows_one_ev(what, obj, default_ev):
    """W1334 §5.5: one layer states one row key under ONE evidence — Refused on a key with rows of a confirmed and of a
    provisional evidence (its rows are then read in one pass, in the document's order)"""
    for kind, key in ROW_KEYS.items():
        seen = {}
        for r in obj.get(kind) or []:
            if not isinstance(r, dict):
                continue
            ev = r.get("evidence", default_ev)
            conf = ev != "provisional"
            k = key(r)
            if k in seen and seen[k] != conf:
                raise Refused("%s: %s %s stated under a confirmed and a provisional evidence (one key, one evidence)" % (
                    what, kind, "/".join(str(x) for x in k if x is not None)))
            seen[k] = conf


def rows_above_entry(what, m, default_ev):
    """W1334 part M15 (W1422 L10; M11.6 (2)): a CONFIRMED row of a class whose layout the model gives by its own class entries
    (`classes` with `attrs`) that are every one PROVISIONAL is Refused: on a model the identity chose, the provisional entry is
    held while the row is in force (omcid_profile.h R6), so the class has no registration and the row's creation fails the
    whole MIB. default_ev: the evidence of the model's one device (an entry's own, else it)"""
    mib = m.get("mib") if isinstance(m.get("mib"), dict) else {}
    hands = {}
    for e in m.get("classes") or []:
        if isinstance(e, dict) and isinstance(e.get("class"), int) and isinstance(e.get("attrs"), list):
            hands.setdefault(e["class"], []).append(e.get("evidence", default_ev))
    for k, r in enumerate(mib.get("classes") or []):
        c = r.get("class") if isinstance(r, dict) else None
        ev = r.get("evidence", mib.get("evidence")) if isinstance(r, dict) else None
        if c in hands and ev != "provisional" and all(x == "provisional" for x in hands[c]):   # (lib_dist-mutant: row_above_entry)
            raise Refused("%s row %d (class %d): stated as %s, while the model's own class entry that lays the class out is "
                          "provisional — on a model the identity chose the entry is held and the row is not, so the row would "
                          "have no class to be made in and the whole MIB would fail: state the entry under the row's evidence, "
                          "or the row as provisional" % (what, k, c, ev))


def _held_once(what, m, eng, fam):
    """W1334 §5.1 C1 / C2 (W1343 M1, S2), in §5.5's vocabulary: what a model takes from its family is held ONCE — each take a
    fact the family holds (a policy slot it states, its behaviours, its class set, its answers), never also stated by the
    model, carrying the model's own `<take>_src`; a slot or a class set equal to the family's, or every family behaviour,
    taken, never restated. _model_ok's rule; lift()'s output is held to it (its selftest)"""
    own = m.get("policy") or {}
    for k in eng.get("takes", []):
        if k not in TAKES:
            raise Refused("%s: engine.takes %r — a model takes %s" % (what, k, " | ".join(TAKES)))
        if taken(fam, k) is None:
            raise Refused("%s: engine.takes %s, which engine %s does not hold" % (what, k, eng.get("family")))
        if (k == "answers" and "unsupported" in m) or (k == "known_classes" and k in m) or (k in dict(SLOTS) and k in own):
            raise Refused("%s: %s is taken from engine %s AND stated by the model (one way)" % (what, k, eng.get("family")))
        # W1343 M1 (W1334 §5.1 C1): a take carries the MODEL's own evidence that the family's fact holds for it
        if not (isinstance(m.get(k + "_src"), str) and m[k + "_src"].strip()):
            raise Refused("%s: engine.takes %s, and no %s_src says why that fact of engine %s holds for this model" % (
                what, k, k, eng.get("family")))
    # W1343 S2 (W1334 §5.1 C2): a fact is held ONCE. A slot the model states equal to the family's is taken, never restated; a
    # model that takes the family's behaviours lists none of them again, one that does not may list a PROPER part of them (its
    # evidence confirms that part) but not all of them (then it takes them); an `unsupported` equal to the family's `answers`, or
    # the family's class set, is taken, never restated
    takes = eng.get("takes", [])
    fp = fam_policy(fam)
    for s, _ in SLOTS:
        if s in own and s in fp and own[s] == fp[s]:
            raise Refused("%s: policy.%s %s is engine %s's — take %s" % (what, s, own[s], eng.get("family"), s))
    fb, ob = set(fp.get("behaviours") or []), set(own.get("behaviours") or [])
    if "behaviours" in takes and ob & fb:
        raise Refused("%s: takes the behaviours of engine %s and lists %s of them again (one way)" % (
            what, eng.get("family"), ", ".join(sorted(ob & fb))))
    if "behaviours" not in takes and fb and fb <= ob:
        raise Refused("%s: lists every behaviour engine %s holds — take behaviours and state only the model's own" % (
            what, eng.get("family")))
    if "answers" not in takes and "answers" in fam and "unsupported" in m and \
            m["unsupported"] == ANSWERS_AS.get(fam["answers"].get("v")):
        raise Refused("%s: unsupported %r is engine %s's answers — take answers" % (what, m["unsupported"], eng.get("family")))
    if "known_classes" not in takes and "known_classes" in fam and "known_classes" in m:
        kv = m["known_classes"].get("v") if isinstance(m["known_classes"], dict) else m["known_classes"]
        if isinstance(kv, list) and sorted(kv) == sorted(fam["known_classes"].get("v") or []):
            raise Refused("%s: known_classes is engine %s's class set — take known_classes" % (what, eng.get("family")))


def has_rows(mib):
    """W1334 §5.3 THE SHAPE (W1416): the model HAS ROWS — mib_rows.has_rows, the ONE test of what is COMPILED as a rows
    document (`mib_rows` in the index, mib_rows/<id>.json, template_of's rows, rows_compile): `classes`, `not_created` or
    `not_decoded` as a class list. `configuration`, `builds` and `mib.modes` never make one"""
    return mib_rows().has_rows(mib)


def words_form(mib):
    """W1334 §5.3 3a: `{"not_decoded": WORDS}` — the model knows nothing of the firmware's instances (the module presents its
    own, every class open)"""
    return isinstance(mib, dict) and "not_decoded" in mib and not isinstance(mib["not_decoded"], list)


def mib_form(what, m, names=None):
    """W1334 §5.3 THE SHAPE (W1416: ONE shape, on a text as on rows): a model's `mib` is `{"not_decoded": plain words of what
    is known, "src"}` ALONE (the firmware creates its instances in code nobody decoded: the module presents its own, every
    class open), or THE SHAPE mib_rows.check holds — a text alone included: `file` and / or rows, with configuration +
    builds, evidence, values_not_decoded and `modes` (a mode whose MIB the decode did not read) by its rules. names: the model's
    modes (_model_modes; [] = none) — None: their names are not checked. Refused on the first rule broken. -> the section"""
    mib = m.get("mib")
    if not isinstance(mib, dict):
        raise Refused("%s: mib is {\"not_decoded\": what is known of the firmware's instances} or the shape of its instances "
                      "(a text and / or rows: mib_rows.py)" % what)
    if not (isinstance(mib.get("src"), str) and mib["src"].strip()):
        raise Refused("%s: mib names no source (src)" % what)
    if words_form(mib):
        _keys_ok("%s mib" % what, mib, ("not_decoded",))   # (a model that knows nothing states nothing beside it)
        if not (isinstance(mib["not_decoded"], str) and mib["not_decoded"].strip()):
            raise Refused("%s: mib.not_decoded is the words of what is known (a text, not empty)" % what)
        return mib
    mr, mid = mib_rows(), m.get("id") or what
    probs = mr.check({"format": mr.FORMAT, "model": mid, "oem": mid, "image": mid, "mib": mib}, modes=names)
    if probs:
        raise Refused("%s: mib — %s%s" % (what, "; ".join(probs[:4]), " (and %d more)" % (len(probs) - 4) if len(probs) > 4
                                          else ""))
    return mib


def fam_states(fam, k):
    """the family (an engine) states fact kind k (W1334 part O4b's join)"""
    return bool(fam_policy(fam)) if k == "policy" else k in fam


def _leaves_ok(what, eng, fam):
    """W1334 §5.6 (part O4b): `engine.leaves` — each a fact kind its family STATES (LEAVES_KINDS), at most once, never one the
    model also takes (a slot or the behaviours are a part of `policy`, a class set of `known_classes`: TAKE_KIND), with the
    model's own evidence `engine.leaves_src`"""
    lv = eng.get("leaves")
    if lv is None:
        return
    if not isinstance(lv, list) or not lv or any(not isinstance(k, str) for k in lv) or len(set(lv)) != len(lv):
        raise Refused("%s: engine.leaves is a list of fact kinds, each once" % what)
    for k in lv:
        if k not in LEAVES_KINDS:
            raise Refused("%s: engine.leaves %r — a model leaves a fact a family states (%s)" % (what, k, " | ".join(LEAVES_KINDS)))
        if not fam_states(fam, k):
            raise Refused("%s: engine.leaves %s, which engine %s does not state" % (what, k, eng.get("family")))
        both = [t for t in eng.get("takes", []) if TAKE_KIND.get(t) == k]
        if both:
            raise Refused("%s: engine.leaves %s and takes %s of it — a model leaves a fact of its family or takes it, never both"
                          % (what, k, ", ".join(both)))
    if not (isinstance(eng.get("leaves_src"), str) and eng["leaves_src"].strip()):
        raise Refused("%s: engine.leaves, and no engine.leaves_src says why those facts of engine %s do not hold for this model"
                      % (what, eng.get("family")))


def _model_ok(mid, m, engines, pr):
    """one model document's own joins"""
    what = "model %s" % mid
    eng = m.get("engine", {})                   # (none: the family is the serial's maker code's — omcid_profile.h R2)
    if not isinstance(eng, dict) or ("engine" in m and eng.get("family") not in engines):
        raise Refused("%s: engine.family %r is not an engine of engines.json" % (what, (eng or {}).get("family")))
    _keys_ok("%s engine" % what, eng, ("family", "takes", "leaves"))
    fam = engines.get(eng.get("family"), {})
    if "policy" in m:
        policy_ok(what, m["policy"])
    if "unsupported" in m and m["unsupported"] not in VOCAB["unsupported"]:
        raise Refused("%s: unsupported %r is not one of its words (%s)" % (what, m["unsupported"], " | ".join(VOCAB["unsupported"])))
    _held_once(what, m, eng, fam)
    _leaves_ok(what, eng, fam)
    ident = m.get("identity")
    if not isinstance(ident, dict):
        raise Refused("%s: no identity section (the cells, ident_cells.py)" % what)
    for c in ident_cells.CORE:
        if c not in ident:
            raise Refused("%s: no cell %s (%s) — state it: a value, per unit, or not known" % (
                what, c, ident_cells.COORDS[c][2]))
    try:
        ident_cells.compile_cells({k: v for k, v in ident.items() if not is_text(k)}, what)
    except ident_cells.Bad as e:
        raise Refused(str(e))
    sp = m.get("service_point")
    if not isinstance(sp, dict) or ("class" in sp) == ("not_known" in sp):
        raise Refused("%s: service_point is {\"class\": 11 | 329} or {\"not_known\": what would settle it}" % what)
    _keys_ok("%s service_point" % what, sp, ("class", "not_known"))
    if "class" in sp and sp["class"] not in UNI_OF_CLASS:
        raise Refused("%s: service_point.class is 11 (the PPTP Ethernet UNI) or 329 (the VEIP)" % what)
    names = _model_modes(mid, m, pr)
    pm = ((m.get("identity") or {}).get("256.4") or {}).get("modes")
    if isinstance(pm, dict) and set(pm) - set(names or ()):   # (W1444 TM: cell 256.4's modes are the model's own)
        raise Refused("%s: identity 256.4 modes names %s — not a mode of the model (%s)" % (
            what, ", ".join(sorted(set(pm) - set(names or ()))), ", ".join(names or ()) or "none"))
    mib = mib_form(what, m, names)   # (the shape, mib.modes over the model's modes included: mib_rows.check)
    shape_opts_ok(what, m)           # (W1334 part M14 (iii): each shape option in the LOADER's form)
    if "file" in mib:
        path = os.path.join(pr, "persona", str(mib.get("file")))
        try:
            text = open(path, encoding="utf-8").read()
        except OSError:
            raise Refused("%s: persona/%s is not a file" % (what, mib.get("file")))
        bad = _sections_bad(text, names, mib.get("modes"))
        if bad:
            raise Refused("%s: persona/%s: %s" % (what, mib.get("file"), bad))
        bad = ident_cells.check_filler(text, what)
        if bad:
            raise Refused("; ".join(bad))
        text_plugin_ok("%s: persona/%s" % (what, mib.get("file")), text, m)
        if "class" not in sp:
            raise Refused("%s: a model with its own MIB text states its service point's class" % what)
        if not any(ln.split()[:1] == [str(sp["class"])] for ln in text.splitlines()):
            raise Refused("%s: its MIB text has no line of its service point's class %d" % (what, sp["class"]))
        for k in ("module_mib", "veip_layout", "pon_slot", "ip_hosts"):
            if k in m:
                raise Refused("%s: %s beside its own MIB text (the module template's options)" % (what, k))
    else:
        # W1334 part M15 (a) (W1422 P3): without a text of its own, a model never lays out a class the module keeps — the daemon
        # keeps its class whatever a model entry says (omcid_persona.c keeps_driven): an entry with `attrs` would be read in
        # one layout by the compiler and ignored by the unit
        for e in m.get("classes") or []:
            if isinstance(e, dict) and isinstance(e.get("attrs"), list) and mib_rows().keeps(e.get("class")):   # (lib_dist-mutant: own_kept)
                raise Refused("%s: its own class entry of class %d states attributes, and the module keeps that class (its own "
                              "code makes or drives it): the module's layout stands and what it shows the OLT is the class "
                              "tables' — take the attributes out of the entry" % (what, e["class"]))
    # W1334 §5.8 part M14 (iii) (§5.3 THE ENGINE-OWNED CLASSES "the model states it by its row"): a model whose rows state its
    # service point's class gives its slot BY THAT ROW (the daemon's shape step reads the row in force: omcid_persona_row_slot) —
    # a pon_slot of its own beside it would be a second statement of one fact
    if "pon_slot" in m and "class" in sp and any(r.get("class") == sp["class"] for r in mib.get("classes") or []):   # (lib_dist-mutant: slot_beside_row)
        raise Refused("%s: pon_slot beside a row of its service point's class %d — the row gives the slot (the slot of its id "
                      "whose port is 01): state no pon_slot" % (what, sp["class"]))
    tab = m.get("tables")
    if tab is not None:
        _keys_ok("%s tables" % what, tab, ("document",))
        id_ok("%s tables" % what, "the table document's id", tab.get("document"))   # (lib_dist-mutant: id_table)
        if "known_classes" in m or "known_classes" in eng.get("takes", []):
            raise Refused("%s: known_classes beside tables (the tables give the class set)" % what)
        _layout_carrier_ok(what, m, eng, fam, tab, pr)
    if has_rows(mib):
        rows_compile(mid, m, names, pr)   # (W1334 §5.3 3b: the joins that need the class tables — the shape is mib_form's)


# W1334 part M4f (W1418 B4): the BEHAVIOUR that states a class's layout — the module's one (src/omcid/omcid_fallback.c
# omcid_layout_stated: dyn_pwr_later presents ME 336 in its second layout). A class table that states the class names its
# layout itself (gen_oem_classes.entry: `layout`), so the two never stand together: one carrier
LAYOUT_BEHAVIOURS = {"dyn_pwr_later": 336}


def _layout_carrier_ok(what, m, eng, fam, tab, pr):
    """a model whose table document states a class (any record of it) does not also list — or take from its family — the
    behaviour that states that class's layout (LAYOUT_BEHAVIOURS): the table's entry is the one carrier. Refused otherwise"""
    import gen_oem_classes
    beh = set((m.get("policy") or {}).get("behaviours") or [])
    if "behaviours" in eng.get("takes", []):
        beh |= set(fam_policy(fam).get("behaviours") or [])
    want = {b: c for b, c in LAYOUT_BEHAVIOURS.items() if b in beh}
    if not want:
        return
    try:
        stated = {t.get("class") for t in gen_oem_classes.load_tables(tab.get("document"), pr)["tables"]}
    except gen_oem_classes.Bad as e:
        raise Refused("%s: %s" % (what, e))
    for b, c in sorted(want.items()):
        if c in stated:   # (lib_dist-mutant: layout_one_carrier)
            raise Refused("%s: lists the behaviour %s, and its table document %s states ME %d — the table's entry names that "
                          "class's layout (one carrier): leave the behaviour out" % (what, b, tab.get("document"), c))


def _model_modes(mid, m, pr):
    """W1344: the names of a model's modes — its own `modes`, or its table document's (two or more); never both (one carrier)"""
    import gen_oem_classes
    tab = None
    if "tables" in m:
        try:
            tab = gen_oem_classes.compiled_modes(m["tables"].get("document"), pr)
        except gen_oem_classes.Bad as e:
            raise Refused("model %s: %s" % (mid, e))
    if "modes" in m:
        if tab:
            raise Refused("model %s: modes beside its table document's (%s): one carrier — the OEM's own rule is the table "
                          "document's" % (mid, ", ".join(x["name"] for x in tab)))
        try:
            gen_oem_classes.check_modes(m["modes"], "model %s" % mid, std=False, least=2)
        except gen_oem_classes.Bad as e:
            raise Refused(str(e))
        names = [x["name"] for x in m["modes"]]
    else:
        names = [x["name"] for x in tab] if tab else []
    if "identify" in m:   # W1334 §5.4.1: beside the model's OWN modes (a table document's rules travel with its modes)
        identify_ok("model %s" % mid, m["identify"], "modes" in m)
    return names


IDENT_MAX = 8   # the loader's OMCID_IDENT_MAX (omcid_persona.h)


def identify_ok(what, rules, has_modes):
    """W1334 §5.4.1 (part I1): an `identify` list — 1-IDENT_MAX rules {on: {set: CLASS} | {create: CLASS}, while:
    "unidentified" (optional), as: {vendor: 4 characters | "" (an OLT that names none)}, src}, BESIDE the document's own modes,
    each request once (a second rule on it would never fire); OLT-G's Set is {on: {set: 131}, while: "unidentified"} with no `as`
    (the Set names the vendor; a list without it reads OLT-G at any time) — the loader's rule
    (omcid_library.c identify_of). Refused otherwise"""
    if not has_modes:
        raise Refused("%s: identify beside no modes of its own (the document that states the modes states its rules)" % what)
    if not isinstance(rules, list) or not 1 <= len(rules) <= IDENT_MAX:
        raise Refused("%s: identify is a list of 1-%d rules" % (what, IDENT_MAX))
    seen = set()
    for r in rules:
        on, as_ = (r.get("on"), r.get("as")) if isinstance(r, dict) else (None, None)
        if on == {"set": 131}:
            if {k for k in r if not is_text(k)} != {"on", "while"} or r["while"] != "unidentified":
                raise Refused("%s: identify: a Set of OLT-G is {on: {set: 131}, while: \"unidentified\"}, no as (the Set names "
                              "the vendor)" % what)
            as_ = {"vendor": ""}
        if not isinstance(r, dict) or {k for k in r if not is_text(k)} - {"on", "while", "as"} or \
                not isinstance(on, dict) or len(on) != 1 or set(on) - {"set", "create"} or \
                not isinstance(as_, dict) or set(as_) != {"vendor"} or not isinstance(as_["vendor"], str) or \
                len(as_["vendor"]) not in (0, 4) or r.get("while", "unidentified") != "unidentified":
            raise Refused("%s: identify: each rule {on: {set: CLASS} | {create: CLASS}, while: \"unidentified\", as: {vendor: "
                          "4 characters or \"\"}}" % what)
        (act, cls), = on.items()
        if not isinstance(cls, int) or isinstance(cls, bool) or not 1 <= cls <= 65535:
            raise Refused("%s: identify: on's class is 1-65535" % what)
        if (act, cls) in seen:
            raise Refused("%s: identify: two rules on %s %d (the second never fires)" % (what, act, cls))
        seen.add((act, cls))
    return rules


def maker_codes_ok(devs, models, engines):
    """W1334 §5.5 THE LAYERS (W1414, part I3): A MAKER CODE NAMES A FAMILY ONLY WHERE IT NAMES ONE. A family lists a serial
    maker code only while every ONT of that maker a line can present — a device entry whose `match` names that vendor id — is a
    model of THAT family: on the unit a model naming none takes the family of the serial's code (omcid_profile.h R2), so a device
    of another stack, or of none, under a listed code would run on a family that is not its own. Refused otherwise, the family,
    the code, the device and its model's family named: the day a second stack is decoded under a code, the code leaves every
    family in the commit that lands the device. A device only a name chooses (no `match`: ma5671a_own, the label devices) is no
    such device. engines: the engines.json list"""
    for e in engines:
        codes = e.get("maker_codes")
        for code in codes if isinstance(codes, list) else []:
            for d in devs:
                if not any(isinstance(m, dict) and m.get("vendor_id") == code for m in d.get("match") or []):
                    continue
                fam = ((models.get(d.get("model")) or {}).get("engine") or {}).get("family")
                if fam != e["name"]:   # (lib_dist-mutant: maker_code_one_family)
                    raise Refused("engine %s lists the maker code %s, and device %s (its match names that vendor id) is a "
                                  "model of %s: a maker code names a family only where every device under it is of that "
                                  "family — take the code out of the family's maker_codes" % (
                                      e["name"], code, d["name"], "the family %s" % fam if fam else "no family"))


def _sections_bad(text, names, unknown=None):
    """W1344: a MIB text's section headers — `[common]` or `[mode A B ...]` naming 1-8 of the model's modes (the template
    loader's rule, omcid_mibfile.c omcid_mibfile_section), and (W1416) none naming a mode stated not known (`unknown`: the
    model's mib.modes — a statement cannot hold in a mode the model does not know) — the first that is not one, else None"""
    for ln in text.splitlines():
        if not ln.startswith("["):
            continue
        body = ln.rstrip()
        w = body[1:-1].split() if body.endswith("]") else None
        if not w or not (w == ["common"] or (w[0] == "mode" and 2 <= len(w) <= 9 and all(x in names for x in w[1:]))):
            return "the section %r is not [common] or [mode <its modes>] (modes: %s)" % (ln[:40], ", ".join(names) or "none")
        nk = sorted(set(w[1:]) & set(unknown or ())) if w[0] == "mode" else []
        if nk:
            return ("the section %r names %s, stated not known (mib.modes) — no statement names a mode the model does not "
                    "know: the lines outside a section load there" % (ln[:40], ", ".join(nk)))
    return None


# ------------------------------------------------------------------------------- THE MODEL'S OWN INSTANCES (W1334 §5.3 3b)
# A model WITH ROWS (has_rows) is CHECKED — mib_rows.py first (mib_form: the one checker of the shape of every `mib`, beside
# this file: never a rule copied here), then the joins that need the model's class tables (every row's class and parent class
# has a layout; a value is the attribute's bytes; a `model` row under values_not_decoded states every attribute the tables
# upload; a class is stated by its text OR by its rows) — and COMPILED (rows_compile) into ONE document beside the index, read
# for the persona in force alone: its rows that hold from the start as template lines, one text per evidence word, and the rest
# as its `instances`. The form is written once, in this module's docstring (THE COMPILED ROWS).
_MR = []
_OMCID = {}
_OMCID_NAMES = {}   # (class, layout number 1…) -> {n: the model's attribute name}; filled by omcid_model() (W1441 part FL)


def mib_rows():
    """mib_rows.py — THE one checker of the row shape, imported plainly from this directory (W1334 §5.8 part T4)"""
    if not _MR:
        import mib_rows as mod  # noqa: E402 — HERE is on sys.path (the module's head)
        _MR.append(mod)
    return _MR[0]


def same_build(a, b):
    """two model documents of ONE build: their mib.builds — wherever stated, on a text as on rows (W1416) — share a build"""
    def builds(x):
        mib = x.get("mib")
        bl = mib.get("builds") if isinstance(mib, dict) else None
        return {s for s in bl if isinstance(s, str)} if isinstance(bl, list) else set()
    return bool(builds(a) & builds(b))


def template_of(m, pr):
    """W1334 §5.3 "A ROW OF A CLASS OMCID HOLDS UNDER THE SAME NUMBER WITH ANOTHER LAYOUT" (part M2): (template, alone) of a SOURCE
    model document — what gen_oem_classes.expand() takes. template: the classes whose instances the model GIVES — True for a
    model with a MIB text (a text gives every class of its MIB: a template device, as built), a row model's rows' and
    not_created classes, none for any other model: such a class's OEM record of another layout replaces omcid's class — never a
    class THE MODULE KEEPS (W1334 part M15, W1422 P3: mib_rows.keeps, the daemon's one predicate — engine-owned, module-made or a
    handler group's —: it stays the module's whatever a row says, its entry the restatement). alone: the classes its ROWS give
    instances of — each carried where no table of a mode holds it: for the MIB alone (its record's layout), or, a class the
    module keeps, as the restatement of the module's class (gen_oem_classes.restated: the table's defaults for the row's
    instance in that mode) — never an engine-owned class (the engine gives its bytes). And never a class DECODED IN ITS IDS ALONE (W1334 part M10 (b), W1421 D1: ids_alone() — the ONE predicate,
    values_left — read on the model's own class tables (pr: the source tree, REQUIRED — a default would read another tree's
    tables for a planted copy): the model gives its ids, the module its bytes, so
    no `replaces` and no MIB-alone entry is compiled for it and the compiled table says what the unit does; a model with a text
    beside such a class is refused at the compile, rows_compile)"""
    mib = m.get("mib") or {}
    if not has_rows(mib):
        return (True if isinstance(mib, dict) and "file" in mib else set()), set()
    mr = mib_rows()
    rows = {r.get("class") for r in mib.get("classes") or [] if isinstance(r, dict)}
    rows = {c for c in rows if isinstance(c, int)}
    got = rows | {x.get("class") for x in mib.get("not_created") or [] if isinstance(x, dict) and isinstance(x.get("class"), int)}
    got = {c for c in got if not mr.keeps(c)}   # (lib_dist-mutant: template_kept)
    rows -= set(mr.ENGINE_OWNED)
    if "file" in mib:
        return True, rows
    # (the predicate reads what the class tables UPLOAD and DEFAULT — their records, never the entries this template chooses: so
    # the context it is read on may be built from the template before the subtraction)
    alone = ids_alone(mib, _rows_ctx(m, pr, (got, rows)), "model %s" % m.get("id"))   # (lib_dist-mutant: template_alone)
    # W1444 Z4 (the coordinator's ruling, R694 on 242 / 253): a class in its ids alone that NO template of the module holds (no
    # line of it in either MODULE_TEMPLATES file) has no instance of the module's at any id — every instance of it is SHOWN-only,
    # its bytes the row's values, the entry's defaults or zero (ids_alone) —, so they are laid on the MODEL's class: its OEM
    # record of another layout replaces omcid's (the placeholder "dummy" of 242 / 247 / 253, omcid_model.c). One the module's
    # templates hold keeps the module's layout (its bytes are the module's)
    return got - (alone & module_template_classes()), rows - alone


_MT_CLASSES = []


def module_template_classes():
    """the classes a line of either module template (MODULE_TEMPLATES, the files the daemon's Phase 1 loads) gives an instance of"""
    if not _MT_CLASSES:
        out = set()
        for name in sorted(set(MODULE_TEMPLATES.values())):
            with open(os.path.join(HERE, "..", "omcid", "test", "fixtures", "mibs", name), encoding="utf-8") as f:
                for ln in f:
                    t = ln.split("#", 1)[0].split()
                    if not t or t[0].startswith("["):
                        continue
                    if t[0] in ("?", "*"):
                        t = t[1:]
                    elif t[0][:1] in ("?", "*"):
                        t = [t[0][1:]] + t[1:]
                    try:
                        out.add(int(t[0], 0))
                    except (ValueError, IndexError):
                        continue
        _MT_CLASSES.append(frozenset(out))
    return _MT_CLASSES[0]


def table_templates(models, pr):
    """{table document: template} — what the models naming one table document give, TOGETHER (True when one has a text, else the
    union of their sets): a table document is one per build (same_build), so its entries are the same whoever names it, and a
    class entry one model gives and another does not is registered only where THAT model's statement of the class is in force
    (on the unit: omcid_persona.c omcid_persona_class)"""
    out = {}
    for m in models:
        name = (m.get("tables") or {}).get("document")
        if not isinstance(name, str):
            continue
        (t, a), (ht, ha) = template_of(m, pr), out.get(name, (set(), set()))
        out[name] = (True if t is True or ht is True else ht | t, ha | a)
    return out


def stated_omcc(m):
    """W1334 part M28: the OMCC version a SOURCE model document states its ONT presents — its own cell 257.2 when that is a value
    ({"v": N}), else None (not known, per unit, or not stated: a family's version is not the model's statement). The one reader
    of the version a table document's OMCC masks are evaluated at (gen_oem_classes.version_at)"""
    c = (m.get("identity") or {}).get("257.2")
    v = c.get("v") if isinstance(c, dict) else None
    return v if isinstance(v, int) and not isinstance(v, bool) else None


def table_versions_ok(models, pr):
    """W1334 part M28: a table document whose attributes carry OMCC masks compiles at ONE version — the one its models state;
    the models naming one such document at two versions are refused, naming them (its entries are one block on the unit)"""
    import gen_oem_classes
    by = {}
    for m in models:
        name = (m.get("tables") or {}).get("document")
        if isinstance(name, str):
            by.setdefault(name, {}).setdefault(stated_omcc(m), []).append(m.get("id"))
    for name in sorted(by):
        if len(by[name]) < 2:
            continue
        try:
            if not gen_oem_classes.masked(gen_oem_classes.load_tables(name, pr)):
                continue
        except gen_oem_classes.Bad as e:
            raise Refused(str(e))
        raise Refused("oem table %s states its attributes by OMCC version, and its models state different versions (%s): one "
                      "table document compiles at one version — the models of one build present one" % (name, "; ".join(
                          "%s: %s" % (", ".join(sorted(ids)), "none" if v is None else v)
                          for v, ids in sorted(by[name].items(), key=lambda x: (x[0] is None, x[0] or 0)))))


def _kind(fmt, size):
    """how the template loader stores an attribute: num (big-endian, sizes 1 / 2 / 4 / 8), str (the bytes, zero-filled), tbl
    (no line can hold it: the load fails), bad (a number of another size: the load fails) — omcid_mibfile.c line_image"""
    if fmt == "TBL":
        return "tbl"
    if fmt == "STR":
        return "str"
    if fmt is None:
        return "num" if size in NUM_SIZES else "str"   # (no format of omcid's: the loader decides by the size)
    return "num" if size in NUM_SIZES else "bad"


def omcid_model():
    """THE ONE READER of the module's own classes (W1334 part M4d): {class: [layout, …]}, layout {n: (size, format, (read, write,
    set-by-create))} — read from gen_model.py's INPUTS (src/omcid/me_desc: stock2's model, omcid751_me.json, with the later
    attributes omcid819_later.json `append`s; ME 336's OMCC 0xA4 / 0xB4 layout, its `a4`, a second one): the source the daemon's
    classes are generated from (omcid_model.c, every handler group's class), never a table of this module's. The FIRST layout is
    the one the MIB registers at the module's default OMCC version (omcid_class_resolve's class); a second is a variant by OMCC
    version. Every question "what does the module's class look like" reads it here — the generator's restatement rules and
    defaults (gen_oem_classes.load_model), the template lines and the rows' joins (omcid_layouts)"""
    if not _OMCID:
        md = os.path.join(HERE, "..", "omcid", "me_desc")
        with open(os.path.join(md, "omcid751_me.json"), encoding="utf-8") as f:
            base = json.load(f)["classes"]
        with open(os.path.join(md, "omcid819_later.json"), encoding="utf-8") as f:
            later = json.load(f)

        def lay(rows):   # (the model's `prop` holds R / W / S at its first three characters)
            return {a["n"]: (a["size"], a["fmt"], (a["prop"][0] == "R", a["prop"][1] == "W", a["prop"][2] == "S")) for a in rows}
        for k, v in base.items():
            rows = list(v["attrs"]) + list(later.get("append", {}).get(k, []))
            _OMCID[int(k)] = [lay(rows)]
            _OMCID_NAMES[(int(k), 1)] = {a["n"]: a.get("name") or "" for a in rows}
        for k, v in later.get("a4", {}).items():
            _OMCID.setdefault(int(k), []).append(lay(v["attrs"]))
            _OMCID_NAMES[(int(k), len(_OMCID[int(k)]))] = {a["n"]: a.get("name") or "" for a in v["attrs"]}
    return _OMCID


def omcid_layouts(c):
    """omcid's own layouts of class c — [{n: (size, format)}]: omcid_model()'s (the one reader); [] = omcid does not model c"""
    return [{n: (s, f) for n, (s, f, _) in lay.items()} for lay in omcid_model().get(c, [])]


def _entry_layouts(e, c):
    """the layouts [{n: (size, kind)}] the loader gives class c under a class entry e of the model's tables (gen_oem_classes'
    output): omcid's class — part M4f: the layout the entry NAMES (`layout`, absent = the first; the loader lays it there and the
    module registers it while the entry is in force) — with the OEM's attributes it lacks appended (a derived class) — or,
    `replaces` / a class omcid lacks, the entry's own attributes; an attribute number omcid's class has keeps omcid's format
    (omcid_model_attr), any other is stored by its size"""
    om = omcid_layouts(c)
    attrs = e.get("attrs") or []
    if om and not e.get("replaces"):
        out = []
        for lay in om[e.get("layout", 1) - 1:e.get("layout", 1)]:   # (lib_dist-mutant: entry_layout_named)
            got = {n: (s, _kind(f, s)) for n, (s, f) in lay.items()}
            for a in attrs:
                if a["n"] not in got:
                    got[a["n"]] = (a["size"], "tbl" if a.get("table") else _kind(None, a["size"]))
            out.append(got)
        return out
    # (`replaces` / a class omcid lacks: a class of its own — the loader stores each attribute by its size, omcid's format not
    # consulted: omcid_mibfile.c line_image with no model row. M2 found the earlier reading, omcid's format kept, disagreeing)
    return [_own_layout(attrs)]


def _own_layout(attrs):
    """a class of its own's layout {n: (size, kind)} — the loader's: a table attribute, else stored by its size"""
    return {a["n"]: (a["size"], "tbl" if a.get("table") else _kind(None, a["size"])) for a in attrs}


def _uploads(lay):
    """the attributes a layout {n: (size, kind)} uploads, as the compile reads the module's upload rule: no table, 1-16"""
    return {n for n, (_, k) in lay.items() if k != "tbl" and n <= 16}


def _rows_ctx(m, pr, tpl=None):
    """what the joins read of a model's class tables: its table document's generated entries and raw tables per class, its
    modes and defined options (none: omcid's own classes alone). tpl: the table document's template (table_templates: what
    every model naming it gives) — None: this model's own (template_of)"""
    import gen_oem_classes
    tpl = template_of(m, pr) if tpl is None else tpl
    ctx = {"entries": {}, "raw": {}, "modes": [], "defined": set(), "template": tpl[0], "alone": tpl[1],
           "model": gen_oem_classes.load_model(), "info": {}, "own": {}}
    omcc = stated_omcc(m)   # (W1334 part M28: the version the model's ONT presents — its table document's masks are read at it)
    # W1334 part M11 (W1420 ruling L2): the model's OWN class entries that lay their class out (`attrs`) — the layout the loader
    # registers for that class (omcid_library.c one_class; omcid_persona.c omcid_persona_class), a text's line and a row's
    # instance alike; _class_info reads one where the table document holds no record of the class
    for e in m.get("classes") or []:
        if isinstance(e, dict) and isinstance(e.get("class"), int) and isinstance(e.get("attrs"), list):
            ctx["own"].setdefault(e["class"], []).append(e)
    tab = m.get("tables")
    if tab:
        name = tab.get("document")
        try:
            doc = gen_oem_classes.load_tables(name, pr)
            _, gen, _ = gen_oem_classes.expand({"file": name}, pr, template=ctx["template"], alone=ctx["alone"], omcc=omcc)
            ctx["modes"] = gen_oem_classes.modes_of(doc, name)
            at = gen_oem_classes.version_at(doc, name, omcc)
        except gen_oem_classes.Bad as e:
            raise Refused("model %s: %s" % (m.get("id"), e))
        for e in gen:
            ctx["entries"].setdefault(e["class"], []).append(e)
        # (W1334 part M28: the records AS THE ONT SHOWS THEM at the model's version — an attribute its OMCC mask excludes is not
        # in a record's list, so no reader of the records (what a row may state, what the class uploads) counts it)
        for t in sorted(doc["tables"], key=lambda t: (t["index"], t["class"])):
            ctx["raw"].setdefault(t["class"], []).append(gen_oem_classes.at_version(t, at)[0])   # (lib_dist-mutant: raw_at_version)
        ctx["defined"] = set(doc["defined_options"])
    return ctx


def _class_info(c, ctx, where):
    """{layouts, uploaded, defaulted, not_read_by} of class c under the model — Refused when the class has no layout (omcid does not model
    it, the model's class tables hold no record of it and the model states no class entry of it with attributes). layouts:
    every layout the class may take under the model (each entry of its tables — per mode / release —, the class's record where
    a mode does not know it, else omcid's own); uploaded: the attributes the class's tables in force in some mode (else every
    record) upload — else omcid's own —, and (W1428 F1, part M21) of each entry's `not_read` the attributes omcid's class uploads in
    the layout the entry fits: what the class IN FORCE uploads; defaulted: the attributes one of those tables states a default
    of; not_read_by: per compiled entry (its mode, every attribute its `not_read` names — tables included —, of them the ones
    omcid's class uploads): its table document's lists are not whole, the COMPILED entry's fact (gen_oem_classes.entry), never the
    raw list and the document's word read a second time; a row reads it for its modes (not_read_in).
    W1334 part M11 (W1420 ruling L2): where the table document holds NO RECORD of the class (no entry, no table), the model's
    OWN class entries with `attrs` (_rows_ctx, ctx["own"]) are its layout — each as the loader lays an entry (_entry_layouts: a
    restatement on omcid's class, a class of its own or `replaces` by its attributes; a `known` false one its record's) —, its
    uploaded set the attributes they list (no table, 1-16) but `not_uploaded` and `unsupported` (W1334 part M31: held, never
    uploaded), its defaulted set their `defaults` and
    `zero_defaults`: one layout source for a line of the class, whoever wrote the line. Where both state the class the model's
    entry is refused at the compile (oem_expand: a hand entry beside its OEM's tables carries only the overlay keys)"""
    if c in ctx["info"]:
        return ctx["info"][c]
    hand = [] if ctx["entries"].get(c) or ctx["raw"].get(c) else ctx["own"].get(c, [])   # (lib_dist-mutant: hand_layout)
    if hand:
        lays, uploaded, defaulted = [], set(), set()
        for e in hand:
            for lay in ([_own_layout(e["attrs"])] if e.get("known") is False else _entry_layouts(e, c)):
                if lay not in lays:
                    lays.append(lay)
            nu = set(e.get("not_uploaded") or []) | set(e.get("unsupported") or [])   # (part M31: held, never uploaded)
            uploaded |= {a["n"] for a in e["attrs"] if not a.get("table") and a["n"] <= 16 and a["n"] not in nu}
            defaulted |= {d["n"] for d in e.get("defaults") or []}   # (lib_dist-mutant: hand_defaults)
            defaulted |= {n for n in range(1, 17) if (e.get("zero_defaults") or 0) & (0x8000 >> (n - 1))}
        ctx["info"][c] = info = {"layouts": lays, "uploaded": uploaded, "defaulted": defaulted, "not_read_by": []}
        return info
    import gen_oem_classes
    ents = ctx["entries"].get(c, [])
    # (W1334 part M15: a known-false entry of a class the module keeps carries the RESTATEMENT — the module's layout, as a known
    # entry's —, any other its record's own layout: the class for the MIB alone)
    kept = mib_rows().keeps(c)
    known = [e for e in ents if e.get("known") is not False or (kept and "attrs" in e)]   # (lib_dist-mutant: kept_carrier)
    alone = [e for e in ents if e.get("known") is False and "attrs" in e and not kept]
    raw = ctx["raw"].get(c, [])
    lays = []
    for e in known:
        lays += _entry_layouts(e, c)
    for e in alone:   # (W1334 §5.3, part M2: a mode no table of which holds a class the model gives — its record, the MIB alone)
        lays.append(_own_layout(e["attrs"]))
    if raw:
        try:
            vs = gen_oem_classes.variants(raw, ctx["modes"])
        except gen_oem_classes.Bad as e:
            raise Refused("%s: %s" % (where, e))
        cand = [t for t, _, _ in vs if t is not None]
        if not cand or any(t is None for t, _, _ in vs):
            cand = raw                       # (a mode the class tables do not know the class in: its record)
    else:
        cand = []
    if (not known and not alone) or any(e.get("known") is False and "attrs" not in e for e in ents):
        tpl = ctx["template"] is True or c in ctx["template"]
        rec = [gen_oem_classes.entry(t, None, None, ctx["model"], tpl, [], ctx["defined"]) for t in raw]
        rec = [r for r in rec if r]
        for r in rec:
            lays += _entry_layouts(r, c)
        if not rec:
            lays += [{n: (s, _kind(f, s)) for n, (s, f) in lay.items()} for lay in omcid_layouts(c)]
    uniq = []
    for lay in lays:
        if lay not in uniq:
            uniq.append(lay)
    if not uniq:
        raise Refused("%s: class %d has no layout — omcid does not model it and the model's class tables hold no record of "
                      "it" % (where, c))
    uploaded, defaulted = set(), set()
    cand = [t for t in cand if t["attrs"] is not None]   # (W1334 part M15 (b): a record whose attributes were not read states none)
    for t in cand:
        defaulted |= {int(k) for k in (t.get("defaults") or {})}
        uploaded |= {a["n"] for a in t["attrs"] if a["option"] in ctx["defined"] and a["n"] <= 16 and a["type"] != "table"
                     and a.get("upload") is not False}
    if not cand:
        uploaded = _uploads(uniq[0])
    # W1428 F1 (part M21): A NOT-READ ATTRIBUTE IS THE MODULE'S OWN, AND THE CLASS IN FORCE UPLOADS IT — under a table document
    # whose lists are not whole a restatement's `not_read` are omcid's attributes its front end did not read: the module's own
    # stands there and its class uploads it by its own rule. Read as uploaded, they reach values_left: a row cannot state them
    # (presented), so under values_not_decoded the class goes to its ids alone — the module's bytes for the whole instance, never
    # zeros nobody read beside the decode's values
    # (M21's second reader, V1: kept PER ENTRY, in the document's order, with the entry's mode and release word — a row reads the
    # entries in force in the modes it is in force in, not_read_in(); `uploaded` stays class-wide, as its listed half: the class's
    # tables in force in SOME mode)
    by = []
    for e in ents:
        nr, up = set(), set()
        if any(e is k for k in known):
            nr = set(e.get("not_read") or [])
            for lay in _entry_layouts(e, c):
                up |= nr & _uploads(lay)
        by.append((e.get("mode"), bool(e.get("when")), nr, up))
        uploaded |= up   # (lib_dist-mutant: not_read_uploaded)
    ctx["info"][c] = info = {"layouts": uniq, "uploaded": uploaded, "defaulted": defaulted, "not_read_by": by}
    return info


def not_read_in(info, modes):
    """W1428 F1 (part M21; its second reader's V1): the not-read attributes of the class's compiled entries IN FORCE in `modes` (a
    row's modes; None: a model with no modes) -> [(not_read, of them the uploaded), …] one per entry in force. In force in mode m,
    as the loader takes it (registered_layout, lm_layout): the FIRST entry in the document's order whose mode is absent or m — and,
    before it, every release variant (`when`) of m, any of which a session's OLT may pick. ONE reading for the row's two refusals:
    presented (a row names n: refused as not read only where NO entry it is in force under read n) and the whole-object claim (a
    row leaves n: refused where SOME entry it is in force under did not read n and the class uploads it there)"""
    out = []
    for m in modes or [None]:
        for em, when, nr, up in info["not_read_by"]:
            if em is not None and em != m:
                continue
            out.append((nr, up))
            if not when:
                break
    return out


def plugin_type_ok(where, c, ids, common, byid, ctx, m):
    """W1334 part M12 (W1420 ruling L1c): a row's instance of a cardholder (5: attributes 1, 2) or a circuit pack (6: attribute
    1) whose plug-in unit type is outside the module's list (mib_rows.PLUGIN_TYPES; a cardholder's 0 too) — the row's value
    (values_by_id, else values), else, at an attribute the row states no value at (one it does not name, or a per-unit one:
    W1334 part M10, W1420 L1d), a default a record of the class in the model's table document states (the class's initial
    image the loader lays, omcid_persona.c omcid_persona_row_image) — is REFUSED
    unless the model's policy states cp_type_any: the module's class refuses that type at the build (omcid_me_equip.c, the
    validator's enumeration; omcid_validate.c lifts it under the word), and a model is never half built. A zero no statement
    gives (nothing stated, no default) is not a type stated: the decode did not read it (W1420 L1b). A class DECODED IN ITS IDS
    ALONE (ids_alone, part M9) is not checked at all: no line and no image of it is laid — the module's own instance gives the
    bytes, its type the module's (the caller skips it)"""
    mr = mib_rows()
    if "cp_type_any" in ((m.get("policy") or {}).get("behaviours") or []):
        return
    for (pc, a), empty in sorted(mr.PLUGIN_ATTRS.items()):
        if pc != c:
            continue
        ok = set(mr.PLUGIN_TYPES) | ({0} if empty else set())
        defaults = sorted({bytes.fromhex(t["defaults"][str(a)]) for t in ctx["raw"].get(c, [])
                           if str(a) in (t.get("defaults") or {})})
        for i in (ids if isinstance(ids, list) else [None]):
            v = (byid.get(i) or {}).get(a, common.get(a))
            said = [("its value", v)] if v is not None else [("its class's default", d) for d in defaults]
            for how, b in said:
                t = int.from_bytes(b, "big")
                if t not in ok:   # (lib_dist-mutant: plugin_type)
                    raise Refused("%s%s: attribute %d — %s — is the plug-in unit type %d, outside the module's list (%s): the "
                                  "module's class refuses it at the build; where the OEM's own instances hold that type the "
                                  "model's policy states cp_type_any" % (
                                      where, "" if i is None else " instance %d" % i, a, how, t,
                                      ", ".join(map(str, sorted(ok)))))


def text_plugin_ok(where, text, m):
    """W1334 part M15 (c) (W1422 P4 (c), M12 (b)'s principle): plugin_type_ok's rule on a model's MIB TEXT — a line of a cardholder
    (5: attributes 1, 2) or a circuit pack (6: attribute 1), in any section, whose plug-in unit type (the line's value token in
    the template loader's order: the third, the fourth) is outside the module's list (mib_rows.PLUGIN_TYPES; a cardholder's 0
    too) is REFUSED unless the model's policy states cp_type_any: the module's class refuses that type at the build"""
    mr = mib_rows()
    if "cp_type_any" in ((m.get("policy") or {}).get("behaviours") or []):
        return
    for no, ln in enumerate(text.splitlines(), 1):
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            c, i = int(t[0], 0), int(t[1], 0)
        except (ValueError, IndexError):
            continue
        for (pc, a), empty in sorted(mr.PLUGIN_ATTRS.items()):
            if pc != c or len(t) <= 1 + a:
                continue
            try:
                v = int(t[1 + a], 0)
            except ValueError:
                continue
            ok = set(mr.PLUGIN_TYPES) | ({0} if empty else set())
            if v not in ok:   # (lib_dist-mutant: text_plugin)
                raise Refused("%s line %d (class %d instance 0x%04x): attribute %d is the plug-in unit type %d, outside the "
                              "module's list (%s): the module's class refuses it at the build; where the OEM's own instances "
                              "hold that type the model's policy states cp_type_any" % (
                                  where, no, c, i, a, v, ", ".join(map(str, sorted(ok)))))


def _attr_of(info, n, where):
    """(size, kind) of attribute n — the same in every layout the class may take, else Refused (a generated line holds ONE
    image)"""
    got = {lay.get(n) for lay in info["layouts"]}
    if None in got:
        raise Refused("%s: the class has no attribute %d%s" % (where, n, "" if got == {None} else " in every layout it takes"))
    if len(got) != 1:
        raise Refused("%s: attribute %d differs by mode or release (%s) — a generated line holds one image" % (
            where, n, ", ".join("%d bytes %s" % x for x in sorted(got))))
    return got.pop()


def olt_writes(c, n, ctx):
    """W1334 part M6 (i): attribute n of class c is one the OLT CAN WRITE under the model — its words (the source of the fact),
    "" when it cannot. The model's class record(s) in its table document (any record defining n: `write`), else omcid's own class
    (omcid_model(), THE ONE READER of the module's classes the generator reads too: its access word's W)"""
    recs = [a for t in ctx["raw"].get(c, []) for a in t["attrs"] or [] if a["n"] == n]   # (null: not read — part M15 (b))
    if recs:
        return "the class's record in its table document says write" if any(a.get("write") for a in recs) else ""
    lays = omcid_model().get(c) or []
    return "omcid's class has it writable" if lays and n in lays[0] and lays[0][n][2][1] else ""


def _str_token(b):
    """a text attribute's bytes as ONE token of the template loader (its trailing zeros dropped: the loader zero-fills; \\0 a
    NUL, \\s a blank, \\xHH any byte that is not a plain printable — never a quote, a backslash or a '#')"""
    b = b.rstrip(b"\0") or b"\0"
    out = []
    for x in b:
        if x == 0:
            out.append("\\0")
        elif x == 0x20:
            out.append("\\s")
        elif 0x21 <= x <= 0x7e and chr(x) not in "#\\\"'":
            out.append(chr(x))
        else:
            out.append("\\x%02x" % x)
    return "".join(out), len(b)


def image(c, i, info, vals):
    """(the image {n: bytes}, its last attribute that is not zero) of instance i of class c: the row's values, and at every cell
    coordinate the FILLER (ident_cells.cell_field: TM_RUN in ONU-G's 4th field). The class's DEFAULTS are not in it: they are
    the class's initial image, laid on the unit by that one mechanism at the attributes a row does not name (W1334 §5.3 THE
    BINDING; part M4) — never compiled into a line"""
    img = dict(vals)
    for n in sorted({k for lay in info["layouts"] for k in lay}):
        size = info["layouts"][0].get(n, (None,))[0]
        cf = ident_cells.cell_field(c, i, n, size) if size else None
        if cf is not None:
            img[n] = cf
    return img, max([n for n, b in img.items() if any(b)] or [0])


def _line(c, i, info, vals, hidden, where):
    """ONE generated line of instance i of class c — its image (image()) written up to its last attribute that is not zero, in
    the template loader's own form. Refused where the loader's grammar cannot hold it (a table attribute or a number of another
    size at or before the last, an attribute the class lacks, the class's layout differing by mode or release there, a token or
    a line longer than the loader reads)"""
    img, last = image(c, i, info, vals)
    toks = []
    for n in range(1, last + 1):
        size, kind = _attr_of(info, n, "%s instance %d" % (where, i))
        b = img.get(n, b"\0" * size)
        if kind in ("tbl", "bad"):
            raise Refused("%s instance %d: attribute %d is %s — a template line cannot hold it, nor any attribute after it (a "
                          "value or default at %d)" % (where, i, n, "a table attribute" if kind == "tbl" else
                                                       "a number of %d bytes" % size, last))
        if kind == "num":
            toks.append("0x" + b.hex())
        else:
            t, dl = _str_token(b)
            if dl > TOKEN_MAX:
                raise Refused("%s instance %d: attribute %d holds %d bytes — the template loader's token holds %d" % (
                    where, i, n, dl, TOKEN_MAX))
            toks.append(t)
    line = " ".join((["?"] if hidden else []) + [str(c), str(i)] + toks)
    if len(line) > LINE_MAX:
        raise Refused("%s instance %d: the line is %d bytes — the template loader reads %d" % (where, i, len(line), LINE_MAX))
    return line


def _text_classes(text):
    """the classes a MIB text's lines create (the template loader's first token; '?' / '*' its own token)"""
    out = set()
    for ln in text.splitlines():
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            out.add(int(t[0], 0))
        except (ValueError, IndexError):
            pass
    return out


def _text_insts(text):
    """the (class, instance) pairs a MIB text's lines create, in any section (the template loader's first two tokens)"""
    out = set()
    for ln in text.splitlines():
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            out.add((int(t[0], 0), int(t[1], 0)))
        except (ValueError, IndexError):
            pass
    return out


def mandatory_missing(mib, names, text_insts=None):
    """W1334 §5.3 THE MECHANISM "THE INSTANCES THE MODULE'S OWN CODE NEEDS" (parts M2, M1c (2)): the instances of
    mib_rows.mandatory() — the engine's (MANDATORY) and the cells' (computed from ident_cells.CORE) — the MIB built from a model
    with rows would lack, every row in force -> [(class, instance, what, why, [mode…] or None = every mode)]. One is GIVEN by a
    line of the model's own text (text_insts: the text is the shape — no module template beside it, any section), by list rows of
    the class naming the id in every mode of `names`, or — a model with no text — by the module's template where the model leaves
    the class open (no row or not_created of it, and the class not_decoded or some class not_decoded beside it: omcid_persona.c
    inst_decodes). A class DECODED IN ITS IDS ALONE (ids_alone, W1420 L1f) is read as given like any other: its list rows name
    the id, and the module's template of the shape gives that instance with its bytes (every shipped module template the
    configuration chooses holds the five: W1334 part M9)"""
    mr = mib_rows()
    rows = mib.get("classes", [])
    nd = mib.get("not_decoded") or []
    stated = {r["class"] for r in rows} | {e["class"] for e in mib.get("not_created", [])}
    out = []
    for c, i, what, why in mr.mandatory():
        if text_insts is not None:
            # W1334 §5.8 part M6 (ii): beside a text the mandatory instances are THE TEXT'S — rows can be set aside
            # (-device.instances) or held, a text cannot: a row giving one is refused too (M3a.6 F3: synth_file_rows' ONU data 2 #0
            # was a row, and with its rows set aside its upload broke)
            if (c, i) in text_insts:
                continue
            if any(r["class"] == c and (r.get("ids") == "parent" or i in (r.get("ids") or [])) for r in rows):
                out.append((c, i, what, "a row of the model gives it beside its MIB text — the instances the module's own "
                            "code needs are the text's, since rows can be set aside or held and a text cannot (%s)" % why, None))
            else:
                out.append((c, i, what, why, None))
            continue
        if c not in stated and nd:
            continue
        every, modes = False, set()
        for r in rows:
            if r["class"] == c and isinstance(r.get("ids"), list) and i in r["ids"]:
                if r.get("modes"):
                    modes |= set(r["modes"])
                else:
                    every = True
        if every or (modes and set(names) <= modes):
            continue
        out.append((c, i, what, why, sorted(set(names) - modes) if modes else None))
    return out


def values_left(c, i, r, info):
    """W1334 §5.3 THE SHAPE `values` (W1420): THE ONE PREDICATE — the attributes the class tables upload (info: _class_info —
    what the class IN FORCE uploads: under a document whose lists are not whole, a not-read attribute omcid's class uploads too,
    W1428 F1) that row r leaves, at its id i (None: a `parent` row), neither stated (values, that id's values_by_id), defaulted nor
    per unit; a cell coordinate out (the cell is the one carrier). Under values_not_decoded a `model` row with one is refused (a
    confirmed row is confirmed in its bytes) and a class with one is DECODED IN ITS IDS ALONE (ids_alone)"""
    said = ({int(a) for a in r.get("values") or {}} | {int(a) for a in ((r.get("values_by_id") or {}).get(str(i)) or {})} |
            {int(a) for a in r.get("per_unit") or {}} | info["defaulted"])
    return sorted(n for n in info["uploaded"] - said if not ident_cells.coord_of(c, -1 if i is None else i, n))


def ids_alone(mib, ctx, what):
    """W1334 §5.3 THE SHAPE `values` (W1420, L1b; part M9): the classes of a model stating values_not_decoded DECODED IN THEIR
    IDS ALONE — an engine-owned class never (it is the engine's already) —: one of whose rows leaves, for one of its ids, an
    attribute values_left() names. The word is the SET's, as `evidence` is: one such id puts the class to the module. Such a
    class compiles no line: at an id the module holds the model gives the id, the module its bytes. W1440 S3 (design §1.4, §2.6):
    AN INSTANCE AT EVERY STATED ID — at an id the module does NOT hold the instance is SHOWN-ONLY (omcid_present.c: never an engine
    MIB instance, nothing driven), its bytes the row's values (compiled as the row's id_values), else the class entry's defaults,
    else zero — never the module's own bytes (the coordinator's ruling, W1440 S3J) — those zero bytes counted "value unknown":
    at the compile (shown_value_unknown: the compiled `value_unknown`) and per instance where it is built (the daemon). A row
    the class tables cannot lay out is left to its own refusal, said in its turn (rows_compile). A model without the word has none
    (its decode read the whole object)"""
    if "values_not_decoded" not in mib:
        return set()
    eo, out = set(mib_rows().ENGINE_OWNED), set()
    for k, r in enumerate(mib.get("classes", [])):
        c = r["class"]
        if c in eo or c in out:
            continue
        try:
            info = _class_info(c, ctx, "%s row %d (class %d)" % (what, k, c))
        except Refused:
            continue
        # W1443 SV (E; the coordinator's ruling 2026-12-02): THE DECODE DECIDES, NEVER THE VALUES — for a class the module gives,
        # a row's values are SHOWN values (omcid_present.c THE SHOWN VALUES: over the module's instance where it holds the id, a
        # SHOWN-only instance where it does not); they never make it a model-made engine instance. So a row is judged here
        # without its values: it replaces W1420 L1b's "a row stating every uploaded attribute is decoded whole" (W1441 HB: the
        # UNI-G 264 line failed the module's validation, the 350 line broke the stock ONT's held-instance answers)
        bare = {k2: v2 for k2, v2 in r.items() if k2 not in ("values", "values_by_id", "get_values", "get_values_by_id")}
        if any(values_left(c, i, bare, info) for i in (r["ids"] if isinstance(r["ids"], list) else [None])):
            out.add(c)   # (lib_dist-mutant: ids_alone_none)
    return out


# W1440 S3J: THE MODULE'S TEMPLATES by the port type the model states (omcid_config.c Phase 1: gpon.onu.uni_type; their files are
# stock2's, byte-equal to src/omcid/test/fixtures/mibs/ — decode_compile_check.py FIXTURE_MIBS), and the classes whose slot-1 port
# ids the slot moves (omcid_mibfile.c xf_slot_port: the ONE list, copied — shown_value_unknown's selftest case compares a count
# with the daemon's)
MODULE_TEMPLATES = {11: "data_1g_8q_us1280_ds512.ini", 329: "data_1v_8q.ini"}
SLOT_PORT_CLASSES = (11, 264, 329, 65297, 65301, 65305, 65306)
PON_TYPES = range(243, 250)   # G.988 Table 9.1.5-1: the G-PON plug-in types (omcid_present.c omcid_present_pon_type)


def _module_held(rows, sp, ids_alone_cls):
    """the (class, id) the module's template of port type sp lays under the model's rows: its lines, the UNI's card pair and the
    slot-1 ports moved to the slot of the row of sp whose id's port is 01 (omcid_persona.c omcid_persona_row_slot), the ANI-side
    pair of a PON type moved to the id a row of a class in its ids alone states for a PON type (omcid_present_ani_id)"""
    path = os.path.join(HERE, "..", "omcid", "test", "fixtures", "mibs", MODULE_TEMPLATES[sp])
    slot = next((i >> 8 for r in rows if r["class"] == sp and isinstance(r.get("ids"), list) for i in r["ids"]
                 if i & 0xff == 1), None)
    ani = None
    for r in rows:
        if r["class"] in (5, 6) and r["class"] in ids_alone_cls and isinstance(r.get("ids"), list) and ani is None:
            for i in r["ids"]:
                v = dict(r.get("values") or {})
                v.update((r.get("values_by_id") or {}).get(str(i)) or {})
                if v.get("1") and int(v["1"], 16) in PON_TYPES:
                    ani = i
                    break
    out = set()
    with open(path, encoding="utf-8") as f:
        for ln in f:
            t = ln.split("#", 1)[0].split()
            if not t or t[0].startswith("["):
                continue
            if t[0] in ("?", "*"):
                t = t[1:]
            elif t[0][:1] in ("?", "*"):
                t = [t[0][1:]] + t[1:]
            try:
                c, i = int(t[0], 0), int(t[1], 0)
            except (ValueError, IndexError):
                continue
            if slot is not None and c in (5, 6) and i & 0xff == 1:
                i = 0x100 | slot
            elif slot is not None and c in SLOT_PORT_CLASSES and i >> 8 == 1:
                i = slot << 8 | (i & 0xff)
            if ani is not None and c in (5, 6) and len(t) > 2 and int(t[2], 0) in PON_TYPES:
                i = ani
            out.add((c, i))
    return out


def shown_value_unknown(m, rows, alone, names, ctx, what, text_insts=None):
    """W1440 S3J (the coordinator's ruling: no module byte stands in): THE VALUE-UNKNOWN COUNT of the model's SHOWN instances — the
    stated ids, of a class in its ids alone or of the UNI 11 / VEIP 329 / LCT 83, that the module's template of the model's own
    port type does not hold (_module_held) — each the bytes of the attributes the class uploads under the model that its row
    neither states (values, that id's values_by_id) nor defaults: the zeros the daemon lays and counts (omcid_present.c
    image_build; persona.json presented[].value_unknown). The most of any mode (a row holding in a mode counts in it); beside the
    model's own MIB text (text_insts) the held instances are the text's. 0 = none"""
    sp = ((m.get("service_point") or {}).get("class")) or 11
    held = text_insts if text_insts is not None else _module_held(rows, sp, alone)
    mr = mib_rows()
    best = 0
    for mode in (names or [None]):
        n = 0
        for k, r in enumerate(rows):
            c = r["class"]
            if not isinstance(r.get("ids"), list) or (mode and r.get("modes") and mode not in r["modes"]):
                continue
            if not ((c in alone and c not in mr.MODULE_MADE) or c in (11, 83, 329)):
                continue
            try:   # (the layout the daemon lays the image on: the class registered under the model — omcid's for a class
                   # in its ids alone, never the decode's: omcid_present.c layout_of)
                info = _class_info(c, ctx, "%s row %d (class %d)" % (what, k, c))
            except Refused:
                continue
            lay = info["layouts"][0]
            for i in r["ids"]:
                if (c, i) in held:
                    continue
                vals = dict(r.get("values") or {})
                vals.update((r.get("values_by_id") or {}).get(str(i)) or {})
                # (a value is laid only at its attribute's width in that layout — the decode's width may differ)
                said = {int(a) for a, h in vals.items() if int(a) in lay and len(h) // 2 == lay[int(a)][0]} | info["defaulted"]
                n += sum(lay[a][0] for a in info["uploaded"] - said if a in lay)
        best = max(best, n)
    return best


def rows_compile(mid, m, names, pr=HERE, tpl=None):
    """a model WITH ROWS (has_rows) — its shape held (mib_form: mib_rows.check, run by _model_ok) — joined and compiled -> its
    document (THE COMPILED ROWS, this module's docstring). names: the model's modes (_model_modes); tpl: its table document's
    template (table_templates; None: the model's own). Refused on the first rule it breaks"""
    what = "model %s" % mid
    mr = mib_rows()
    mib = m["mib"]
    rows = mib.get("classes", [])
    ti = None
    if "file" in mib:
        with open(os.path.join(pr, "persona", mib["file"]), encoding="utf-8") as f:
            txt = f.read()
            tc, ti = _text_classes(txt), _text_insts(txt)
        # W1441 part TX, W1443 part ND3 (the coordinator's ruling): BESIDE A TEXT, THE ROWS ARE WHAT THE OLT IS SHOWN, THE TEXT
        # IS WHAT THE MODULE RUNS — a row of the T-CONT / queue / scheduler (ENGINE_VALUED: no line, its values per id; the text's
        # instances are the engine's plan, the rows the OLT's view of it — omcid_present.c THE BINDING RULE) or of the
        # engine-owned UNI / VEIP (SHOWN_OVER_OWNED: its values SHOWN over the text's own instance in the upload and in a Get —
        # omcid_present.c THE SHOWN VALUES; the text's line still makes the instance and programs the port) stands beside the
        # text's own lines of its class. Their not_created / not_decoded, and every other class stated by both, stay refused
        # (omcid_library.c text_rows_one holds the same rule at the load)
        both = sorted(tc & ({r["class"] for r in rows if r["class"] not in mr.ENGINE_VALUED + mr.SHOWN_OVER_OWNED} |
                            {e["class"] for e in mib.get("not_created", [])} | set(mib.get("not_decoded", []))))
        if both:
            raise Refused("%s: class(es) %s stated by its MIB text AND by its rows — the set is their union, one statement a "
                          "class" % (what, ", ".join(str(c) for c in both)))
    ctx = _rows_ctx(m, pr, tpl)
    allm, eo, vnd = list(names), set(mr.ENGINE_OWNED), "values_not_decoded" in mib
    alone = ids_alone(mib, ctx, what)
    if alone and ti is not None:   # (lib_dist-mutant: text_alone)
        # W1334 part M10 (b), W1421 D3: under the model's own text the module's template is not loaded, so a class the model gives
        # in its ids alone would have no giver — a silent absence
        raise Refused("%s: class(es) %s decoded in their ids alone beside its MIB text — under its own text the module's template "
                      "is not loaded, so nothing would give their bytes: state them whole, or leave the text" % (
                          what, ", ".join(str(c) for c in sorted(alone))))
    # (W1421 D1, part M10 (b): a class in its ids alone has no entry in the table document — the module gives its bytes —, so its
    # rows' values, the decode's reading compiled to nothing, are checked on the layout its class tables give it as a class the
    # model gives: the decode's own, as before D1 — never on omcid's class, which holds the module's bytes)
    actx = ctx
    if alone:
        given = alone - set(mr.MODULE_MADE)
        actx = _rows_ctx(m, pr, (True if ctx["template"] is True else ctx["template"] | given, ctx["alone"] | given))
    lines, out_rows = [], []
    for k, r in enumerate(rows):
        c = r["class"]
        where = "%s row %d (class %d)" % (what, k, c)
        info = _class_info(c, actx if c in alone else ctx, where)   # (lib_dist-mutant: alone_layout)
        for p in r.get("parents") or []:
            _class_info(p["class"], actx if p["class"] in alone else ctx, "%s: its parent class %d" % (where, p["class"]))
        ev = r.get("evidence", mib["evidence"])
        nrs = not_read_in(info, (r.get("modes") or allm) or None)   # (the entries in force in the row's modes: V1)

        def presented(n, label):
            # W1408 (§5.3 THE SHAPE, values): a row names only an attribute the class PRESENTS under the model — one a record
            # of the class in its table document defines (listed, its option one the document defines); omcid's own where the
            # tables hold no record of the class (the layout joins below)
            if nrs and all(n in nr for nr, _ in nrs):   # (W1428 F1, part M21: its true reason — lib_dist-mutant: presented_modes)
                raise Refused("%s %s: attribute %d is one the class's table document did not read (its attribute lists are not "
                              "whole) — the module's own attribute stands there and the OLT reads the module's bytes, so a row "
                              "states no value of it" % (where, label, n))
            raw = [t for t in ctx["raw"].get(c, []) if t["attrs"] is not None]   # (null: not read, part M15 (b) — no statement)
            if raw and not any(a["n"] == n and a["option"] in ctx["defined"] for t in raw for a in t["attrs"]):
                raise Refused("%s %s: attribute %d is one no record of the class in its table document defines — the class "
                              "does not present it, so no OLT reads it (the decode's evidence, never a row's)" % (where, label, n))

        def vals(d, label):
            out = {}
            for a, h in (d or {}).items():
                presented(int(a), label)
                size, kind = _attr_of(info, int(a), "%s %s" % (where, label))
                if kind == "tbl":
                    raise Refused("%s %s: attribute %s is a table attribute — no upload, stored instance or line holds a "
                                  "table's rows as bytes (the decode's evidence)" % (where, label, a))
                if len(h) // 2 != size:
                    raise Refused("%s %s: attribute %s holds %d bytes and the class's attribute is %d — a value is the "
                                  "attribute's bytes%s" % (where, label, a, len(h) // 2, size, (
                                      "; the module keeps this class (its own code makes or drives it), so the row is laid on "
                                      "the module's layout: state the value at the module's width, or leave it unsaid")
                                      if mr.keeps(c) and c not in alone else ""))
                out[int(a)] = bytes.fromhex(h)
            return out
        common = vals(r.get("values"), "values")
        # W1334 §5.8 part M6 (i), §5.3 THE BINDING "A companion": a companion THE MODULE'S OWN CODE makes takes the model's bytes
        # laid over its stored image and again after each rewrite, never handed to a handler — so a row states a value there only
        # at an attribute the OLT CANNOT write: the OLT's next Set would hand a written one to the class's update (79's every
        # attribute reaches the driver). The fact is the model's class record (`write`), omcid's class where the model has none
        if r["ids"] == "parent" and c in mr.MODULE_MADE:
            for a in sorted(common):
                said = olt_writes(c, a, ctx)
                if said:   # (lib_dist-mutant: companion_writable)
                    raise Refused("%s values: attribute %d is one the OLT can write (%s) — the module makes this companion, so "
                                  "the model's byte would reach the class's update at the OLT's next Set; a row states a value "
                                  "of the module's companion only where the OLT cannot write" % (where, a, said))
        for a in r.get("per_unit") or {}:   # (words: no bytes are written — the class presents it in some layout)
            presented(int(a), "per_unit")
            if not any(int(a) in lay for lay in info["layouts"]):
                raise Refused("%s per_unit: the class has no attribute %s" % (where, a))
        byid = {int(i): vals(v, "values_by_id %s" % i) for i, v in (r.get("values_by_id") or {}).items()}
        # W1443 SV: SHOWN VALUES on an instance the module holds — what the OEM answers a GET where it is not what it uploads
        # (get_values / get_values_by_id; one stated, the other follows: omcid_present.c), and on the UNI 11 / VEIP 329
        # (mib_rows.SHOWN_OVER_OWNED) every stated value: compiled per id beside the row (id_common / id_values, id_get_common /
        # id_get_values), never on a line — the module's instance keeps and runs its own bytes
        # (W1444 S4: the ANI-G 263 only beside a MIB text — there the text's own line is the engine's instance, with its
        # thresholds; a row model's 263 row IS its line, and that line bare would build the ANI-G with SF / SD 0, which the
        # module's validation refuses: DATA, the GN630V / SK-G7220 / MitraStar builds, creation error -7)
        over = c in mr.SHOWN_OVER_OWNED and (c != 263 or ti is not None)
        gcommon = vals(r.get("get_values"), "get_values")
        gbyid = {int(i): vals(v, "get_values_by_id %s" % i) for i, v in (r.get("get_values_by_id") or {}).items()}
        gown = list(r.get("get_own") or [])
        for a in gown:
            presented(a, "get_own")
        # the ANI-G of a model without a text: its line is the module's own, but an attribute the module reads live (the received
        # level, the response time) and the stock ONT answers from its stored row is a shown value over it — of the attributes the
        # OLT cannot write alone, so that the line stays the one statement of the others
        line_get = c == 263 and not over and isinstance(r["ids"], list)
        if line_get:
            for a in sorted({a for v in [gcommon] + list(gbyid.values()) for a in v}):
                said = olt_writes(c, a, ctx)
                if said:
                    raise Refused("%s get_values: attribute %d is one the OLT can write (%s) — the ANI-G's line states it" % (
                        where, a, said))
        if (gcommon or gbyid or gown) and not (over or line_get or (c in alone and isinstance(r["ids"], list))):
            raise Refused("%s: get_values on a row of a class whose instance the module does not hold — a Get value is a shown "
                          "value over the module's own instance (a class decoded in its ids alone, the UNI 11, the VEIP 329)" %
                          where)
        # (W1443 SV: the module's plug-in type list (W1334 M12) holds on a LINE's type alone — a stated type of a class in its ids
        # alone is a SHOWN value, the engine keeps its own card type)
        if c not in alone:   # (a class in its ids alone lays no image: the module's own bytes — lib_dist-mutant: plugin_alone)
            plugin_type_ok(where, c, r["ids"], common, byid, ctx, m)
        # W1408 ruling 1 (§5.3 THE BINDING, "ON A ROW'S INSTANCE TOO"): WHAT THE ROW NAMES, compiled — a stated zero and an
        # attribute it does not name are one token in a line, and a stated zero must stand against the class's default
        named = sorted({int(a) for a in r.get("values") or {}} | {int(a) for a in r.get("per_unit") or {}})
        # W1420 L1d (part M10): of what it names, the attributes that are PER UNIT — the row states no value there, so its
        # instance starts from the class's default at them (moment (b)); `named` keeps them (a companion the module's own code
        # makes keeps them as it made them: moment (c))
        unit = sorted(int(a) for a in r.get("per_unit") or {})
        named_by_id = {str(i): sorted(v) for i, v in sorted(byid.items()) if v}
        ids = r["ids"]
        if vnd and ev == "model" and c not in eo:
            for i in (ids if isinstance(ids, list) else [None]):
                left = values_left(c, i, r, info)
                if left:
                    raise Refused("%s%s: evidence model under values_not_decoded, and attribute(s) %s the class tables upload "
                                  "are neither stated, defaulted nor per unit — a confirmed row is confirmed in its bytes" % (
                                      where, "" if i is None else " instance %d" % i, ", ".join(map(str, left))))
        # W1428 F1 (part M21), the rule's other half: a model WITHOUT values_not_decoded says its decode read the whole object —
        # which cannot stand beside a list that is not whole where its row gives the class an instance leaving a not-read attribute
        # the class uploads (no row can state one)
        if not vnd and c not in eo:   # (lib_dist-mutant: not_read_whole_claim)
            for i in (ids if isinstance(ids, list) else [None]):
                left = [n for n in values_left(c, i, r, info) if any(n in up for _, up in nrs)]   # (lib_dist-mutant: claim_modes)
                if left:
                    raise Refused("%s%s: attribute(s) %s were not read by the class's table document (its attribute lists are "
                                  "not whole) and the module's class uploads them, but the model does not state "
                                  "values_not_decoded, so it says its decode read the whole object — state values_not_decoded: "
                                  "the class is then given by its ids alone, with the module's bytes" % (
                                      where, "" if i is None else " instance %d" % i, ", ".join(map(str, left))))
        e = {"class": c, "evidence": ev}
        mine = r.get("modes") or allm
        if c in alone:
            # W1334 §5.3 THE SHAPE `values` (W1420, part M9): a class DECODED IN ITS IDS ALONE — its rows' ids (a parent row's
            # parents) in `instances` as an engine-owned class's are; no line, no value, nothing it names: the module's template
            # gives the instances whose id the rows give, with the module's bytes (the class listed in instances.ids_alone)
            if ids == "parent":
                e["parents"] = [{k2: p[k2] for k2 in ("class", "except_ids") if k2 in p} for p in r["parents"]]
                e.update({k2: r[k2] for k2 in ("modes", "not_uploaded", "not_uploaded_in") if k2 in r})
            else:
                e["ids"] = list(ids)
                # W1435 §3.2 (part M32 (3)): a row's upload statement follows its id — the class has no line to carry a `?`, so
                # the row carries it (the loader lays the template's line at that id hidden in its modes). True alone: a list of
                # ids (the source grammar allows it) is not carried — refused by name, none is shipped
                if isinstance(r.get("not_uploaded"), list):   # (lib_dist-mutant: alone_nu_list)
                    raise Refused("%s: not_uploaded names ids on a row of a class decoded in its ids alone — the compiled form "
                                  "carries `true` (every id of the row) alone: split the row by its upload" % where)
                e.update({k2: r[k2] for k2 in ("modes", "not_uploaded", "not_uploaded_in") if k2 in r})
                # W1440 S3: the row's values at each id that states one — a shown-only instance's bytes where the module does not
                # hold the id (omcid_present.c); at an id it holds the module's bytes stand, as before (W1441 CR: the values equal
                # at every id once, id_common — mib_rows.id_values_compiled)
                e.update(mr.id_values_compiled(ids, common, byid))
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))   # (W1443 SV)
                if gown:
                    e["get_own"] = gown
            out_rows.append(e)
            continue
        if c in mr.ENGINE_VALUED and ids != "parent":
            # W1440 S4c: ONE FORM — a T-CONT / priority queue / traffic scheduler row (mib_rows.ENGINE_VALUED) compiles its values
            # per id into `id_values` {ID: {ATTR: hex}}: the bound entity's shown image, read by omcid_present.c THE BINDING
            # RULE (the loader takes id_values on these classes). No line: the engine's own entities are the template's, and a
            # stated attribute is the one id_values names (no `named`)
            # (its upload statement as an ids-alone row carries one: `true` on the row — a row naming some ids is compiled as two
            # rows, the ids it hides apart; the binding keeps such an entity bound and out of the upload)
            nu = r.get("not_uploaded")
            hid = list(ids) if nu is True else [i for i in ids if isinstance(nu, list) and i in nu]
            for part in ([i for i in ids if i not in hid], hid):
                if not part:
                    continue
                e2 = dict(e, ids=part)
                if "modes" in r:
                    e2["modes"] = r["modes"]
                if part is hid:
                    e2["not_uploaded"] = True
                    if "not_uploaded_in" in r:
                        e2["not_uploaded_in"] = r["not_uploaded_in"]
                e2.update(mr.id_values_compiled(part, common, byid))   # (W1441 CR: id_common + what differs per id)
                da = [i for i in (r.get("default_alloc_ids") or []) if i in part]
                if da:
                    e2["default_alloc_ids"] = da   # (W1443 EA2: the engine presents its own ONU-ID there — omcid_present.c)
                if "unassigned_alloc_id" in r:
                    e2["unassigned_alloc_id"] = r["unassigned_alloc_id"]   # (W1444 UM: the firmware's marker, omcid_present.c)
                out_rows.append(e2)
            continue
        if ids == "parent":
            e["parents"] = [{k2: p[k2] for k2 in ("class", "except_ids") if k2 in p} for p in r["parents"]]
            for k2 in ("modes", "values"):
                if k2 in r:
                    e[k2] = r[k2]
            if named:
                e["named"] = named
            if unit:
                e["unit"] = unit   # (lib_dist-mutant: unit_parent)
            for k2 in ("not_uploaded", "not_uploaded_in"):
                if k2 in r:
                    e[k2] = r[k2]
        else:
            e["ids"] = list(ids)
            if "modes" in r:
                e["modes"] = r["modes"]
            if named:
                e["named"] = named
            if unit:
                e["unit"] = unit   # (lib_dist-mutant: unit_list)
            if named_by_id:
                e["named_by_id"] = named_by_id
            nu = r.get("not_uploaded")
            if over:   # (W1443 SV: the UNI's line is the module's own; its stated values are shown, never laid — nor named)
                pu = sorted(int(a) for a in r.get("per_unit") or {})
                if pu:
                    e["named"] = pu
                else:
                    e.pop("named", None)
                e.update(mr.id_values_compiled(ids, common, byid))
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))
                if gown:
                    e["get_own"] = gown
            elif line_get:
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))
                if gown:
                    e["get_own"] = gown
            for i in ids:
                if over and ti is not None:   # (W1443 ND3: beside a text the UNI's instance is the text's line — no line here)
                    continue
                img = dict(common)
                img.update(byid.get(i, {}))
                if over:
                    img = {}
                hide = nu is True or (isinstance(nu, list) and i in nu)
                hmodes = (r.get("not_uploaded_in") or mine) if hide else []
                shown = [x for x in mine if x not in hmodes]
                if not allm:
                    lines.append((ev, None, _line(c, i, info, img, hide, where)))
                    continue
                if shown:
                    lines.append((ev, tuple(shown), _line(c, i, info, img, False, where)))
                if hmodes:
                    lines.append((ev, tuple(x for x in allm if x in hmodes), _line(c, i, info, img, True, where)))
        out_rows.append(e)
    texts = {}
    for ev in mr.EVIDENCE:
        mine = [(ms, ln) for e2, ms, ln in lines if e2 == ev]
        if not mine:
            continue
        groups = {}
        for ms, ln in mine:
            key = None if ms is None or list(ms) == allm else ms
            groups.setdefault(key, []).append(ln)
        out = []
        for key in sorted(groups, key=lambda x: (x is not None, [allm.index(n) for n in x or ()])):
            if allm:
                out.append("[common]" if key is None else "[mode %s]" % " ".join(key))
            out += groups[key]
        texts[ev] = "\n".join(out) + "\n"
    # W1334 §5.3 THE MECHANISM (parts M2, M1c (2)): a WHOLE-model rule, after every row's own — the instances the module's own
    # code needs in the MIB it builds (mib_rows.mandatory: the engine's and the cells')
    for _c, _i, inst, why, ms in mandatory_missing(mib, names, ti):
        raise Refused("%s: its MIB would hold no %s%s — %s: %s" % (
            what, inst, " in mode %s" % ", ".join(ms) if ms else "", why,
            "state it by a line of the MIB text" if ti is not None else
            "state it in a row (in every mode), or leave the class to the module (not_decoded)"))
    inst = {"rows": out_rows}
    if mib.get("not_created"):
        inst["not_created"] = [x["class"] for x in mib["not_created"]]
    if mib.get("not_decoded"):
        inst["not_decoded"] = list(mib["not_decoded"])
    if alone:
        inst["ids_alone"] = sorted(alone)
    vu = shown_value_unknown(m, rows, alone, allm, ctx, what, ti)   # (W1440 S3J: the shown instances' zero bytes)
    if vu:
        inst["value_unknown"] = vu
    if vnd:
        inst["values_not_decoded"] = mib["values_not_decoded"]
    if ti is not None:   # (lib_dist-mutant: beside_text)
        # W1431 §1.2: the rows stand BESIDE the model's MIB text — what the SOURCE states (`mib.file` beside the rows), so the
        # compiled document says it and travels with it: an export carries it whole, with or without the text
        inst["beside_text"] = True
    doc = {"format": ROWS_FORMAT, "id": mid, "texts": texts, "instances": inst}
    if "upload" in mib:   # W1440 part S2: THE UPLOAD PLAN (upload_compile); absent, the document is byte for byte as before
        beh = set((m.get("policy") or {}).get("behaviours") or [])
        doc["upload"] = upload_compile(what, mib, allm, ctx, ti, {c for b, c in LAYOUT_BEHAVIOURS.items() if b in beh})
    return doc


UPLOAD_PLAIN, UPLOAD_VALUES, UPLOAD_RAW = 0, 1, 2   # a compiled record's kind (omcid_persona.h OMCID_UPR_*)
UPLOAD_RECS_MAX = 1024                               # the loader's OMCID_UPLOAD_RECS_MAX (records of one plan)


def upload_record(c, i, mask, kind, body):
    """ONE compiled upload record (THE COMPILED ROWS `upload`): class, id, mask (2 bytes each, big-endian), kind, the body's
    length, the body -> bytes"""
    return bytes([c >> 8, c & 255, i >> 8, i & 255, mask >> 8, mask & 255, kind, len(body)]) + body


def upload_layouts(c, mask, ctx, stated_lay, rw):
    """the layouts a PLAIN plan record of class c under `mask` is laid out on (upload_compile's FACTS: every layout the class may
    take — of a class in stated_lay the one the model's behaviour states, where it is one of them), every bit of the mask an
    attribute of each, never a table, at most 26 bytes in each -> those layouts; Refused (rw names the record) otherwise. Also
    read by tools/corpus/candidate_profile.py stamp (W1441 part TX: a record the module cannot lay out is left out of a plan)"""
    mr = mib_rows()
    try:
        info = _class_info(c, ctx, rw)
    except Refused:
        raise Refused("%s: its class has no layout under the model, so the module cannot lay the record out — state "
                      "it raw (its bytes, each with its source)" % rw)
    bits = [a for a in range(1, 17) if mask & (0x8000 >> (a - 1))]
    lays = info["layouts"]
    om = omcid_layouts(c) if c in stated_lay else []
    if len(om) > 1 and {n: (s, _kind(f, s)) for n, (s, f) in om[1].items()} in lays:   # (W1441 part TX)
        lays = [{n: (s, _kind(f, s)) for n, (s, f) in om[1].items()}]
    for lay in lays:
        off = [a for a in bits if a not in lay or lay[a][1] == "tbl"]
        if off:
            raise Refused("%s: mask %04x names attribute(s) %s that the class's layout lacks or holds as a table — a "
                          "record names only attributes the module can lay out" % (rw, mask, ", ".join(map(str, off))))
        size = sum(lay[a][0] for a in bits)
        if size > mr.RECORD_VALUES:
            raise Refused("%s: its attributes hold %d bytes — one upload-next record holds at most %d" % (
                rw, size, mr.RECORD_VALUES))
    return lays


def upload_compile(what, mib, allm, ctx, text_insts=None, stated_lay=()):
    """W1440 §2.8-2.9 (part S2): THE UPLOAD PLAN compiled — mib.upload (its shape mib_rows.check's) -> [{modes?, evidence,
    unknown?, records: HEX}], one per plan; text_insts: the (class, instance) pairs of the model's own MIB text the rows stand
    beside (W1441 part TX: a line of the text gives the instance as a row does); stated_lay: the classes whose layout the model's
    own policy behaviour states (LAYOUT_BEHAVIOURS: dyn_pwr_later, ME 336's second — omcid_fallback.c omcid_layout_stated), read
    in that layout alone where it is one the class may take. THE FACTS, refused by name:
      a plain record (no raw)  its class has a layout under the model (_class_info: the one the loader registers); every bit of
                               its mask an attribute of EVERY layout the class may take, never a table; its attributes' sizes at
                               most 26 bytes in each; an upload-only value exactly its attribute's size
      a raw record             its bytes at most 26 (the shape's); the class's layout is not consulted (an undecoded class)
      the instance             a list row's id holding in a mode of the plan, a class a parent row states, an engine-owned class
                               (the module gives it), a class the model leaves to the module (not_decoded), a line of the
                               model's own MIB text (text_insts, any section) — or a raw record
      a VALUE UNKNOWN          a raw record with a byte per unit or not held, or none under a mask (mib_rows.value_unknown):
                               COUNTED (`unknown`); where an identity alone could apply the plan — evidence `model` on an
                               automatic device — the device is refused (lower_device: upload_d7_ok)
    The records in the plan's order, each upload_record() — kind 0 plain, 1 with upload-only values (body: attribute, length,
    bytes, per value, ascending), 2 raw (body: the bytes)."""
    mr = mib_rows()
    eo = set(mr.ENGINE_OWNED)
    rows = mib.get("classes", [])
    nd = set(mib.get("not_decoded") or [])
    out = []
    for p, plan in enumerate(mib["upload"]):
        where = "%s upload plan %d" % (what, p)
        pm = plan.get("modes") or allm
        recs = plan["records"]
        if len(recs) > UPLOAD_RECS_MAX:
            raise Refused("%s: %d records — the loader reads at most %d a plan" % (where, len(recs), UPLOAD_RECS_MAX))
        blob, unknown = b"", 0
        for n, r in enumerate(recs):
            rw = "%s record %d (class %d id %d)" % (where, n, r["class"], r["id"])
            c, i, mask = r["class"], r["id"], int(r["mask"], 16)
            if "raw" in r:
                unknown += mr.value_unknown(r)
                blob += upload_record(c, i, mask, UPLOAD_RAW, bytes.fromhex(r["raw"]["bytes"]))
                continue

            def holds(row):
                return not row.get("modes") or not pm or set(row["modes"]) & set(pm)
            stated = any(row["class"] == c and holds(row) and (row["ids"] == "parent" or i in row["ids"]) for row in rows)
            stated = stated or (text_insts is not None and (c, i) in text_insts)   # (lib_dist-mutant: upload_text_inst)
            if not (stated or c in eo or c in nd):
                raise Refused("%s: the model states no such instance (no row in the plan's modes gives it, the class is not "
                              "engine-owned nor left to the module) — state it, or the record raw" % rw)
            lays = upload_layouts(c, mask, ctx, stated_lay, rw)
            body = b""
            for a in sorted(int(x) for x in r.get("upload_values") or {}):
                v = bytes.fromhex(r["upload_values"][str(a)])
                for lay in lays:
                    if len(v) != lay[a][0]:
                        raise Refused("%s: upload_values attribute %d holds %d bytes and the attribute is %d" % (
                            rw, a, len(v), lay[a][0]))
                body += bytes([a, len(v)]) + v
            blob += upload_record(c, i, mask, UPLOAD_VALUES if body else UPLOAD_PLAIN, body)
        e = {}
        if plan.get("modes"):
            e["modes"] = list(plan["modes"])
        e["evidence"] = plan.get("evidence", mib["evidence"])
        if unknown:
            e["unknown"] = unknown
        e["records"] = blob.hex()
        out.append(e)
    return out


def upload_d7_ok(d, m, rows_doc):
    """W1440 D7 (part S2): a plan holding a VALUE UNKNOWN (its compiled `unknown`) is never applied by an identity alone — refused
    when the device is automatic (its match list, its evidence not provisional: omcid_persona.c omcid_persona_automatic) and the
    plan's evidence is `model` (a provisional statement is held without the owner's consent: omcid_profile.c, the consent rule)"""
    auto = provisional_held(d)   # (W1443 PF: the one consent — the D7 rule protects an owner who did not choose; the member chooses)
    for p, e in enumerate((rows_doc or {}).get("upload") or []):
        if e.get("unknown") and auto and e["evidence"] == "model":
            raise Refused("device %s: model %s's upload plan %d holds %d record(s) whose value is unknown, and an identity alone "
                          "applies it (an automatic device, the plan's evidence model) — a value not held is shown only where "
                          "the owner chose the model: grade the plan provisional, or the device by name only" % (
                              d["name"], m["id"], p, e["unknown"]))


def _token_bytes(t):
    """a token as the template loader decodes it (common/omng_mibtok.h omng_mibtok_decode: \\0, \\s, \\xHH, any other byte itself)"""
    out, k = bytearray(), 0
    while k < len(t):
        if t[k] == "\\":
            esc = t[k + 1:k + 2]
            if esc == "0":
                out.append(0)
                k += 2
            elif esc == "s":
                out.append(0x20)
                k += 2
            elif esc == "x":
                out.append(int(t[k + 2:k + 4], 16))
                k += 4
            else:
                raise ValueError("a token the loader refuses: %r" % t)
        else:
            out.append(ord(t[k]))
            k += 1
    return bytes(out)


def read_line(line, layout):
    """THE TEMPLATE LOADER'S READING of one generated line (omcid_mibfile.c line_image: '?' its own token, then the class, the
    instance and one token per attribute from 1; a number big-endian over its size, a text its bytes zero-filled) against a
    layout {n: (size, kind)} -> (hidden, class, instance, {n: bytes}) — the selftest's proof that a line loads its image"""
    toks = line.split(" ")
    hidden = toks[0] == "?"
    toks = toks[1:] if hidden else toks
    img = {}
    for n, t in enumerate(toks[2:], 1):
        size, kind = layout[n]
        b = _token_bytes(t)
        img[n] = int(b.decode("ascii"), 0).to_bytes(size, "big") if kind == "num" else b[:size].ljust(size, b"\0")
    return hidden, int(toks[0], 0), int(toks[1], 0), img


def _put(out, key, val, src=None):
    out[key] = val
    if src:
        out[key + "_src"] = src


def _texts(out, obj, keys):
    """obj's members `keys` with their `<key>_src` texts into out"""
    for k in keys:
        if k in obj:
            _put(out, k, obj[k], obj.get(k + "_src"))


def _cells(out, ident, what):
    """the identity cells as the model's `cells` (format 4: ident_cells.compile_cells — the cells ARE the carrier), the
    section's own `src` as cells_src"""
    try:
        out["cells"] = ident_cells.compile_cells({k: v for k, v in ident.items() if not is_text(k)}, what)
    except ident_cells.Bad as e:
        raise Refused(str(e))
    top = cell_words_max()
    for c, cell in out["cells"].items():
        for k in CELL_WORDS:
            w = cell.get(k) if isinstance(cell, dict) else None
            if isinstance(w, str) and len(w.encode("utf-8")) > top:
                raise Refused("%s: cell %s: its %s words are %d bytes — the loader takes at most %d, and a longer text loses "
                              "the WHOLE library on the unit (omcid_library.c)" % (what, c, k, len(w.encode("utf-8")), top))
    if ident.get("src"):
        out["cells_src"] = ident["src"]


CELL_WORDS = ("per_unit", "not_known", "inferred")   # a cell's words, as the loader reads them (omcid_library.c, the cells)
_WORDS_MAX = []


def cell_words_max():
    """the LOADER's bound on a cell's words (CELL_WORDS), READ from src/omcid/omcid_library.c — never a number of this file:
    the cells' two calls of vstr() (their maxlen) under vstr()'s own buffer (`char t[N]`: at most N - 1 characters, whatever a
    call asks). A longer text fails the loader's parse of the library, and with it every persona on the unit"""
    if not _WORDS_MAX:
        with open(os.path.join(HERE, "..", "omcid", "omcid_library.c"), encoding="utf-8") as f:
            src = f.read()
        buf = re.search(r"static bool vstr\([^)]*\)\s*\{\s*char t\[(\d+)\];", src)
        calls = [int(x) for x in re.findall(r'vstr\(c, y, (\d+), "cells: (?:per_unit / not_known|inferred)"', src)]
        if not buf or len(calls) != 2:
            raise RuntimeError("lib_dist: the loader's bound on a cell's words is not readable in src/omcid/omcid_library.c "
                               "(vstr's buffer, the cells' two calls of it) — the check cannot run")
        _WORDS_MAX.append(min([int(buf.group(1)) - 1] + calls))
    return _WORDS_MAX[0]


# W1334 §5.8 part M6 (iii), W1418 D4: THE LOADER'S TEXT BOUNDS — every text of what this compiler writes that the LOADER copies
# into a FIXED buffer (src/omcid/omcid_library.c: vstr() / fstr() into vstr's `char t[N]` at a call's maxlen, jv_str() into a
# fixed local buffer, the documents' read buffers of omcid_library.h's OMCID_LIB_* sizes) is bounded here by THE LOADER'S OWN
# NUMBER, READ from those two files at the call / the define — never typed in this file. A text one byte over fails the
# loader's parse: in the index it loses the WHOLE library on the unit, in a table document that document (and the persona of
# every device naming it), in a rows document that model's rows. (member path, the loader's function, the call's needle — its
# number the needle's group 1; "#NAME" = the define NAME of omcid_library.h, minus 1 where it is a buffer of NAME bytes).
# The cells' words are cell_words_max()'s (part M1c), the same reading
LOADER_TEXTS = {
    "index": (
        ("devices[].label", "device_of", "=OMCID_LIB_LABEL_MAX"),
        ("devices[].oem", "device_of", r'fstr\(c, e, "oem", (\d+),'),
        ("devices[].match[].equipment_id_prefix", "device_of", r'vstr\(c, y, (\d+), "equipment_id_prefix"'),
        ("devices[].match[].vendor_id", "device_of", r'vstr\(c, y, (\d+), "vendor_id"'),
        ("devices[].lines[].olt_vendor", "lines_of", r'vstr\(c, y, (\d+), "lines: olt_vendor"'),
        ("devices[].lines[].operator", "lines_of", r'vstr\(c, y, (\d+), "lines: operator"'),
        ("devices[].lines[].image", "lines_of", r'vstr\(c, y, (\d+), "lines: image"'),
        ("devices[].operators[]", "lines_of", r'vstr\(c, x, (\d+), "operators: a name"'),
        ("devices[].router_advice[].text", "advice_of", r'vstr\(c, y, (\d+), "text"'),
        ("models[].mib", "device_of", "=OMCID_LIB_MIB_FILE_MAX"),
        ("models[].mib_not_known[]", "mib_unknown_of", "=OMCID_LIB_MODE_WORD_MAX"),
        ("models[].classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("models[].classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
        ("families[].label", "family_of", "=OMCID_LIB_LABEL_MAX"),
        ("families[].maker", "family_of", r'fstr\(c, o, "maker", (\d+),'),
        ("families[].software", "family_of", r'fstr\(c, o, "software", (\d+),'),
        ("families[].maker_codes[]", "family_of", r'vstr\(c, x, (\d+), "maker code"'),
        ("families[].classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("families[].classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
        ("oem_tables[].label", "tabs_of", "=OMCID_LIB_LABEL_MAX"),
    ),
    "table": (
        ("classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
    ),
    "rows": (
        ("texts.*", "inst_text", "#OMCID_LIB_TMPL_MAX"),
        ("instances.values_not_decoded", "rows_body", "=OMCID_INST_WORDS_MAX"),
    ),
}
# W1334 part M7 (a): THE TEXT RULE's members — every row of LOADER_TEXTS but a rows document's MIB texts (TEXT_RULE_OUT: lines
# of the template grammar, read by inst_text, never shown), and a cell's words, a model's and a family's (their bound is
# cell_words_max()'s, checked where the cells compile)
TEXT_RULE_OUT = ("texts.*",)
TEXT_RULE_CELLS = tuple("%s[].cells.*.%s" % (o, w) for o in ("models", "families") for w in CELL_WORDS)


def text_offence(s):
    """THE TEXT RULE (W1334 part M7 (a), W1419 P1 (ii)): a text a person reads is well-formed UTF-8 with no control character
    (U+0000-U+001F, U+007F-U+009F — unicodedata's Cc, the loader's text_rule). None when s holds to it, else what breaks it, in
    plain words (a refusal names it). A str from JSON can hold a lone surrogate (\\ud800 escaped): no UTF-8 encodes it"""
    for i, ch in enumerate(s):
        o = ord(ch)
        if 0xd800 <= o <= 0xdfff:
            return "a lone surrogate U+%04X at character %d, which is not UTF-8" % (o, i + 1)
        if unicodedata.category(ch) == "Cc":
            return "the control character U+%04X at character %d" % (o, i + 1)
    return None


def text_rule_members(kind, d):
    """[(where, text)] of every text of one installed document (kind: index / table / rows) the text rule covers"""
    paths = [p for p, _, _ in LOADER_TEXTS[kind] if p not in TEXT_RULE_OUT] + (list(TEXT_RULE_CELLS) if kind == "index" else [])
    return [(w, v) for p in paths for w, v in _members(d, p) if isinstance(v, str)]


# the documents themselves, each read whole into a buffer of the define's bytes (at most that minus 1: the reader's NUL)
LOADER_DOCS = {"index": "OMCID_LIB_TEXT_MAX", "table": "OMCID_LIB_TABLE_TEXT_MAX", "rows": "OMCID_LIB_ROWS_TEXT_MAX",
               "template": "OMCID_LIB_TMPL_MAX"}
_LOADER = {}


def _loader_src():
    """(omcid_library.c, omcid_library.h) — the loader's source, read once"""
    if not _LOADER:
        d = os.path.join(HERE, "..", "omcid")
        for k in ("c", "h"):
            with open(os.path.join(d, "omcid_library." + k), encoding="utf-8") as f:
                _LOADER[k] = f.read()
    return _LOADER["c"], _LOADER["h"]


def _loader_define(name):
    """the value of omcid_library.h's #define NAME — a number, or a product of numbers (`(192u * 1024u)`)"""
    m = re.search(r"#define %s\s+\(?([0-9u \*]+)\)?" % re.escape(name), _loader_src()[1])
    if not m:
        raise RuntimeError("lib_dist: #define %s is not readable in src/omcid/omcid_library.h — the check cannot run" % name)
    v = 1
    for x in m.group(1).split("*"):
        v *= int(x.strip().rstrip("u"))
    return v


def _loader_fn(name):
    """the body of omcid_library.c's function NAME (its definition to its closing brace at the start of a line)"""
    src = _loader_src()[0]
    m = re.search(r"\n(?:static )?[a-z][\w ]*\*?\b%s\([^;{]*\)\s*\{" % re.escape(name), src)
    if not m:
        raise RuntimeError("lib_dist: the loader's %s() is not in src/omcid/omcid_library.c — the check cannot run" % name)
    return src[m.end():src.index("\n}\n", m.end())]


def loader_text_max(fn, needle):
    """THE LOADER'S BOUND on one text (bytes): omcid_library.h's define — `#NAME` a buffer's size (minus 1), `=NAME` a
    maximum the loader's fn takes (W1334 part M17: the bound its reasons are sized from; fn's body must name it) —, else the
    smallest group 1 of needle in fn's body — a vstr() / fstr() maxlen under vstr's own buffer (`char t[N]`: at most N - 1
    whatever a call asks), or a fixed buffer's size minus 1 (jv_str: the text and its NUL). RuntimeError when the loader no
    longer reads it so (the check cannot run: never a silent pass)"""
    key = (fn, needle)
    if key not in _LOADER:
        if needle.startswith("=") and not re.search(r"\b%s\b" % re.escape(needle[1:]), _loader_fn(fn)):
            raise RuntimeError("lib_dist: the loader's %s() does not take its text by %s — the check cannot run" % (fn, needle[1:]))
        if needle.startswith(("#", "=")):
            n = _loader_define(needle[1:])
            _LOADER[key] = n if needle.startswith("=") else n - 1
        else:
            got = [int(x) for x in re.findall(needle, _loader_fn(fn))]
            if not got:
                raise RuntimeError("lib_dist: the loader's %s() reads no text by %r — the check cannot run" % (fn, needle))
            top = min(got)
            if "vstr" in needle or "fstr" in needle:
                buf = re.search(r"char t\[(\d+)\];", _loader_fn("vstr"))
                if not buf:
                    raise RuntimeError("lib_dist: vstr()'s buffer is not readable in src/omcid/omcid_library.c")
                top = min(top, int(buf.group(1)) - 1)
            else:
                top -= 1
            _LOADER[key] = top
    return _LOADER[key]


# W1334 §5.8 part M14 (iii): THE LOADER'S FORM OF A MODEL'S SHAPE OPTIONS — each member the loader reads through opt_value()
# (src/omcid/omcid_library.c device_of: module_mib, veip_layout, pon_slot, ip_hosts — and uni_type, which a model document never
# states: lower_model writes it from the service point), read from the loader's own calls, never listed here: a number option
# a JSON whole number, a word option a text of at most opt_value()'s buffer, and either one then THE validator's form of its
# option (common/gpon_keys.h GPON_KEYS through tools/gpon_keys_src.py — the kinds these options use, judged as gpon_keys.c
# check_row judges them; the shared vectors common/key_vectors.json hold the judgement equal: --selftest). A member the loader
# refuses refuses the WHOLE library on the unit (W1422 P1: a pon_slot typed as a text compiled, and no persona ran)
_SHAPE = {}


def loader_shape_opts():
    """{"calls": [(member, option, number)] — the loader's opt_value() calls in device_of(), "max": opt_value()'s text bound
    (`char t[N]`: N - 1), "forms": {option: its row of the option table}}. RuntimeError when the loader no longer reads them so
    (the check cannot run: never a silent pass)"""
    if not _SHAPE:
        calls = re.findall(r'opt_value\(c, o, "(\w+)", "([\w.]+)", (true|false),', _loader_fn("device_of"))
        buf = re.search(r"char t\[(\d+)\]", _loader_fn("opt_value"))
        if not calls or not buf:
            raise RuntimeError("lib_dist: the loader's device_of() reads no option through opt_value(), or opt_value()'s "
                               "buffer is not readable (src/omcid/omcid_library.c) — the shape options cannot be checked")
        import gpon_keys_src
        try:
            rows = {r["key"]: r for r in gpon_keys_src.read()}
        except gpon_keys_src.Broken as e:
            raise RuntimeError("lib_dist: the option table cannot be read: %s" % e)
        miss = sorted(o for _, o, _ in calls if o not in rows)
        if miss:
            raise RuntimeError("lib_dist: the loader reads option(s) %s the option table lacks (common/gpon_keys.h)" % miss)
        _SHAPE.update(calls=[(k, o, n == "true") for k, o, n in calls], max=int(buf.group(1)) - 1,
                      forms={o: rows[o] for _, o, _ in calls})
    return _SHAPE


def option_takes(row, text):
    """THE validator's verdict (gpon_keys.c check_row) on a NON-EMPTY text of the option whose table row is `row` — for the
    kinds the loader's shape options use (num, uint, enum, file); RuntimeError for another kind (the check cannot judge it)"""
    k = row["kind"]
    if k in ("num", "uint"):
        m = re.fullmatch(r"0[xX]([0-9a-fA-F]+)", text) if k == "num" else None   # (gk_num: decimal, or hex after 0x)
        if m is None and not re.fullmatch(r"[0-9]+", text):
            return False
        x = int(m.group(1), 16) if m else int(text)
        return x <= 0xffffffff and row["lo"] <= x <= row["hi"]
    if k == "enum":   # (lo 1: the words in any case — gpon_keys.c any_case, W1334 part O5c)
        words = (row.get("arg") or "").split("|")
        return text in words or (row["lo"] == 1 and text.isascii() and text.lower() in words)
    if k == "file":   # (a blank inside, none at either end, never a path — W1334 part O5c, the template step's form)
        return (all(0x20 <= ord(ch) <= 0x7e for ch in text) and "/" not in text and text[:1] != " " and text[-1:] != " " and
                text not in (".", "..") and len(text) <= row["hi"])
    raise RuntimeError("lib_dist: option %s is of kind %s, which the compiler's shape check does not judge" % (row["key"], k))


def shape_opts_ok(what, m):
    """a model's shape options in the loader's form (above) — Refused, naming the member and its option's form, otherwise"""
    sh = loader_shape_opts()
    for key, opt, number in sh["calls"]:
        if key not in m:
            continue
        v = m[key]
        if number:
            ok = isinstance(v, int) and not isinstance(v, bool) and 0 <= v <= 0xffffffff   # (vint: a JSON whole number)
            text = str(v) if ok else None
        else:
            ok = isinstance(v, str) and 0 < len(v) <= sh["max"]
            text = v if ok else None
        if not (ok and option_takes(sh["forms"][opt], text)):   # (lib_dist-mutant: shape_form)
            raise Refused("%s: %s %s is not in the loader's form — %s of the option %s (%s); the loader would refuse the whole "
                          "library" % (what, key, json.dumps(v), "a whole number" if number else "a text", opt[len("gpon.onu."):],
                                       _form_words(sh["forms"][opt])))


def _form_words(row):
    """an option's form in words (gpon_keys.c gk_format_text's, for the kinds option_takes judges)"""
    k = row["kind"]
    return {"uint": "a number from %d to %d" % (row["lo"], row["hi"]),
            "num": "a number from %d to %d (decimal, or hex after 0x)" % (row["lo"], row["hi"]),
            "enum": "one of: %s%s" % (", ".join((row.get("arg") or "").split("|")), " (in any case)" if row["lo"] == 1 else ""),
            "file": "a file name of up to %d characters, without /" % row["hi"]}.get(k, k)


def _members(x, path, at=""):
    """[(where, value)] of every value at path (members split by '.', '[]' a list's items, '*' every member of an object)"""
    if not path:
        return [(at, x)]
    head, _, rest = path.partition(".")
    out = []
    name, lists = head.rstrip("[]"), head.count("[]")
    if name == "*":
        items = [("%s.%s" % (at, k) if at else k, v) for k, v in x.items()] if isinstance(x, dict) else []
    else:
        items = [("%s.%s" % (at, name) if at else name, x.get(name))] if isinstance(x, dict) and name in x else []
    for _ in range(lists):
        items = [("%s[%d]" % (w, i), v) for w, l in items if isinstance(l, list) for i, v in enumerate(l)]
    for w, v in items:
        out += _members(v, rest, w)
    return out


def _named(doc, where):
    """a member's place, named by its object's own name: `devices[3].label` -> `device synth_rows: label`"""
    m = re.match(r"(devices|models|families|oem_tables|classes)\[(\d+)\](?:\.(.*))?$", where)
    if not m:
        return where
    obj = doc[m.group(1)][int(m.group(2))]
    name = obj.get("class") if m.group(1) == "classes" else obj.get("name", obj.get("id"))
    kind = {"devices": "device", "models": "model", "families": "family", "oem_tables": "oem table", "classes": "class"}
    return "%s %s: %s" % (kind[m.group(1)], name, m.group(3) or "")


def loader_texts_check(doc, pr=HERE):
    """THE LOADER'S TEXT BOUNDS (LOADER_TEXTS, LOADER_DOCS) over what this compiler writes for doc (installed(): the index,
    each table document, each rows document) and the MIB texts the models name (persona/) — Refused on the first text over
    its loader's number, naming the member and the cost"""
    index, tabs, rows = installed(doc)
    cost = {"index": "loses the WHOLE library on the unit", "table": "loses that table document, and every device naming it "
            "its persona", "rows": "loses that model's rows, and its device its persona"}
    for kind, docs in (("index", [index]), ("table", tabs), ("rows", rows)):
        for d in docs:
            what = {"index": "the library's index", "table": "oem table %s" % d.get("id"),
                    "rows": "model %s (its compiled rows)" % d.get("id")}[kind]
            for path, fn, needle in LOADER_TEXTS[kind]:
                top = loader_text_max(fn, needle)
                for where, v in _members(d, path):
                    n = len(v.encode("utf-8")) if isinstance(v, str) else 0
                    if n > top:
                        raise Refused("%s: %s is %d bytes — the loader (src/omcid/omcid_library.c %s) takes at most %d, and a "
                                      "longer text %s" % (what, _named(d, where), n, fn, top, cost[kind]))
            for where, v in text_rule_members(kind, d):   # W1334 part M7 (a): THE TEXT RULE, beside each bound
                bad = text_offence(v)
                if bad:
                    raise Refused("%s: %s holds %s — a text a person reads is plain UTF-8 text with no control character "
                                  "(the loader refuses it), and such a text %s" % (what, _named(d, where), bad, cost[kind]))
            n, top = len(text(d).encode("utf-8")), _loader_define(LOADER_DOCS[kind]) - 1
            if n > top:
                raise Refused("%s is %d bytes — the loader reads at most %d (omcid_library.h %s), and a longer document %s" % (
                    what, n, top, LOADER_DOCS[kind], cost[kind]))
    top = _loader_define(LOADER_DOCS["template"]) - 1
    for m in index.get("models", []):
        if isinstance(m.get("mib"), str):
            try:
                n = os.path.getsize(os.path.join(pr, "persona", m["mib"]))
            except OSError:
                continue   # (a file the joins name is theirs to refuse)
            if n > top:
                raise Refused("model %s: its MIB text %s is %d bytes — the loader reads at most %d (omcid_library.h %s), and a "
                              "longer text loses that model's persona" % (m.get("id"), m["mib"], n, top, LOADER_DOCS["template"]))


def _ordered(d, order):
    """d's members in the library's order, each text after its member"""
    out = {}
    for k in ("name", "id", "label", "oem", "src", "note"):
        if k in d:
            out[k] = d[k]
    for k in order:
        for kk in (k, k + "_src"):
            if kk in d:
                out[kk] = d[kk]
    for k in d:
        if k not in out:
            out[k] = d[k]
    return out


def _policy_ordered(pol):
    """a policy's slots in the vocabulary's order, the behaviours last, each text after its item"""
    out = {}
    for k in [s for s, _ in SLOTS] + ["behaviours"]:
        for kk in (k, k + "_src"):
            if kk in pol:
                out[kk] = pol[kk]
    for k in pol:
        if k not in out:
            out[k] = pol[k]
    return out


def lower_entry(d, mid):
    """a device entry of devices.d as an ENTRY of library format 4 (it names its model), provenance kept"""
    out = {}
    for k in ("name", "label", "oem", "src", "note"):
        if k in d:
            out[k] = d[k]
    _texts(out, d, ("evidence", "evidence_from", "match"))
    out["model"] = mid
    if d.get("builds"):   # W1462 FV2: the device's builds, the default first — what the unit's build rule picks among
        out["builds"] = [{"build": b, "name": n} for b, n in d["builds"]]
    if d.get("build_of"):
        out["build_of"], out["build"] = d["build_of"], d["build"]
    _texts(out, d, ("lines", "operators", "router_advice"))
    if d.get("provisional_in_force"):   # (W1443 PF: what the loader reads — the owner's words stay in the source)
        out["provisional_in_force"] = {"by": d["provisional_in_force"]["by"], "date": d["provisional_in_force"]["date"]}
    for k in d:
        if is_text(k) and k not in out:
            out[k] = d[k]
    return _ordered(out, ENTRY_ORDER)


def lower_model(m, engines, what, pr=HERE, tpls=None):
    """a model document as a MODEL of library format 4: ITS OWN statements — what it states, and what it `takes` laid in at
    the model's evidence with the model's `<take>_src` (W1334 §5.5 THE COMPILE RULE: nothing of the family is copied in)"""
    out = {"id": m["id"]}
    eng = m.get("engine", {})
    fam = engines.get(eng.get("family"), {})
    if fam:
        _put(out, "family", fam["name"], eng.get("src"))
    if eng.get("leaves"):   # (W1334 part O4b: the facts of its family it leaves, its own evidence the text)
        _put(out, "leaves", list(eng["leaves"]), eng.get("leaves_src"))
    _cells(out, m["identity"], what)
    sp = m["service_point"]
    if "modes" in m:   # W1344: the model's own modes (a table document's travel with its block: oem_expand)
        _put(out, "modes", m["modes"], m.get("modes_src"))
    if "identify" in m:   # W1334 §5.4.1: its own rules, beside its own modes
        _put(out, "identify", m["identify"], m.get("identify_src"))
    if "file" in (m.get("mib") or {}):          # (W1334 §5.3 3a: a not-decoded instance set lowers to nothing)
        _put(out, "mib", m["mib"]["file"], m["mib"].get("src"))
        if (_deltas().get(m["id"]) or {}).get("values"):   # W1462 FV2: the build's values over its base's text
            out["mib_values"] = [dict(v) for v in _deltas()[m["id"]]["values"]]
        _put(out, "router_point", sp["class"], sp.get("src"))
    elif "class" in sp:
        _put(out, "uni_type", UNI_OF_CLASS[sp["class"]], sp.get("src"))
    # W1344, W1416: the modes whose MIB the model does not know — wherever mib.modes is stated, with a text or with rows only
    # (configuration and builds lower to nothing: what the model IS, never read on the unit)
    nk = sorted((m.get("mib") or {}).get("modes", {}))
    if nk:
        _put(out, "mib_not_known", nk, "; ".join("%s: %s" % (k, m["mib"]["modes"][k]["not_known"]) for k in nk))
    if has_rows(m.get("mib")):   # W1334 §5.3 3b: the rows compiled — the index names them, their document is apart
        out["mib_rows"] = True
        out["_rows_doc"] = rows_compile(m["id"], m, _model_modes(m["id"], m, pr), pr,
                                        (tpls or {}).get((m.get("tables") or {}).get("document")))
    if "tables" in m:
        t = {"file": m["tables"]["document"]}
        if m["tables"].get("src"):
            t["src"] = m["tables"]["src"]
        out["oem_tables"] = t
    _texts(out, m, MODEL_FACTS)
    takes = eng.get("takes", [])
    # (W1334 §5.1 C1: each taken fact carries the MODEL's own text, `<take>_src` — _model_ok requires it)
    pol = dict(m.get("policy") or {})
    for s, _ in SLOTS:
        if s in takes:
            pol[s] = fam_policy(fam)[s]
            pol[s + "_src"] = m[s + "_src"]
    if "behaviours" in takes:
        words = set(pol.get("behaviours") or []) | set(fam_policy(fam)["behaviours"])
        pol["behaviours"] = [b for b in VOCAB["behaviours"] if b in words]
        pol["behaviours_src"] = m["behaviours_src"]
    if "policy" in m or any(k in takes for k in [s for s, _ in SLOTS] + ["behaviours"]):
        out["policy"] = _policy_ordered(pol)
    if "known_classes" in takes:
        out["known_classes"] = {"v": list(fam["known_classes"]["v"]), "src": m["known_classes_src"]}
    if "answers" in takes:
        _put(out, "unsupported", ANSWERS_AS[fam["answers"]["v"]], m["answers_src"])
    skip = {k + "_src" for k in TAKES}
    for k in m:
        if is_text(k) and k not in out and k not in skip:
            out[k] = m[k]
    return _ordered(out, MODEL_ORDER)


def lower_device(d, m, engines, what, pr=HERE, tpls=None):
    """a device entry with its model document -> (ENTRY, MODEL) of library format 4, provenance kept (tpls: table_templates)"""
    out = lower_model(m, engines, what, pr, tpls)
    upload_d7_ok(d, m, out.get("_rows_doc"))
    return lower_entry(d, m["id"]), out


def lower_label(d, engines, what):
    """a label device (labels.json) -> (ENTRY, MODEL) of library format 4: a model of its own cells with the family its entry
    names (none named: on the unit the serial decides — W1334 §5.5 S3)"""
    e = {k: d[k] for k in ("name", "label", "evidence") if k in d}
    e["model"] = d["name"]
    if "operators" in d:
        e["operators"] = d["operators"]
    for k in ("src", "note"):
        if k in d:
            e[k] = d[k]
    m = {"id": d["name"]}
    if "engine" in d:
        m["family"] = d["engine"]
    _cells(m, d.get("identity") or {}, what)
    sp = d.get("service_point")
    if sp is not None:
        if not isinstance(sp, dict) or sp.get("class") not in UNI_OF_CLASS:
            raise Refused("%s: service_point.class is 11 or 329" % what)
        m["uni_type"] = UNI_OF_CLASS[sp["class"]]
    return _ordered(e, ENTRY_ORDER), _ordered(m, MODEL_ORDER)


def lower_engine(e):
    """an engine as a FAMILY of library format 4 — a layer of its own (the model's family, else the one the serial's maker code
    names): ITS OWN statements at the family's evidence"""
    out = {}
    for k, v in e.items():
        if k == "modes":   # W1344: the family's modes (the huawei engine's OLT type)
            import gen_oem_classes
            try:
                gen_oem_classes.check_modes(v, "engine %s" % e["name"], std=False, least=2)
            except gen_oem_classes.Bad as ex:
                raise Refused(str(ex))
            out[k] = v
        elif k == "identify":   # W1334 §5.4.1: the family's rules, beside its own modes
            out[k] = identify_ok("engine %s" % e["name"], v, "modes" in e)
        elif k == "identity":
            for c, cell in v.items():
                if c != "257.2":
                    raise Refused("engine %s: identity cell %s — a family states its OMCC version (257.2) alone" % (e["name"], c))
                try:
                    if ident_cells.value(c, {kk: vv for kk, vv in cell.items() if kk != "evidence"}) is None:
                        raise Refused("engine %s: cell 257.2 is a value or is left out" % e["name"])
                except ident_cells.Bad as ex:
                    raise Refused("engine %s: %s" % (e["name"], ex))
                out["cells"] = {c: {kk: vv for kk, vv in cell.items() if kk != "note"}}
        elif k == "policy":
            out[k] = dict(v, v=_policy_ordered(v["v"]))
        else:
            out[k] = v
    return out


def lift(entry, model, why, engines=None, pr=HERE, mib_text=None):
    """the inverse of lower_device for ONE device in library form (format 4: an ENTRY and its MODEL — an intake: a
    contributor's exported profile, tools/corpus/profile_intake.py) -> (device entry, model document, MIB text | None) of the
    source, the model named after the device; mib_text (the export's own template) comes back with the FILLER in the identity's
    fields of its 256 / 257 lines (ident_cells.fill — the cells are the identity's one carrier, W1334 §5.5), whatever they held. Its identity is the model's cells (format 4's carrier), every CORE coordinate it leaves out NOT
    KNOWN with `why` (the words: where the entry comes from, so what would settle the cell); its router point / UNI type the service point; `oem_tables` {id} the table document of that
    id. W1334 §5.1 C2 (c), in §5.5's vocabulary: TAKES included — a policy slot equal to its family's, the family's behaviours
    all listed, `unsupported` = the family's `answers`, `known_classes` = the family's set: each lifted as a take, its
    `<take>_src` = why (that IS the model's evidence: a profile that ran with the fact, at the entry's own grade). The facts
    of its family the model LEAVES (`leaves`, lower_model's member) come back as `engine.leaves` with their own text, else
    why. A model with rows (`mib_rows`) is REFUSED, by name: its source is its decode's documents, never an export.
    engines: {name: engine} (default: pr's engines.json)"""
    if engines is None:
        engines = {e["name"]: e for e in _load(os.path.join(pr, "engines.json"), pr)["engines"]}
    d = model
    name = entry["name"]
    if d.get("mib_rows") or "_rows_doc" in d:
        raise Refused("device %s: its model has MIB rows — a model with rows is not lifted: its source is the documents its "
                      "firmware decode wrote (rows, tables, evidence), not an exported profile" % name)
    dev = {k: entry[k] for k in ("name", "label", "oem", "src", "note") if k in entry}
    _texts(dev, entry, ("evidence", "evidence_from", "match"))
    dev["model"] = name
    _texts(dev, entry, ("lines", "operators", "router_advice"))
    left = sorted(k for k in entry if k not in dev and not is_text(k) and k != "model")
    if left:
        raise Refused("device %s: %s — no place in the source for it" % (name, ", ".join(left)))
    m = {"format": MODEL_FORMAT, "id": name, "label": entry.get("label", name)}
    if "family" in d:
        m["engine"] = {"family": d["family"]}
        if d.get("leaves"):   # (lower_model's `leaves`: the facts of its family the model's own evidence sets aside)
            m["engine"]["leaves"] = list(d["leaves"])
            m["engine"]["leaves_src"] = d.get("leaves_src") or why
    ident = {"src": d.get("cells_src") or why}
    ident.update({c: dict(cell) for c, cell in (d.get("cells") or {}).items()})
    for c in ident_cells.CORE:
        ident.setdefault(c, {"not_known": why})
    m["identity"] = ident
    if "router_point" in d or "uni_type" in d:
        m["service_point"] = {"class": d["router_point"] if "router_point" in d else
                              {v: k for k, v in UNI_OF_CLASS.items()}[d["uni_type"]], "src": why}
    else:
        m["service_point"] = {"not_known": why}
    if "modes" in d:   # W1344
        m["modes"] = d["modes"]
    if "identify" in d:   # W1334 §5.4.1
        m["identify"] = d["identify"]
    m["mib"] = {"file": d["mib"], "src": why} if "mib" in d else \
        {"not_decoded": "the exported profile names no MIB text of its own", "src": why}
    if "mib" in d and d.get("mib_not_known"):   # W1344: the modes whose MIB the model does not know
        m["mib"]["modes"] = {k: {"not_known": why} for k in d["mib_not_known"]}
    if "oem_tables" in d:
        m["tables"] = {"document": d["oem_tables"].get("id") or d["oem_tables"].get("file"), "src": why}
    _texts(m, d, MODEL_FACTS)
    fam = engines.get(d.get("family"), {}) if "family" in d else {}
    fp = fam_policy(fam)
    takes = []
    if isinstance(m.get("policy"), dict):
        own = {k: v for k, v in m["policy"].items() if not is_text(k)}
        for s, _ in SLOTS:
            if s in fp and own.get(s) == fp[s]:
                own.pop(s)
                takes.append(s)
        fb = list(fp.get("behaviours") or [])
        if fb and set(fb) <= set(own.get("behaviours") or []):
            rest = [b for b in own["behaviours"] if b not in fb]
            own.pop("behaviours")
            if rest:
                own["behaviours"] = rest
            takes.append("behaviours")
        if takes and not own:
            m.pop("policy")
            m.pop("policy_src", None)
        else:
            m["policy"] = own
        for k in takes:
            m[k + "_src"] = why
    kc = m.get("known_classes")
    if "known_classes" in fam and kc is not None and \
            sorted(kc.get("v") if isinstance(kc, dict) else kc) == sorted(fam["known_classes"].get("v") or []):
        m.pop("known_classes")
        m["known_classes_src"] = why
        takes.append("known_classes")
    if "answers" in fam and "unsupported" in m and m["unsupported"] == ANSWERS_AS.get(fam["answers"].get("v")):
        m.pop("unsupported")
        m.pop("unsupported_src", None)            # (the text of a stated rule; a take's is answers_src)
        m["answers_src"] = why
        takes.append("answers")
    if takes:
        m["engine"]["takes"] = [k for k in TAKES if k in takes]
    left = sorted(k for k in d if k not in m and not is_text(k) and k not in (
        "id", "family", "cells", "router_point", "uni_type", "mib", "oem_tables",
        "modes", "identify", "mib_not_known") and k not in takes and not (k == "unsupported" and "answers" in takes) and
        not (k == "policy" and takes) and not (k == "leaves" and "leaves" in m.get("engine", {})))
    if left:
        raise Refused("device %s: %s — no place in the source for it" % (name, ", ".join(left)))
    return dev, m, (ident_cells.fill(mib_text) if mib_text is not None else None)


OVERLAY_KEYS = {"class", "name", "src", "note", "about", "evidence", "sources", "refuse", "get_values", "service"}


def oem_expand(d, label=None, pr=HERE, tpl=None, omcc=None):
    """W1297: a MODEL naming `oem_tables` gets its known_classes and the classes its OEM's tables give
    (gen_oem_classes.expand); a hand `classes` entry of such a class may carry only what the tables cannot (OVERLAY_KEYS:
    `sources` [{n, source}] laid onto the attributes, `refuse`, `get_values`, `service` onto every variant) — Refused
    otherwise. omcc: the masks are evaluated at it)"""
    import gen_oem_classes
    ref = d.get("oem_tables")
    if ref is None:
        return d
    name = d.get("id")
    if "known_classes" in d:
        raise Refused("model %s: known_classes beside oem_tables (the tables give the class set)" % name)
    try:
        # (W1334 §5.3, part M2: tpl = what the models naming the table give — table_templates; None: this lowered model's
        # own text or none)
        tpl = ((True if d.get("mib") else set()), set()) if tpl is None else tpl
        known, gen, _ = gen_oem_classes.expand(ref, pr, template=tpl[0], alone=tpl[1], omcc=omcc)
    except gen_oem_classes.Bad as e:
        raise Refused("model %s: %s" % (name, e))
    by = {}
    for e in gen:
        by.setdefault(e["class"], []).append(e)
    rest = []
    recs = {t["class"] for t in gen_oem_classes.load_tables(ref["file"], pr)["tables"]}
    for h in d.get("classes", []):
        c = h.get("class")
        if c not in by:
            # W1334 part M15 (W1422 L10; M11.6 (1)): beside a record of its class the table document states the class — where the
            # generator leaves the record out (its report says why), a model entry with attributes would be a second layout
            if "attrs" in h and c in recs:   # (lib_dist-mutant: hand_beside_record)
                raise Refused("model %s class %s: a class entry with attributes beside its OEM's table record of the class (which "
                              "compiles no entry of it — gen_oem_classes --report says why): the record states the class, one "
                              "statement a class — correct the table document, or take the attributes out" % (name, c))
            rest.append(h)
            continue
        extra = sorted(set(h) - OVERLAY_KEYS)
        if extra:
            raise Refused("model %s class %s: %s restate what its OEM's tables give (one way: only %s beside them)" % (
                name, c, ", ".join(extra), ", ".join(sorted(OVERLAY_KEYS - {"class", "name"}))))
        for e in by[c]:
            if e.get("known") is False:
                continue
            for k in ("refuse", "get_values", "service", "evidence"):
                if k in h:
                    e[k] = h[k]
            for s in h.get("sources", []):
                at = next((a for a in e["attrs"] if a["n"] == s.get("n")), None)
                if at is None:
                    raise Refused("model %s class %s: sources names attribute %s, which its OEM's layout lacks" % (
                        name, c, s.get("n")))
                at["source"] = s.get("source")
            for k in ("src", "note"):
                if k in h:
                    e[k] = h[k]
    out = {k: v for k, v in d.items() if k not in ("oem_tables", "oem_tables_src", "classes")}
    out["known_classes"] = {"v": known, "src": "generated from oem_tables %s (gen_oem_classes.py)" % ref["file"]}
    out["classes"] = sorted(rest + gen, key=lambda e: e["class"])
    # W1299 (the coordinator's decision on the export): the OEM's tables are LIBRARY data — the installed library holds them once,
    # as a block {id, sha256, label, known_classes, classes} the device names (installed() below); an owner's exported profile
    # names the block the same way and the import resolves it from the module's library. W1306 M1: named by the OEM BINARY's
    # own sha256 (the table document's `sha256` member: libmib's), never our transcription file's — a corrected or regenerated
    # transcription keeps every owner's profile importing; only a module without that binary's tables refuses
    sha = gen_oem_classes.load_tables(ref["file"], pr).get("sha256", "")
    if not (isinstance(sha, str) and len(sha) == 64 and all(ch in "0123456789abcdef" for ch in sha)):
        raise Refused("model %s: oem_tables/%s.json names no OEM binary sha256 (its `sha256` member)" % (name, ref["file"]))
    out["_oem_block"] = {"id": ref["file"], "sha256": sha, "label": label or ref["file"],
                         "known_classes": {"v": known}, "classes": sorted(gen, key=lambda e: e["class"])}
    modes = gen_oem_classes.compiled_modes(ref["file"], pr)   # W1344: the OEM's own modes (two or more), its classes name them
    if modes:
        out["_oem_block"]["modes"] = modes
    rules = gen_oem_classes.load_tables(ref["file"], pr).get("identify")
    if rules is not None:   # W1334 §5.4.1: the OEM's own rules beside its own modes (written by its front end)
        out["_oem_block"]["identify"] = identify_ok("oem_tables/%s.json" % ref["file"], rules, bool(modes))
    return out


def unread_names(e):
    """W1441 part FL (TASKS #867): the attribute numbers of table entry e whose `name` the daemon NEVER READS, so the unit's copy
    leaves it out — a RESTATEMENT of omcid's class (omcid_library.c, the arm "W1297: a RESTATEMENT": `attrs`, no `replaces`, no
    `known`, no `creatable` / `pm`, a class omcid models at the entry's `layout`) and an attribute omcid's class has at that
    layout, which the model names. That arm stores a `name` only for an attribute it APPENDS (omcid's class lacks it); every
    other attribute keeps omcid's own descriptor, so each reader of a name — omcid_cli.c attr_info (the CLI dump, the ubus
    mib.dump behind the LuCI MIB viewer, the logger's mib.log and `omng mib`) and the profile export (added attributes, classes
    of their own) — shows the model's text, never the table's. Every other entry — a class of its own, `replaces`, `known`
    false (a kept class's restatement included: left whole), a class omcid lacks — keeps every name. set() = none"""
    if not isinstance(e.get("attrs"), list) or e.get("replaces") or any(k in e for k in ("known", "creatable", "pm")):
        return set()
    omcid_model()
    names = _OMCID_NAMES.get((e.get("class"), e.get("layout", 1))) or {}
    return {a["n"] for a in e["attrs"] if isinstance(a, dict) and "name" in a and names.get(a.get("n"))}


def installed_table(t):
    """a table document as the unit gets it (W1441 part FL): t with every attribute name unread_names() gives left out — the
    same document for the daemon, ~180 KB less on the image (W1441_parts/FL.md (c))"""
    out = []
    for e in t.get("classes", []):
        drop = unread_names(e)
        if drop:
            e = dict(e, attrs=[{k: v for k, v in a.items() if k != "name"} if isinstance(a, dict) and a.get("n") in drop else a
                               for a in e["attrs"]])
        out.append(e)
    return dict(t, classes=out) if "classes" in t else t


def installed(doc):
    """the library as the unit reads it: (the index, [table documents], [compiled rows]). A model built on an OEM's tables
    names the table {id, sha256} and keeps only its own entries; the index lists each table once {id, sha256, label} (two
    models naming one must agree on it), each table its own document {id, sha256, known_classes, classes} (W1303); a model
    with rows names them (`mib_rows`: true) and they are a document of their own (W1334 §5.3 3b)"""
    blocks, mods, rows = {}, [], []
    for d in doc["models"]:
        if "_rows_doc" in d:
            rows.append(d["_rows_doc"])
            d = {k: v for k, v in d.items() if k != "_rows_doc"}
        b = d.get("_oem_block")
        if not b:
            mods.append(d)
            continue
        if b["id"] in blocks and dict(blocks[b["id"]], label=None) != dict(b, label=None):
            raise Refused("oem table %s: two models generate it differently (overlays)" % b["id"])
        if b["id"] in blocks:   # (W1334 §5.3: two models of one build name one table — the index keeps the first's label)
            b = blocks[b["id"]]
        if any(o["sha256"] == b["sha256"] and o["id"] != b["id"] for o in blocks.values()):
            raise Refused("oem table %s: another table document names the same OEM binary" % b["id"])
        blocks[b["id"]] = b
        own = [c for c in d["classes"] if c not in b["classes"]]
        e = {k: v for k, v in d.items() if k not in ("_oem_block", "known_classes", "classes")}
        e["oem_tables"] = {"id": b["id"], "sha256": b["sha256"]}
        if own:
            e["classes"] = own
        mods.append(_ordered(e, MODEL_ORDER))
    out = {"format": doc["format"], "devices": doc["devices"], "models": mods, "families": doc["families"]}
    if "fidelity_asks" in doc:   # (W1446 FL: the asks table, once)
        out["fidelity_asks"] = doc["fidelity_asks"]
    if blocks:
        out["oem_tables"] = [{k: blocks[i][k] for k in ("id", "sha256", "label")} for i in sorted(blocks)]
    return out, [installed_table({k: blocks[i][k] for k in ("id", "sha256", "modes", "identify", "known_classes", "classes")
                                  if k in blocks[i]}) for i in sorted(blocks)], rows


TABLE_DIR = "oem_tables"
DOC_DIRS = (TABLE_DIR, ROWS_DIR)   # the documents beside the index, each directory written whole by --out


def installed_files(doc):
    """{relative path: text} of what the package installs: personas.json, oem_tables/<sha256>.json and (W1334 §5.3 3b)
    mib_rows/<model id>.json"""
    index, tabs, rows = installed(doc)
    out = {"personas.json": text(index)}
    for t in tabs:
        out["%s/%s.json" % (TABLE_DIR, t["sha256"])] = text(t)
    for r in rows:
        out["%s/%s.json" % (ROWS_DIR, r["id"])] = text(r)
    return out


def views(doc):
    """the HOST TOOLS' view of a format-4 library (merge()'s, installed()'s or a unit's): one dict per device — its entry's
    members and its model's (the model's `id` and the entry's `model` dropped), the model's family by name. A view, never
    written: the unit reads the entry and the model apart"""
    mods = {m.get("id"): m for m in doc.get("models", [])}
    out = []
    for e in doc.get("devices", []):
        v = {k: x for k, x in e.items() if k != "model"}
        v.update({k: x for k, x in (mods.get(e.get("model")) or {}).items() if k != "id"})
        out.append(v)
    return out


def split_view(v):
    """views()'s inverse for ONE device dict: (its entry, its model) — the entry its own keys (DEVICE_KEYS) naming the model,
    the model every other member under the device's name as its id"""
    e = {k: x for k, x in v.items() if k in DEVICE_KEYS + ("fidelity",)}   # (W1446 FL: compiled, never a source key)
    m = {k: x for k, x in v.items() if k not in DEVICE_KEYS + ("fidelity",) and k != "id"}
    e["model"] = v["name"]
    return e, dict({"id": v["name"]}, **m)


def device_views(pr=HERE):
    """the devices of devices.d as the library holds them (each with its model laid in; no table expanded) — gen_labels.py's
    view of the boxes a device already is"""
    devs, models, _, eg = source(pr, labels=False)
    engines = {e["name"]: e for e in eg}
    out = []
    for d in devs:
        e, m = lower_device(d, models[d["model"]], engines, "model %s" % d["model"], pr)
        out += views({"devices": [e], "models": [m]})
    return out


def _shape_of(mod, pr):
    """a compiled model's statements an OLT can tell apart: everything but its id, its provenance texts, the version cells and
    the table document's file (its members instead: _tables_core) — W1462 FV2 refusal (iii)"""
    import gen_oem_classes

    def strip(x):
        if isinstance(x, dict):
            return {k: strip(v) for k, v in x.items() if not is_text(k)}
        if isinstance(x, list):
            return [strip(v) for v in x]
        return x
    s = strip({k: v for k, v in mod.items() if k not in ("id", "oem_tables", "_rows_doc")})
    if isinstance(s.get("cells"), dict):
        s["cells"] = {k: v for k, v in s["cells"].items() if k not in VERSION_CELLS}
    elif isinstance(s.get("cells"), list):
        s["cells"] = [c for c in s["cells"] if not (isinstance(c, dict) and c.get("id") in VERSION_CELLS)]
    t = (mod.get("oem_tables") or {}).get("file")
    try:
        s["_tables"] = _tables_core(gen_oem_classes.load_tables(t, pr)) if t else None
    except gen_oem_classes.Bad:
        s["_tables"] = t
    rd = mod.get("_rows_doc")
    s["_rows"] = strip({k: v for k, v in rd.items() if k not in ("id",)}) if isinstance(rd, dict) else None
    return json.dumps(s, sort_keys=True, ensure_ascii=False)


def builds_dup_ok(entries, mods, pr=HERE):
    """W1462 FV2 refusal (iii): two models of ONE device (its base and its build variants) whose compiled statements differ only
    in the version cells — a version-only build is listed in the base's mib.builds"""
    by = {m["id"]: m for m in mods}
    dev = {d["name"]: d for d in entries}
    for e in entries:
        seen = {}
        for x in e.get("builds") or []:
            mid = (dev.get(x["name"]) or {}).get("model")
            if mid not in by:
                continue
            k = _shape_of(by[mid], pr)
            if k in seen:
                raise Refused("device %s: builds %s and %s compile to the same statements but for the version cells — a "
                              "version-only build is listed in the base's mib.builds, never a model of its own (iii)" % (
                                  e["name"], seen[k], x["build"]))
            seen[k] = x["build"]


def merge(pr=HERE):
    """the library with its provenance: {"format": 4, "devices": [entries], "models", "families"} — every model ITS OWN
    statements, every family its own (W1334 §5.5 THE COMPILE RULE)"""
    devs, models, labels, eg = source(pr)
    engines = {e["name"]: e for e in eg}
    table_versions_ok(models.values(), pr)   # (W1334 part M28: a masked table document compiles at ONE version)
    tpls = table_templates(models.values(), pr)   # (W1334 part M2: one table document, one set of entries — its models' union)
    entries, mods = [], []
    for d in devs:
        src = models[d["model"]]
        e, m = lower_device(d, src, engines, "model %s" % d["model"], pr, tpls)
        entries.append(e)
        mods.append(oem_expand(m, d.get("label"), pr, tpls.get((src.get("tables") or {}).get("document")), stated_omcc(src)))
    for d in labels:
        e, m = lower_label(d, engines, "label device %s" % d["name"])
        entries.append(e)
        mods.append(m)
    ids = [m["id"] for m in mods]
    if len(set(ids)) != len(ids):
        raise Refused("two models with the id %s" % next(i for i in ids if ids.count(i) > 1))
    out = {"format": FORMAT, "devices": entries, "models": mods, "families": [lower_engine(e) for e in eg]}
    builds_dup_ok(entries, mods, pr)   # (W1462 FV2 refusal (iii))
    fid = fidelity_of(pr)   # (W1446 FL: each device's fidelity entry, the asks table once)
    if fid is not None:
        names = {e["name"] for e in entries}
        stale = sorted(set(fid["devices"]) - names)
        if stale:
            raise Refused("fidelity.json names device(s) the library does not hold: %s" % ", ".join(stale))
        for e in entries:
            if e["name"] in fid["devices"]:
                e["fidelity"] = fid["devices"][e["name"]]
        out["fidelity_asks"] = fid["asks"]
    loader_texts_check(out, pr)   # W1334 part M6 (iii): every text the loader reads into a fixed buffer, by its own number
    return out


# W1446 FL (TASKS #871): THE FIDELITY OF A MODEL — tools/corpus/fidelity.json (I1, written by tools/corpus/fidelity.py: never by
# hand) compiled into each device entry it names as a compact `fidelity` {g, l, s, k, i, u, z, ua, asks} and the asks ONCE at the
# index's top (`fidelity_asks` {ID: {where, family, cmds, doc}}: a device lists ids; the asks' texts are the pages' strings). A
# device the file does not name gets none (fidelity_missing says which). A source tree other than this one (the synthetic library
# of test/) reads its own fidelity.json, if it holds one
FIDELITY = os.path.join(HERE, "..", "..", "tools", "corpus", "fidelity.json")
FID_LINES = ("none", "runs", "matched")
FID_SOURCES = ("recording", "firmware", "display", "text", "identity")
FID_WHERE = ("original", "module")
FID_UA_MAX, FID_ASKS_MAX, FID_CMDS_MAX = 40, 3, 8   # (omcid_persona.h OMCID_FID_UA_MAX / _ASKS_MAX / _CMDS_MAX)
FID_FAMILY_MAX, FID_TABLE_MAX = 48, 64   # (omcid_library.c fid_asks_of: an ask's family text, the asks a library holds)
# the I1 member of the FOURTH count, "the unit's own or live" (part FT3: its record names it) -> the compact key `p`. None = the file
# states none yet: the entry carries no `p` and the documents show null
FID_P_MEMBER = "unit_own"
# the members of a fidelity.json device / ask the compiler KNOWINGLY leaves out of the library (no reader on the unit: FT's fixed-byte
# measure and the line's evidence are ours, the sessions' names are testers'). Any other member is REFUSED by name, so a member a
# new FT adds (the fourth count) cannot be dropped silently: map it here, or to FID_P_MEMBER
FID_DEV_COMPILED = ("grade", "line", "source", "known", "inferred", "unknown", "zero_bytes", "unknown_attrs", "asks")
FID_DEV_LEFT = ("fixed_bytes", "fixed_equal", "fixed_differs", "fixed_differs_attrs", "line_sessions", "line_why")
FID_ASK_COMPILED = ("where", "family", "cmds", "doc", "private")
FID_ASK_LEFT = ("settles",)
_FID_ATTR = re.compile(r"^[1-9][0-9]{0,4}\.([1-9][0-9]?|[a-z][a-z_]{0,10})$")


def _fid_attr_ok(x):
    """a decision value of `ua` as the loader takes it (omcid_library.c fid_coord_ok) — tools/corpus/decision_values.py's KEY:
    CLASS.ATTR (a class 1-65535, an attribute 1-16), or CLASS.WORD for a value that is no one attribute (`262.in_use`: which
    T-CONTs the upload shows in use)"""
    if not isinstance(x, str) or not _FID_ATTR.match(x):
        return False
    c, a = x.split(".")
    return int(c) <= 65535 and (not a.isdigit() or int(a) <= 16)
_FID_ID = re.compile(r"^[a-z0-9][a-z0-9_.-]{0,31}$")


def fidelity_path(pr=HERE):
    return FIDELITY if pr == HERE else os.path.join(pr, "fidelity.json")


def fidelity_of(pr=HERE):
    """the fidelity document of source tree pr, checked and compacted -> {"devices": {name: entry}, "asks": {id: ask}}, or None
    (no file). Refused on the first rule it breaks"""
    path = fidelity_path(pr)
    if not os.path.isfile(path):
        return None
    try:
        doc = json.load(open(path, encoding="utf-8"))
    except ValueError as e:
        raise Refused("fidelity.json: not JSON (%s)" % e)
    if not isinstance(doc, dict) or doc.get("format") != 1 or not isinstance(doc.get("devices"), dict) or \
            not isinstance(doc.get("asks"), dict):
        raise Refused("fidelity.json: {format: 1, devices: {...}, asks: {...}}")
    asks = {}
    for aid, a in sorted(doc["asks"].items()):
        w = "fidelity.json ask %s" % aid
        if not _FID_ID.match(aid) or not isinstance(a, dict):
            raise Refused("%s: an ask id is [a-z0-9_.-], 1-32 characters, its entry an object" % w)
        cmds = a.get("cmds")
        if a.get("where") not in FID_WHERE or not isinstance(a.get("family"), str) or not a["family"] or \
                len(a["family"].encode("utf-8")) > FID_FAMILY_MAX or \
                not isinstance(cmds, list) or not 1 <= len(cmds) <= FID_CMDS_MAX or \
                not all(isinstance(c, str) and c and len(c) <= 200 for c in cmds) or \
                not isinstance(a.get("doc"), str) or not _FID_ID.match(a["doc"]):
            raise Refused("%s: where original|module, family (1-%d bytes), cmds [1-%d texts of at most 200], doc a slug" % (
                w, FID_FAMILY_MAX, FID_CMDS_MAX))
        extra = sorted(set(a) - set(FID_ASK_COMPILED) - set(FID_ASK_LEFT))
        if extra or not isinstance(a.get("private", False), bool):
            raise Refused("%s: %s" % (w, "private is true | false" if not extra else
                                      "member(s) %s neither compiled nor knowingly left (lib_dist.py FID_ASK_*)" % ", ".join(extra)))
        # (private: the ask's output carries the unit's serial or a credential — handed over as a FILE, never pasted: the pages)
        asks[aid] = {"where": a["where"], "family": a["family"], "cmds": list(cmds), "doc": a["doc"],
                     "private": a.get("private", False)}
    devs = {}
    for name, d in sorted(doc["devices"].items()):
        w = "fidelity.json device %s" % name
        if not isinstance(d, dict):
            raise Refused("%s: an object" % w)
        extra = sorted(set(d) - set(FID_DEV_COMPILED) - set(FID_DEV_LEFT) - ({FID_P_MEMBER} if FID_P_MEMBER else set()))
        if extra:
            raise Refused("%s: member(s) %s neither compiled nor knowingly left (lib_dist.py FID_DEV_* / FID_P_MEMBER)" % (
                w, ", ".join(extra)))
        nums = [d.get(k) for k in ("known", "inferred", "unknown", "zero_bytes")]
        pv = d.get(FID_P_MEMBER) if FID_P_MEMBER else None
        if pv is not None and (not isinstance(pv, int) or isinstance(pv, bool) or not 0 <= pv <= 65535):
            raise Refused("%s: %s (the unit's own or live count) is 0-65535" % (w, FID_P_MEMBER))
        if d.get("grade") not in (1, 2, 3) or d.get("line") not in FID_LINES or d.get("source") not in FID_SOURCES or \
                not all(isinstance(n, int) and not isinstance(n, bool) and 0 <= n <= 65535 for n in nums):
            raise Refused("%s: grade 1-3, line %s, source %s, known / inferred / unknown / zero_bytes 0-65535" % (
                w, "|".join(FID_LINES), "|".join(FID_SOURCES)))
        ua, ak = d.get("unknown_attrs", []), d.get("asks", [])
        if not isinstance(ua, list) or len(ua) > FID_UA_MAX or not all(_fid_attr_ok(x) for x in ua) or \
                len(set(ua)) != len(ua):
            raise Refused("%s: unknown_attrs is at most %d distinct CLASS.ATTR or CLASS.WORD (a class 1-65535, an attribute "
                          "1-16, a word of a-z and _ up to 11)" % (w, FID_UA_MAX))
        if not isinstance(ak, list) or len(ak) > FID_ASKS_MAX or len(set(ak)) != len(ak) or not all(x in asks for x in ak):
            raise Refused("%s: asks is at most %d distinct ids of the asks table" % (w, FID_ASKS_MAX))
        devs[name] = {"g": d["grade"], "l": d["line"], "s": d["source"], "k": nums[0], "i": nums[1], "u": nums[2]}
        if pv is not None:
            devs[name]["p"] = pv
        devs[name].update({"z": nums[3], "ua": list(ua), "asks": list(ak)})
    used = {x for v in devs.values() for x in v["asks"]}
    if len(used) > FID_TABLE_MAX:
        raise Refused("fidelity.json: the devices name %d asks; a library holds at most %d" % (len(used), FID_TABLE_MAX))
    return {"devices": devs, "asks": {k: v for k, v in asks.items() if k in used}}


def fidelity_missing(doc):
    """the device names of a merged library that carry no fidelity entry (where the library holds a fidelity table)"""
    return sorted(e["name"] for e in doc.get("devices", []) if "fidelity" not in e)


def dist(x):
    """x without a provenance text at any depth"""
    if isinstance(x, dict):
        return {k: dist(v) for k, v in x.items() if not is_text(k)}
    if isinstance(x, list):
        return [dist(v) for v in x]
    return x


def text(doc):
    return json.dumps(dist(doc), ensure_ascii=False, separators=(",", ":")) + "\n"


def texts_in(x, path="$"):
    """every provenance key left at any depth: [path]"""
    out = []
    if isinstance(x, dict):
        for k, v in x.items():
            if is_text(k):
                out.append("%s.%s" % (path, k))
            out += texts_in(v, "%s.%s" % (path, k))
    elif isinstance(x, list):
        for i, v in enumerate(x):
            out += texts_in(v, "%s[%d]" % (path, i))
    return out


def take_texts(doc, devs, models):
    """[(device, take)] whose compiled taken fact does not carry its model's own `<take>_src` (W1334 §5.1 C1)"""
    mod = {d["name"]: models.get(d.get("model")) for d in devs}
    out = []
    for e in views(doc):
        m = mod.get(e.get("name"))
        for k in ((m or {}).get("engine") or {}).get("takes") or []:
            if k == "answers":
                got = e.get("unsupported_src")
            elif k == "known_classes":
                got = (e.get(k) or {}).get("src")
            else:
                got = (e.get("policy") or {}).get(k + "_src")
            if got != m.get(k + "_src"):
                out.append((e["name"], k))
    return out


# -------------------------------------------------------------------------------------------------------------- the selftest
def selftest():
    """each planted fault must be refused; the controls must pass"""
    bad = 0
    with tempfile.TemporaryDirectory(prefix="lib_dist.") as t:
        def fresh():
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            os.mkdir(p)
            for f in ("engines.json", "labels.json"):
                shutil.copy(os.path.join(HERE, f), p)
            for sub in ("devices.d", "models", "persona", "oem_tables"):
                shutil.copytree(os.path.join(HERE, sub), os.path.join(p, sub))
            return p

        def edit(p, rel, fn):
            path = os.path.join(p, rel)
            d = json.load(open(path, encoding="utf-8"))
            fn(d)
            json.dump(d, open(path, "w", encoding="utf-8"))

        def pick(p, sub, want):
            docs = [(f, json.load(open(os.path.join(p, sub, f)))) for f in sorted(os.listdir(os.path.join(p, sub)))]
            for f, d in docs:
                # (W1462 FV2: a delta document and a device with builds plant no other fault)
                if "base" in d or d.get("builds"):
                    continue
                if want(d):
                    return "%s/%s" % (sub, f)
            raise Refused("no %s entry to plant the fault in" % sub)

        def model(p, want):
            return pick(p, "models", want)

        def first_dev(p):
            return sorted(os.listdir(os.path.join(p, "devices.d")))[0]

        def rename_first(p, to, name):
            os.rename(os.path.join(p, "devices.d", first_dev(p)), os.path.join(p, "devices.d", to))
            if name:
                edit(p, "devices.d/" + to, lambda d: d.__setitem__("name", name))

        def label_twin(p):
            src = json.load(open(os.path.join(p, model(p, lambda m: _box(m.get("identity"))))))
            edit(p, "labels.json", lambda d: d["devices"][0].__setitem__(
                "identity", {c: {"text": src["identity"][c]["text"]} for c in ("256.1", "257.1")}))

        def takes(m):
            return (m.get("engine") or {}).get("takes") or []

        def twin_device(p):
            shutil.copy(os.path.join(p, "devices.d", first_dev(p)), os.path.join(p, "devices.d", "twin.json"))
            edit(p, "devices.d/twin.json", lambda d: (d.__setitem__("name", "twin"), d.pop("match", None)))

        def first_slot(m):
            return next((s for s, _ in SLOTS if s in takes(m)), None)

        def leavable(p, m, stated):
            """W1334 part O4b: the first LEAVES_KINDS kind m's family states (stated) / does not state, that m does not take"""
            fam = fam_of(p, m)
            if not fam:
                return None
            tk = {TAKE_KIND.get(t) for t in takes(m)}
            return next((k for k in LEAVES_KINDS if fam_states(fam, k) == stated and k not in tk), None)

        def leaves_control(p):
            """the control: it compiles, and the compiled model carries `leaves` (the loader's member)"""
            f = model(p, lambda m: leavable(p, m, True))
            mm = json.load(open(os.path.join(p, f)))
            k = leavable(p, mm, True)
            edit(p, f, lambda m: m["engine"].update(leaves=[k], leaves_src="the control's own evidence"))
            got = [x for x in merge(p)["models"] if x["id"] == mm["id"]]
            if not got or got[0].get("leaves") != [k]:
                raise Refused("the control's compiled model does not carry leaves [%s]: %r" % (k, got and got[0].get("leaves")))

        def fam_of(p, m):
            return {e["name"]: e for e in json.load(open(os.path.join(p, "engines.json")))["engines"]}.get(
                (m.get("engine") or {}).get("family"), {})

        def mib_line(p, cls_of, new, want=lambda m: "file" in m["mib"]):
            f = model(p, want)
            name = json.load(open(os.path.join(p, f)))["mib"]["file"]
            path = os.path.join(p, "persona", name)
            lines = open(path, encoding="utf-8").read().splitlines(True)
            for i, ln in enumerate(lines):
                if ln.startswith(cls_of):
                    lines[i] = new(ln)
            open(path, "w", encoding="utf-8").write("".join(lines))

        cases = [
            ("control: the source as committed", lambda p: None, False),
            ("a device named x_… (the owner's local prefix)", lambda p: rename_first(p, "x_planted.json", "x_planted"), True),
            ("a label device named x_…", lambda p: edit(p, "labels.json", lambda d: d["devices"][0].__setitem__(
                "name", "x_label")), True),
            ("a device file whose name is not its device's", lambda p: rename_first(p, "renamed.json", None), True),
            ("an engine named like a device", lambda p: edit(p, "engines.json", lambda d: d["engines"][0].__setitem__(
                "name", first_dev(p)[:-5])), True),
            ("a model naming an engine the library lacks", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m["engine"].__setitem__("family", "nosuch")), True),
            ("a label device that is a box devices.d already holds", label_twin, True),
            ("a MIB text no model names", lambda p: open(os.path.join(p, "persona", "orphan.ini"), "w").close(), True),
            ("a MIB text a model names, not shipped", lambda p: edit(
                p, model(p, lambda m: "file" in m["mib"]), lambda m: m["mib"].__setitem__("file", "absent.ini")), True),
            # W1297: a model whose classes come from its OEM's tables
            ("a hand layout of a class the OEM's tables give (one way)", lambda p: edit(
                p, model(p, lambda m: "tables" in m), lambda m: m.setdefault("classes", []).append(
                    {"class": 65297, "attrs": [{"n": 1, "size": 1, "access": "RW"}]})), True),
            ("known_classes beside tables", lambda p: edit(
                p, model(p, lambda m: "tables" in m), lambda m: m.__setitem__("known_classes", {"v": [2]})), True),
            ("sources naming an attribute the OEM's layout lacks", lambda p: edit(
                p, model(p, lambda m: "tables" in m), lambda m: m.setdefault("classes", []).append(
                    {"class": 65300, "sources": [{"n": 12, "source": "gem.rx_frames.sum"}]})), True),
            ("tables naming no table document", lambda p: edit(
                p, model(p, lambda m: "tables" in m), lambda m: m["tables"].__setitem__("document", "nosuch")), True),
            # W1334: one home per fact
            ("a device entry stating a value the OLT reads (omcc)", lambda p: edit(
                p, "devices.d/" + first_dev(p), lambda d: d.__setitem__("omcc", 160)), True),
            ("a device naming no model document", lambda p: edit(
                p, "devices.d/" + first_dev(p), lambda d: d.__setitem__("model", "nosuch")), True),
            ("a model no device names", lambda p: (shutil.copy(os.path.join(p, model(p, lambda m: "file" not in m["mib"] and "tables"
                                                                                    not in m)),
                                                               os.path.join(p, "models", "idle.json")),
                                                   edit(p, "models/idle.json", lambda m: m.__setitem__("id", "idle"))), True),
            ("a model whose id is not its file's name", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m.__setitem__("id", "other")), True),
            ("a family fact copied into the model that takes it", lambda p: edit(
                p, model(p, lambda m: "known_classes" in takes(m)), lambda m: m.__setitem__("known_classes", {"v": [2]})),
             True),
            ("a model taking a fact its engine does not hold", lambda p: edit(
                p, model(p, lambda m: "tables" not in m and "known_classes" not in m and "known_classes" not in takes(m)),
                lambda m: (m["engine"].__setitem__("takes", ["known_classes"]),
                           m["engine"].__setitem__("family", "lantiq"))), True),
            ("a model without a CORE cell (7.1.1)", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m["identity"].pop("7.1.1")), True),
            ("a cell in two states", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m["identity"].__setitem__("256.2", {"text": "V1", "per_unit": "x"})),
             True),
            ("an identity member outside the cells (label_values)", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m.__setitem__("label_values", {"sw_version": "V1"})), True),
            ("a model without a service point", lambda p: edit(
                p, model(p, lambda m: True), lambda m: m.pop("service_point")), True),
            ("a service point of a class that is no UNI", lambda p: edit(
                p, model(p, lambda m: "class" in m["service_point"]), lambda m: m["service_point"].__setitem__("class", 12)),
             True),
            # W1334 §5.5 THE MIB FILLER: a text repeats no identity — a value in any of its five identity fields is refused
            ("a MIB text with a value in an identity field (the OMCC version)", lambda p: mib_line(
                p, "257 0 ", lambda ln: ln.replace(" 0x", " 0x7", 1)), True),
            ("a MIB text with a value in an identity field (the vendor id)", lambda p: mib_line(
                p, "256 0 ", lambda ln: ln.replace("256 0 \\0\\0\\0\\0 ", "256 0 ALCL ", 1)), True),
            ("a MIB text without a line of the service point's class", lambda p: (
                mib_line(p, "11 ", lambda ln: "# " + ln), mib_line(p, "329 ", lambda ln: "# " + ln)), True),
            # W1334 §5.5: the cells are the carrier — a model without a MIB text states its product code (the control)
            ("a product code cell on a model with no MIB text", lambda p: edit(
                p, model(p, lambda m: "file" not in m["mib"]), lambda m: m["identity"].__setitem__("257.3", {"v": 340})), False),
            # W1344: the named modes — one carrier, the names a MIB text and its not-known modes use
            ("modes beside the table document's (one carrier)", lambda p: edit(
                p, model(p, lambda m: (m.get("tables") or {}).get("document") == "cig_3FE49717AOCK38"),
                lambda m: m.__setitem__("modes", [{"name": "a", "when": {"olt_vendor": "ALCL"}}, {"name": "b"}])), True),
            ("a model's modes: one mode only", lambda p: edit(
                p, model(p, lambda m: "modes" in m), lambda m: m.__setitem__("modes", m["modes"][-1:])), True),
            ("a model's modes: the last with a condition", lambda p: edit(
                p, model(p, lambda m: "modes" in m), lambda m: m["modes"][-1].__setitem__("when", {"olt_vendor": "HWTC"})),
             True),
            ("a model's modes: a mode with std_types (the table document's member)", lambda p: edit(
                p, model(p, lambda m: "modes" in m), lambda m: m["modes"][0].__setitem__("std_types", [0])), True),
            ("mib.modes naming a mode the model lacks", lambda p: edit(
                p, model(p, lambda m: (m.get("mib") or {}).get("modes")), lambda m: m["mib"]["modes"].__setitem__(
                    "nosuch", {"not_known": "x"})), True),
            ("a MIB text section naming a mode the model lacks", lambda p: mib_line(
                p, "[mode alu]", lambda ln: "[mode alcl]\n", lambda m: "modes" in m and "file" in m["mib"]), True),
            ("a MIB text section in the old OLT form", lambda p: mib_line(
                p, "[mode alu]", lambda ln: "[olt_vendor ALCL]\n", lambda m: "modes" in m and "file" in m["mib"]), True),
            ("an engine's mode naming no condition", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "modes" in e)["modes"][0].__setitem__("when", {})),
             True),
            # W1334 §5.4.1 (part I1): `identify` — beside the modes of the document that states them, the loader's rule shape
            ("an engine's identify without its modes", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "identify" in e).pop("modes")), True),
            ("an identify rule on OLT-G's Set (the module's own rule)", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "identify" in e)["identify"][0].__setitem__(
                    "on", {"set": 131})), True),
            ("two identify rules on one request", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "identify" in e)["identify"].append(
                    dict(next(e for e in d["engines"] if "identify" in e)["identify"][0]))), True),
            ("an identify rule's vendor of three characters", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "identify" in e)["identify"][0].__setitem__(
                    "as", {"vendor": "HWT"})), True),
            ("an identify rule's while another word", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if "identify" in e)["identify"][0].__setitem__(
                    "while", "identified")), True),
            ("a model's identify beside its table document's modes (one carrier)", lambda p: edit(
                p, model(p, lambda m: (m.get("tables") or {}).get("document") == "cig_3FE49717AOCK38"),
                lambda m: m.__setitem__("identify", [{"on": {"set": 262}, "as": {"vendor": ""}}])), True),
            ("control: a model's identify beside its own modes", lambda p: edit(
                p, model(p, lambda m: "modes" in m), lambda m: m.__setitem__("identify", [
                    {"on": {"create": 266}, "while": "unidentified", "as": {"vendor": ""}}])), False),
            ("a table document's identify beside one mode (no modes compiled)", lambda p: edit(
                p, "oem_tables/mitrastar_100XNT0b23_4.json", lambda d: d.__setitem__("identify", [
                    {"on": {"set": 262}, "as": {"vendor": ""}}])), True),
            ("control: a table document's identify beside its two modes", lambda p: edit(
                p, "oem_tables/cig_3FE49717AOCK38.json", lambda d: d.__setitem__("identify", [
                    {"on": {"set": 262}, "while": "unidentified", "as": {"vendor": ""}}])), False),
            # W1334 §5.6 (part O4b): a model's `leaves` — a fact its family states, never one it takes, with its own evidence
            ("a model leaving a fact its family does not state", lambda p: edit(
                p, model(p, lambda m: leavable(p, m, False)), lambda m: m["engine"].update(
                    leaves=[leavable(p, m, False)], leaves_src="planted")), True),
            ("a model leaving a fact it takes (its class set)", lambda p: edit(
                p, model(p, lambda m: "known_classes" in takes(m)), lambda m: m["engine"].update(
                    leaves=["known_classes"], leaves_src="planted")), True),
            ("a model leaving the policy whose slot it takes", lambda p: edit(
                p, model(p, lambda m: first_slot(m)), lambda m: m["engine"].update(leaves=["policy"], leaves_src="planted")), True),
            ("a model leaving a fact with no leaves_src", lambda p: edit(
                p, model(p, lambda m: leavable(p, m, True)), lambda m: m["engine"].update(leaves=[leavable(p, m, True)])), True),
            ("a model leaving one fact twice", lambda p: edit(
                p, model(p, lambda m: leavable(p, m, True)), lambda m: m["engine"].update(
                    leaves=[leavable(p, m, True)] * 2, leaves_src="planted")), True),
            ("a model leaving a kind no family states (instances)", lambda p: edit(
                p, model(p, lambda m: leavable(p, m, True)), lambda m: m["engine"].update(
                    leaves=["instances"], leaves_src="planted")), True),
            ("control: a model leaving a fact its family states and it does not take, with its evidence", leaves_control, False),
            # W1334 §5.1 C1 (W1343 M1): a take carries the model's own evidence
            ("a take whose <fact>_src is deleted (answers)", lambda p: edit(
                p, model(p, lambda m: "answers" in takes(m)), lambda m: m.pop("answers_src")), True),
            ("a take whose <fact>_src is deleted (known_classes)", lambda p: edit(
                p, model(p, lambda m: "known_classes" in takes(m)), lambda m: m.pop("known_classes_src")), True),
            # W1334 §5.1 C2 (W1343 S2), §5.5's vocabulary: a fact is held once — refused in the source
            ("a taken slot stated again by the model", lambda p: edit(
                p, model(p, lambda m: first_slot(m)), lambda m: m.setdefault("policy", {}).__setitem__(
                    first_slot(m), fam_policy(fam_of(p, m))[first_slot(m)])), True),
            ("a family fact copied into a model (a slot equal to its family's, not taken)", lambda p: edit(
                p, model(p, lambda m: "get_undefined" in takes(m)),
                lambda m: (m["engine"].__setitem__("takes", [k for k in takes(m) if k != "get_undefined"]),
                           m.setdefault("policy", {}).__setitem__("get_undefined",
                                                                  fam_policy(fam_of(p, m))["get_undefined"]))), True),
            ("the family's answers stated as unsupported, not taken", lambda p: edit(
                p, model(p, lambda m: "answers" in takes(m)),
                lambda m: (m["engine"].__setitem__("takes", [k for k in takes(m) if k != "answers"]),
                           m.__setitem__("unsupported", ANSWERS_AS[fam_of(p, m)["answers"]["v"]]))), True),
            ("the family's class set stated, not taken", lambda p: edit(
                p, model(p, lambda m: "known_classes" in takes(m)),
                lambda m: (m["engine"].__setitem__("takes", [k for k in takes(m) if k != "known_classes"]),
                           m.__setitem__("known_classes", {"v": list(fam_of(p, m)["known_classes"]["v"])}))), True),
            ("a take whose <slot>_src is deleted", lambda p: edit(
                p, model(p, lambda m: "unknown_class" in takes(m)), lambda m: m.pop("unknown_class_src")), True),
            ("control: a PROPER part of the family's slots taken (the model's evidence confirms that part)",
             lambda p: edit(p, model(p, lambda m: "unknown_class" in takes(m) and "absent_instance" in takes(m)),
                            lambda m: (m["engine"].__setitem__("takes", [k for k in takes(m) if k != "absent_instance"]),
                                       m.pop("absent_instance_src"))), False),
            # W1334 §5.5: the typed policy — its words, a model's rule, what a family may state, one key one evidence
            ("a policy slot word outside its vocabulary", lambda p: edit(
                p, model(p, lambda m: "policy" in m), lambda m: m["policy"].__setitem__("get_undefined", "7")), True),
            ("a policy item that is no slot (an r683 quirk word)", lambda p: edit(
                p, model(p, lambda m: "policy" in m), lambda m: m["policy"].__setitem__("unknown_class_4", "on")), True),
            ("a behaviour the vocabulary lacks", lambda p: edit(
                p, model(p, lambda m: "policy" in m), lambda m: m["policy"].__setitem__("behaviours", ["no_such_behaviour"])),
             True),
            ("unsupported outside its words (strict: r683's)", lambda p: edit(
                p, model(p, lambda m: "unsupported" in m), lambda m: m.__setitem__("unsupported", "strict")), True),
            ("unsupported in an engine (only a model states it)", lambda p: edit(
                p, "engines.json", lambda d: d["engines"][0].__setitem__("unsupported", "refuse")), True),
            ("a MIB in an engine (only a model states it)", lambda p: edit(
                p, "engines.json", lambda d: d["engines"][0].__setitem__("mib", {"file": "fgw6.ini"})), True),
            ("a refusal key under a confirmed and a provisional evidence in one layer", lambda p: edit(
                p, "engines.json", lambda d: next(e for e in d["engines"] if e.get("refusals")).__setitem__(
                    "refusals", next(e for e in d["engines"] if e.get("refusals"))["refusals"] + [
                        dict(next(e for e in d["engines"] if e.get("refusals"))["refusals"][0], evidence="model"),
                        dict(next(e for e in d["engines"] if e.get("refusals"))["refusals"][0], evidence="provisional")])),
             True),
            ("a model named by two devices", twin_device, True),
            # W1443 PF: the owner's consent in data — refused on a device only a name chooses, and in another form
            ("provisional_in_force on a device that is not automatic", lambda p: edit(
                p, pick(p, "devices.d", lambda d: not d.get("match")), lambda d: d.__setitem__(
                    "provisional_in_force", {"by": "owner", "date": "2026-12-02", "src": "w"})), True),
            ("provisional_in_force not by the owner", lambda p: edit(
                p, pick(p, "devices.d", lambda d: automatic(d)), lambda d: d.__setitem__(
                    "provisional_in_force", {"by": "the coordinator", "date": "2026-12-02", "src": "w"})), True),
        ]
        for why, plant, must_refuse in cases:
            p = fresh()
            try:
                plant(p)
                doc = merge(p)
                refused, txt = False, "%d devices, %d models, %d families" % (len(doc["devices"]), len(doc["models"]),
                                                                              len(doc["families"]))
            except Refused as e:
                refused, txt = True, str(e)
            ok = refused == must_refuse
            bad += not ok
            print("  %-6s %s: %s" % ("PASS" if ok else "FAIL", why, txt[:170]))
        doc = merge()
        files = installed_files(doc)
        index = json.loads(files["personas.json"])
        tabs = [json.loads(v) for k, v in files.items() if k.startswith(TABLE_DIR + "/")]   # (the TABLE documents alone)
        ok = bool(tabs) and all(set(e) == {"id", "sha256", "label"} for e in index.get("oem_tables", [])) and \
            all("oem_tables/%s.json" % t["sha256"] in files and t["classes"] for t in tabs) and \
            not any("known_classes" in e or "classes" in e for e in index.get("oem_tables", []))
        bad += not ok
        print("  %-6s the index names each OEM table {id, sha256, label}; each table is its own document (%d, %d KB index)" % (
            "PASS" if ok else "FAIL", len(tabs), len(files["personas.json"]) // 1024))
        gone = ("label_values", "sw_images", "omcc", "tm_option", "product_code")
        ok = all("cells" in d and not any(k in d for k in gone) for d in index["models"]) and \
            all(set(f.get("cells") or {}) <= {"257.2"} and not any(k in f for k in gone) for f in index["families"])
        bad += not ok
        print("  %-6s ONE carrier of the identity: every model states `cells`, a family 257.2 at most, no member repeats one "
              "(%s)" % ("PASS" if ok else "FAIL", ", ".join(gone)))
        devs, models, _, eg = source()
        # W1334 §5.1 C2 (c): lift is the INVERSE of lower_device, takes included — every device of devices.d, lifted from its
        # library form (no texts: an export's entry and model), lowers back to that form, and the lifted model holds each family
        # fact once (_held_once: what C2 refused of the old lift). Positive control: the same models with their takes put back
        # as stated facts (the old lift's output) — at least one refused. A model's `leaves` is lifted too: one device of a
        # planted copy whose model leaves a fact of its family goes the same way round (no shipped model without rows leaves
        # one). A device whose model has ROWS is counted APART (W1334 §5.8 part M13): it is never lifted — below
        engines = {e["name"]: e for e in eg}
        pl = fresh()
        bases = {json.load(open(os.path.join(pl, "models", f))).get("base") for f in os.listdir(os.path.join(pl, "models"))}
        # (W1462 FV2: never the model a build variant is a delta of — the plant drops its mib.builds, which its device's default
        #  names)
        pf = model(pl, lambda m: leavable(pl, m, True) and (m.get("mib") or {}).get("file") and m.get("id") not in bases)
        # (W1443 GD: no shipped model with a family fact to leave is row-less any more — the planted copy's text model is
        #  taken WITHOUT its rows, which beside a text are presentation only: a row-less model, as the lift needs)
        edit(pl, pf, lambda m: [m["mib"].pop(k, None) for k in ("classes", "upload", "configuration", "builds", "evidence")])
        pmid = json.load(open(os.path.join(pl, pf)))["id"]
        edit(pl, pf, lambda m: m["engine"].update(leaves=[leavable(pl, m, True)], leaves_src="the planted copy's evidence"))
        pdevs, pmodels, _, _ = source(pl)
        rt_bad, n_takes, untaken_refused, n_lifted, n_leaves = [], 0, 0, 0, 0
        for dv, mods in [(x, models) for x in devs] + [(x, pmodels) for x in pdevs if x["model"] == pmid]:
            if has_rows(mods[dv["model"]].get("mib")):
                continue
            n_lifted += 1
            d0 = dist(list(lower_device(dv, mods[dv["model"]], engines, "model %s" % dv["model"])))
            n_leaves += bool(d0[1].get("leaves"))
            try:
                e0, m0 = json.loads(json.dumps(d0))
                e2, m2, _t = lift(e0, dict(m0, id=dv["name"]), "the selftest's lift", engines)
                eng2 = m2.get("engine", {})
                fam2 = engines.get(eng2.get("family"), {})
                _held_once("lifted %s" % dv["name"], m2, eng2, fam2)
                back = dist(list(lower_device(e2, m2, engines, "lifted %s" % dv["name"])))
                if [dict(back[0], model=d0[0]["model"]), dict(back[1], id=d0[1]["id"])] != list(d0):
                    rt_bad.append("%s: lowers back to another entry" % dv["name"])
            except (Refused, KeyError) as ex:
                rt_bad.append("%s: %s" % (dv["name"], ex))
                continue
            if eng2.get("takes"):
                n_takes += 1
                old = dict(m2, engine={k: v for k, v in eng2.items() if k != "takes"})
                for k in eng2["takes"]:
                    if k == "answers":
                        old["unsupported"] = ANSWERS_AS[fam2["answers"]["v"]]
                    elif k == "known_classes":
                        old["known_classes"] = {"v": list(fam2["known_classes"]["v"])}
                    elif k == "behaviours":
                        old.setdefault("policy", {})["behaviours"] = list(fam_policy(fam2)["behaviours"])
                    else:
                        old["policy"] = dict(old.get("policy") or {}, **{k: fam_policy(fam2)[k]})
                try:
                    _held_once("untaken %s" % dv["name"], old, old["engine"], fam2)
                except Refused:
                    untaken_refused += 1
        ok = not rt_bad and n_takes > 0 and untaken_refused == n_takes and n_leaves > 0
        bad += not ok
        print("  %-6s lift is lower_device's inverse, takes and leaves included: %d devices lifted and lowered back (%d leaving "
              "a fact of its family), %d with takes — each held once; the same %d with the takes stated again: %d refused%s" % (
                  "PASS" if ok else "FAIL", n_lifted, n_leaves, n_takes, n_takes, untaken_refused,
                  "" if not rt_bad else " — " + "; ".join(rt_bad[:4])))

        # a model with ROWS is not lifted (W1334 §5.8 part M13; W1410 H): every rows device — the shipped library's and the
        # synthetic one's, so the clause never runs on none — is refused by lift, by name, in the form a unit's index holds it
        # (`mib_rows`, its document apart). Mutant: a lift that drops the rows silently must be caught here
        def rows_lifts(lift_fn, refused):
            """(rows devices of the shipped library, of the synthetic one, refused by lift_fn naming the rows)"""
            per, named = [], 0
            for lib, pr in ((doc, HERE), (merge(SYNTH), SYNTH)):
                eng = {e["name"]: e for e in source(pr)[3]}
                mods = {m["id"]: m for m in lib["models"]}
                n = 0
                for e in lib["devices"]:
                    if not mods[e["model"]].get("mib_rows"):
                        continue
                    n += 1
                    unit = {k: v for k, v in dist(mods[e["model"]]).items() if k != "_rows_doc"}
                    try:
                        lift_fn(dist(e), dict(unit, id=e["name"]), "the selftest's lift", eng)
                    except refused as ex:
                        named += "MIB rows" in str(ex)
                per.append(n)
            return per[0], per[1], named
        n_ship, n_syn, named = rows_lifts(lift, Refused)
        ok = n_syn > 0 and named == n_ship + n_syn
        bad += not ok
        print("  %-6s a model with rows is not lifted: %d rows device(s) shipped, %d synthetic — %d refused by lift naming its "
              "rows" % ("PASS" if ok else "FAIL", n_ship, n_syn, named))
        src_ = open(os.path.abspath(__file__), encoding="utf-8").read()
        needle = "    if d.get(\"mib_rows\") or \"_rows_doc\" in d:\n        raise Refused("
        ok = src_.count(needle) == 1
        if ok:
            ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src_.replace(needle, "    d = {k: v for k, v in d.items() if k not in (\"mib_rows\", \"_rows_doc\")}\n"
                                              "    if False:\n        raise Refused("), "lib_dist_mutant", "exec"), ns)
            ms, my, mnamed = rows_lifts(ns["lift"], ns["Refused"])
            ok = ms + my == n_ship + n_syn and mnamed < ms + my
        bad += not ok
        print("  %-6s mutant 'lift drops the rows silently' seen by that clause" % ("PASS" if ok else "FAIL"))
        miss = take_texts(doc, devs, models)
        ok = not miss and any((m.get("engine") or {}).get("takes") for m in models.values())
        bad += not ok
        print("  %-6s every taken fact carries its model's own text (W1334 §5.1 C1)%s" % ("PASS" if ok else "FAIL",
                                                                                        "" if ok else ": %s" % miss[:4]))
        mut = json.loads(json.dumps(doc))
        hit = next((e for e in mut["models"] if "unsupported_src" in e and e.get("unsupported")), None)
        if hit:
            hit["unsupported_src"] = "the engine's answers (engines.json)"
        ok = bool(hit) and bool(take_texts(mut, devs, models))
        bad += not ok
        print("  %-6s mutant 'lower_device hands a taken fact another text' seen by that check" % ("PASS" if ok else "FAIL"))
        # W1334 §5.5.2 F1: the vocabulary is READ from its one home (common/profile_fields.h PROFILE_POLICY, through
        # tools/profile_fields_src.py) — a table read as nothing would let every policy word through unchecked
        ok = len(SLOTS) >= 4 and all(len(ws) >= 2 for _, ws in SLOTS) and len(VOCAB["behaviours"]) >= 5 and \
            "default" in VOCAB["unsupported"]
        bad += not ok
        print("  %-6s the policy vocabulary read from profile_fields.h: %d slots, %d behaviours, unsupported %s" % (
            "PASS" if ok else "FAIL", len(SLOTS), len(VOCAB["behaviours"]), " | ".join(VOCAB["unsupported"])))
        left = texts_in(json.loads(text(doc)))
        ok = not left and bool(texts_in(doc))
        bad += not ok
        print("  %-6s the written library carries no provenance text (%d in the source's view, %d written)" % (
            "PASS" if ok else "FAIL", len(texts_in(doc)), len(left)))
        ok = bool(texts_in(json.loads(json.dumps(doc, ensure_ascii=False))))   # the stripping skipped: the check must see it
        bad += not ok
        print("  %-6s mutant 'the stripping skipped' seen by the provenance check" % ("PASS" if ok else "FAIL"))
        # W1334 §5.5's mutant (a): the filler check taken out of a copy of this module — a text with a value in an identity
        # field then compiles, so the refusal cases above are what see it
        src = open(os.path.abspath(__file__), encoding="utf-8").read()
        needle = "        bad = ident_cells.check_filler(text, what)\n"
        ok = src.count(needle) == 1
        if ok:
            ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src.replace(needle, "        bad = []\n"), "lib_dist_mutant", "exec"), ns)
            pm = fresh()
            mib_line(pm, "256 0 ", lambda ln: ln.replace("256 0 \\0\\0\\0\\0 ", "256 0 ALCL ", 1))
            try:
                ns["merge"](pm)
            except ns["Refused"]:
                ok = False
        bad += not ok
        print("  %-6s mutant 'the filler check taken out' compiles a text holding a vendor id (seen by its refusal case)" % (
            "PASS" if ok else "FAIL"))
    # W1334 §5.8 part M1c (2): --out writes EVERY document directory — mib_rows/ holding one document per model of the index with
    # rows, EMPTY when none has (the package copies it whole); --check refuses a build that lacks it, takes it back once written
    with tempfile.TemporaryDirectory(prefix="lib_dist_dirs.") as t:
        idx, rdir = os.path.join(t, "personas.json"), os.path.join(t, ROWS_DIR)
        with open(os.devnull, "w") as quiet:
            so, sys.stdout = sys.stdout, quiet
            try:
                rc_out = main(["--out", idx])
                nrow = sum(1 for m in json.load(open(idx, encoding="utf-8")).get("models", []) if m.get("mib_rows") is True)
                laid = os.path.isdir(rdir) and sorted(os.listdir(rdir)) == sorted(
                    "%s.json" % m["id"] for m in json.load(open(idx, encoding="utf-8"))["models"] if m.get("mib_rows") is True)
                shutil.rmtree(rdir, ignore_errors=True)
                rc_gone = main(["--check", idx])
                rc_again = main(["--out", idx])
                rc_back = main(["--check", idx])
            finally:
                sys.stdout = so
        ok = rc_out == 0 and laid and rc_gone == 1 and rc_again == 0 and rc_back == 0
        bad += not ok
        print("  %-6s --out writes mib_rows/ (the shipped library: %d model(s) with rows%s); --check refuses the build without "
              "it, takes it back written%s" % ("PASS" if ok else "FAIL", nrow, ", the directory EMPTY" if not nrow else "",
                                               "" if ok else ": out %s laid %s gone %s back %s" % (rc_out, laid, rc_gone,
                                                                                                     rc_back)))
    bad += rows_selftest()
    bad += builds_selftest()
    bad += selftest_m12()
    bad += selftest_m14()
    bad += selftest_m15()
    print("lib_dist selftest: %s" % ("PASSED" if not bad else "FAILED (%d)" % bad))
    return 1 if bad else 0


SYNTH = os.path.join(HERE, "test", "lib_rows")          # the synthetic source library: every member of the row form
SYNTH_OUT = os.path.join(HERE, "test", "compiled")      # its compiled documents (M1b's fixture: --check against the source)
# THE KNOWN ANSWERS of the synthetic library, written by hand from the rules (not from a run): the texts a model's rows compile to
SYNTH_TEXTS = {
    "synth_rows": {
        "model": "[common]\n"
                 "65400 1 0x0a\n"                              # values 1 (the class's defaults are not a line's)
                 "65400 2 0x0a 0x41422300\n"                   # values_by_id over values
                 "256 0 \\0 \\0 \\0 0x02 0x00 0x00 0x00 0x01\n"   # the filler at the coordinates; TM_RUN in field 4; value 8
                 "7 0\n7 1\n"                                  # ME 7: every attribute a cell coordinate (zero)
                 "65403 1 0x07\n"                              # W1334 part M2: mode b's tables alone hold it (mode a: the MIB alone)
                 "65404 2 0x0abc\n"                            # ... no mode's table holds it (the MIB alone everywhere)
                 "65405 1\n"                                   # two records: no mode's (1 byte, the first) and mode b's (2 + 2)
                 "83 257\n83 1281\n"                          # the LCT UNI (engine-owned, part M8): written; the loader skips them
                 "[mode b]\n"
                 "? 65400 3\n"                                 # not_uploaded in mode b, the only mode it holds in
                 "65401 1\n",                                  # a class mode b's tables know (its record in mode a)
        "provisional": "[common]\n"                    # (W1440 S4c: the T-CONT rows — QoS, mib_rows.ENGINE_VALUED — carry no line)
                       "253 1 0x0102 0x03\n"},                 # M2: the OEM's layout (2 + 1 bytes: numbers by size), not omcid's text
    # (W1334 part M9: values_not_decoded — 2, 130, 157, 256, 257 and the added 6, 46, 305 leave an uploaded attribute unsaid, so
    # they are DECODED IN THEIR IDS ALONE: no line; 7 is cells alone — made from its lines. W1443 SV (E) replaces W1420 L1b's
    # "131 is stated whole, made from its line": the decode decides, never the values — 131 states 1 / 2 by value, so it is in
    # its ids alone too, its values SHOWN over the module's OLT-G)
    "synth_vnd": {
        "provisional": "7 0\n7 1\n"},
    # (W1334 part M14: synth_vnd with the stock ONT's VEIP in slot 2 — its row of the engine-owned 329 written, the loader skips
    # it; the shape step reads it for the slot)
    "synth_slot": {
        "provisional": "7 0\n7 1\n329 513\n"},
    # (W1334 part M25: the stock ONT's PPTP UNI in slot 1 — its row of the engine-owned 11 written, the loader skips it; 5 / 6 in
    # their ids alone: no line)
    "synth_slot1": {
        "provisional": "7 0\n7 1\n11 257\n"},
    "synth_file_rows": {},   # (part M6 (ii): its ONU data 2 #0 is its text's line now — no list row is left, no line)
    # (M2: a whole decode states ME 2 — the MIB's own; M1c (2): and both software images. W1443 SV (E) replaces W1420 L1b for
    # ONU-G / ONU2-G: they state their attributes BY VALUE, and values never make a class the model's — both in their ids alone,
    # their values shown over the module's own 256 / 257 #0, no line)
    "synth_rows_cfg2": {"model": "[common]\n65400 7 0x07\n2 0\n7 0\n7 1\n"},
    # W1416: rows stating mode b NOT KNOWN — the rows that name no mode are [common] (they load in b as they are), the row of
    # mode a its own section; no line can name b (M1c (2): the instances the module's own code needs among them, naming no mode)
    "synth_rows_nk": {"model": "[common]\n2 0\n157 1 0x01\n256 0 \\0 \\0 \\0 0x02\n"
                               "257 0 \\0 0x00 0x0000 0x01 0x01 0x0000 0x00 0x01\n7 0\n7 1\n[mode a]\n157 2\n"},
    # W1334 part M11 (W1420 L2): a class the model ITSELF defines (65410: its own class entry, no table document, omcid lacks it)
    # — its list row's lines laid out by that entry (1 + 2 + 4 bytes); #2's values_by_id over values; the parent row makes no line
    "synth_hand": {"model": "2 0\n256 0 \\0 \\0 \\0 0x02\n257 0 \\0 0x00 0x0000 0x01 0x01 0x0000 0x00 0x01\n7 0\n7 1\n"
                            "65410 1 0x07\n65410 2 0x07 0xabcd\n"},
}
# W1416 (W1334 §5.3 THE SHAPE): what the two models stating a mode not known compile to in the INDEX — a text with configuration
# and builds compiles as a text (no rows document: they lower to nothing), and mib_not_known is compiled wherever mib.modes is
# stated, beside rows as beside a text
SYNTH_NK = {"synth_text_cfg": {"mib": "synth_text_cfg.ini", "mib_not_known": ["b"], "router_point": 11},
            "synth_rows_nk": {"mib_not_known": ["b"], "mib_rows": True, "uni_type": "veip"}}


def _syn_text(p, header):
    """a planted copy's synth_text_cfg.ini with its service point's line under HEADER (W1416: a `[mode …]` section)"""
    path = os.path.join(p, "persona", "synth_text_cfg.ini")
    lines = open(path, encoding="utf-8").read().splitlines(True)
    k = next(i for i, ln in enumerate(lines) if ln.startswith("11 "))
    open(path, "w", encoding="utf-8").write("".join(lines[:k] + [header + "\n"] + lines[k:]))


def _same_build(m, build):
    """a text model planted to name the synthetic table document, stating the model's configuration + builds (W1416: a text
    states them as a model with rows does; one table document per build)"""
    m["tables"] = {"document": "synth_tables", "src": "planted"}
    m["mib"].update(configuration={"board": {"v": "planted", "kind": "product", "src": "planted"}}, builds=[build])


def builds_selftest():
    """W1462 FV2: THE BUILDS OF ONE DEVICE — the shipped G-010G-R (one device, two delta variants) compiles; each of the five
    refusals (i)-(v) refuses its planted copy, naming its clause; and the flatten lays exactly the delta (control)"""
    bad = 0
    base, v55, v67 = "cig_3FE49717AOCK38", "cig_3FE49717AOCK55", "cig_3FE49717AOCK67"
    with tempfile.TemporaryDirectory(prefix="lib_dist_builds.") as t:
        def fresh():
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            os.mkdir(p)
            for f in ("engines.json", "labels.json"):
                shutil.copy(os.path.join(HERE, f), p)
            for sub in ("devices.d", "models", "persona", "oem_tables"):
                shutil.copytree(os.path.join(HERE, sub), os.path.join(p, sub))
            return p

        def edit(p, rel, fn):
            path = os.path.join(p, rel)
            d = json.load(open(path, encoding="utf-8"))
            fn(d)
            json.dump(d, open(path, "w", encoding="utf-8"))

        def say(ok, what):
            print("  %-6s builds: %s" % ("PASS" if ok else "FAIL", what))
            return 0 if ok else 1

        def refused(plant, clause, what):
            p = fresh()
            plant(p)
            try:
                merge(p)
            except Refused as e:
                return say(clause in str(e), "%s: %s" % (what, str(e)[:150]))
            return say(False, "%s: compiled — the refusal %s did not hold" % (what, clause))
        # the control: the shipped library — the base, its two variants, the flatten's laying
        try:
            lib = merge(HERE)
            dev = {d["name"]: d for d in lib["devices"]}
            mods = {m["id"]: m for m in lib["models"]}
            ok = [x["name"] for x in dev["g010g_r"].get("builds", [])] == ["g010g_r", "g010g_r_aock55", "g010g_r_aock67"] and \
                dev["g010g_r_aock55"].get("build_of") == "g010g_r" and "match" not in dev["g010g_r_aock55"] and \
                mods[v55]["mib"] == mods[base]["mib"] and \
                mods[v55].get("mib_values") == [{"class": 65296, "id": 0, "attr": 11, "written": "0x00000011"}] and \
                mods[v55]["cells"]["7.0.1"]["text"] == "3FE49717AOCK55" and \
                {k: v for k, v in mods[v55]["cells"].items() if k != "7.0.1"} == \
                {k: v for k, v in mods[base]["cells"].items() if k != "7.0.1"}
            bad += say(ok, "control: the G-010G-R is one device with two build variants, each its base's text and cells with "
                           "only its delta (AOCK55: 7.0.1 and 65296.11)")
        except Refused as e:
            bad += say(False, "control: the shipped library: %s" % e)
        d55 = "models/%s.json" % v55
        bad += refused(lambda p: edit(p, d55, lambda m: m["delta"]["identity"].update(
            {"7.0.5": json.load(open(os.path.join(p, "models", base + ".json")))["identity"]["7.0.5"]})), "(i)",
            "(i) a delta cell equal to the base's")
        bad += refused(lambda p: edit(p, d55, lambda m: m["delta"]["text_values"][0].update(hex="00000021")), "(i)",
                       "(i) a delta text value equal to the base text's")
        bad += refused(lambda p: edit(p, d55, lambda m: [m["delta"].pop(k) for k in ("tables", "text_values")]), "(ii)",
                       "(ii) a delta changing nothing but its version")
        # (iii) after the compile: the variant's model made its base's but for its id and version cell
        try:
            lib = merge(HERE)
            mods = [dict(m) for m in lib["models"]]
            b0 = next(m for m in mods if m["id"] == base)
            dup = copy.deepcopy(b0)
            dup["id"] = v55
            dup["cells"] = dict(dup["cells"], **{"7.0.1": {"text": "3FE49717AOCK55"}})
            mods = [dup if m["id"] == v55 else m for m in mods]
            try:
                builds_dup_ok(lib["devices"], mods, HERE)
                bad += say(False, "(iii) two compiled models differing only in 7.0.1: not refused")
            except Refused as e:
                bad += say("(iii)" in str(e), "(iii) two compiled models differing only in 7.0.1: %s" % str(e)[:120])
            builds_dup_ok(lib["devices"], lib["models"], HERE)
            bad += say(True, "(iii) control: the shipped variants are told apart")
        except Refused as e:
            bad += say(False, "(iii) control: %s" % e)
        bad += refused(lambda p: (edit(p, "models/%s.json" % v67, lambda m: m.__setitem__("base", v55)),
                                  edit(p, "devices.d/g010g_r.json", lambda d: d["builds"].__setitem__(
                                      "variants", [v for v in d["builds"]["variants"] if v["build"] != "3FE49717AOCK67"]))),
                       "itself a delta", "(iv) a base that is itself a delta")
        bad += refused(lambda p: edit(p, "models/%s.json" % v67, lambda m: m.__setitem__("base", v55)), "no delta of the device",
                       "(iv) a variant whose model is a delta of another model")
        bad += refused(lambda p: (edit(p, "devices.d/g010g_r.json", lambda d: d["builds"].__setitem__(
            "variants", [v for v in d["builds"]["variants"] if v["build"] != "3FE49717AOCK55"])),
            json.dump({"name": "lone55", "label": "planted", "oem": "planted", "evidence": "provisional", "model": v55,
                       "lines": []}, open(os.path.join(p, "devices.d", "lone55.json"), "w"))), "(iv)",
            "(iv) a device naming a delta model directly")
        bad += refused(lambda p: edit(p, "devices.d/g010g_r.json", lambda d: d["builds"]["variants"][1].__setitem__(
            "build", "3FE49717AOCK55")), "(v)", "(v) one build twice")
        bad += refused(lambda p: edit(p, "devices.d/g010g_r.json", lambda d: d["builds"].__setitem__(
            "default", "3FE49717AOCK12")), "(v)", "(v) a default its model does not state")
    return bad


def rows_selftest():
    """W1334 §5.3 3b, the rows compile (part M1a) on the SYNTHETIC library (test/lib_rows): it compiles; every rule of the shape
    refuses a planted copy that breaks it, and its control passes; the texts are the known answers; every generated line reads
    back (read_line) as the image it was written from; the compiled documents are the committed fixture (test/compiled); and
    each MUTANT of this module — one check taken out — compiles a copy its refusal case refuses. -> the failures"""
    bad = 0
    with tempfile.TemporaryDirectory(prefix="lib_dist_rows.") as t:
        def fresh():
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            shutil.copytree(SYNTH, p)
            return p

        def em(p, mid, fn):
            path = os.path.join(p, "models", mid + ".json")
            d = json.load(open(path, encoding="utf-8"))
            fn(d)
            json.dump(d, open(path, "w", encoding="utf-8"))

        def rows(m):
            return m["mib"]["classes"]

        def of(m, c, k=0):
            return [r for r in rows(m) if r["class"] == c][k]

        def add(c, ids, **kw):
            r = {"class": c, "ids": ids, "routine": "r", "address": "0x1", "rule": "planted"}
            r.update(kw)
            return lambda m: rows(m).append(r)

        R, V, F, C2 = "synth_rows", "synth_vnd", "synth_file_rows", "synth_rows_cfg2"
        NK, TC = "synth_rows_nk", "synth_text_cfg"
        big = {str(n): "01" * 25 for n in range(2, 17)}
        cases = [
            ("control: the synthetic library as committed", None, None, False),
            # the shape — port_scoping/scripts/mib_rows.py, the one checker
            ("a row value at a cell coordinate (256.4)", R, lambda m: of(m, 256)["values"].update({"4": "01"}), True),
            # (W1440 part S4D: the T-CONT, queue and scheduler state their OEM's values — mib_rows.ENGINE_VALUED; the UNI does not)
            ("control: an engine-valued row with values (T-CONT)", R, lambda m: of(m, 262).update(values={"2": "01"}), False),
            ("a Get value on a class whose instance the module does not hold (W1443 SV: a line's class)", R,
             lambda m: of(m, 65400).update(get_values={"1": "01"}), True),
            ("an engine-owned row with a value (the LCT UNI 83, part M8)", R, lambda m: of(m, 83).update(values={"1": "00"}),
             True),
            ("ids and parent together (listed ids with parents)", R, lambda m: of(m, 46).update(ids=[1]), True),
            ("a mode word nobody defines", R, lambda m: of(m, 65400, 1).update(modes=["c"], not_uploaded_in=["c"]), True),
            ("modes on a model that has none", V, lambda m: of(m, 2).update(modes=["a"]), True),
            ("an old spelling (per_id)", R, lambda m: of(m, 65400).update(per_id={"1": {"1": "01"}}), True),
            ("requests_unknown (the class tables state it)", R, lambda m: of(m, 65400).update(requests_unknown=True), True),
            ("values_not_decoded without words", V, lambda m: m["mib"].update(values_not_decoded=" "), True),
            ("a configuration input without its kind", R, lambda m: m["mib"]["configuration"]["board"].pop("kind"), True),
            ("no builds", R, lambda m: m["mib"].pop("builds"), True),
            ("a class in two states (rows and not_decoded)", R, lambda m: m["mib"]["not_decoded"].append(65400), True),
            ("two evidence words in one class", R, lambda m: of(m, 65400, 1).update(evidence="provisional"), True),
            ("not_uploaded_in without not_uploaded", R, lambda m: of(m, 65400, 1).pop("not_uploaded"), True),
            ("not_uploaded_in outside the row's modes", R, lambda m: of(m, 65400, 1).update(not_uploaded_in=["a"]), True),
            ("an id given by two rows in one mode", R, add(65400, [1], modes=["b"]), True),
            ("an attribute both per unit and stated", R, lambda m: of(m, 65400)["per_unit"].update({"1": "w"}), True),
            ("values_by_id on a parent row", R, lambda m: of(m, 46).update(values_by_id={"1": {"2": "0000"}}), True),
            # W1435 §3.2 (part M32 (3)): a row of a class in its ids alone carries its upload statement `true` alone
            ("control: an ids-alone list row's not_uploaded true (synth_vnd's 2 #0)", V,
             lambda m: of(m, 2).update(not_uploaded=True), False),
            ("an ids-alone list row's not_uploaded naming one of its ids (not carried: 6 #384 of 384, 258)", V,
             lambda m: of(m, 6).update(not_uploaded=[384]), True),
            # W1416 (W1334 §5.3 THE SHAPE): ONE shape — configuration + builds on a text, a mode not known in every form
            ("control: rows stating a mode not known (synth_rows_nk), a text stating configuration, builds and a mode not known "
             "(synth_text_cfg) — as committed", None, None, False),
            ("a row naming a mode stated not known", NK, lambda m: of(m, 157, 1).update(modes=["b"]), True),
            ("a row's not_uploaded_in naming a mode stated not known", NK,
             lambda m: of(m, 157).update(not_uploaded=True, not_uploaded_in=["b"]), True),
            ("control: the same row hidden in the mode the model knows", NK,
             lambda m: of(m, 157).update(not_uploaded=True, not_uploaded_in=["a"]), False),
            ("a text section naming a mode stated not known", None, lambda p: _syn_text(p, "[mode b]"), True),
            ("control: a text section naming the mode the model knows", None, lambda p: _syn_text(p, "[mode a]"), False),
            ("mib.modes naming a mode the model lacks", NK, lambda m: m["mib"]["modes"].update(c={"not_known": "x"}), True),
            ("mib.modes on a model that has no modes", V, lambda m: m["mib"].update(modes={"a": {"not_known": "x"}}), True),
            ("mib.modes beside the words of a model that knows nothing", "synth_nd",
             lambda m: m["mib"].update(modes={"a": {"not_known": "x"}}), True),
            ("configuration without builds on a text", TC, lambda m: m["mib"].pop("builds"), True),
            ("builds without configuration on a text", TC, lambda m: m["mib"].pop("configuration"), True),
            ("control: a text stating neither configuration nor builds", TC,
             lambda m: (m["mib"].pop("builds"), m["mib"].pop("configuration")), False),
            ("rows without configuration and builds", NK,
             lambda m: (m["mib"].pop("builds"), m["mib"].pop("configuration")), True),
            ("evidence on a text", TC, lambda m: m["mib"].update(evidence="model"), True),
            ("rows without evidence", NK, lambda m: m["mib"].pop("evidence"), True),
            ("values_not_decoded on a text", TC, lambda m: m["mib"].update(values_not_decoded="the decode read the ids"), True),
            ("an empty classes list", NK, lambda m: m["mib"].update(classes=[]), True),
            ("an empty not_created list", NK, lambda m: m["mib"].update(not_created=[]), True),
            ("an empty not_decoded list", NK, lambda m: m["mib"].update(not_decoded=[]), True),
            ("control: a text of the build of a table document naming it (one table document per build: builds on a text)",
             "synth_text", lambda m: _same_build(m, "SYNTH1"), False),
            ("a text of another build naming that table document", "synth_text", lambda m: _same_build(m, "SYNTH9"), True),
            # the loader's bound on a cell's words (cell_words_max: read from omcid_library.c) — a longer text loses the whole
            # library on the unit
            ("a cell's words one byte over the loader's bound", TC,
             lambda m: m["identity"].update({"257.1": {"not_known": "x" * (cell_words_max() + 1)}}), True),
            ("control: a cell's words at the loader's bound", TC,
             lambda m: m["identity"].update({"257.1": {"not_known": "x" * cell_words_max()}}), False),
            ("a not-decoded model gaining a row member alone",
             "synth_nd", lambda m: m["mib"].update(builds=["X"]), True),
            # the joins that need the class tables — this module's
            ("a parent class with no layout", R, lambda m: of(m, 305).update(parents=[{"class": 65499}]), True),
            ("a row of a class with no layout (omcid lacks it, the tables have no record)", R, add(65499, [1]), True),
            ("a value longer than the attribute", R, lambda m: of(m, 65400)["values"].update({"1": "0a0b"}), True),
            ("a value shorter than the attribute", R, lambda m: of(m, 65400)["values"].update({"3": "01"}), True),
            # (no table document: omcid's own OLT-G, attributes 1-4 — the layout's own refusal)
            ("a value at an attribute the class lacks", V, lambda m: of(m, 131)["values"].update({"9": "01"}), True),
            ("a per_unit attribute the class lacks", V, lambda m: of(m, 131)["per_unit"].update({"9": "w"}), True),
            ("a value after a table attribute (no line holds the table)", R,
             lambda m: of(m, 65400)["values"].update({"6": "01"}), True),
            ("a value at a table attribute", R, lambda m: of(m, 65400)["values"].update({"5": "01" * 8}), True),
            ("a parent row's value at a table attribute (no line: the value check alone)", R,
             add(65400, "parent", parents=[{"class": 45}], values={"5": "01" * 8}), True),
            # W1408 (§5.3 THE SHAPE, values): an attribute the class does not PRESENT under the model — 256.9 is omcid's ONU-G
            # attribute, and the synthetic table document's record of 256 defines 1-8
            ("a value at an attribute no record of the class defines", R, lambda m: of(m, 256)["values"].update({"9": "01"}),
             True),
            ("a values_by_id attribute no record of the class defines", R,
             lambda m: of(m, 256).update(values_by_id={"0": {"9": "01"}}), True),
            ("a per_unit attribute no record of the class defines", R, lambda m: of(m, 256).update(per_unit={"9": "w"}), True),
            ("control: a class whose defaults differ by mode (the defaults are the initial image's, never a line's)", R,
             add(65402, [1]), False),
            # (W1334 part M4b: the synthetic 65400 states a default at 6 now — behind its table attribute —, so the case
            # leaves 2 unsaid, which no record defaults)
            ("values_not_decoded: a model row leaving an attribute unsaid that its table does not default", C2,
             lambda m: of(m, 65400)["per_unit"].pop("2"), True),
            ("a line longer than the template loader reads", V,   # (W1443 SV: without the word — a line by its values)
             lambda m: (m["mib"].pop("values_not_decoded"), m["mib"]["classes"].remove(of(m, 130)), of(m, 157)["values"].update(big)),
             True),
            ("a class stated by the MIB text and by a row", F, add(257, [0]), True),
            ("values_not_decoded: a model row leaving an uploaded attribute unsaid", V,
             lambda m: of(m, 131)["per_unit"].pop("4"), True),
            ("control: the same row provisional (it states what its decode read)", V,
             lambda m: (of(m, 131)["per_unit"].pop("4"), of(m, 131).update(evidence="provisional")), False),
            ("a table document named by a model of another build", C2, lambda m: m["mib"].update(builds=["SYNTH9"]), True),
            ("control: a parent row with except_ids and two parent classes", F,
             lambda m: of(m, 264)["parents"][0].update(except_ids=[1, 2]), False),
        ]
        for why, mid, fn, must in cases:
            p = fresh()
            try:
                if fn:
                    fn(p) if mid is None else em(p, mid, fn)   # (mid None: the planted copy's files themselves)
                doc = merge(p)
                refused, txt = False, "%d models" % len(doc["models"])
            except Refused as e:
                refused, txt = True, str(e)
            ok = refused == must
            bad += not ok
            print("  %-6s rows: %s: %s" % ("PASS" if ok else "FAIL", why, txt[:150]))
        # W1416: the index entries of the models stating a mode not known (SYNTH_NK) — their known answer
        def nk_of(d):
            return {m["id"]: dict({k: m.get(k) for k in SYNTH_NK[m["id"]]}, rows="_rows_doc" in m) for m in d["models"]
                    if m["id"] in SYNTH_NK}
        want_nk = {k: dict(v, rows=bool(v.get("mib_rows"))) for k, v in SYNTH_NK.items()}
        ok = nk_of(merge(SYNTH)) == want_nk
        bad += not ok
        print("  %-6s rows: the models stating a mode not known compile as the known answer — the text with configuration "
              "and builds as a text (no rows document), mib_not_known beside rows and beside the text%s" % (
                  "PASS" if ok else "FAIL", "" if ok else ": %r" % nk_of(merge(SYNTH))))
        # the known answers, and every line read back as its image
        doc = merge(SYNTH)
        got = {m["id"]: m["_rows_doc"] for m in doc["models"] if "_rows_doc" in m}
        ok = {k: v["texts"] for k, v in got.items()} == SYNTH_TEXTS
        bad += not ok
        print("  %-6s rows: the compiled texts are the known answers (%d models)%s" % (
            "PASS" if ok else "FAIL", len(got), "" if ok else ": %r" % {k: v["texts"] for k, v in got.items()}))
        # (W1408: `named` — what values and per_unit name, a stated zero included —, `named_by_id` — what each id's values_by_id
        # names: 65400 #1 states 3 = 0000 against the class's default 0102, #2 states 2 — two ids, two different attributes)
        # (W1334 part M10, W1420 L1d: `unit` — what per_unit names, beside `named`: 65400 #1 / #2's 4)
        want = {"rows": [{"class": 65400, "evidence": "model", "ids": [1, 2], "named": [1, 4], "unit": [4],
                          "named_by_id": {"1": [3], "2": [2]}},
                         {"class": 65400, "evidence": "model", "ids": [3], "modes": ["b"]},
                         {"class": 65401, "evidence": "model", "ids": [1], "modes": ["b"]},
                         {"class": 256, "evidence": "model", "ids": [0], "named": [8]},
                         {"class": 7, "evidence": "model", "ids": [0, 1]},
                         {"class": 262, "evidence": "provisional", "ids": [32769, 32784]},   # (W1440 S4c: a QoS row's upload
                         {"class": 262, "evidence": "provisional", "ids": [32768], "not_uploaded": True},   # statement splits it)
                         {"class": 46, "evidence": "provisional", "parents": [{"class": 45, "except_ids": [0]}],
                          "values": {"2": "0000", "5": "00", "7": "0002"}, "named": [2, 5, 7]},
                         {"class": 305, "evidence": "provisional", "parents": [{"class": 45}], "not_uploaded": True,
                          "not_uploaded_in": ["b"]},
                         {"class": 65406, "evidence": "provisional",
                          "parents": [{"class": 11}, {"class": 329}, {"class": 84, "except_ids": [514]}],
                          "values": {"1": "abcd"}, "named": [1]},
                         {"class": 253, "evidence": "provisional", "ids": [1], "named": [1, 2]},
                         {"class": 65403, "evidence": "model", "ids": [1], "named": [1]},
                         {"class": 65404, "evidence": "model", "ids": [2], "named": [1]},
                         {"class": 65405, "evidence": "model", "ids": [1]},
                         {"class": 83, "evidence": "model", "ids": [257, 1281]}],
                "not_created": [53], "not_decoded": [48]}
        want_vnd = [None] * 10   # synth_vnd: no row names anything — a class in its ids alone compiles nothing it names (part M9;
        # W1443 SV: 131 is one now), and 7 is cells alone
        want_alone = {"synth_vnd": [2, 6, 46, 130, 131, 157, 256, 257, 305],   # (part M9: absent where a model has none;
                      "synth_slot": [2, 6, 46, 130, 131, 157, 256, 257, 305],   # W1443 SV: 131 — its values never decide)
                      "synth_slot1": [2, 5, 6, 131, 256, 257],   # (part M14 / M25: its row of 329 / 11 engine-owned, never alone)
                      "synth_rows_cfg2": [256, 257]}   # (W1443 SV: ONU-G / ONU2-G stated by value — in their ids alone)
        want_vnd_unit = [None] * 10   # (part M10: a class in its ids alone compiles no `unit` — W1443 SV: 131 is one now)
        # (part M10: synth_rows_cfg2 — per_unit on list rows of 65400, 2, 256, 257 and on the parent row of 79, a module-made class)
        want_cfg2_unit = {(65400, "7"): [2, 6], (2, "0"): [1], (79, "parent"): list(range(2, 11))}   # (W1443 SV: 256 / 257 alone)

        def cfg2_unit(g):
            rows = ((g.get("synth_rows_cfg2") or {}).get("instances") or {}).get("rows", [])
            return {(r["class"], "parent" if "parents" in r else ",".join(map(str, r["ids"]))): r["unit"] for r in rows if "unit" in r}

        def inst_ok(g):
            v = (g.get("synth_vnd") or {}).get("instances") or {}
            return ((g.get("synth_rows") or {}).get("instances") == want and "values_not_decoded" in v and
                    [r.get("named") for r in v.get("rows", [])] == want_vnd and
                    [r.get("unit") for r in v.get("rows", [])] == want_vnd_unit and cfg2_unit(g) == want_cfg2_unit and
                    {k: d["instances"]["ids_alone"] for k, d in g.items() if "ids_alone" in d["instances"]} == want_alone)
        ok = inst_ok(got)
        bad += not ok
        print("  %-6s rows: the instances member is the known answer (parents, ids, modes, named, unit, named_by_id, "
              "not_uploaded_in, not_created, not_decoded)%s" % ("PASS" if ok else "FAIL", "" if ok else ": %r" % got.get("synth_rows", {}).get("instances")))
        models = source(SYNTH)[1]
        n_lines, rt_bad = 0, []
        for mid, rd in sorted(got.items()):
            ctx = _rows_ctx(models[mid], SYNTH)
            want = {}
            for r in rows(models[mid]):
                if isinstance(r["ids"], list):
                    for i in r["ids"]:
                        v = {int(a): bytes.fromhex(h) for a, h in (r.get("values") or {}).items()}
                        v.update({int(a): bytes.fromhex(h) for a, h in ((r.get("values_by_id") or {}).get(str(i)) or {}).items()})
                        want[(r["class"], i)] = v
            for txt in rd["texts"].values():
                for ln in txt.splitlines():
                    if ln.startswith("["):
                        continue
                    n_lines += 1
                    toks = ln.split(" ")
                    c, i = int(toks[1 if toks[0] == "?" else 0]), int(toks[2 if toks[0] == "?" else 1])
                    info = _class_info(c, ctx, "readback")
                    img, last = image(c, i, info, want[(c, i)])
                    _, c2, i2, back = read_line(ln, info["layouts"][0])
                    full = {n: img.get(n, b"\0" * info["layouts"][0][n][0]) for n in range(1, last + 1)}
                    # (a stated zero past the line's last attribute is no token: the line reads it as the loader's zero
                    # fill — which is why what a row NAMES is compiled apart, `named`)
                    if (c2, i2) != (c, i) or back != full or any(v != back.get(n, b"\0" * len(v))
                                                                 for n, v in want[(c, i)].items()):
                        rt_bad.append(ln)
        ok = n_lines > 0 and not rt_bad
        bad += not ok
        print("  %-6s rows: every generated line (%d) reads back as its image — the values and the cells' filler%s" % (
            "PASS" if ok else "FAIL", n_lines, "" if ok else ": %s" % rt_bad[:3]))
        # the committed fixture: the compiled documents of the synthetic library
        files = installed_files(doc)
        stale = []
        for rel, txt in sorted(files.items()):
            try:
                if open(os.path.join(SYNTH_OUT, rel), encoding="utf-8").read() != txt:
                    stale.append(rel)
            except OSError:
                stale.append(rel)
        ok = not stale and sum(1 for k in files if k.startswith(ROWS_DIR + "/")) == len(SYNTH_TEXTS)
        bad += not ok
        print("  %-6s rows: test/compiled holds what the synthetic source compiles to (%d documents)%s" % (
            "PASS" if ok else "FAIL", len(files), "" if ok else ": stale %s (lib_dist.py --source %s --out %s)" % (
                stale, SYNTH, os.path.join(SYNTH_OUT, "personas.json"))))
        # the mutants: one check of this module taken out of a copy — its refusal case must then compile
        src = open(os.path.abspath(__file__), encoding="utf-8").read()
        mutants = [
            ("the shape check skipped (mib_rows.check)",
             '    probs = mr.check({"format": mr.FORMAT, "model": mid, "oem": mid, "image": mid, "mib": mib}, modes=names)\n',
             "    probs = []\n", R, lambda m: of(m, 256)["values"].update({"4": "01"})),
            # W1416: a text's section naming a mode stated not known taken; the loader's bound on a cell's words not asked
            ("a text section naming a mode stated not known taken",
             "        nk = sorted(set(w[1:]) & set(unknown or ())) if w[0] == \"mode\" else []\n", "        nk = []\n",
             None, lambda p: _syn_text(p, "[mode b]")),
            ("the loader's bound on a cell's words not asked",
             '            if isinstance(w, str) and len(w.encode("utf-8")) > top:\n', "            if False:\n",
             TC, lambda m: m["identity"].update({"257.1": {"not_known": "x" * (cell_words_max() + 1)}})),
            ("the table attribute's stop removed", '        if kind in ("tbl", "bad"):\n', "        if False:\n",
             R, lambda m: of(m, 65400)["values"].update({"6": "01"})),
            ("the parent class's layout not asked",
             '            _class_info(p["class"], actx if p["class"] in alone else ctx, "%s: its parent class %d" % (where, '
             'p["class"]))\n', "            pass\n",
             R, lambda m: of(m, 305).update(parents=[{"class": 65499}])),
            ("values_not_decoded's check skipped", '        if vnd and ev == "model" and c not in eo:\n', "        if False:\n",
             V, lambda m: of(m, 131)["per_unit"].pop("4")),
            ("one table document per build ignored",
             "            if f in named and not variant_text and not same_build(models[named[f]], m):\n", "            if False:\n",
             C2, lambda m: m["mib"].update(builds=["SYNTH9"])),
            ("the presented-attribute check taken out",
             '            if raw and not any(a["n"] == n and a["option"] in ctx["defined"] for t in raw for a in t["attrs"]):\n',
             "            if False:\n", R, lambda m: of(m, 256)["values"].update({"9": "01"})),
            ("a value at a table attribute taken (a parent row: no line refuses it)",
             '                if kind == "tbl":\n', "                if False:\n",
             R, add(65400, "parent", parents=[{"class": 45}], values={"5": "01" * 8})),
        ]
        for why, needle, repl, mid, fn in mutants:
            ok = src.count(needle) == 1
            if ok:
                ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
                exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
                p = fresh()
                fn(p) if mid is None else em(p, mid, fn)
                try:
                    ns["merge"](p)
                except ns["Refused"]:
                    ok = False
            bad += not ok
            print("  %-6s rows: mutant '%s' compiles the copy its refusal case refuses" % ("PASS" if ok else "FAIL", why))
        # W1416: the mutants that move what IS compiled — each seen by the known answer of the models stating a mode not
        # known (SYNTH_NK), or by its committed control refused
        for why, needle, repl in (
                ("a text with configuration given a rows document",
                 '    if has_rows(m.get("mib")):   # W1334 §5.3 3b: the rows compiled — the index names them, their document is '
                 'apart\n',
                 '    if has_rows(m.get("mib")) or "configuration" in (m.get("mib") or {}):\n'),
                ("mib_not_known dropped beside rows",
                 '    nk = sorted((m.get("mib") or {}).get("modes", {}))\n',
                 '    nk = sorted((m.get("mib") or {}).get("modes", {})) if "file" in (m.get("mib") or {}) else []\n'),
                ("mib.modes beside rows refused (the withdrawn refusal restored)",
                 '    mr, mid = mib_rows(), m.get("id") or what\n',
                 '    if has_rows(mib) and "modes" in mib:\n        raise Refused("%s: mib.modes beside the row form" % what)\n'
                 '    mr, mid = mib_rows(), m.get("id") or what\n'),
                ("builds read beside rows alone (one table document per build)",
                 '        bl = mib.get("builds") if isinstance(mib, dict) else None\n',
                 '        bl = mib.get("builds") if has_rows(mib) else None\n')):
            ok = src.count(needle) == 1
            if ok:
                ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
                exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
                p = fresh()
                if why.startswith("builds"):
                    em(p, "synth_text", lambda m: _same_build(m, "SYNTH1"))
                try:
                    ok = nk_of(ns["merge"](p)) != want_nk
                except ns["Refused"]:
                    ok = True
            bad += not ok
            print("  %-6s rows: mutant '%s' moves the known answer or refuses its control" % ("PASS" if ok else "FAIL", why))
        # the filler laid by ident_cells: taken out, the 256 line holds the table's default vendor id — the known answer sees it
        needle = "        cf = ident_cells.cell_field(c, i, n, size) if size else None\n"
        ok = src.count(needle) == 1
        if ok:
            ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src.replace(needle, "        cf = None\n"), "lib_dist_mutant", "exec"), ns)
            ok = {m["id"]: m["_rows_doc"]["texts"] for m in ns["merge"](SYNTH)["models"] if "_rows_doc" in m} != SYNTH_TEXTS
        bad += not ok
        print("  %-6s rows: mutant 'the cells' filler not laid' moves the known answer" % ("PASS" if ok else "FAIL"))
        # W1408: what a row NAMES left out of the compiled form — the instances member's known answer sees each
        for why, needle, repl in (
                ("`named` left out of a row",
                 '        named = sorted({int(a) for a in r.get("values") or {}} | {int(a) for a in r.get("per_unit") or {}})\n',
                 "        named = []\n"),
                ("`named_by_id` left out of a list row",
                 "        named_by_id = {str(i): sorted(v) for i, v in sorted(byid.items()) if v}\n",
                 "        named_by_id = {}\n"),
                # (W1334 part M10: `unit` left out of a list row, of a parent row, or holding what `named` holds)
                ("`unit` left out of a list row", '                e["unit"] = unit   # (lib_dist-mutant: unit_list)\n', "                pass\n"),
                ("`unit` left out of a parent row", '                e["unit"] = unit   # (lib_dist-mutant: unit_parent)\n', "                pass\n"),
                ("`unit` holding every attribute the row names",
                 '        unit = sorted(int(a) for a in r.get("per_unit") or {})\n', "        unit = named\n")):
            ok = src.count(needle) == 1
            if ok:
                ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
                exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
                ok = not inst_ok({m["id"]: m["_rows_doc"] for m in ns["merge"](SYNTH)["models"] if "_rows_doc" in m})
            bad += not ok
            print("  %-6s rows: mutant '%s' moves the instances member's known answer" % ("PASS" if ok else "FAIL", why))
        bad += rows_selftest_m2(fresh, em, of, src)
        bad += rows_selftest_m9(fresh, em, of, src, inst_ok)
        bad += rows_selftest_m10(fresh, em, of, src)
        bad += rows_selftest_tx(fresh, em, src)
        bad += rows_selftest_m11(fresh, em, of, src)
        bad += rows_selftest_m21(fresh, em, of, src)
        bad += rows_selftest_m28(fresh, em, of, src)
        bad += rows_selftest_m6(fresh, em, of, src)
        bad += rows_selftest_m4f(fresh, em, src)
        bad += rows_selftest_m27(fresh, src)
        bad += maker_codes_selftest(fresh, em, src)
    return bad


def maker_codes_selftest(fresh, em, src):
    """W1334 §5.8 part I3 — A MAKER CODE NAMES ONE FAMILY (maker_codes_ok), on planted copies of the synthetic library (one family,
    synthfam; synth_rows the one device with a `match`, vendor id SYNT): the family listing SYNT while synth_rows's model names
    ANOTHER family (synthfam2) — refused, both named; while it names NO family — refused; its controls: the model naming synthfam
    compiles, and a device no `match` names (synth_vnd: chosen by name only, as the module's own ONT) whose model presents SYNT
    and names another family compiles; the mutant (the check taken out of a copy of this module) compiles both refused copies.
    -> the failures"""
    bad = 0
    R, V = "synth_rows", "synth_vnd"

    def say(ok, why, txt=""):
        print("  %-6s maker codes: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def engines(p, fn):
        path = os.path.join(p, "engines.json")
        d = json.load(open(path, encoding="utf-8"))
        fn(d["engines"])
        json.dump(d, open(path, "w", encoding="utf-8"), ensure_ascii=False)

    def lists(code, name="synthfam"):
        return lambda es: next(e for e in es if e["name"] == name).__setitem__("maker_codes", [code])

    def second(es):
        es.append(dict(es[0], name="synthfam2", label="Synthetic family two"))

    def fam(name):
        return lambda m: m.__setitem__("engine", {"family": name})

    def comp(plants, ns=None):
        p = fresh()
        for fn in plants:
            fn(p)
        try:
            (ns["merge"] if ns else merge)(p)
            return "compiles"
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)
    other = [lambda p: engines(p, second), lambda p: engines(p, lists("SYNT", "synthfam2")),
             lambda p: em(p, R, fam("synthfam"))]
    none = [lambda p: engines(p, lists("SYNT"))]
    t = comp([lambda p: engines(p, lists("SYNT")), lambda p: em(p, R, fam("synthfam"))])
    bad += say(t == "compiles", "control: synthfam lists SYNT, the one device matching SYNT a model of synthfam — compiles", t)
    t = comp(other)
    bad += say("engine synthfam2" in t and "maker code SYNT" in t and "device synth_rows" in t and "the family synthfam" in t,
               "a family listing SYNT while the device matching SYNT is a model of ANOTHER family: refused, both named", t)
    t = comp(none)
    bad += say("engine synthfam " in t and "maker code SYNT" in t and "device synth_rows" in t and "no family" in t,
               "a family listing SYNT while the device matching SYNT is a model of NO family: refused (on the unit it would "
               "take the serial's)", t)
    t = comp([lambda p: engines(p, second), lambda p: engines(p, lists("SYNT")), lambda p: em(p, R, fam("synthfam")),
              lambda p: em(p, V, lambda m: (m["identity"].__setitem__("256.1", {"text": "SYNT"}),
                                            m.__setitem__("engine", {"family": "synthfam2"})))])
    bad += say(t == "compiles", "control: a device no match names (by name only) presenting SYNT under another family — "
               "compiles", t)
    needle = "                if fam != e[\"name\"]:   # (lib_dist-mutant: maker_code_one_family)\n"
    if src.count(needle) == 1:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "                if False:\n"), "lib_dist_mutant", "exec"), ns)
        t = [comp(other, ns), comp(none, ns)]
    else:
        t = ["the needle is not in this module once"]
    bad += say(t == ["compiles", "compiles"], "mutant 'the check taken out' compiles both copies it refuses", t)
    return bad


def rows_selftest_m9(fresh, em, of, src, inst_ok):
    """W1334 §5.8 part M9 — A CLASS DECODED IN ITS IDS ALONE (§5.3 THE SHAPE `values`, W1420 L1b / L1f), on planted copies of
    the synthetic library: the class is the predicate's (values_left: one id leaving an uploaded attribute unsaid puts the whole
    class to the module — the word is the SET's), it compiles no line and nothing its rows name, it is listed ascending; a `model`
    row of such a class is refused as before (a confirmed row is confirmed in its bytes); a model WITHOUT the word has none; the
    mandatory instances given by an ids-alone row's ids are given (L1f) and an ids-alone row that does not name one is refused as
    any row is. And the mutants: the predicate never true, the branch taken out, the member not written — each moves the known
    answer. -> the failures"""
    bad = 0
    V, C2 = "synth_vnd", "synth_rows_cfg2"

    def say(ok, why, txt=""):
        print("  %-6s rows: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def comp(mid, fn, ns=None):
        p = fresh()
        if fn:
            em(p, mid, fn)
        try:
            d = (ns["merge"] if ns else merge)(p)
            return {m["id"]: m["_rows_doc"] for m in d["models"] if "_rows_doc" in m}
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def alone(g, mid):
        return g[mid]["instances"].get("ids_alone") if isinstance(g, dict) else g

    def has_line(g, mid, c):
        return isinstance(g, dict) and any(ln.split(" ")[1 if ln.startswith("? ") else 0] == str(c)
                                           for t in g[mid]["texts"].values() for ln in t.splitlines() if ln[:1] != "[")
    # (1) the class-wide grain: cfg2's 65400 (its table uploads 1-4 and 6, defaults 1 / 3 / 4 / 6) planted provisional with two
    # ids — #7 stating 2 by id (read whole), #8 leaving 2 unsaid: the class goes to the module WHOLE
    g = comp(C2, lambda m: of(m, 65400).update(ids=[7, 8], evidence="provisional", per_unit={"6": "w"},
                                               values_by_id={"7": {"2": "41424344"}}))
    bad += say(alone(g, C2) == [256, 257, 65400] and not has_line(g, C2, 65400),   # (W1443 SV: cfg2's 256 / 257 by value)
               "a class one id of which leaves an attribute unsaid is in its ids alone WHOLE (cfg2's 65400 #7 / #8, attribute 2 "
               "unsaid): listed, no line of either id", alone(g, C2) if isinstance(g, dict) else g)
    # (1b) W1443 SV (E): a row of UNI-G 264 stating every uploaded attribute BY VALUE (the HG8010H's config option status 0x000e
    # — the module's validation refuses it on its own instance) is still in its ids alone: no line, its values shown
    g = comp(C2, lambda m: m["mib"]["classes"].append({"class": 264, "ids": [257], "evidence": "provisional", "routine": "r",
                                                      "address": "0x1", "rule": "planted",
                                                      "values": {"1": "000e", "2": "00", "3": "00", "4": "0000"}}))
    bad += say(isinstance(g, dict) and 264 in (alone(g, C2) or []) and not has_line(g, C2, 264),
               "a 264 row stating every uploaded attribute by value stays in its ids alone (W1443 SV): no line, its values shown",
               alone(g, C2) if isinstance(g, dict) else g)
    # (2) a model row of it is refused as before; provisional compiles
    g = comp(V, lambda m: of(m, 257).update(evidence="model"))
    bad += say(isinstance(g, str) and "a confirmed row is confirmed in its bytes" in g,
               "a model row of a class in its ids alone (257) is refused as before", g)
    # (3) a model without values_not_decoded has none — the same rows, the word taken: 257 etc. made from their lines
    g = comp(V, lambda m: (m["mib"].pop("values_not_decoded"), m["mib"]["classes"].remove(of(m, 157)),
                           m["mib"]["classes"].remove(of(m, 130))))
    bad += say(isinstance(g, dict) and "ids_alone" not in g[V]["instances"] and has_line(g, V, 257),
               "a model without values_not_decoded has no class in its ids alone (its lines made, as before)",
               g if isinstance(g, str) else g[V]["instances"].get("ids_alone"))
    # (4) L1f: the mandatory instances an ids-alone row names are given (synth_vnd: 2 / 256 / 257 #0 — the committed control);
    # an ids-alone row of ONU-G 257 that does not name #0 is refused as any row is
    g = comp(V, lambda m: of(m, 257).update(ids=[1]))
    bad += say(isinstance(g, str) and "instance 0 of ME 257" in g,
               "an ids-alone row of 257 naming #1 alone: the mandatory 257 #0 has no giver — refused (L1f: as given only by the "
               "row's ids)", g)
    # (5) a parent row in its ids alone compiles neither its values nor what it names (46 states 2 / 5 / 7)
    g = comp(V, None)
    r46 = [r for r in g[V]["instances"]["rows"] if r["class"] == 46] if isinstance(g, dict) else []
    bad += say(r46 == [{"class": 46, "evidence": "provisional", "parents": [{"class": 45}]}],
               "a parent row in its ids alone (46 beside 45) compiles its parents alone — no values, nothing named", r46)
    # the mutants: each must move the known answer (inst_ok, the texts)
    for why, needle, repl in (
            ("the predicate never true", "            out.add(c)   # (lib_dist-mutant: ids_alone_none)\n", "            pass\n"),
            ("the ids-alone branch taken out", "        if c in alone:\n", "        if False:\n"),
            ("the member not written", "    if alone:\n        inst[\"ids_alone\"] = sorted(alone)\n", "")):
        ok = src.count(needle) == 1
        if ok:
            ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
            got = comp(V, None, ns)
            ok = isinstance(got, str) or not inst_ok(got) or {k: v["texts"] for k, v in got.items()} != SYNTH_TEXTS
        bad += say(ok, "mutant '%s' moves the known answer" % why)
    return bad


def rows_selftest_m10(fresh, em, of, src):
    """W1334 §5.8 part M10 (b) — W1421 D1 and D3, on planted copies of the synthetic library. D1: synth_rows_cfg2 (values_not_decoded,
    table document synth_tables) planted with a row of 247 — a class synth_tables holds in another layout than omcid's, given by no
    other model — stating nothing (its ids alone): the model lists it in ids_alone, and — W1444 Z4 — since no module template holds
    a 247 its instances are shown-only and synth_tables carries its REPLACING entry (template_of: only a class a module template
    holds stays on the module's layout; the mutant reading every ids-alone class so carries none); its control, the row stating 247's uploaded attribute (not in its ids alone): the model
    gives 247 and synth_tables carries its replacing entry; the mutant (template_of not reading the predicate) carries it for the
    ids-alone row. An ids-alone row STATING a value at one id (247 #1 by id, #2 leaving it): the value — the decode's reading,
    compiled to nothing — is checked on the layout its tables give the class (1 byte), never on omcid's class the table document
    now leaves registered (30 bytes; the zte_f601 decode's 247 row met exactly that); its mutant refuses it. D3: synth_file_rows (its own MIB text) planted with values_not_decoded and a row of 247 stating nothing — refused,
    naming 247; the mutant (the refusal taken out) compiles it. -> the failures"""
    bad = 0
    C2, F = "synth_rows_cfg2", "synth_file_rows"

    def say(ok, why, txt=""):
        print("  %-6s rows: m10 %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def comp(mid, fn, ns=None):
        p = fresh()
        em(p, mid, fn)
        try:
            return (ns["merge"] if ns else merge)(p)
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def got(d, mid):
        """(the classes the model lists in ids_alone, the table document's entries of 247 as (known, replaces)) — or the refusal"""
        if isinstance(d, str):
            return d
        doc = [m["_rows_doc"] for m in d["models"] if m["id"] == mid][0]
        tab = syn_block(d)
        return (doc["instances"].get("ids_alone") or [],
                [(e.get("known"), e.get("replaces")) for e in tab["classes"] if e["class"] == 247])

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns
    row = {"class": 247, "ids": [1], "evidence": "provisional", "routine": "r", "address": "0x1", "rule": "planted"}
    bare = (lambda m: m["mib"]["classes"].append(dict(row)))
    # (W1443 SV (E) replaces W1421 D1's control "stating 247's uploaded attribute BY VALUE — given": a value never makes a class
    # the model's; a decode that READ it — per unit — still does)
    whole = (lambda m: m["mib"]["classes"].append(dict(row, per_unit={"1": "read per unit"})))
    g = got(comp(C2, bare), C2)
    bad += say(not isinstance(g, str) and 247 in g[0] and g[1] == [(None, True)],
               "D1 (W1444 Z4): a class in its ids alone (cfg2's planted 247, stating nothing) that no module template holds — listed "
               "in ids_alone, its shown-only instances on the model's class: the replacing entry compiled", g)
    g = got(comp(C2, whole), C2)
    bad += say(not isinstance(g, str) and 247 not in g[0] and g[1] == [(None, True)],
               "D1 control: the same row reading 247's uploaded attribute per unit — given, its replacing entry compiled", g)
    g = got(comp(C2, lambda m: m["mib"]["classes"].append(dict(row, values={"1": "05"}))), C2)
    bad += say(not isinstance(g, str) and 247 in g[0] and g[1] == [(None, True)],
               "D1 (W1443 SV, W1444 Z4): the same row stating 247's uploaded attribute BY VALUE — still in its ids alone (a value "
               "is shown), its replacing entry as the bare row's", g)
    # an ids-alone row STATING a value at one id (247 #1: 1 = 05 by id, #2 leaving it — the class-wide grain): its value is the
    # decode's reading in its tables' layout (1 byte), never omcid's 30-byte class — compiled, no entry, no line
    byid = (lambda m: m["mib"]["classes"].append(dict(row, ids=[1, 2], values_by_id={"1": {"1": "05"}})))
    g = got(comp(C2, byid), C2)
    bad += say(not isinstance(g, str) and 247 in g[0] and g[1] == [(None, True)],
               "D1: an ids-alone row stating a value by id (247 #1 = 05, #2 unsaid) — its value checked on its tables' 1-byte "
               "layout, not omcid's class: compiled, listed, the replacing entry", g)
    # (W1444 Z4: the alone_layout mutant — the value read on the class the document registers — no longer moves this answer:
    # the document now registers the 1-byte class itself for a 247 no module template holds; the case stays the D1 rule's
    # for a class a template holds)
    ns = mutant("    return got - (alone & module_template_classes()), rows - alone\n", "    return got - alone, rows - alone\n")
    g = got(comp(C2, bare, ns), C2) if ns else "no needle"
    bad += say(not isinstance(g, str) and g[1] == [],
               "D1 mutant (template_of leaving every ids-alone class to the module, the module templates unread): no entry", g)
    # (every row of the text model provisional: under values_not_decoded a `model` row leaving an attribute unsaid is refused on
    # its own — the mutant must meet THIS refusal alone)
    vnd = (lambda m: (m["mib"].update(values_not_decoded="planted: the decode read the ids alone"),
                      [r.update(evidence="provisional") for r in m["mib"]["classes"]],
                      m["mib"]["classes"].append(dict(row))))
    g = comp(F, vnd)
    bad += say(isinstance(g, str) and "decoded in their ids alone beside its MIB text" in g and "247" in g,
               "D3: a model with its own MIB text and a class in its ids alone (synth_file_rows' planted 247) is refused, naming "
               "it", g if isinstance(g, str) else "compiled")
    ns = mutant("    if alone and ti is not None:   # (lib_dist-mutant: text_alone)\n", "    if False:\n")
    g = comp(F, vnd, ns) if ns else "no needle"
    bad += say(isinstance(g, dict), "D3 mutant (the refusal taken out) compiles the planted text model",
               g if isinstance(g, str) else "")
    return bad


def rows_selftest_tx(fresh, em, src):
    """W1441 part TX — BESIDE A TEXT, ROWS ARE WHAT IS SHOWN, THE TEXT IS WHAT RUNS, on planted copies of synth_file_rows (its own
    MIB text): the text given a T-CONT line (262 #0x8000) and the model a 262 row of that id with values compiles — no line of it in
    the texts, its values in the row's id_values, the rows beside the text; a row of a class the text states that is not a T-CONT,
    queue or scheduler (2 #0) is still refused, naming it; an upload plan record naming an instance the text alone gives (2 #0)
    compiles. Mutants: the QoS exception taken out (the 262 row refused); the text's instances not read by the plan (refused).
    -> the failures"""
    bad = 0
    F = "synth_file_rows"

    def say(ok, why, txt=""):
        print("  %-6s rows: tx %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns

    def comp(fn, ns=None):
        p = fresh()
        with open(os.path.join(p, "persona", "synth_file.ini"), "a", encoding="utf-8") as f:
            f.write("262 0x8000 0x00ff 1 2\n")
        em(p, F, fn)
        try:
            return (ns["merge"] if ns else merge)(p)
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def row(c, ids, **kw):
        r = {"class": c, "ids": ids, "evidence": "provisional", "routine": "r", "address": "0x1", "rule": "planted"}
        r.update(kw)
        return r
    qos = (lambda m: m["mib"]["classes"].append(row(262, [0x8000], values={"2": "01", "3": "01"})))
    plan = (lambda m: (qos(m), m["mib"].update(upload=[{"src": "planted", "records": [
        {"class": 2, "id": 0, "mask": "8000"}, {"class": 262, "id": 0x8000, "mask": "6000"}]}])))
    g = comp(qos)
    doc = None if isinstance(g, str) else [m["_rows_doc"] for m in g["models"] if m["id"] == F][0]
    r262 = [r for r in (doc or {}).get("instances", {}).get("rows", []) if r["class"] == 262]
    bad += say(doc is not None and r262 and r262[0].get("id_common") == {"2": "01", "3": "01"} and
               "id_values" not in r262[0] and doc["instances"].get("beside_text") is True and
               not any(ln.startswith(("262 ", "? 262 ")) for t in doc["texts"].values() for ln in t.split("\n")),
               "a T-CONT row beside a text that holds the T-CONT compiles: its values in id_common (one id: every value is "
               "common), no line, beside the text",
               g if isinstance(g, str) else r262)
    g = comp(lambda m: m["mib"]["classes"].append(row(2, [0])))
    bad += say(isinstance(g, str) and "class(es) 2 stated by its MIB text AND by its rows" in g,
               "a row of a class the text states that is no T-CONT / queue / scheduler (2 #0) is still refused", g)
    uni = (lambda m: m["mib"]["classes"].append(row(11, [0x0101], values={"1": "2f", "8": "0600", "11": "02"})))
    g = comp(uni)
    doc = None if isinstance(g, str) else [m["_rows_doc"] for m in g["models"] if m["id"] == F][0]
    r11 = [r for r in (doc or {}).get("instances", {}).get("rows", []) if r["class"] == 11]
    bad += say(doc is not None and r11 and r11[0].get("id_common") == {"1": "2f", "8": "0600", "11": "02"} and
               doc["instances"].get("beside_text") is True and
               not any(ln.startswith(("11 ", "? 11 ")) for t in doc["texts"].values() for ln in t.split("\n")),
               "W1443 ND3: a UNI row beside a text that holds the UNI compiles: its values shown (id_common), no line of its "
               "own (the text's 11 line still makes and programs the module's PPTP)",
               g if isinstance(g, str) else (r11, (doc or {}).get("instances", {}).get("beside_text"),
                                             [ln for t in (doc or {}).get("texts", {}).values() for ln in t.split("\n")
                                              if ln.startswith(("11 ", "? 11 "))]))
    ns = mutant('        both = sorted(tc & ({r["class"] for r in rows if r["class"] not in mr.ENGINE_VALUED + mr.SHOWN_OVER_OWNED} |\n',
                '        both = sorted(tc & ({r["class"] for r in rows if r["class"] not in mr.ENGINE_VALUED} |\n')
    g = comp(uni, ns) if ns else "no needle"
    bad += say(isinstance(g, str) and "AND by its rows" in g and "11" in g,
               "mutant (the UNI exception taken out): the UNI row beside the text refused", g if isinstance(g, str) else "")
    ns = mutant('        both = sorted(tc & ({r["class"] for r in rows if r["class"] not in mr.ENGINE_VALUED + mr.SHOWN_OVER_OWNED} |\n',
                '        both = sorted(tc & ({r["class"] for r in rows} |\n')
    g = comp(qos, ns) if ns else "no needle"
    bad += say(isinstance(g, str) and "AND by its rows" in g and "262" in g,
               "mutant (the QoS exception taken out): the T-CONT row beside the text refused", g if isinstance(g, str) else "")
    g = comp(plan)
    up = None if isinstance(g, str) else [m["_rows_doc"] for m in g["models"] if m["id"] == F][0].get("upload")
    bad += say(bool(up) and up[0]["records"].startswith("000200008000"),
               "an upload plan beside the text: its record of 2 #0 (the text's instance, no row) compiles", g if isinstance(g, str) else up)
    ns = mutant("            stated = stated or (text_insts is not None and (c, i) in text_insts)   "
                "# (lib_dist-mutant: upload_text_inst)\n", "")
    g = comp(plan, ns) if ns else "no needle"
    bad += say(isinstance(g, str) and "the model states no such instance" in g,
               "mutant (the plan blind to the text's instances): 2 #0 refused", g if isinstance(g, str) else "")
    return bad


def rows_selftest_m11(fresh, em, of, src):
    """W1334 §5.8 part M11 (W1420 ruling L2) — A ROW'S LAYOUT FROM THE MODEL'S OWN CLASS ENTRIES, on the synthetic library:
    synth_hand (no table document) states its own class 65410 (a1 1 byte, a2 2, a3 4; a default at a3) — omcid does not model
    it — and a list row (#1, #2) and a parent row (beside ONU-G) of it. Known answers written from the rules: the class's layout,
    uploaded and defaulted sets are the entry's; its rows' instances member. Planted: the entry taken away (the rows have no
    layout: refused, as the start refused the model), a value of another size and one at an attribute the entry lacks (the
    layout is READ), a hand entry with attributes beside a table document holding the class (the existing rule, oem_expand),
    and under values_not_decoded the entry's default standing for the attribute the rows leave (its control without the
    default: the confirmed row refused, naming it). Mutants: the hand entry not read; its defaults not read. -> the failures"""
    bad = 0
    H, R = "synth_hand", "synth_rows"

    def say(ok, why, txt=""):
        print("  %-6s rows: m11 %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def comp(mid, fn, ns=None):
        p = fresh()
        if fn:
            em(p, mid, fn)
        try:
            return (ns["merge"] if ns else merge)(p)
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def doc_of(d, mid):
        return d if isinstance(d, str) else [m["_rows_doc"] for m in d["models"] if m["id"] == mid][0]

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns
    # the known answers (from the rules, not from a run)
    m = source(SYNTH)[1][H]
    info = _class_info(65410, _rows_ctx(m, SYNTH), "m11")
    want_info = {"layouts": [{1: (1, "num"), 2: (2, "num"), 3: (4, "num")}], "uploaded": {1, 2, 3}, "defaulted": {3},
                 "not_read_by": []}
    bad += say(info == want_info, "the model's own class entry is 65410's layout — its attributes at their sizes, uploaded "
               "1-3, defaulted 3 (the entry's)", info)
    want_rows = [{"class": 2, "evidence": "model", "ids": [0]}, {"class": 256, "evidence": "model", "ids": [0]},
                 {"class": 257, "evidence": "model", "ids": [0], "named": [4, 5, 8]},
                 {"class": 7, "evidence": "model", "ids": [0, 1]},
                 {"class": 65410, "evidence": "model", "ids": [1, 2], "named": [1], "named_by_id": {"2": [2]}},
                 {"class": 65410, "evidence": "model", "parents": [{"class": 256}], "values": {"2": "1234"}, "named": [2]}]
    d = doc_of(comp(H, None), H)
    bad += say(not isinstance(d, str) and d["instances"] == {"rows": want_rows},
               "synth_hand compiles: its list row and its parent row of 65410 in the instances member as the known answer",
               d if isinstance(d, str) else d["instances"])
    # planted
    g = comp(H, lambda m: m.pop("classes"))
    bad += say(isinstance(g, str) and "class 65410 has no layout" in g,
               "control: the model's own class entry taken away — its rows have no layout (the start's refusal)", g)
    g = comp(H, lambda m: of(m, 65410)["values"].update({"1": "0a0b"}))
    bad += say(isinstance(g, str) and "attribute 1 holds 2 bytes and the class's attribute is 1" in g,
               "a value of another size than the entry's attribute: refused (the entry's layout is read)", g)
    g = comp(H, lambda m: of(m, 65410)["values"].update({"4": "01"}))
    bad += say(isinstance(g, str) and "the class has no attribute 4" in g,
               "a value at an attribute the entry lacks: refused", g)
    g = comp(R, lambda m: m.setdefault("classes", []).append(
        {"class": 65404, "name": "planted", "attrs": [{"n": 1, "size": 2, "access": "R"}]}))
    bad += say(isinstance(g, str) and "class 65404" in g and "restate what its OEM's tables give" in g,
               "a hand entry with attributes beside a table document holding the class: refused (the existing rule)", g)

    def vnd(keep_default):
        def fn(m):
            m["mib"]["values_not_decoded"] = "planted: the decode read what each row states"
            for r in m["mib"]["classes"]:
                if r["class"] != 65410:
                    r["evidence"] = "provisional"
            # (the list row and the parent row READ a1, a2 per unit — and leave a3. W1443 SV (E) replaces W1420 L1b's reading
            # by value: a value never decides the class, so the case reads them per unit)
            for k in (0, 1):
                r = of(m, 65410, k)
                r.pop("values", None)
                r.pop("values_by_id", None)
                r["per_unit"] = {"1": "read per unit", "2": "read per unit"}
            if not keep_default:
                m["classes"][0].pop("defaults")
        return fn
    d = doc_of(comp(H, vnd(True)), H)
    bad += say(not isinstance(d, str) and 65410 not in (d["instances"].get("ids_alone") or []),
               "values_not_decoded: the entry's default at a3 stands for the attribute the confirmed rows leave — compiled, "
               "65410 not in its ids alone", d if isinstance(d, str) else d["instances"].get("ids_alone"))
    g = comp(H, vnd(False))
    bad += say(isinstance(g, str) and "class 65410" in g and "attribute(s) 3 " in g,
               "control: the same without the entry's default — the confirmed row refused, naming attribute 3", g)
    # mutants
    ns = mutant('    hand = [] if ctx["entries"].get(c) or ctx["raw"].get(c) else ctx["own"].get(c, [])   '
                '# (lib_dist-mutant: hand_layout)\n', "    hand = []\n")
    g = comp(H, None, ns) if ns else "no needle"
    bad += say(isinstance(g, str) and "class 65410 has no layout" in g,
               "mutant (the model's own class entry not read): synth_hand refused", g)
    ns = mutant('            defaulted |= {d["n"] for d in e.get("defaults") or []}   # (lib_dist-mutant: hand_defaults)\n',
                "            pass\n")
    g = comp(H, vnd(True), ns) if ns else "no needle"
    bad += say(isinstance(g, str) and "attribute(s) 3 " in g,
               "mutant (the entry's defaults not read): the planted confirmed row refused", g)
    return bad

def rows_selftest_m21(fresh, em, of, src):
    """W1428 F1 (part M21) — THE VALUES PREDICATE READS WHAT THE CLASS IN FORCE UPLOADS, on planted copies of the synthetic library:
    synth_vnd (values_not_decoded, no table document) planted with a table document of its own whose lists are NOT whole
    (`attrs_whole` false): 131's record lists 1-3 (omcid's class has 1-4: the compiled restatement carries not_read [4], a
    string the module's class uploads), 305's lists 1 with a default (not_read [2, 3]: tables, uploaded by no class); the 131
    row states 1, 2 and 3 per unit. Known answers, written from the rule: 131 in its ids alone and no line of it; the same list
    WHOLE — given by its row (a line); 305 (a not-read table alone) given; the 131 row `model` — refused naming attribute 4; the
    model without values_not_decoded — refused by name; a row naming 4 — refused saying it was not read. Mutants: the rule's line
    out (the old reading: the raw list alone), a table counted, the refusal out, presented's reason out — each caught by its own
    subject's answer, never by a refusal alone. ITS SECOND READER'S V1 (two modes: mode a's 131 record lists 1-4, mode b's 1-3, so
    only mode b's entry carries not_read [4]): a row in force in mode a alone naming 4 compiles (mode a read it) and the same row
    in mode b is refused as not read; without values_not_decoded a row in mode a alone leaving 4 compiles (its decode read the
    whole object there) and in mode b is refused. Mutants: each refusal reading the not-read attributes of every mode (M21's first
    reading). -> the failures"""
    bad = 0
    V, DOC = "synth_vnd", "synth_tables_m21"

    def say(ok, why, txt=""):
        print("  %-6s rows: m21 %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def attr(n, name, size, sbc=False):
        return {"n": n, "name": name, "type": "string" if size > 2 else "u8", "size": size, "read": True, "write": sbc,
                "sbc": sbc, "option": 1, "avc": False}

    def plant(whole, fn=None, two=False):
        p = fresh()
        olt_g = [attr(1, "VendorId", 4), attr(2, "EquipId", 20), attr(3, "Version", 14)]
        doc = {"format": "oem-tables-1", "oem": "synthetic", "image": "SYNTH2", "file": "none",
               "sha256": "5a3a810f912ac257cd0dd7033de17cf10af89301f00e5249d757d75aaafeffdd",
               "src": "synthetic: a planted table document (lib_dist.py --selftest, part M21)", "attrs_whole": whole,
               "classes_whole": True,
               "defined_options": [1], "modes": [{"name": "standard", "std_types": [0]}],
               "tables": [{"index": 1, "class": 131, "name": "SynthOltG", "std": 0, "created_by": "onu", "actions": 384,
                           "attrs": list(olt_g)},
                          {"index": 2, "class": 305, "name": "SynthCfmStack", "std": 0, "created_by": "onu", "actions": 384,
                           "attrs": [attr(1, "Layer2Type", 1)], "defaults": {"1": "00"}}]}
        if two:   # (V1: mode a's 131 record lists 1-4, mode b's 1-3; 305 one record of both)
            doc["modes"] = [{"name": "a", "when": {"olt_identified": True}, "std_types": [0]}, {"name": "b", "std_types": [1]}]
            doc["tables"][0]["attrs"] = olt_g + [attr(4, "TimeOfDay", 14)]
            doc["tables"][1]["std"] = [0, 1]
            doc["tables"].append({"index": 3, "class": 131, "name": "SynthOltG", "std": 1, "created_by": "onu",
                                  "actions": 384, "attrs": list(olt_g)})
        json.dump(doc, open(os.path.join(p, "oem_tables", DOC + ".json"), "w", encoding="utf-8"))

        def m21(m):
            m["tables"] = {"document": DOC, "src": "synthetic: planted (part M21)"}
            of(m, 131)["per_unit"].pop("4")
            # (W1443 SV (E): a value never decides the class — so the 131 row READS 1 / 2 per unit here, and whether the class is
            # in its ids alone stays the not-read attribute 4's question, M21's subject)
            of(m, 131)["per_unit"].update({a: "read per unit" for a in of(m, 131).pop("values", {})})
            if fn:
                fn(m)
        em(p, V, m21)
        return p

    def comp(whole, fn=None, ns=None, two=False):
        try:
            d = (ns["merge"] if ns else merge)(plant(whole, fn, two))
            return [m["_rows_doc"] for m in d["models"] if m["id"] == V][0]
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def alone(d):
        return d if isinstance(d, str) else d["instances"].get("ids_alone") or []

    def line(d, c):
        return isinstance(d, dict) and any(ln.split(" ")[1 if ln.startswith("? ") else 0] == str(c)
                                           for t in d["texts"].values() for ln in t.splitlines() if ln[:1] != "[")

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns
    prov = (lambda m: of(m, 131).update(evidence="provisional"))
    nov = (lambda m: (prov(m), m["mib"].pop("values_not_decoded"), m["mib"]["classes"].remove(of(m, 157)),
                      m["mib"]["classes"].remove(of(m, 130))))
    named = (lambda m: (prov(m), of(m, 131).setdefault("values", {}).update({"4": "00" * 14})))
    d = comp(False, prov)
    bad += say(isinstance(d, dict) and 131 in alone(d) and not line(d, 131) and 305 not in alone(d),
               "not whole: 131 (not_read [4], uploaded by the module's class, stated by no row) in its ids alone, no line; 305 "
               "(not_read [2, 3]: tables alone; its record's default at 1) given by its parent row, not in its ids alone",
               alone(d))
    d = comp(True, prov)
    bad += say(isinstance(d, dict) and 131 not in alone(d) and line(d, 131),
               "the same list WHOLE (4 absent): 131 given by its row", alone(d))
    d = comp(False)
    bad += say(isinstance(d, str) and "evidence model under values_not_decoded" in d and "attribute(s) 4 " in d,
               "not whole, the 131 row `model`: refused, naming attribute 4 (a confirmed row is confirmed in its bytes)", d)
    d = comp(False, nov)
    bad += say(isinstance(d, str) and "row" in d and "(class 131)" in d and "attribute(s) 4 were not read" in d and
               "values_not_decoded" in d, "not whole, the model without values_not_decoded: refused by name (class 131, "
               "attribute 4)", d)
    d = comp(False, named)
    bad += say(isinstance(d, str) and "attribute 4 is one the class's table document did not read" in d,
               "not whole, a row naming the not-read 4: refused saying it was not read", d)
    # V1 (its second reader): the not-read attributes of the modes the row is in force in
    in_a = (lambda m: (prov(m), of(m, 131).update(modes=["a"]), of(m, 131).update(per_unit=dict(of(m, 131)["per_unit"], **{"4": "read"}))))
    in_b = (lambda m: (prov(m), of(m, 131).update(modes=["b"]), of(m, 131).setdefault("values", {}).update({"4": "00" * 14})))
    nov_a = (lambda m: (nov(m), of(m, 131).update(modes=["a"])))
    nov_b = (lambda m: (nov(m), of(m, 131).update(modes=["b"])))
    d = comp(False, in_a, two=True)
    bad += say(isinstance(d, dict) and 131 not in alone(d) and line(d, 131),
               "V1, two modes: a row in force in mode a alone naming 4 (mode a's record lists it) compiles, 131 given by its row",
               d if isinstance(d, str) else alone(d))
    d = comp(False, in_b, two=True)
    bad += say(isinstance(d, str) and "attribute 4 is one the class's table document did not read" in d,
               "V1 control: the same row in mode b alone (its entry's not_read [4]) refused as not read", d)
    d = comp(False, nov_a, two=True)
    bad += say(isinstance(d, dict) and line(d, 131),
               "V1, two modes, no values_not_decoded: a row in mode a alone leaving 4 compiles (mode a read it)",
               d if isinstance(d, str) else alone(d))
    d = comp(False, nov_b, two=True)
    bad += say(isinstance(d, str) and "attribute(s) 4 were not read" in d,
               "V1 control: the same row in mode b alone refused (its decode cannot have read 4 there)", d)
    # the mutants — each caught by its own subject's answer (a refusal of another kind does not count)
    PRES = ("            if nrs and all(n in nr for nr, _ in nrs):   # (W1428 F1, part M21: its true reason — lib_dist-mutant: "
            "presented_modes)\n")
    CLAIM = ("                left = [n for n in values_left(c, i, r, info) if any(n in up for _, up in nrs)]   # (lib_dist-mutant: "
             "claim_modes)\n")
    for why, needle, repl, fn, two, ok_of in (
            ("the rule's line out (the old reading: the raw list alone)",
             "        uploaded |= up   # (lib_dist-mutant: not_read_uploaded)\n", "        pass\n", prov, False,
             lambda d: isinstance(d, dict) and 131 not in alone(d) and line(d, 131)),
            ("a table counted", "            up |= nr & _uploads(lay)\n", "            up |= {n for n in nr if n <= 16}\n", prov,
             False, lambda d: isinstance(d, dict) and 305 in alone(d)),
            ("the refusal out", "        if not vnd and c not in eo:   # (lib_dist-mutant: not_read_whole_claim)\n",
             "        if False:\n", nov, False, lambda d: isinstance(d, dict) and line(d, 131)),
            ("presented's reason out", PRES, "            if False:\n",
             named, False, lambda d: isinstance(d, str) and "no record of the class in its table document defines" in d),
            ("presented reads every entry (M21's first reading)", PRES,
             "            if any(n in nr for _, _, nr, _ in info[\"not_read_by\"]):\n", in_a, True,
             lambda d: isinstance(d, str) and "attribute 4 is one the class's table document did not read" in d),
            ("the whole-object claim reads every entry (M21's first reading)", CLAIM,
             CLAIM.replace("any(n in up for _, up in nrs)", "any(n in up for _, _, _, up in info[\"not_read_by\"])"), nov_a, True,
             lambda d: isinstance(d, str) and "attribute(s) 4 were not read" in d)):
        ns = mutant(needle, repl)
        ok = ns is not None and ok_of(comp(False, fn, ns, two))
        bad += say(ok, "mutant '%s' moves its known answer" % why, "no needle" if ns is None else "")
    return bad


def rows_selftest_m28(fresh, em, of, src):
    """W1334 part M28 — A TABLE DOCUMENT'S OMCC MASKS AT THE VERSION ITS MODEL STATES, through the whole compile (merge) on planted
    copies of the synthetic library: synth_vnd planted with a table document of its own (whole lists) whose OLT-G (131) record
    carries attribute 2 at OMCC mask 0x300 (the others 0x3ff), and its 131 row stating 1 and 2. Known answers, written from the
    rule: at version 160 (bit 0x080) the row naming 2 is refused as an attribute no record of the class defines (the records are
    read AS THE ONT SHOWS THEM at the version: _rows_ctx); at 162 (bit 0x200) it compiles; the row stating 1 alone at 160
    compiles, and the table block's 131 entry lists 1, 3, 4 with its omcc_src (a text: the installed document has none of it,
    nor any omcc_mask); the model stating no version (257.2 not known, as committed) is refused by name (the model, cell 257.2);
    a second model naming the document at another version is refused naming both. Mutant: the records read as written
    (raw_at_version) — the row naming 2 at 160 compiles. -> the failures"""
    bad = 0
    V, R, DOC = "synth_vnd", "synth_vnd_b", "synth_tables_m28"

    def say(ok, why, txt=""):
        print("  %-6s rows: m28 %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def attr(n, name, size, mask):
        return {"n": n, "name": name, "type": "string" if size > 2 else "u8", "size": size, "read": True, "write": False,
                "sbc": False, "option": 1, "avc": False, "omcc_mask": mask}

    def plant(omcc, fn=None, other=None):
        p = fresh()
        doc = {"format": "oem-tables-1", "oem": "synthetic", "image": "SYNTH28", "file": "none",
               "sha256": "c1e2f9a7d37b4c0b8a5e6f1d2c3b4a5968778695a4b3c2d1e0f9a8b7c6d5e4f3",
               "src": "synthetic: a planted table document (lib_dist.py --selftest, part M28)", "attrs_whole": True,
               "classes_whole": True,
               "defined_options": [1], "modes": [{"name": "standard", "std_types": [0]}],
               "tables": [{"index": 1, "class": 131, "name": "SynthOltG", "std": 0, "created_by": "onu", "actions": 384,
                           "attrs": [attr(1, "VendorId", 4, "0x3ff"), attr(2, "EquipId", 20, "0x300"),
                                     attr(3, "Version", 14, "0x3ff"), attr(4, "TimeOfDay", 14, "0x3ff")]}]}
        json.dump(doc, open(os.path.join(p, "oem_tables", DOC + ".json"), "w", encoding="utf-8"))

        def m28(m):
            m["tables"] = {"document": DOC, "src": "synthetic: planted (part M28)"}
            if omcc is not None:
                m["identity"]["257.2"] = {"v": omcc, "src": "synthetic: planted (part M28)"}
            if fn:
                fn(m)
        em(p, V, m28)
        if other is not None:   # (a second model of the same build: synth_vnd's copy R, its device beside it)
            for sub, key in (("models", "id"), ("devices.d", "name")):
                d = json.load(open(os.path.join(p, sub, V + ".json"), encoding="utf-8"))
                d[key] = R
                if sub == "devices.d":
                    d["model"] = R
                json.dump(d, open(os.path.join(p, sub, R + ".json"), "w", encoding="utf-8"))
            em(p, R, lambda m: (m["identity"].update({"257.2": {"v": other, "src": "synthetic: planted (part M28)"}}),
                                of(m, 131)["values"].update({"2": "00" * 20})))   # (its row whole at its own version)
        return p

    def comp(omcc, fn=None, ns=None, other=None):
        try:
            return (ns["merge"] if ns else merge)(plant(omcc, fn, other))
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def ent(d, c):
        b = [m["_oem_block"] for m in d["models"] if m["id"] == V][0]
        return [e for e in b["classes"] if e["class"] == c]
    one = (lambda m: of(m, 131)["values"].pop("2"))
    d = comp(160)
    bad += say(isinstance(d, str) and "attribute 2 is one no record of the class in its table document defines" in d,
               "version 160: the row naming 131.2 (masked out at the version) refused as not presented", d)
    d = comp(162)
    bad += say(isinstance(d, dict), "control, version 162 (bit 0x200 inside 0x300): the same row compiles", d)
    d = comp(160, one)
    e = ent(d, 131) if isinstance(d, dict) else d
    bad += say(isinstance(d, dict) and [[a["n"] for a in x["attrs"]] for x in e] == [[1, 3, 4]] and
               "absent at OMCC version 160" in e[0].get("omcc_src", ""),
               "version 160, the row stating 1 alone: compiles; 131's entry lists 1, 3, 4 with its omcc_src", e)
    if isinstance(d, dict):
        _, tabs, _ = installed(d)
        txt = "".join(text(t) for t in tabs if t["id"] == DOC)
        bad += say(txt and "omcc_mask" not in txt and "omcc_src" not in txt and '"n":2,' not in txt and '"n":3,' in txt,
                   "…and the installed table document holds the result alone: no omcc_mask, no omcc_src, no attribute 2")
    d = comp(None, one)
    bad += say(isinstance(d, str) and "model %s" % V in d and "cell 257.2" in d and DOC in d,
               "no version stated (257.2 not known, as committed): refused by name — the model, the document, the cell", d)
    d = comp(160, one, other=162)
    bad += say(isinstance(d, str) and DOC in d and "different versions" in d and "%s: 160" % V in d and "%s: 162" % R in d,
               "a second model naming the document at version 162: refused, naming both with their versions", d)
    needle = ("            ctx[\"raw\"].setdefault(t[\"class\"], []).append(gen_oem_classes.at_version(t, at)[0])   "
              "# (lib_dist-mutant: raw_at_version)\n")
    ns = None
    if src.count(needle) == 1:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "            ctx[\"raw\"].setdefault(t[\"class\"], []).append(t)\n"), "lib_dist_mutant",
                     "exec"), ns)
    d = comp(160, None, ns) if ns else "no needle"
    bad += say(ns is not None and isinstance(d, dict),
               "mutant 'the records read as written' (raw_at_version): the row naming 131.2 at 160 compiles", d)
    return bad


def plugin_lists(csrc):
    """the daemon's plug-in unit type lists as its source text declares them (omcid_me_equip.c): {cp_cp_type: (…), cp_plugin:
    (…)}, None for a list it does not declare in that form"""
    out = {}
    for name in ("cp_cp_type", "cp_plugin"):
        mm = re.search(r"static const u16 %s\[\] = \{([0-9, ]+)\};" % name, csrc)
        out[name] = tuple(int(x) for x in mm.group(1).split(",")) if mm else None
    return out


def plugin_equal(cl, mr):
    """the daemon's lists are the checker's ONE tuple: a circuit pack's types ARE mib_rows.PLUGIN_TYPES, a cardholder's 0 and
    them (mib_rows.PLUGIN_ATTRS: 5.1 / 5.2 take 0, 6.1 does not)"""
    return cl == {"cp_cp_type": tuple(mr.PLUGIN_TYPES), "cp_plugin": (0,) + tuple(mr.PLUGIN_TYPES)} and \
        mr.PLUGIN_ATTRS == {(5, 1): True, (5, 2): True, (6, 1): False}


def selftest_m12():
    """W1334 part M12 (b) on copies of the SYNTHETIC library (test/lib_rows) — (1) THE ID GRAMMAR AT ITS BOUNDARY, THROUGH THE
    HOST LOADER (omcid_mibdump: the daemon's library load, src/omcid/mibequiv/mibdump.c): a table document's id and a model's id
    of 40 characters compile and LOAD (`library 1`, the device in force); a dotted id and a 41-character one, of a table and of a
    model, are REFUSED by the compiler, naming them — and with the grammar taken out of a copy of this module (the mutant) they
    compile and the LOADER refuses each (`library 0`, the table's refusal naming THAT table: omcid_library.c `where` before its
    check), so the two grammars agree on both sides of the boundary; (2) THE PLUG-IN TYPES: a cardholder row stating type 39 is
    refused naming cp_type_any, and compiles with the word; a circuit pack row stating nothing over a class default 00 is refused,
    with type 22 stated it compiles; the mutant (the check taken out) compiles the type-39 case; (3) mib_rows.PLUGIN_TYPES equal to
    the daemon's lists (omcid_me_equip.c), and a control (a list one type short) unequal. -> the failures"""
    import importlib.util
    import subprocess
    bad = 0
    mr = mib_rows()

    def say(ok, why, txt=""):
        print("  %-6s m12: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok
    src = open(os.path.abspath(__file__), encoding="utf-8").read()

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns
    omng = os.path.normpath(os.path.join(HERE, "..", ".."))
    r = subprocess.run(["make", "-s", "--no-print-directory", "-C", omng, "build/host/omcid_mibdump"], capture_output=True,
                       text=True)
    tool = os.path.join(omng, "build", "host", "omcid_mibdump")
    if r.returncode or not os.access(tool, os.X_OK):
        return say(False, "the host loader (omcid_mibdump) builds", r.stderr.strip()[-300:])
    spec = importlib.util.spec_from_file_location("lib_dist_m12_prt", os.path.join(omng, "tools", "corpus",
                                                                                   "profile_roundtrip.py"))
    prt = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(prt)
    with tempfile.TemporaryDirectory(prefix="lib_dist_m12.") as t:
        s2 = os.path.join(t, "s2")
        os.makedirs(os.path.join(s2, "etc"))
        os.symlink(os.path.join(omng, "src", "omcid", "test", "fixtures", "mibs"), os.path.join(s2, "etc", "mibs"))
        n = [0]

        def fresh():
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            shutil.copytree(SYNTH, p)
            return p

        def jed(path, fn):
            d = json.load(open(path, encoding="utf-8"))
            fn(d)
            json.dump(d, open(path, "w", encoding="utf-8"))

        def table_as(p, new):
            os.rename(os.path.join(p, "oem_tables", "synth_tables.json"), os.path.join(p, "oem_tables", new + ".json"))
            for f in sorted(os.listdir(os.path.join(p, "models"))):
                jed(os.path.join(p, "models", f), lambda m: (m.get("tables") or {}).get("document") == "synth_tables" and
                    m["tables"].__setitem__("document", new))

        def model_as(p, old, new):
            os.rename(os.path.join(p, "models", old + ".json"), os.path.join(p, "models", new + ".json"))
            jed(os.path.join(p, "models", new + ".json"), lambda m: m.__setitem__("id", new))
            for f in sorted(os.listdir(os.path.join(p, "devices.d"))):
                jed(os.path.join(p, "devices.d", f), lambda d: d.get("model") == old and d.__setitem__("model", new))

        def comp(p, ns=None):
            """-> (the compiled document, None) or (None, the refusal)"""
            try:
                return (ns["merge"] if ns else merge)(p), None
            except (ns["Refused"] if ns else Refused) as e:
                return None, str(e)

        def load(p, doc, dev, ns=None):
            """THE HOST LOADER over a unit root holding the compiled library (its documents) naming device dev -> (library
            line, persona line)"""
            n[0] += 1
            libdir = os.path.join(t, "lib%d" % n[0])
            for k, v in (ns["installed_files"] if ns else installed_files)(doc).items():
                os.makedirs(os.path.dirname(os.path.join(libdir, k)), exist_ok=True)
                open(os.path.join(libdir, k), "w", encoding="utf-8").write(v)
            for sub in DOC_DIRS:
                os.makedirs(os.path.join(libdir, sub), exist_ok=True)
            root = os.path.join(t, "root%d" % n[0])
            prt.make_root(root, json.load(open(os.path.join(libdir, "personas.json"), encoding="utf-8")), {"persona": dev}, {},
                          s2, tables=os.path.join(libdir, TABLE_DIR))
            for f in os.listdir(os.path.join(p, "persona")):
                shutil.copyfile(os.path.join(p, "persona", f), os.path.join(root, "usr", "share", "omci-ng", "persona", f))
            rr = subprocess.run([tool, "--root", root], capture_output=True, timeout=120, encoding="utf-8",
                                errors="surrogateescape")
            lines = rr.stdout.splitlines()
            one = lambda k: next((x[len(k) + 1:] for x in lines if x.startswith(k + " ")), None)   # noqa: E731
            return one("library") or "(none: rc %d %s)" % (rr.returncode, rr.stderr.strip()[-200:]), one("persona")
        # (1) the boundary: 40 characters, a table's and a model's id, compiled and loaded
        T40, M40 = "synth_tables_" + "x" * 27, "synth_vnd_" + "y" * 30
        p = fresh()
        table_as(p, T40)
        model_as(p, "synth_vnd", M40)
        doc, why = comp(p)
        ok = doc is not None
        bad += say(ok, "a table document's id and a model's id of 40 characters compile", why)
        if ok:
            for dev in ("synth_rows", "synth_vnd"):   # (synth_rows names the 40-character table, synth_vnd is the model)
                lib, per = load(p, doc, dev)
                bad += say(lib.startswith("1 ") and per == dev, "the host loader takes them: device %s in force" % dev,
                           "library %s, persona %s" % (lib, per))
        off = mutant("    if not isinstance(s, str) or not ID_RE.match(s):\n", "    if False:\n")
        bad += say(off is not None, "the mutant (the id grammar taken out) is made")
        for kind, bad_id in (("table", "synth.tables"), ("table", "synth_tables_" + "x" * 28), ("model", "synth.vnd"),
                             ("model", "synth_vnd_" + "y" * 31)):
            p = fresh()
            table_as(p, bad_id) if kind == "table" else model_as(p, "synth_vnd", bad_id)
            doc, why = comp(p)
            bad += say(doc is None and repr(bad_id) in (why or "") and ID_WORDS in why,
                       "a %s id %r (%d characters) is refused by the compiler, naming it" % (kind, bad_id, len(bad_id)),
                       why or "compiled")
            if off is None:
                continue
            doc, why = comp(p, off)
            if doc is None:
                bad += say(False, "the mutant compiles the %s id %r" % (kind, bad_id), why)
                continue
            lib, per = load(p, doc, "synth_rows" if kind == "table" else "synth_vnd", off)
            want = "oem table %s: its id is not" % bad_id if kind == "table" else "device synth_vnd: a device names its model"
            bad += say(lib.startswith("0 ") and want in lib,
                       "the host loader refuses the %s id %r too — the WHOLE library, naming it" % (kind, bad_id),
                       "library %s" % lib)
        # (2) the plug-in types
        row = lambda c, ids, **kw: dict({"class": c, "ids": ids, "routine": "r", "address": "0x1", "rule": "planted"}, **kw)  # noqa
        R = os.path.join("models", "synth_rows.json")

        def plant(p, rw, word=False, default=None, model=R):
            jed(os.path.join(p, model), lambda m: m["mib"]["classes"].append(rw))
            if word:
                jed(os.path.join(p, model), lambda m: m.update(policy={"behaviours": ["cp_type_any"]},
                                                           policy_src="synthetic: the selftest's word"))
            if default is not None:
                def add(d):
                    k = max(x["index"] for x in d["tables"]) + 1
                    d["tables"].append({"index": k, "class": 6, "name": "SynthCircuitPack", "std": 0, "created_by": "onu",
                                        "actions": 256, "attrs": [
                                            {"n": 1, "name": "Type", "type": "u8", "size": 1, "read": True, "write": False,
                                             "sbc": False, "option": 1, "avc": False},
                                            {"n": 2, "name": "Ports", "type": "u8", "size": 1, "read": True, "write": False,
                                             "sbc": False, "option": 1, "avc": False}],
                                        "defaults": {"1": default}})
                jed(os.path.join(p, "oem_tables", "synth_tables.json"), add)
        C2M = os.path.join("models", "synth_rows_cfg2.json")   # (values_not_decoded: a class may be in its ids alone)
        for why, rw, word, dflt, want, model in (
                ("a cardholder row stating plug-in type 39 (5.1) without the word: refused, naming cp_type_any",
                 row(5, [257], values={"1": "27"}), False, None, "plug-in unit type 39", R),
                ("... with the model's policy word cp_type_any: compiled", row(5, [257], values={"1": "27"}), True, None, None, R),
                ("a cardholder row stating 0 (an empty slot): compiled", row(5, [257], values={"1": "00", "2": "00"}), False,
                 None, None, R),
                ("a circuit pack row stating nothing over its class default 00 (6.1): refused, naming cp_type_any",
                 row(6, [257]), False, "00", "its class's default — is the plug-in unit type 0", R),
                ("... the same row stating type 22: compiled", row(6, [257], values={"1": "16"}), False, "00", None, R),
                # part M10 (W1420 L1d): a per-unit attribute takes the class's default at the build, so a per-unit type is judged
                # by that default as an unnamed one is
                ("a circuit pack row whose type (6.1) is PER UNIT over its class default 00: refused, naming cp_type_any",
                 row(6, [257], per_unit={"1": "the unit's own"}), False, "00", "its class's default — is the plug-in unit type 0",
                 R),
                ("... the same per-unit row over a class default 22: compiled", row(6, [257], per_unit={"1": "the unit's own"}),
                 False, "16", None, R),
                # part M9's ids alone (synth_rows_cfg2 states values_not_decoded): a class one of whose ids leaves an uploaded
                # attribute unsaid lays no image — the default 00 is never laid, the module gives the bytes: not checked
                ("a circuit pack row IN ITS IDS ALONE (attribute 2 unsaid) over the class default 00: compiled",
                 row(6, [257], evidence="provisional"), False, "00", None, C2M),
                # (W1443 SV (E) replaces W1420 L1b here: a value never takes the class from its ids alone — it is SHOWN, the
                # engine keeps its own card type, so the module's type list is not read; the list holds on a line's type)
                ("... the same row stating attribute 2 (still in its ids alone: a shown value) over the default 00: compiled",
                 row(6, [257], evidence="provisional", values={"2": "01"}), False, "00", None, C2M)):
            p = fresh()
            plant(p, rw, word, dflt, model)
            doc, got = comp(p)
            ok = (doc is not None) if want is None else (doc is None and want in got and "cp_type_any" in got)
            bad += say(ok, why, got or "compiled")
        pm = mutant("                if t not in ok:   # (lib_dist-mutant: plugin_type)\n", "                if False:\n")
        p = fresh()
        plant(p, row(5, [257], values={"1": "27"}))
        bad += say(pm is not None and comp(p, pm)[0] is not None,
                   "the mutant (the plug-in check taken out) compiles the type-39 row")
        am = mutant("        if c not in alone:   # (a class in its ids alone lays no image: the module's own bytes — lib_dist-mutant: "
                    "plugin_alone)\n", "        if True:\n")
        p = fresh()
        plant(p, row(6, [257], evidence="provisional"), False, "00", C2M)
        bad += say(am is not None and comp(p, am)[0] is None and comp(p)[0] is not None,
                   "the mutant (the ids-alone skip taken out) refuses the ids-alone row the tree compiles")
        # (3) the ONE list, equal to the daemon's
        csrc = open(os.path.join(omng, "src", "omcid", "omcid_me_equip.c"), encoding="utf-8").read()
        cl = plugin_lists(csrc)
        bad += say(plugin_equal(cl, mr), "mib_rows.PLUGIN_TYPES is the daemon's list (omcid_me_equip.c cp_cp_type; cp_plugin = 0 "
                   "+ it)", cl)
        ctl = plugin_lists(csrc.replace(", 32, 35, 37 };   /* 0x455098 */", ", 32, 35 };   /* 0x455098 */"))
        bad += say(ctl != cl and not plugin_equal(ctl, mr), "control: a daemon list one type short reads unequal", ctl)
    return bad


def selftest_m15():
    """W1334 part M15 (W1422 P3, P7, L10) on copies of the SYNTHETIC library (test/lib_rows): (a) THE ONE PREDICATE — mib_rows.HANDLED
    equal to the classes the daemon's handler groups register (handled_from_code over src/omcid), a planted group's class seen, the
    tuple one class short unequal; a KEPT class a row states (65528 planted: its record in mode b's table alone) compiles no
    `replaces`, its known-false entry (mode a) the restatement, the row's values judged on the module's layout — one at another
    width refused naming the class kept; a rows model's own entry with `attrs` of a kept class refused; a model's entry with
    `attrs` beside a record of its class in its table document refused (M11.6 (1)); a confirmed row of a class whose only layout
    is a provisional entry of the model's refused (M11.6 (2)); (c) a MIB text's cardholder line of type 39 refused unless the
    model states cp_type_any. Each refusal's mutant (the rule taken out of a copy of this module) compiles. -> the failures"""
    bad = 0
    mr = mib_rows()
    MUT = "lib_dist-mutant" + ": "   # (split: the needle is found once, in the code)

    def say(ok, why, txt=""):
        print("  %-6s m15: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok
    src = open(os.path.abspath(__file__), encoding="utf-8").read()

    def mutant(needle):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        lines = src.split("\n")
        k = next(i for i, ln in enumerate(lines) if needle in ln)
        ind = lines[k][:len(lines[k]) - len(lines[k].lstrip())]
        lines[k] = ind + {MUT + "template_kept": "got = set(got)",
                          MUT + "kept_carrier": "known = [e for e in ents if e.get(\"known\") is not False]"}.get(
            needle, "if False:")
        if needle == MUT + "kept_carrier":
            lines[k + 1] = ind + "alone = [e for e in ents if e.get(\"known\") is False and \"attrs\" in e]"
        exec(compile("\n".join(lines), "lib_dist_mutant", "exec"), ns)
        return ns
    # (a) the one predicate: the daemon's groups' classes
    omcid = os.path.join(HERE, "..", "omcid")
    h, unk = handled_from_code(omcid)
    bad += say(not unk and tuple(sorted(h)) == tuple(mr.HANDLED),
               "mib_rows.HANDLED is the classes the daemon's handler groups register (%d, read from src/omcid)" % len(h),
               (sorted(set(h) ^ set(mr.HANDLED)), unk))
    bad += say(set(mr.ENGINE_OWNED) | set(mr.MODULE_MADE) <= set(h) and all(mr.keeps(c) for c in h) and not mr.keeps(65000),
               "keeps() is the handler groups' set: the engine-owned and module-made classes among them, 65000 not kept")
    with tempfile.TemporaryDirectory() as td:
        for f in os.listdir(omcid):
            if f.endswith((".c", ".h")):
                shutil.copyfile(os.path.join(omcid, f), os.path.join(td, f))
        with open(os.path.join(td, "omcid_me_planted.c"), "w", encoding="utf-8") as fh:
            fh.write("#define PLANTED_CLASS 65001u\nstatic const struct me_class me_planted = { .class_id = PLANTED_CLASS, .name = "
                     "\"p\" };\nstatic const struct me_class *const planted_classes[] = { &me_planted };\nstatic const struct "
                     "omcid_group planted_group = { \"planted\", planted_classes, 1, NULL, 0, NULL };\nOMCID_GROUP(planted_group);\n")
        h2, u2 = handled_from_code(td)
    bad += say(65001 in h2 and not u2 and tuple(sorted(h2)) != tuple(mr.HANDLED) and
               tuple(sorted(h)) != tuple(c for c in mr.HANDLED if c != 65528),
               "a planted group's class (a #define) is seen and breaks the equality; the tuple one class short is unequal",
               (65001 in h2, u2))
    with tempfile.TemporaryDirectory(prefix="lib_dist_m15.") as t:
        def fresh():
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            shutil.copytree(SYNTH, p)
            return p

        def jed(path, fn):
            d = json.load(open(path, encoding="utf-8"))
            fn(d)
            json.dump(d, open(path, "w", encoding="utf-8"))

        def comp(p, ns=None):
            try:
                return (ns["merge"] if ns else merge)(p), None
            except (ns["Refused"] if ns else Refused) as e:
                return None, str(e)
        R, T = os.path.join("models", "synth_rows.json"), os.path.join("oem_tables", "synth_tables.json")

        def kept_row(p, values):
            def tab(d):
                d["tables"].append({"index": 900, "class": 65528, "name": "PlantedLoop", "std": 11, "created_by": "onu",
                                    "actions": 384, "attrs": [
                                        {"n": k + 1, "name": "a%d" % (k + 1), "type": tp, "size": sz, "read": True,
                                         "write": k > 0, "sbc": False, "option": 1, "avc": False}
                                        for k, (tp, sz) in enumerate((("string", 4), ("u16", 2), ("u16", 2)))],
                                    "defaults": {"1": "00000000", "2": "0001", "3": "0001"}})
            jed(os.path.join(p, T), tab)
            jed(os.path.join(p, R), lambda m: m["mib"]["classes"].append(
                {"class": 65528, "ids": [0], "values": values, "routine": "r", "address": "0x1", "rule": "planted"}))

        def ents(doc, c):
            return [e for e in syn_block(doc)["classes"] if e["class"] == c]
        # a kept class a row states: no replaces, its known-false entry the restatement, the row compiled
        p = fresh()
        kept_row(p, {"1": "00000000"})
        doc, why = comp(p)
        e = ents(doc, 65528) if doc else why
        bad += say(doc is not None and [(x.get("known"), x.get("mode"), "replaces" in x, [a["size"] for a in x.get("attrs", [])],
                                         x.get("defaults")) for x in e] ==
                   [(False, "a", False, [4, 2, 2], [{"n": 2, "hex": "0001"}, {"n": 3, "hex": "0001"}]),
                    (None, None, False, [4, 2, 2], [{"n": 2, "hex": "0001"}, {"n": 3, "hex": "0001"}])],
                   "a KEPT class a row states (65528, its record in mode b's table alone): no replaces; mode a's known-false "
                   "entry the restatement with the table's defaults; the row compiles", e)
        ns = mutant(MUT + "kept_carrier")
        d2, w2 = comp(p, ns) if ns else (None, "no needle")
        bad += say(d2 is None and "differs by mode" in (w2 or ""), "mutant (a kept class's known-false entry read as a layout of "
                   "its own): the row's attribute 1 differs by mode — refused", w2 or "compiled")
        # ... a row's value at another width than the module's: refused, naming the class kept
        p = fresh()
        kept_row(p, {"2": "00000001"})
        doc, why = comp(p)
        bad += say(doc is None and "class 65528" in (why or "") and "the module keeps this class" in (why or ""),
                   "a row of the kept class stating 4 bytes where the module's attribute holds 2: refused, naming the class kept",
                   why or "compiled")
        # a rows model's own entry with attrs of a kept class
        p = fresh()
        jed(os.path.join(p, R), lambda m: m.setdefault("classes", []).append(
            {"class": 65528, "name": "own", "attrs": [{"n": 1, "name": "a1", "size": 4, "access": "R"}]}))
        doc, why = comp(p)
        bad += say(doc is None and "class 65528" in (why or "") and "keeps" in (why or ""),
                   "a rows model's own entry with attributes of a kept class (65528): refused, naming it", why or "compiled")
        ns = mutant(MUT + "own_kept")
        d2, w2 = comp(p, ns) if ns else (None, "no needle")
        bad += say(d2 is not None, "mutant (the rule taken out): it compiles", w2)
        # a model entry with attrs beside a record of its class (247: the record compiles no entry — another layout, given by none)
        p = fresh()
        jed(os.path.join(p, R), lambda m: m.setdefault("classes", []).append(
            {"class": 247, "name": "hand", "attrs": [{"n": 1, "name": "a1", "size": 1, "access": "R"}]}))
        doc, why = comp(p)
        bad += say(doc is None and "class 247" in (why or "") and "table record" in (why or ""),
                   "a model's entry with attributes beside a record of its class in its table document (247): refused",
                   why or "compiled")
        ns = mutant(MUT + "hand_beside_record")
        d2, w2 = comp(p, ns) if ns else (None, "no needle")
        bad += say(d2 is not None, "mutant (the rule taken out): it compiles", w2)
        # a confirmed row over a provisional entry of the model's own (synth_hand's 65410)
        p = fresh()
        jed(os.path.join(p, "models", "synth_hand.json"), lambda m: m["classes"][0].update(evidence="provisional"))
        doc, why = comp(p)
        bad += say(doc is None and "class 65410" in (why or "") and "provisional" in (why or ""),
                   "a confirmed row of a class whose only layout is the model's provisional entry (65410): refused",
                   why or "compiled")
        ns = mutant(MUT + "row_above_entry")
        d2, w2 = comp(p, ns) if ns else (None, "no needle")
        bad += say(d2 is not None, "mutant (the rule taken out): it compiles", w2)
        # (c) a MIB text's cardholder of type 39
        p = fresh()
        with open(os.path.join(p, "persona", "synth_text.ini"), "a", encoding="utf-8") as f:
            f.write("5 0x0101 39 39 0 0 0 0 0 0 0\n")
        doc, why = comp(p)
        bad += say(doc is None and "type 39" in (why or "") and "cp_type_any" in (why or "") and "synth_text" in (why or ""),
                   "a MIB text's cardholder line of type 39: refused, naming the model, the line and cp_type_any",
                   why or "compiled")
        ns = mutant(MUT + "text_plugin")
        d2, w2 = comp(p, ns) if ns else (None, "no needle")
        bad += say(d2 is not None, "mutant (the check taken out): it compiles", w2)
        jed(os.path.join(p, "models", "synth_text.json"), lambda m: m.update(
            policy={"behaviours": ["cp_type_any"]}, policy_src="synthetic: the selftest's word"))
        doc, why = comp(p)
        bad += say(doc is not None, "... with cp_type_any stated: it compiles", why)
        # (b) M16 — a table record of a class omcid models (171) whose attributes were NOT READ (`attrs` null), shared by a TEXT model:
        # the compiled entry is {class, name, actions} and THE HOST LOADER takes it (omcid_mibdump: `library 1`, `tables 1 -`, the
        # text model in force); the boundary's control: the same compiled entry with a default beside it is refused by the loader
        bad += m16_boundary(t, fresh, jed, comp, say)
    return bad


def m16_boundary(t, fresh, jed, comp, say):
    """selftest_m15's part M16 case (see its call) -> the failures"""
    import importlib.util
    import subprocess
    bad = 0
    omng = os.path.normpath(os.path.join(HERE, "..", ".."))
    r = subprocess.run(["make", "-s", "--no-print-directory", "-C", omng, "build/host/omcid_mibdump"], capture_output=True,
                       text=True)
    tool = os.path.join(omng, "build", "host", "omcid_mibdump")
    if r.returncode or not os.access(tool, os.X_OK):
        return say(False, "m16: the host loader (omcid_mibdump) builds", r.stderr.strip()[-300:])
    spec = importlib.util.spec_from_file_location("lib_dist_m16_prt", os.path.join(omng, "tools", "corpus", "profile_roundtrip.py"))
    prt = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(prt)
    s2 = os.path.join(t, "s2")
    os.makedirs(os.path.join(s2, "etc"), exist_ok=True)
    if not os.path.lexists(os.path.join(s2, "etc", "mibs")):
        os.symlink(os.path.join(omng, "src", "omcid", "test", "fixtures", "mibs"), os.path.join(s2, "etc", "mibs"))

    def load(p, files, tag):
        libdir = os.path.join(t, "m16lib_" + tag)
        for k, v in files.items():
            os.makedirs(os.path.dirname(os.path.join(libdir, k)), exist_ok=True)
            open(os.path.join(libdir, k), "w", encoding="utf-8").write(v)
        for sub in DOC_DIRS:
            os.makedirs(os.path.join(libdir, sub), exist_ok=True)
        root = os.path.join(t, "m16root_" + tag)
        prt.make_root(root, json.load(open(os.path.join(libdir, "personas.json"), encoding="utf-8")), {"persona": "synth_text"},
                      {}, s2, tables=os.path.join(libdir, TABLE_DIR))
        for f in os.listdir(os.path.join(p, "persona")):
            shutil.copyfile(os.path.join(p, "persona", f), os.path.join(root, "usr", "share", "omci-ng", "persona", f))
        rr = subprocess.run([tool, "--root", root], capture_output=True, timeout=120, encoding="utf-8", errors="surrogateescape")
        lines = rr.stdout.splitlines()
        return {k: next((x[len(k) + 1:] for x in lines if x.startswith(k + " ")), None) for k in ("library", "tables", "persona")}
    p = fresh()
    jed(os.path.join(p, "oem_tables", "synth_tables.json"),
        lambda d: next(x for x in d["tables"] if x["class"] == 171).update(attrs=None))
    jed(os.path.join(p, "models", "synth_text.json"), lambda m: (m.update(tables={"document": "synth_tables"}), m["mib"].update(
        builds=["SYNTH1"], configuration={"board": {"v": "synthetic board 1", "kind": "product", "src": "synthetic: m16"}})))
    doc, why = comp(p)
    e = [x for x in syn_block(doc)["classes"] if x["class"] == 171] if doc else why
    bad += say(doc is not None and e == [{"class": 171, "name": "SynthExtVlan", "actions": 424}],
               "m16: a record of a class omcid models with attrs null, its document shared by a text model: the entry {class, "
               "name, actions}", e)
    if doc is None:
        return bad
    files = installed_files(doc)
    got = load(p, files, "taken")
    bad += say((got["library"] or "").startswith("1 ") and got["tables"] == "1 -" and got["persona"] == "synth_text",
               "m16: the host loader takes it: library 1, tables 1 -, the text model in force", got)
    k = next(k for k in files if k.startswith(TABLE_DIR + "/") and '"class":171,"name":"SynthExtVlan","actions":424}' in files[k])
    files[k] = files[k].replace('"class":171,"name":"SynthExtVlan","actions":424}',
                                '"class":171,"name":"SynthExtVlan","actions":424,"defaults":[{"n":1,"hex":"01"}]}')
    got = load(p, files, "refused")
    bad += say(got["persona"] != "synth_text" and "needs its attrs" in (got["tables"] or ""),
               "m16: the control — the same entry with a default beside it: the loader refuses it (a template device's class "
               "needs its attrs), no model in force", got)
    return bad


def selftest_m14():
    """W1334 part M14 (iii) on copies of the SYNTHETIC library — (1) THE FORM JUDGED AS THE MODULE JUDGES IT: every case of the
    shared vectors (common/key_vectors.json) of an option the loader's opt_value() reads, its non-empty value through
    option_takes() = the case's verdict; (2) THE COMPILER: a shape option out of the loader's form (pon_slot as a text, 256, a
    fraction; ip_hosts 0; veip_layout prx; module_mib with a /) refused naming the member, in form compiled (PRX126 too: the
    VEIP layout in any case, W1334 part O5c); (3) THROUGH THE HOST
    LOADER (omcid_mibdump): the compiled pon_slot 4 loads (`library 1`, the device in force), and with the form check taken out
    of a copy of this module (the mutant) the text "4" compiles and the LOADER refuses the whole library (`library 0`, naming
    pon_slot); (4) THE ROW GIVES THE SLOT: a row of the service point's class (329 #0x0401) beside pon_slot refused, either
    alone compiled, the mutant (the rule taken out) compiles the pair -> the failures"""
    import importlib.util
    import subprocess
    bad = 0

    def say(ok, why, txt=""):
        print("  %-6s m14: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok
    src = open(os.path.abspath(__file__), encoding="utf-8").read()

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns
    # (1) the vectors
    sh = loader_shape_opts()
    vec = json.load(open(os.path.join(HERE, "..", "common", "key_vectors.json"), encoding="utf-8"))["cases"]
    n, wrong = 0, []
    for c in vec:
        if c.get("key") in sh["forms"] and c.get("value"):
            n += 1
            if option_takes(sh["forms"][c["key"]], c["value"]) != c["ok"]:
                wrong.append((c["key"], c["value"], c["ok"]))
    bad += say(n >= 20 and not wrong, "the loader's shape options judged as the module judges them: %d shared vectors of %s" % (
        n, ", ".join(sorted(o[len("gpon.onu."):] for o in sh["forms"]))), wrong or "only %d vectors" % n)
    omng = os.path.normpath(os.path.join(HERE, "..", ".."))
    with tempfile.TemporaryDirectory(prefix="lib_dist_m14.") as t:
        def fresh(**members):
            p = os.path.join(t, "pr")
            if os.path.isdir(p):
                shutil.rmtree(p)
            shutil.copytree(SYNTH, p)
            f = os.path.join(p, "models", "synth_vnd.json")   # (a VEIP model with rows on the module's template)
            d = json.load(open(f, encoding="utf-8"))
            for k, v in members.items():
                if k == "row":
                    d["mib"]["classes"].append(dict({"routine": "r", "address": "0x1", "rule": "planted"}, **v))
                else:
                    d[k] = v
            json.dump(d, open(f, "w", encoding="utf-8"))
            return p

        def comp(p, ns=None):
            try:
                return (ns["merge"] if ns else merge)(p), None
            except (ns["Refused"] if ns else Refused) as e:
                return None, str(e)
        # (2) the compiler
        for members, want in (({"pon_slot": "4"}, "pon_slot \"4\""), ({"pon_slot": 256}, "pon_slot 256"),
                              ({"pon_slot": 4.5}, "pon_slot 4.5"), ({"pon_slot": True}, "pon_slot true"),
                              ({"ip_hosts": 0}, "ip_hosts 0"), ({"veip_layout": "prx"}, "veip_layout \"prx\""),
                              ({"module_mib": "a/b.ini"}, "module_mib \"a/b.ini\""),
                              ({"pon_slot": 4}, None), ({"pon_slot": 0}, None), ({"ip_hosts": 3}, None),
                              ({"veip_layout": "prx126"}, None), ({"veip_layout": "PRX126"}, None)):
            doc, why = comp(fresh(**members))
            ok = doc is not None if want is None else doc is None and want in why and "loader's form" in why
            bad += say(ok, "%s: %s" % (json.dumps(members), "compiled" if want is None else "refused, naming the member"),
                       why or "compiled")
        # (3) the host loader
        r = subprocess.run(["make", "-s", "--no-print-directory", "-C", omng, "build/host/omcid_mibdump"], capture_output=True,
                           text=True)
        tool = os.path.join(omng, "build", "host", "omcid_mibdump")
        if r.returncode or not os.access(tool, os.X_OK):
            return bad + say(False, "the host loader (omcid_mibdump) builds", r.stderr.strip()[-300:])
        spec = importlib.util.spec_from_file_location("lib_dist_m14_prt", os.path.join(omng, "tools", "corpus",
                                                                                       "profile_roundtrip.py"))
        prt = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(prt)
        s2 = os.path.join(t, "s2")
        os.makedirs(os.path.join(s2, "etc"))
        os.symlink(os.path.join(omng, "src", "omcid", "test", "fixtures", "mibs"), os.path.join(s2, "etc", "mibs"))
        k = [0]

        def load(p, doc, ns=None):
            k[0] += 1
            libdir = os.path.join(t, "lib%d" % k[0])
            for f, v in (ns["installed_files"] if ns else installed_files)(doc).items():
                os.makedirs(os.path.dirname(os.path.join(libdir, f)), exist_ok=True)
                open(os.path.join(libdir, f), "w", encoding="utf-8").write(v)
            for sub in DOC_DIRS:
                os.makedirs(os.path.join(libdir, sub), exist_ok=True)
            root = os.path.join(t, "root%d" % k[0])
            prt.make_root(root, json.load(open(os.path.join(libdir, "personas.json"), encoding="utf-8")),
                          {"persona": "synth_vnd"}, {}, s2, tables=os.path.join(libdir, TABLE_DIR))
            for f in os.listdir(os.path.join(p, "persona")):
                shutil.copyfile(os.path.join(p, "persona", f), os.path.join(root, "usr", "share", "omci-ng", "persona", f))
            rr = subprocess.run([tool, "--root", root], capture_output=True, timeout=120, encoding="utf-8",
                                errors="surrogateescape")
            lines = rr.stdout.splitlines()
            one = lambda w: next((x[len(w) + 1:] for x in lines if x.startswith(w + " ")), None)   # noqa: E731
            return one("library") or "(none: rc %d %s)" % (rr.returncode, rr.stderr.strip()[-200:]), one("persona")
        p = fresh(pon_slot=4)
        doc, why = comp(p)
        lib, per = load(p, doc) if doc else ("(not compiled: %s)" % why, None)
        bad += say(lib.startswith("1 ") and per == "synth_vnd", "the host loader takes pon_slot 4: synth_vnd in force",
                   "library %s, persona %s" % (lib, per))
        off = mutant("        if not (ok and option_takes(sh[\"forms\"][opt], text)):   # (lib_dist-mutant: shape_form)\n",
                     "        if False:\n")
        bad += say(off is not None, "the mutant (the form check taken out) is made")
        if off is not None:
            p = fresh(pon_slot="4")
            doc, why = comp(p, off)
            lib, per = load(p, doc, off) if doc else ("(not compiled: %s)" % why, None)
            bad += say(lib.startswith("0 ") and "pon_slot" in lib,
                       "the mutant compiles pon_slot \"4\" and the host loader refuses the WHOLE library, naming pon_slot",
                       "library %s" % lib)
        # (4) the row gives the slot
        row = {"class": 329, "ids": [0x0401], "evidence": "provisional"}
        for members, want in (({"row": row, "pon_slot": 4}, "pon_slot beside a row of its service point's class 329"),
                              ({"row": row}, None), ({"row": dict(row, **{"class": 11}), "pon_slot": 4}, None)):
            doc, why = comp(fresh(**members))
            ok = doc is not None if want is None else doc is None and want in why
            bad += say(ok, "a row of class %d%s: %s" % (members["row"]["class"], " beside pon_slot 4" if "pon_slot" in members
                       else "", "compiled" if want is None else "refused (the row gives the slot)"), why or "compiled")
        rm = mutant("    if \"pon_slot\" in m and \"class\" in sp and any(r.get(\"class\") == sp[\"class\"] for r in "
                    "mib.get(\"classes\") or []):   # (lib_dist-mutant: slot_beside_row)\n", "    if False:\n")
        bad += say(rm is not None and comp(fresh(row=row, pon_slot=4), rm)[0] is not None,
                   "the mutant (the rule taken out) compiles the row beside pon_slot")
    return bad


def rows_selftest_m27(fresh, src):
    """W1431 §1.2 (part M27) — A ROWS DOCUMENT SAYS WHETHER IT IS THE MODEL'S WHOLE STATEMENT, on the synthetic library: the
    known answers from the source — synth_file_rows (its `mib` states a `file` beside its rows) compiles `instances.beside_text`
    true; every model with rows and no `file` (synth_rows, synth_hand, synth_vnd …) compiles no such member; the mutant (the
    member not written) moves the first answer. -> the failures"""
    bad = 0
    models = source(SYNTH)[1]

    def docs(ns=None):
        return {m["id"]: m["_rows_doc"] for m in (ns["merge"] if ns else merge)(fresh())["models"] if "_rows_doc" in m}

    def answer(d):
        return {k: v["instances"].get("beside_text") for k, v in d.items()}
    want = {k: (True if "file" in models[k]["mib"] else None) for k in docs()}
    got = answer(docs())
    ok = got == want and sum(1 for v in want.values() if v) == 1 and any(v is None for v in want.values())
    bad += not ok
    print("  %-6s rows: beside_text is written exactly where the model's mib states a file beside its rows (%s)%s" % (
        "PASS" if ok else "FAIL", ", ".join(sorted(k for k, v in want.items() if v)), "" if ok else ": %r" % got))
    needle = '        inst["beside_text"] = True\n'
    ok = src.count(needle) == 1
    if ok:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "        pass\n"), "lib_dist_mutant", "exec"), ns)
        ok = answer(docs(ns)) != want
    bad += not ok
    print("  %-6s rows: mutant 'beside_text not written' moves the known answer" % ("PASS" if ok else "FAIL"))
    return bad


def rows_selftest_m4f(fresh, em, src):
    """W1334 §5.8 part M4f — A RESTATEMENT NAMES ITS LAYOUT, the compiler's half, on planted copies of the synthetic library: (i)
    ONE CARRIER — a model whose table document states ME 336 and that lists the behaviour dyn_pwr_later is refused, by name;
    its two controls (the record without the behaviour, the behaviour without the record) compile; the mutant (the check taken
    out) compiles what it refuses; (ii) the layouts the joins read of a restatement are the ONE it names — the first where it
    names none, the second where `layout` 2 —, the mutant (every layout of the class) seen by both. -> the failures"""
    bad = 0
    R = "synth_rows"

    def say(ok, why, txt=""):
        print("  %-6s rows: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def tab336(p):
        path = os.path.join(p, "oem_tables", "synth_tables.json")
        d = json.load(open(path, encoding="utf-8"))
        d["tables"].append({"index": 99, "class": 336, "name": "SynthDynPwr", "std": 0, "created_by": "onu", "actions": 384,
                            "attrs": [{"n": n, "name": "a%d" % n, "type": "u8", "size": z, "read": True, "write": n > 1,
                                       "sbc": False, "option": 1, "avc": False}
                                      for n, z in enumerate([1, 1, 2, 2, 4, 4, 2, 8], 1)]})
        json.dump(d, open(path, "w", encoding="utf-8"), ensure_ascii=False)

    def later(m):
        m.setdefault("policy", {})["behaviours"] = ["dyn_pwr_later"]

    def comp(table, beh, ns=None):
        p = fresh()
        if table:
            tab336(p)
        if beh:
            em(p, R, later)
        try:
            (ns["merge"] if ns else merge)(p)
            return "compiles"
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)
    t = comp(True, True)
    bad += say("model synth_rows" in t and "lists the behaviour dyn_pwr_later" in t and "states ME 336" in t and
               "one carrier" in t, "(i) a model whose table document states ME 336 and that lists dyn_pwr_later: refused, by name",
               t)
    t = comp(True, False)
    bad += say(t == "compiles", "(i) control: the table stating ME 336, the behaviour not listed: compiles", t)
    t = comp(False, True)
    bad += say(t == "compiles", "(i) control: the behaviour listed, the table stating no ME 336: compiles", t)
    needle = "        if c in stated:   # (lib_dist-mutant: layout_one_carrier)\n"
    if src.count(needle) == 1:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "        if False:\n"), "lib_dist_mutant", "exec"), ns)
        t = comp(True, True, ns)
    else:
        t = "the needle is not in this module once"
    bad += say(t == "compiles", "(i) mutant 'two carriers taken' compiles the model it refuses", t)
    # (ii) the restatement's layout for the joins (_class_info): the module's ME 336, its two layouts read by omcid_model
    first = [{n: (z, f) for n, (z, f) in lay.items()} for lay in omcid_layouts(336)]
    e8 = {"class": 336, "attrs": [{"n": n, "size": first[0][n][0], "access": "R"} for n in sorted(first[0])]}
    e12 = dict({"class": 336, "attrs": [{"n": n, "size": first[1][n][0], "access": "R"} for n in sorted(first[1])]}, layout=2)

    def proj(lays):
        return [sorted((n, z) for n, (z, _) in lay.items()) for lay in lays]

    def cases(fn):
        return [proj(fn(e8, 336)), proj(fn(e12, 336))]
    want = [proj(first[:1]), proj(first[1:])]
    bad += say(len(first) == 2 and cases(_entry_layouts) == want, "(ii) the joins read a restatement on the layout it names: "
               "none named -> the first (8 attributes), `layout` 2 -> the second (12)", cases(_entry_layouts))
    needle = "        for lay in om[e.get(\"layout\", 1) - 1:e.get(\"layout\", 1)]:   # (lib_dist-mutant: entry_layout_named)\n"
    if src.count(needle) == 1:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "        for lay in om:\n"), "lib_dist_mutant", "exec"), ns)
        got = cases(ns["_entry_layouts"])
        ok = got[0] != want[0] and got[1] != want[1]
    else:
        ok, got = False, "the needle is not in this module once"
    bad += say(ok, "(ii) mutant 'every layout of the class' moves both answers", got)
    return bad


def rows_selftest_m6(fresh, em, of, src):
    """W1334 §5.8 part M6 — THE CHECKER'S THREE REFUSALS on planted copies of the synthetic library, each with its control and its
    mutant (the check taken out of a copy of this module: the case it refuses then compiles): (i) a value of a companion the
    module's own code makes at an attribute the OLT can write — its record's `write` (synth_rows_cfg2's 79 on the synthetic
    table's 79), omcid's class where the model has none (synth_file_rows); (ii) beside a MIB text the mandatory instances are the
    text's — a row giving one refused (synth_file_rows' form before this part: ONU data 2 #0 a row); (iii) a text the loader
    copies into a fixed buffer one byte over the loader's own number (loader_text_max: read from src/omcid/omcid_library.[ch])
    — the index's device label, a family's software, a table document's attribute name, a rows document's words. -> the
    failures"""
    bad = 0
    C2, FR, R, V = "synth_rows_cfg2", "synth_file_rows", "synth_rows", "synth_vnd"

    def say(ok, why, txt=""):
        print("  %-6s rows: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok

    def jedit(p, sub, fn):
        path = os.path.join(p, sub)
        d = json.load(open(path, encoding="utf-8"))
        fn(d)
        json.dump(d, open(path, "w", encoding="utf-8"), ensure_ascii=False)

    def comp(edits, ns=None):
        """edits: [(model id | file under the source, fn)] on a fresh copy, compiled -> "compiles" or the refusal"""
        p = fresh()
        for where, fn in edits:
            if where.endswith((".json", ".ini")):
                fn(p) if where.endswith(".ini") else jedit(p, where, fn)
            else:
                em(p, where, fn)
        try:
            (ns["merge"] if ns else merge)(p)
            return "compiles"
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)

    def mutant(needle, repl):
        if src.count(needle) != 1:
            return None
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
        return ns

    def parent79(**kw):
        r = {"class": 79, "ids": "parent", "parents": [{"class": 47}], "routine": "r", "address": "0x1", "rule": "planted"}
        r.update(kw)
        return lambda m: m["mib"]["classes"].append(r)
    # (i) the companion's value the OLT can write
    i_rec = [(C2, lambda m: of(m, 79).update(values={"1": "01"}))]
    t = comp(i_rec)
    bad += say("model synth_rows_cfg2" in t and "attribute 1 is one the OLT can write (the class's record in its table document "
               "says write)" in t, "(i) a value of the module's companion 79 at 79.1, which its record says the OLT can write: "
               "refused, naming the attribute and the record", t)
    t = comp([(FR, parent79(values={"1": "01"}))])
    bad += say("model synth_file_rows" in t and "attribute 1 is one the OLT can write (omcid's class has it writable)" in t,
               "(i) the same where the model has no record (synth_file_rows: omcid's 79.1 is RW): refused, naming omcid's class", t)
    t = comp([(R, lambda m: of(m, 46)["values"].update({"8": "0000"}))])
    bad += say(t == "compiles", "(i) control: a value of the module's companion 46 where the OLT cannot write (46.8, its record "
               "write false): compiles", t)
    t = comp([(FR, lambda m: of(m, 48)["values"].update({"1": "41" * 24}))])
    bad += say(t == "compiles", "(i) control: the same where the model has no record (synth_file_rows' 48.1: omcid's class R): "
               "compiles", t)
    ns = mutant("                if said:   # (lib_dist-mutant: companion_writable)\n", "                if False:\n")
    t = comp(i_rec, ns) if ns else "the needle is not in this module once"
    bad += say(t == "compiles", "(i) mutant 'the OLT's write not asked' compiles the value it refuses", t)

    # (ii) a text model's mandatory instance given by a row
    def text_without(prefix):
        def fn(p):
            path = os.path.join(p, "persona", "synth_file.ini")
            keep = [ln for ln in open(path, encoding="utf-8").read().splitlines(True) if not ln.startswith(prefix)]
            open(path, "w", encoding="utf-8").write("".join(keep))
        return fn
    two_row = [("persona/synth_file.ini", text_without("2 0")),
               (FR, lambda m: m["mib"]["classes"].append({"class": 2, "ids": [0], "values": {"1": "01"}, "routine": "r",
                                                         "address": "0x1002", "rule": "planted"}))]
    t = comp(two_row)
    bad += say("model synth_file_rows" in t and "ONU data instance 0 (ME 2)" in t and "a row of the model gives it beside its "
               "MIB text" in t and "state it by a line of the MIB text" in t, "(ii) a text beside rows whose ONU data 2 #0 is a "
               "ROW (synth_file_rows' form before part M6): refused, by its name", t)
    t = comp([(FR, lambda m: None)])
    bad += say(t == "compiles", "(ii) control: the text giving it by its line (synth_file_rows as committed): compiles", t)
    ns = mutant("        if text_insts is not None:\n",
                "        if text_insts is not None and (c, i) in text_insts:\n            continue\n        if False:\n")
    t = comp(two_row, ns) if ns else "the needle is not in this module once"
    bad += say(t == "compiles", "(ii) mutant 'a row may give a text model's mandatory instance' (the rule before part M6) "
               "compiles the model it refuses", t)

    # (iii) the loader's text bounds, each read from the loader
    lab = loader_text_max("device_of", LOADER_TEXTS["index"][0][2])
    sw = loader_text_max("family_of", r'fstr\(c, o, "software", (\d+),')
    an = loader_text_max("one_class", r'vstr\(c, y, (\d+), "attribute name"')
    wd = loader_text_max("rows_body", "=OMCID_INST_WORDS_MAX")
    for why, n, edits, want in (
            ("a device label", lab, lambda n: [("devices.d/synth_rows.json", lambda d: d.update(label="L" * n))],
             "the library's index: device synth_rows: label is %d bytes — the loader (src/omcid/omcid_library.c device_of) "
             "takes at most %d, and a longer text loses the WHOLE library" % (lab + 1, lab)),
            ("a family's software", sw, lambda n: [("engines.json", lambda d: d["engines"][0].update(software="S" * n))],
             "family synthfam: software is %d bytes" % (sw + 1)),
            ("a table document's attribute name", an, lambda n: [("oem_tables/synth_tables.json",
                                                                   lambda d: d["tables"][3]["attrs"][0].update(name="A" * n))],
             "oem table synth_tables: class 65400: attrs[0].name is %d bytes" % (an + 1)),
            ("a rows document's values_not_decoded words", wd,
             lambda n: [(V, lambda m: m["mib"].update(values_not_decoded="W" * n))],
             "model synth_vnd (its compiled rows): instances.values_not_decoded is %d bytes" % (wd + 1))):
        t = comp(edits(n + 1))
        bad += say(want in t, "(iii) %s one byte over the loader's bound (%d bytes): refused, naming the member" % (why, n + 1), t)
        t = comp(edits(n))
        bad += say(t == "compiles", "(iii) control: %s at the loader's bound (%d bytes): compiles" % (why, n), t)
    ns = mutant("                    if n > top:\n", "                    if False:\n")
    t = comp([("devices.d/synth_rows.json", lambda d: d.update(label="L" * (lab + 1)))], ns) if ns else "the needle is not once"
    bad += say(t == "compiles", "(iii) mutant 'the loader's text bounds not asked' compiles the label it refuses", t)
    # the numbers are READ: the loader's device label bound is the call's own (a copy of omcid_library.c with another number
    # read through the same reader gives that number)
    c_src, h_src = _loader_src()
    lab_def = re.search(r"#define OMCID_LIB_LABEL_MAX +80u", h_src)
    try:
        _LOADER.clear()
        _LOADER["c"], _LOADER["h"] = c_src, h_src.replace(lab_def.group(0), "#define OMCID_LIB_LABEL_MAX 77u") if lab_def else h_src
        got = loader_text_max("device_of", LOADER_TEXTS["index"][0][2])
        _LOADER.clear()
        _LOADER["c"], _LOADER["h"] = c_src.replace('fstr(c, e, "label", OMCID_LIB_LABEL_MAX,', 'fstr(c, e, "label", 80,'), h_src
        try:
            loader_text_max("device_of", LOADER_TEXTS["index"][0][2])
            unread = "read"
        except RuntimeError as e:
            unread = str(e)
    finally:
        _LOADER.clear()
        _LOADER["c"], _LOADER["h"] = c_src, h_src
    bad += say(got == 77 and lab == 80, "(iii) the bound is the loader's own: read 80 from omcid_library.h's define, and 77 from "
               "a copy whose define says 77", got)
    bad += say("does not take its text by OMCID_LIB_LABEL_MAX" in unread, "(iii) a loader whose call no longer takes the define "
               "is a check that cannot run, never a silent pass", unread)

    # (iv) THE TEXT RULE (W1334 part M7 (a)): a text a person reads is well-formed UTF-8 with no control character — refused by
    # name beside its bound, in every kind of document; a multi-byte character compiles
    lab_r = [("devices.d/synth_rows.json", lambda d: d.update(label="Synth\u0001rows"))]
    for why, edits, want in (
            ("a device label holding U+0001", lab_r,
             "the library's index: device synth_rows: label holds the control character U+0001 at character 6"),
            ("a family's maker holding the C1 control U+0085", [("engines.json", lambda d: d["engines"][0].update(maker="M\u0085"))],
             "family synthfam: maker holds the control character U+0085 at character 2"),
            ("a cell's words holding a tab", [(R, lambda m: m["identity"].update({"257.1": {"not_known": "not\tknown"}}))],
             "cells.257.1.not_known holds the control character U+0009"),
            ("a table document's attribute name holding DEL", [("oem_tables/synth_tables.json",
                                                                lambda d: d["tables"][3]["attrs"][0].update(name="A\u007f"))],
             "oem table synth_tables: class 65400: attrs[0].name holds the control character U+007F"),
            ("a rows document's values_not_decoded holding a newline",
             [(V, lambda m: m["mib"].update(values_not_decoded="the words\nmore"))],
             "model synth_vnd (its compiled rows): instances.values_not_decoded holds the control character U+000A")):
        t = comp(edits)
        bad += say(want in t and "no control character" in t, "(iv) %s: refused, naming the text" % why, t)
    t = comp([("devices.d/synth_rows.json", lambda d: d.update(label="Synth \u00e7\u00e3o \u2014 \U0001f600"))])
    bad += say(t == "compiles", "(iv) control: a device label with two-, three- and four-byte characters compiles", t)
    t = text_offence("A\ud800B")
    bad += say(bool(t) and "lone surrogate U+D800 at character 2" in t, "(iv) a lone surrogate is not UTF-8: refused", t)
    bad += say(text_offence("\u00a0x\u00ff") is None and text_offence("\u009f") is not None,
               "(iv) U+00A0 and U+00FF are text, U+009F a control", text_offence("\u00a0x\u00ff"))
    for mid, needle, repl, edits in (
            ("the text rule not asked", "                bad = text_offence(v)\n", "                bad = None\n", lab_r),
            ("C1 taken as text", '        if unicodedata.category(ch) == "Cc":\n', '        if o < 0x20 or o == 0x7f:\n',
             [("engines.json", lambda d: d["engines"][0].update(maker="M\u0085"))]),
            ("a cell's words outside the rule", "list(TEXT_RULE" "_CELLS)", "list(())",   # (split: the needle once)
             [(R, lambda m: m["identity"].update({"257.1": {"not_known": "not\tknown"}}))])):
        ns = mutant(needle, repl)
        t = comp(edits, ns) if ns else "the needle is not in this module once"
        bad += say(t == "compiles", "(iv) mutant '%s' compiles the text it refuses" % mid, t)
    return bad


# W1334 part M2 (the review): THE CLASSES THE MODULE'S OWN CODE MAKES, derived from the daemon's create sites — never a hand list.
# Every call of mib_me_create / mib_me_create_ex / omcid_core_create in src/omcid/*.c (comments stripped; the definitions and
# declarations skipped) names its class by a literal, by an array of literals in the same file, or by one of these expressions —
# each a class the module does NOT choose itself: an expression outside this list is a create site the derivation does not know
CREATE_SITE_VARS = {
    "m.class_id": "the OLT's Create (omcid_dispatch.c)",
    "em.class_id": "the OLT's Create (omcid_dispatch.c: the request past the presentation boundary, W1440 S4b)",
    "cls_id": "a template line or the command pipe's mec (omcid_mibfile.c, omcid_cli.c)",
    "grp->default_ids[i]": "a handler group's default singleton where no template is read (2, 256, 257)",
    "id": "a persona capability's default instance after the template (omcid_mib.c mib_create_capabilities)",
    "w->cls": "the owner's placement overlay's LOCAL instances (omcid_overlay.c)",
    "r->cls": "a companion a model's `parent` row makes beside a parent (omcid_persona.c companion_make: the mechanism, W1334 "
              "part M3a — never a MODULE_MADE class)",
}
# the files whose create sites run at the MIB's build (not a handler beside a parent): what they make by a literal is the module's
# too, outside MODULE_MADE (the LCT 83 beside the UNI, the owner's extra IP hosts 134) — every one a handler group's class
BUILD_FILES = ("omcid_mib.c", "omcid_mibfile.c")


def daemon_tables(csrc):
    """{ENGINE_OWNED: (class…), MODULE_MADE: (class…)} as the daemon's source text (omcid_persona.c) declares them; None for a
    table it does not declare in that form"""
    out = {}
    for name in ("ENGINE_OWNED", "MODULE_MADE"):
        mm = re.search(r"static const u16 %s\[\] = \{([0-9, ]+)\};" % name, csrc)
        out[name] = tuple(int(x) for x in mm.group(1).split(",")) if mm else None
    return out


def tables_equal(ctab, mr):
    """the daemon's two tables (daemon_tables) are the checker's (mib_rows ENGINE_OWNED, MODULE_MADE), in order"""
    return ctab == {"ENGINE_OWNED": tuple(mr.ENGINE_OWNED), "MODULE_MADE": tuple(mr.MODULE_MADE)}


def module_made_from_code(omcid_dir):
    """-> ({class: [file:line…]} made by a handler beside the request's ME, {class: [...]} made at the build, [unknown sites])"""
    import glob

    def strip(src):
        src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
        return re.sub(r"//[^\n]*", "", src)
    hand, build, unknown = {}, {}, []
    for f in sorted(glob.glob(os.path.join(omcid_dir, "*.c"))):
        s = strip(open(f, encoding="utf-8").read())
        base = os.path.basename(f)
        for m in re.finditer(r"\b(mib_me_create_ex|mib_me_create|omcid_core_create)\s*\(", s):
            if re.search(r"(\*|\bint|\bstruct me)\s*$", s[max(0, m.start() - 24):m.start()]):
                continue   # (a definition or declaration)
            j, depth = m.end(), 1
            while depth and j < len(s):
                depth += {"(": 1, ")": -1}.get(s[j], 0)
                j += 1
            args, d, cur = [], 0, ""
            for ch in s[m.end():j - 1]:
                if ch == "," and d == 0:
                    args.append(cur.strip())
                    cur = ""
                    continue
                d += {"(": 1, "[": 1, "{": 1, ")": -1, "]": -1, "}": -1}.get(ch, 0)
                cur += ch
            args.append(cur.strip())
            arg = args[1 if m.group(1) == "mib_me_create" else 2] if len(args) > 2 else None
            where = "%s:%d" % (base, s.count("\n", 0, m.start()) + 1)
            arr = re.fullmatch(r"(\w+)\[\w+\]", arg or "")
            if arg and re.fullmatch(r"\d+", arg):
                cls = [int(arg)]
            elif arr and re.search(r"\b%s\[\d*\]\s*=\s*\{([0-9,\s]+)\}" % arr.group(1), s):
                cls = [int(x) for x in re.search(r"\b%s\[\d*\]\s*=\s*\{([0-9,\s]+)\}" % arr.group(1), s).group(1).split(",")]
            elif arg in CREATE_SITE_VARS:
                continue
            else:
                unknown.append("%s %s(%s)" % (where, m.group(1), arg))
                continue
            for c in cls:
                (build if base in BUILD_FILES else hand).setdefault(c, []).append(where)
    return hand, build, unknown



def _c_pre(src, defs):
    """the text of C source src as the preprocessor keeps it under defs (integer #defines, updated in order): #if / #ifdef /
    #ifndef / #else / #endif over integers and defined(), lines in a dropped branch blanked; -> the kept text"""
    out, stack = [], []
    for line in src.split("\n"):
        m = re.match(r"\s*#\s*(ifdef|ifndef|if|elif|else|endif|define)\b(.*)", line)
        live = all(stack)
        if not m:
            out.append(line if live else "")
            continue
        k, rest = m.group(1), m.group(2).strip()
        if k == "define" and live:
            dm = re.match(r"(\w+)\s+\(?\s*(0x[0-9a-fA-F]+|\d+)[uUlL]*\s*\)?\s*$", rest)
            if dm:
                defs[dm.group(1)] = int(dm.group(2), 0)
        elif k == "if":
            e = re.sub(r"\bdefined\s*\(?\s*(\w+)\s*\)?", lambda x: "1" if x.group(1) in defs else "0", rest)
            e = re.sub(r"(\d+)[uUlL]+\b", r"\1", e).replace("&&", " and ").replace("||", " or ")
            e = re.sub(r"!(?!=)", " not ", e)
            e = re.sub(r"\b([A-Za-z_]\w*)\b", lambda x: x.group(1) if x.group(1) in ("and", "or", "not") else
                       str(defs.get(x.group(1), 0)), e)
            stack.append(bool(eval(e, {"__builtins__": {}})))   # (integers and operators alone: every name replaced above)
        elif k == "ifdef":
            stack.append(rest in defs)
        elif k == "ifndef":
            stack.append(rest not in defs)
        elif k == "elif":
            raise ValueError("#elif is not read here")
        elif k == "else":
            stack[-1] = not stack[-1]
        elif k == "endif":
            stack.pop()
        out.append("")
    return "\n".join(out)


def handled_from_code(omcid_dir):
    """W1334 part M15 (W1422 P3): THE CLASSES THE DAEMON'S HANDLER GROUPS REGISTER, read from its source — every OMCID_GROUP of
    src/omcid/*.c (omcid_groups.c walks them: omci_me_class_find), its `classes` array, each element's `struct me_class` (or the
    PM group's PM_CLASS) and its .class_id — a literal or an integer #define of the headers / the file, under the file's #if
    (OMCID_ME_DATA_MAX decides the large-string class). -> ({class: [file:var…]}, [what could not be read]): the second
    non-empty = the derivation does not know a form the daemon uses (the selftest fails on it)"""
    import glob

    def strip(src):
        src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
        return re.sub(r"//[^\n]*", "", src)
    srcs = {os.path.basename(f): strip(open(f, encoding="utf-8").read())
            for f in sorted(glob.glob(os.path.join(omcid_dir, "*.c")) + glob.glob(os.path.join(omcid_dir, "*.h")))}
    hdefs, out, unknown = {}, {}, []
    for f in sorted(srcs):
        if f.endswith(".h"):
            try:
                _c_pre(srcs[f], hdefs)
            except (ValueError, SyntaxError, IndexError) as e:
                unknown.append("%s: %s" % (f, e))
    for f in sorted(srcs):
        if not f.endswith(".c"):
            continue
        d = dict(hdefs)
        try:
            t = _c_pre(srcs[f], d)
        except (ValueError, SyntaxError, IndexError) as e:
            unknown.append("%s: %s" % (f, e))
            continue
        for g in re.findall(r"\bOMCID_GROUP\(\s*(\w+)\s*\)", t):
            gm = re.search(r"struct omcid_group\s+%s\s*=\s*\{(.*?)\};" % g, t, re.S)
            if not gm:
                unknown.append("%s: group %s" % (f, g))
                continue
            dm = re.search(r"\.classes\s*=\s*(\w+)", gm.group(1))
            arr = dm.group(1) if dm else (gm.group(1).split(",") + ["", ""])[1].strip()
            if arr == "NULL":
                continue   # (a class-less group: a reset hook alone)
            am = re.search(r"\b%s\[\]\s*=\s*\{(.*?)\};" % re.escape(arr), t, re.S)
            if not am:
                unknown.append("%s: group %s's classes %s" % (f, g, arr))
                continue
            for el in [x.strip() for x in am.group(1).split(",") if x.strip()]:
                v = el.lstrip("&").strip()
                cm = re.search(r"struct me_class\s+%s\s*=\s*\{[^;]*?\.class_id\s*=\s*\(?\s*(\w+)\s*\)?\s*," % re.escape(v),
                               t, re.S) or re.search(r"\bPM_CLASS\(\s*%s\s*,\s*\(?\s*(\w+)\s*\)?\s*," % re.escape(v), t)
                tok = cm.group(1) if cm else None
                nm = re.fullmatch(r"(0x[0-9a-fA-F]+|\d+)[uUlL]*", tok or "")
                c = int(nm.group(1), 0) if nm else d.get(tok)
                if c is None:
                    unknown.append("%s: %s (class %s)" % (f, v, tok))
                else:
                    out.setdefault(c, []).append("%s:%s" % (f, v))
    return out, unknown

# THE KNOWN ANSWER of what the synthetic models GIVE (W1334 §5.8 part M2), by hand from the rules: synth_rows' rows and
# not_created, never its engine-owned (262) or module-made (46) classes; synth_rows_cfg2 adds 2, 257 to its table's union and
# no entry (no record of either: the document's entries are its records'); a text model gives every class
# W1334 part M15: never a class the module keeps (mib_rows.keeps — 256, 7, 305, 53, 2, 257, 157 are handler groups' classes);
# the second set (alone) the classes the rows give instances of but the engine-owned (262, 83): a kept one there is carried as
# its restatement where no table of a mode holds it (46, 48, 79, 303 module-made, 256, 7, 305, 2, 257, 157 a group's)
SYNTH_GIVES = {"synth_rows": ({65400, 65401, 65406, 253, 65403, 65404, 65405},
                              {65400, 65401, 256, 7, 46, 305, 65406, 253, 65403, 65404, 65405}),
               "synth_rows_cfg2": ({65400}, {65400, 2, 7, 79}),   # (W1443 SV: 256 / 257 in their ids alone — given by none) "synth_file_rows": (True, {264, 48, 303}),
               "synth_text": (True, set()), "synth_nd": (set(), set()),
               # W1334 part M4e: a not-decoded model with a table document of its own build (synth_tables_nd) gives nothing
               "synth_nd_tab": (set(), set()),
               # W1416: a text stating configuration + builds gives as a text (every class); rows stating a mode not known theirs
               "synth_text_cfg": (True, set()), "synth_rows_nk": (set(), {2, 157, 256, 257, 7})}
# ... and the entries the table document synth_tables carries for the classes a model gives: (mode, known, replaces, the
# attributes' sizes) per entry, in order; 247 (another layout than omcid's 30-byte stand-in, given by none) has none
SYNTH_BLOCK = {253: [(None, None, True, [2, 1, 4])], 247: [],
               65401: [("a", False, None, [2]), (None, None, None, [2])],
               65403: [("a", False, None, [1, 2]), (None, None, None, [1, 2])],
               65404: [(None, False, None, [2])],
               65406: [(None, None, None, [2])],   # M3a: a companion's class of the model's own (both modes' tables hold it)
               65405: [("a", False, None, [1]), (None, None, None, [2, 2])]}


def syn_block(doc, tid="synth_tables"):
    """the merged table document `tid` of a merged synthetic library (W1334 part M4e: synth_tables_nd, the table of a not-decoded
    model's own build, is a second one — picked by its document name, never as the first model's block)"""
    return next(m["_oem_block"] for m in doc["models"] if (m.get("_oem_block") or {}).get("id") == tid)


def rows_selftest_m2(fresh, em, of, src):
    """W1334 §5.8 part M2 on the synthetic library: what a model GIVES (template_of, table_templates), the entries its table
    document then carries (`replaces` per given class; a known-false entry with its record's layout), the daemon's ONE table of
    the engine-owned and module-made classes equal to mib_rows', a given class of the module's own making never replaced; and the
    mutants of each rule. -> the failures"""
    bad = 0
    models = source(SYNTH)[1]

    def say(ok, why, txt=""):
        print("  %-6s rows: %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": %s" % (txt,)))
        return not ok
    got = {mid: template_of(models[mid], SYNTH) for mid in SYNTH_GIVES}
    bad += say(got == SYNTH_GIVES, "what each model gives is the known answer (a text: every class; rows: theirs but the "
               "classes the module keeps — engine-owned, module-made, a handler group's)", got)
    tt = table_templates(models.values(), SYNTH)
    bad += say(tt == {"synth_tables": (SYNTH_GIVES["synth_rows"][0] | SYNTH_GIVES["synth_rows_cfg2"][0],
                                       SYNTH_GIVES["synth_rows"][1] | SYNTH_GIVES["synth_rows_cfg2"][1]),
                      "synth_tables_nd": SYNTH_GIVES["synth_nd_tab"]},
               "one table document, one set of entries: what every model naming it gives, together", tt)

    def block(doc):
        b = syn_block(doc)
        out = {c: [] for c in SYNTH_BLOCK}
        for e in b["classes"]:
            if e["class"] in out:
                out[e["class"]].append((e.get("mode"), e.get("known"), e.get("replaces"), [a["size"] for a in e.get("attrs", [])]))
        return out
    blk = block(merge(SYNTH))
    bad += say(blk == SYNTH_BLOCK, "the table document's entries of the given classes are the known answer (253 replaces "
               "omcid's; 247 left out; 65401 / 65403 their record in mode a; 65404 the MIB alone in every mode; 65405 its FIRST record "
               "in mode a, mode b's own record in mode b)", blk)
    # THE ONE TABLE: the daemon's (src/omcid/omcid_persona.c), the checker's tuples equal to it
    mr = mib_rows()
    csrc = open(os.path.join(HERE, "..", "omcid", "omcid_persona.c"), encoding="utf-8").read()
    ctab = daemon_tables(csrc)
    bad += say(tables_equal(ctab, mr), "the daemon's engine-owned and module-made tables are mib_rows.py's", ctab)
    # (its control, part M8: the LCT UNI 83 left out of ONE home — the daemon's copy of the source, then the checker's tuple —
    # and the equality fails either way)
    eo_c = "static const u16 ENGINE_OWNED[] = { 11, 83, 262,"
    lct_c = daemon_tables(csrc.replace(eo_c, "static const u16 ENGINE_OWNED[] = { 11, 262,")) if csrc.count(eo_c) == 1 else ctab

    class _Mr:
        ENGINE_OWNED = tuple(c for c in mr.ENGINE_OWNED if c != 83)
        MODULE_MADE = mr.MODULE_MADE
    bad += say(83 in ctab["ENGINE_OWNED"] and not tables_equal(lct_c, mr) and not tables_equal(ctab, _Mr),
               "the LCT UNI 83 is engine-owned in both homes, and left out of either one the equality fails",
               (ctab, lct_c, _Mr.ENGINE_OWNED))
    # ... and MODULE_MADE is what the daemon's handlers make by themselves, derived from its create sites (the review of M2)
    hand, build, unknown = module_made_from_code(os.path.join(HERE, "..", "omcid"))
    bad += say(not unknown and tuple(sorted(hand)) == tuple(mr.MODULE_MADE) and sorted(build) == [83, 134],
               "the classes the module's handlers make beside a parent, derived from every create site, are MODULE_MADE (%s); "
               "the build makes the LCT 83 and the extra IP hosts 134; no create site the derivation does not know"
               % ", ".join(str(c) for c in sorted(hand)), (sorted(hand), sorted(build), unknown))
    # (its control: a handler's create site of a class outside the table is seen)
    with tempfile.TemporaryDirectory() as td:
        for f in ("omcid_me_bridge.c", "omcid_mib.c"):
            shutil.copyfile(os.path.join(HERE, "..", "omcid", f), os.path.join(td, f))
        with open(os.path.join(td, "omcid_me_bridge.c"), "a", encoding="utf-8") as fh:
            fh.write("\nstatic void planted(struct mib *mib) { (void)mib_me_create(mib, 65000, 1, NULL); (void)mib_me_create(mib, n, 1, NULL); }\n")
        h2, _, u2 = module_made_from_code(td)
        bad += say(65000 in h2 and any("(n)" in x for x in u2), "the derivation sees a planted create site of a new class, and "
                   "names one whose class it cannot read", (sorted(h2), u2))
    # a given class of the module's own making with ANOTHER layout (46.8 eight bytes, the Nokia documents' size): never replaced

    def clash46(p):
        path = os.path.join(p, "oem_tables", "synth_tables.json")
        d = json.load(open(path, encoding="utf-8"))
        next(a for t in d["tables"] if t["class"] == 46 for a in t["attrs"] if a["n"] == 8)["size"] = 8
        json.dump(d, open(path, "w", encoding="utf-8"))
    p = fresh()
    clash46(p)
    e46 = [e for e in syn_block(merge(p))["classes"] if e["class"] == 46]
    bad += say(e46 == [], "a module companion (46) of another layout, its row in force: left out — the module keeps its class",
               e46)
    # the mutants: each rule taken out of a copy of this module
    mutants = [
        ("the module's own classes given (engine-owned / module-made kept in the set)",
         "    got = {c for c in got if not mr.keeps(c)}   # (lib_dist-mutant: template_kept)\n", "    got = set(got)\n",
         lambda ns: [e for e in syn_block(ns["merge"](p))["classes"] if e["class"] == 46] != []),
        ("a row model gives nothing (`template` as a text's alone)",
         "    tpls = table_templates(models.values(), pr)   # (W1334 part M2: one table document, one set of entries — its models' "
         "union)\n",
         "    tpls = {k: (set(), set()) for k in table_templates(models.values(), pr)}\n",
         lambda ns: block(ns["merge"](SYNTH)) != SYNTH_BLOCK),
        ("a replaced class's attributes in omcid's format (not the loader's: by size)",
         "    return [_own_layout(attrs)]\n",
         "    return [{a[\"n\"]: (a[\"size\"], \"tbl\" if a.get(\"table\") else _kind((om[0] if om else {}).get(a[\"n\"], (None, None))[1], "
         "a[\"size\"])) for a in attrs}]\n",
         lambda ns: {m["id"]: m["_rows_doc"]["texts"] for m in ns["merge"](SYNTH)["models"] if "_rows_doc" in m} != SYNTH_TEXTS),
        ("a row's not_uploaded uploaded",
         "                hide = nu is True or (isinstance(nu, list) and i in nu)\n", "                hide = False\n",
         lambda ns: {m["id"]: m["_rows_doc"]["texts"] for m in ns["merge"](SYNTH)["models"] if "_rows_doc" in m} != SYNTH_TEXTS),
        ("a mode's row laid in every mode",
         "        mine = r.get(\"modes\") or allm\n", "        mine = allm\n",
         lambda ns: {m["id"]: m["_rows_doc"]["texts"] for m in ns["merge"](SYNTH)["models"] if "_rows_doc" in m} != SYNTH_TEXTS),
    ]
    for why, needle, repl, caught in mutants:
        ok = src.count(needle) == 1
        if ok:
            ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src.replace(needle, repl), "lib_dist_mutant", "exec"), ns)
            try:
                ok = caught(ns)
            except ns["Refused"]:
                ok = True   # (refused outright: the rule's absence is seen)
        bad += say(ok, "mutant '%s' is seen" % why)
    # THE INSTANCES THE MODULE'S OWN CODE NEEDS (W1334 §5.3 THE MECHANISM; parts M2, M1c (2): mib_rows.mandatory — the engine's
    # 2 #0 and 256 #0, the cells' 257 #0, 7 #0, 7 #1): a model with rows whose MIB would lack one is refused by its name —
    # synth_rows_cfg2 states its instances whole (each by a list row naming no mode), synth_file_rows by its text's lines
    C2, FR = "synth_rows_cfg2", "synth_file_rows"

    def drop(c, ids=None):
        """the rows of class c out (ids: keep the row, those ids only)"""
        def fn(m):
            if ids is None:
                m["mib"]["classes"] = [r for r in m["mib"]["classes"] if r["class"] != c]
            else:
                next(r for r in m["mib"]["classes"] if r["class"] == c)["ids"] = list(ids)
        return fn
    drop2 = drop(2)

    def comp(fn, ns=None, mid=C2, text=None):
        p = fresh()
        em(p, mid, fn or (lambda m: None))
        if text:   # (a planted copy of the model's MIB text: its lines of the instance taken out)
            path = os.path.join(p, "persona", "synth_file.ini")
            keep = [ln for ln in open(path, encoding="utf-8").read().splitlines(True) if not ln.startswith(text)]
            open(path, "w", encoding="utf-8").write("".join(keep))
        try:
            (ns["merge"] if ns else merge)(p)
            return "compiles"
        except (ns["Refused"] if ns else Refused) as e:
            return str(e)
    t1 = comp(drop2)
    bad += say("model synth_rows_cfg2" in t1 and "ONU data instance 0 (ME 2)" in t1 and " in mode" not in t1,
               "a whole row model stating no ONU data 2 #0: refused, by its name", t1)
    t2 = comp(lambda m: next(r for r in m["mib"]["classes"] if r["class"] == 2).update(modes=["b"]))
    bad += say("ONU data instance 0 (ME 2) in mode a" in t2, "its ONU data in mode b alone: refused, naming mode a", t2)
    t3 = comp(lambda m: (drop2(m), m["mib"].update(not_decoded=[48])))
    bad += say(t3 == "compiles", "no row of ME 2 and a class not decoded beside it: compiles (the module's template gives it)", t3)
    t4 = comp(lambda m: (drop2(m), m["mib"].update(not_decoded=[2])))
    bad += say(t4 == "compiles", "ME 2 not decoded: compiles (the module's template gives it)", t4)
    # each instance of mandatory() missing: refused, by the model's name and the instance's
    for why, fn, want in (
            ("no ONU-G 256 #0 (the engine's: a GEM port CTP is refused without it)", drop(256), "ONU-G instance 0 (ME 256)"),
            ("no ONU2-G 257 #0 (the cells 257.1 / 257.2)", drop(257), "instance 0 of ME 257 — every model states the cells "
             "257.1, 257.2 there"),
            ("no software image 7 #0 (its four cells)", drop(7, [1]), "instance 0 of ME 7 — every model states the cells 7.0.1"),
            ("no software image 7 #1 (its four cells)", drop(7, [0]), "instance 1 of ME 7 — every model states the cells 7.1.1")):
        t = comp(fn)
        bad += say("model synth_rows_cfg2" in t and want in t and " in mode" not in t, "a whole row model with %s: refused, by "
                   "its name" % why, t)
    t = comp(lambda m: next(r for r in m["mib"]["classes"] if r["class"] == 257).update(modes=["b"]))
    bad += say("instance 0 of ME 257 in mode a" in t, "its ONU2-G in mode b alone: refused, naming mode a", t)
    # given by a list row in every mode (two rows, one a mode), by the module (the class or another not decoded), by a text's line
    def split257(m):
        r = next(r for r in m["mib"]["classes"] if r["class"] == 257)
        r["modes"] = ["a"]
        m["mib"]["classes"].append(dict(copy.deepcopy(r), modes=["b"], address="0x2570"))
    for why, t in (("ONU2-G by two rows, one each mode", comp(split257)),
                   ("no row of ME 257, the class not decoded", comp(lambda m: (drop(257)(m), m["mib"].update(not_decoded=[257])))),
                   ("no row of ME 7 nor 256, another class not decoded beside them",
                    comp(lambda m: (drop(7)(m), drop(256)(m), m["mib"].update(not_decoded=[48])))),
                   ("a text beside rows giving 2 / 256 / 257 / 7 by its lines (as committed; its ONU data a line since "
                    "part M6)", comp(None, mid=FR))):
        bad += say(t == "compiles", "%s: compiles" % why, t)
    for why, line, want in (("its 7 1 line", "7 1", "instance 1 of ME 7"), ("its 256 0 line", "256 0", "ONU-G instance 0 (ME 256)")):
        t = comp(None, mid=FR, text=line)
        bad += say("model synth_file_rows" in t and want in t, "a text beside rows without %s: refused, by its name" % why, t)
    needle = "    for _c, _i, inst, why, ms in mandatory_missing(mib, names, ti):\n"
    ok = src.count(needle) == 1
    if ok:
        ns = {"__name__": "lib_dist_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "    for _c, _i, inst, why, ms in []:\n"), "lib_dist_mutant", "exec"), ns)
        ok = comp(drop2, ns) == "compiles"
    bad += say(ok, "mutant 'the mandatory instances not asked' compiles the model the check refuses")
    # the compiler reads mib_rows.mandatory() — ONE function: each half of it taken out of a COPY of mib_rows.py, the copy
    # standing for the module this compiler reads (_MR), compiles the model its refusal case refuses
    mr = mib_rows()
    msrc = open(mr.__file__, encoding="utf-8").read()
    for why, needle, repl, fn in (
            ("the engine's table not asked", "           for c, i, n in MANDATORY]\n", "           for c, i, n in ()]\n", drop2),
            ("the cells' instances not asked", "    for (c, i), ks in cell_instances().items():\n",
             "    for (c, i), ks in {}.items():\n", drop(257))):
        ok = msrc.count(needle) == 1
        if ok:
            mm = types.ModuleType("mib_rows_mutant")
            mm.__file__ = mr.__file__
            exec(compile(msrc.replace(needle, repl), "mib_rows_mutant", "exec"), mm.__dict__)
            _MR[0] = mm
            try:
                ok = comp(fn) == "compiles"
            finally:
                _MR[0] = mr
        bad += say(ok, "mutant of mib_rows.mandatory '%s' compiles the model the check refuses" % why)
    return bad


def main(argv):
    if argv[:1] in (["-h"], ["--help"]):
        print(__doc__.strip())
        return 0
    pr = HERE
    if argv[:1] == ["--source"] and len(argv) >= 2:   # another source tree (the synthetic library of test/)
        pr, argv = os.path.abspath(argv[1]), argv[2:]
        if not os.path.isfile(os.path.join(pr, "engines.json")):
            print("lib_dist: --source %s holds no engines.json (not a library source)" % pr, file=sys.stderr)
            return 2
    try:
        if argv == ["--selftest"] and pr == HERE:
            return selftest()
        if argv[:1] == ["--view"] and len(argv) == 2:
            for d in views(merge(pr)):
                if d.get("name") == argv[1]:
                    print(json.dumps({k: v for k, v in d.items() if k not in ("_oem_block", "_rows_doc")}, indent=1,
                                     ensure_ascii=False))
                    return 0
            print("lib_dist: no device named %s" % argv[1], file=sys.stderr)
            return 1
        if argv[:1] in (["--out"], ["--check"]) and len(argv) == 2:
            md = merge(pr)
            if argv[0] == "--out":   # (W1446 FL: the compiler says which devices carry no fidelity entry)
                miss = fidelity_missing(md)
                print("lib_dist: fidelity: %s" % (
                    "no fidelity document (%s): no device carries an entry" % os.path.relpath(fidelity_path(pr))
                    if "fidelity_asks" not in md else
                    "every device carries an entry" if not miss else
                    "%d device(s) without an entry: %s" % (len(miss), ", ".join(miss))), file=sys.stderr)
            files = installed_files(md)
            want = {os.path.join(os.path.dirname(argv[1]), k) if k != "personas.json" else argv[1]: v for k, v in files.items()}
            have = set()
            for sub in DOC_DIRS:
                tdir = os.path.join(os.path.dirname(argv[1]), sub)
                have |= {os.path.join(tdir, f) for f in (os.listdir(tdir) if os.path.isdir(tdir) else []) if f.endswith(".json")}
            if argv[0] == "--out":
                # EVERY document directory, an empty one included (no model with rows: mib_rows/ empty) — the package copies
                # each directory whole (W1334 §5.8 part M1c (2): its install line needs the directory, never a file in it)
                for sub in DOC_DIRS:
                    os.makedirs(os.path.join(os.path.dirname(argv[1]), sub), exist_ok=True)
                for f in have - set(want):
                    os.unlink(f)   # (a document no device names any more: the package installs each directory whole)
                for f, t in want.items():
                    try:
                        if open(f, encoding="utf-8").read() == t:
                            continue   # unchanged: never touch an input a running reader stamps (suite_stamp, r683)
                    except OSError:
                        pass
                    os.makedirs(os.path.dirname(f) or ".", exist_ok=True)
                    tmp = f + ".tmp"
                    with open(tmp, "w", encoding="utf-8") as fh:
                        fh.write(t)
                    os.replace(tmp, f)   # a reader sees the old document or the new one, never half of one
                return 0
            for f in sorted(have - set(want)):
                print("lib_dist --check: FAIL %s is a document no device names (stale: make library)" % f)
                return 1
            for sub in DOC_DIRS:
                if not os.path.isdir(os.path.join(os.path.dirname(argv[1]), sub)):
                    print("lib_dist --check: FAIL no %s/ beside %s — the package copies every document directory whole, an "
                          "empty one included (stale: make library)" % (sub, argv[1]))
                    return 1
            for f, t in want.items():
                try:
                    got = open(f, encoding="utf-8").read()
                except OSError as e:
                    print("lib_dist --check: FAIL %s: %s (make library)" % (f, e))
                    return 1
                if got != t:
                    print("lib_dist --check: FAIL %s is not what the source gives (stale: make library)" % f)
                    return 1
            nrows = sum(1 for k in files if k.startswith(ROWS_DIR + "/"))
            print("lib_dist --check: %s and %d table document(s)%s = the source" % (
                argv[1], len(want) - 1 - nrows, " and %d compiled rows document(s)" % nrows if nrows else ""))
            return 0
    except Refused as e:
        print("lib_dist: REFUSED — %s" % e)
        return 1
    print("lib_dist: usage error (see --help)", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
