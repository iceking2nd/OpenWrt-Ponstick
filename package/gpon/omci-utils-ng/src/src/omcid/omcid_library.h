/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_library.h — THE PERSONA LIBRARY at run time (TASKS #694 / #695, W1091; library FORMAT 4: W1334 §5.5 (format 3:
 * TASKS #734, port_scoping/a4_specs/W1189_identity_build_spec.md §1.2); the rules it feeds: omcid_persona.h). PURE tier (the file reads
 * go through the caller's reader and lister: the daemon's io_read_file, the tests' stdio).
 *
 * WHAT: /usr/share/omci-ng/personas.json (ONE file, COMPILED by src/presets/lib_dist.py from the library's source — W1334: the
 * OEM model documents models/<id>.json, the device entries devices.d/<name>.json, the families engines.json and the label
 * devices labels.json — `make library`, build/personas.json; no provenance text) + one document per OEM
 * table (W1303: /usr/share/omci-ng/oem_tables/<sha256>.json, build/oem_tables/, read for the persona in force) + one MIB template per
 * template device (/usr/share/omci-ng/persona/<file>, src/presets/persona/) + the owner's LOCAL PROFILES
 * (/etc/omci-ng/models/x_<name>.json, an import: `omng profile import`). ONE LOADER: it is the daemon's (every
 * configuration load — the start, `ubus call omcid reload`, SIGHUP), the build's validator (make test-omcid-persona: the
 * built library loads with no error) and the unit's (`omcid --check-profile [FILE]`). There is no compiled-in table.
 *
 * THE SCHEMA (format 4, W1334 §5.5; every field typed and bounded, an unknown field refused — the fence that keeps a profile
 * data, never code): {"format": 4, "devices": [ENTRY…], "models": [MODEL…], "families": [FAMILY…], "oem_tables": […]} — at
 * most OMCID_LIB_DEV_MAX devices and OMCID_LIB_STK_MAX families, the text at most OMCID_LIB_TEXT_MAX. Every object may also
 * carry "about", "note", "src" and "<field>_src" texts (the source's provenance: read by people, never by omcid; lib_dist.py
 * drops them from the installed file). A DEVICE is its ENTRY + the MODEL it names (`model`: the model's `id`, 1-40 of A-Z
 * a-z 0-9 _; every model named by exactly ONE entry: a model's statements take its entry's evidence) — loaded as ONE struct
 * omcid_persona of kind MODEL; a FAMILY is a layer document of its own (kind FAMILY). Nothing in the library says what is in
 * force: the resolver decides (omcid_profile.h (A)-(C)).
 *   ENTRY (who the stock ONT model is to the owner and the OLT): name (a-z0-9_, <= 24; never auto / generic, the option's
 *     words; never x_…, the local profiles' prefix) · label (<= 80) · oem (<= 200) · evidence (model | maker | provisional;
 *     default model) · model · lines · operators · router_advice (below) · evidence_from
 *     SELECTION  match ([{vendor_id: 4 characters, equipment_id_prefix: 1-20}…], 1-32) — a device with a match list and
 *       evidence model | maker is chosen AUTOMATICALLY by the configured identity (two such devices may not overlap); any
 *       other device only BY NAME (gpon.onu.persona)
 *   MODEL (what the stock ONT IS — its own statements): id · family (a family's name, checked: the model's OMCI software
 *     family; absent = it names none, and the serial's maker code names it on the unit) · leaves (W1334 §5.6, part O4b: [a
 *     fact kind a family states — policy, known_classes, absent_classes, success_classes, refusals, fixed_answers, classes,
 *     ext_lengths —, each once], 1-14: the facts of its family the model's own evidence shows do not hold for it; the
 *     resolver sets the family's statement of each aside, facts[].why `the model leaves it`; that the family states it and
 *     the model does not take it is the compiler's join, src/presets/lib_dist.py) · the members below
 *     SHOWN  evidence_from (W1208: [firmware | recording], 1-2 distinct words — what the entry's facts were confirmed from:
 *       the stock ONT's own firmware read, a recording of it answering an OLT, or both; absent = not stated; ignored in a local
 *       profile) · cells (W1334 §5.5: THE IDENTITY, {coordinate: cell} — the coordinates of PROFILE_FIELDS' `cell` column,
 *       each a value {text | hex | v} with its `inferred` words, or per_unit / not_known with its words: omcid_library.c
 *       cells_of, src/presets/ident_cells.py; an identity text a text its option takes; the software images' flags for both
 *       images or none — an ME 7 picture) · lines
 *       ([{operator <= 40, country 2 letters, olt_vendor 4 characters, image <= 24}], <= 16: the lines it is proven on —
 *       the count is kept) · operators ([text 1-40], <= 16: who issues the model) · router_advice (<= 8 rows {kind, …,
 *       required, evidence, lines}: what the router must do outside OMCI — shown, never applied; kind one of wan_vlan {vid
 *       1-4094, tagged} · wan_proto {proto dhcp | pppoe | static} · dhcp_vendor_class {text <= 32} · dhcp_client_id {form
 *       mac | text} · wan_mac_gateway {} · igmp_version {v 2 | 3} · mtu {bytes 576-9216}; any other key is refused: never a
 *       value that identifies a unit)
 *     RULES  unsupported refuse | success | default (default: default — W1334 §5.5: a model's, never a family's) · ident_pad (nul | space) · cp_hw_ver_sync ("0" | "1" | "all") · iop_mask (0-4294967295)
 *       · dying_gasp (TASKS #688: true / false, absent = true; that `false` has its evidence is the build's rule —
 *       src/presets/test_library.py — since the installed file carries no provenance) · policy (W1334 §5.5: {unknown_class
 *       default | 4, absent_instance default | 5, get_undefined default | 1 | 3 | 9_bare | 9_masks, table_with_others stock |
 *       all, behaviours [ext_vlan_tpid_8100 | cp_vendor_from_mib | cp_type_any | dyn_pwr_later | ani_g_test_any_select | activate_keeps_commit | ext_pm_any_parent | vlan_tag_any_mode]} —
 *       a slot unstated is its first word, the module's own answer; omcid_persona.h)
 *     SHAPE  mib (a template file name beside the library: a TEMPLATE device) | module_mib (a template of /etc/mibs, by
 *       name) — one of them at most; without mib: uni_type (pptp | veip) · veip_layout (stock | prx126) · pon_slot (0-255)
 *       · ip_hosts (1-10), the module template's options; with mib only, the SHAPE-BOUND facts (omcid_profile.h R4):
 *       router_point (11 | 329) · sink_classes; with or without it: me_types · test_readings (TASKS #736: [{type, hex 2 bytes}])
 *     FACTS  classes · known_classes · success_classes · absent_classes · refusals · fixed_answers · ext_lengths (TASKS #745)
 *     MODES  (W1344, W1334 step 4; omcid_olt.h) modes [{name (a-z, 0-9, _; <= 16), when {olt_identified, olt_vendor |
 *       olt_vendor_not (4 characters), olt_version [min, max] (hex of 1-4 bytes), olt_version_at (0-13)}}, ..., {name}] —
 *       2-8, the last unconditional: what the stock ONT does per OLT maker, the first whose `when` holds on the KEPT OLT
 *       (a model's fixed at each MIB build, a family's at once); a class entry, a value refusal and the template's [mode A B]
 *       sections name them. A device naming oem_tables states none: the table document's are its own (merged at the attach).
 *       identify (W1334 §5.4.1, part I1) [{on {set | create: class 1-65535}, while ("unidentified"), as {vendor: 4
 *       characters | "" (none named)}}] — 1-8, only BESIDE the entry's own modes (a table document's travel with its modes),
 *       each request once, never OLT-G's Set: the requests besides OLT-G that identify the OLT (omcid_olt.h, the walk).
 *       mib_not_known [names]: the modes whose MIB the model does not know — its template loads in them as it is
 *       (persona.mode.mib_known)
 *       mib_values (W1462 FV2) [{class, id, attr 1-16, written}] — 1-16, only beside `mib`: a BUILD VARIANT's values laid over
 *       its base's text (the token of attribute `attr` of the line class / id replaced by `written`; a value naming no line, or an attribute
 *       the line holds no token of, refuses the model: omcid_library.c mib_value_lay)
 *     W1462 FV2, an entry's BUILDS: `builds` [{build (an ME 7 version, 1-14), name}] — 2-8, the default first (the entry's own
 *       name): the firmware builds of one device, each variant a device of its own; a variant's entry states `build_of` (its
 *       base's name) and `build`. omcid_profile.c THE BUILD RULE picks among them (persona.base.build)
 *     A field that is an OPTION's value (ident_pad, cp_hw_ver_sync, module_mib, uni_type, veip_layout: a text · pon_slot,
 *       ip_hosts: a whole number) is checked by THE option validator (gpon_keys.c gk_check on gpon.onu.<option>): one
 *       grammar for the owner's option and the library's field.
 *   FAMILY (an OMCI software family): name · label · maker · software · maker_codes ([4 characters…], 0-8: the serial maker
 *     codes that name it where the model names none) · evidence (default provisional) · answers ({v: strict | promiscuous,
 *     evidence}: SHOWN — what the OEM's dispatcher does with what the OEM ONT lacks — never a rule) · cells ({"257.2": {v:
 *     0-255, evidence}} alone: the OMCC version the maker's ONTs present, TASKS #707) · policy (a fact {v: {…the slots, behaviours},
 *     evidence}) · known_classes · success_classes · absent_classes · refusals · fixed_answers · classes · ext_lengths · modes
 *     (W1344: the family's own list — a row naming one gates the family's own rows alone) · identify (beside its modes, as a
 *     model's). What only a model states
 *     (unsupported, family, a MIB, the shape, the sinks, ME types, software images, readings, Dying Gasp, padding, card
 *     identity, IOP mask, label values, OEM tables) is refused by name
 *   FACT objects carry {v, evidence}: known_classes / success_classes / absent_classes ({v: [class ids]}; absent_classes —
 *     the classes the stock ONT lacks — only where no known_classes set is stated), answers, ext_lengths ({v: [{actions,
 *     result 0-9 or a list of them (absent = any; never on get_all_alarms / mib_upload: no result byte), len 1-64}...]}: an
 *     EXTENDED answer's content length per message type, the first row that matches; no persona stating them = G.988's
 *     table — omcid_persona.h, W1164). refusals: [{class, actions: [words], result (1-9, absent = omcid's own), evidence}].
 *     fixed_answers: [{class 0-65535, action, instance (0-65535; absent = every instance), mask (W1208: 1-65535, the
 *     request's attribute mask must equal it; absent = any; only set / get / get_next / get_current_data / set_table), result
 *     0-7 | 9, evidence}], <= 32:
 *     the request is answered with this result before any other path, nothing carried out — the library form of an owner's
 *     gpon.onu.persona_answer row. classes: [{class, name, evidence, creatable, pm, replaces, layout, mode, when, known, actions (W1334
 *     C2: an OEM table document's entry alone, every one of them but a known-false one, absent refused — its table's word, bit
 *     a-1 = OMCI action a the class takes, the policy slot absent_action answering 2 to a Create / Set it lacks; W1334 C4: or
 *     null = not read, an entry with no word, never judged), attrs: [{n 1-16 ascending,
 *     name, size 1-255, access R | RW | RWS | RS | W | - | WS (W1342: write-only, no OLT access; W1334 C2: write-only + set by
 *     create), table, source}…] (0-16 of them: an
 *     empty list = a class with no OLT-readable
 *     attribute, the G-010G-R's ME 40), get_values: [{n, hex <= 4 bytes}], defaults: [{n, hex = the attribute's size}] and
 *     zero_defaults (1-65535: the attributes whose default is all zero bytes, ONE attribute mask, OMCI numbering — attribute n
 *     = 0x8000 >> (n - 1); part M4c: an OEM table document states a zero default only there, `defaults` the rest; a profile's
 *     export states every one as hex; both give one image, an attribute stated both ways refused) (W1334 §5.3 THE BINDING,
 *     part M4a: THE CLASS'S INITIAL IMAGE — on every entry, a restatement's and a known-false record's too, a zero one kept;
 *     each at an attribute the ENTRY lists — never one `absent` or a restatement leaves out, never a table: the entry's own or,
 *     laid on omcid's layout, omcid's — else the library is refused; part M4e: the entry keeps the layout they were laid
 *     on, def_on, where every reader finds them; laid by ONE mechanism, omcid_persona.c THE CLASS'S INITIAL IMAGE), access:
 *     [{n, access}], absent: [n…], present: [n…], not_uploaded: [n…], unsupported: [n…], refuse: [{n, min, max, result,
 *     mode}]}]. W1297 (a
 *     stock ONT's layouts from its OEM's own tables: src/presets/gen_oem_classes.py):
 *       a class OMCID HAS (a handler group's or the model's) — `attrs` RESTATE it, laid on the LAYOUT the entry names (W1334
 *       part M4f, `layout` 2-n: of a class omcid has in several — ME 336's OMCC 0xA4 / 0xB4 one is its second —; absent = the
 *       first; never the layout registered at load, which an owner's OMCC version chose: the generator judges a restatement
 *       against EACH and names the one it fits, and while the entry is in force the module registers that layout,
 *       omcid.h omcid_layout_now): the OEM's attribute
 *       SET, each attribute the size omcid's class gives it (a table: any row) and (W1342, TASKS #782) its ACCESS — what the OLT is
 *       shown of it: readable, writable, set by create, read by THE accessor (omcid_mib.c omcid_attr_shown) over omcid's
 *       model; no source (omcid's class counts its own) — loaded as present = that set, absent = the rest of omcid's class;
 *       W1342 (W1333 R1): an attribute omcid's class LACKS, with its size and access, is APPENDED — the entry loads as a
 *       DERIVED class (omcid's class, its handlers, its attributes at their offsets, then the appended ones: `added`), stored
 *       and presented, never driven; never a table attribute, never inside omcid's own numbering; or, with `replaces` (only where a
 *       common attribute's size differs from EVERY layout omcid has of the number: another class under that number — no
 *       `layout` beside it), a class of its own in place of omcid's, registered
 *       where the model's statement of the class is in force (a template device's every class; W1334 §5.3, part M2: a row
 *       model's stated classes, never an engine-owned or module-made one, never in place of a class a handler group drives:
 *       omcid_persona.c THE REGISTRATION). Without attrs (on the layout `layout` names, as a restatement) it takes `defaults` / `zero_defaults`, `access` (TASKS #735), `absent` / `present` (TASKS
 *       #736 / #748) and `refuse` (W1164: the VALUES the OEM's Set refuses) — this `access` is an attribute's writability alone;
 *       a template device's entry of such a class
 *       carries only access / absent / present / not_uploaded / unsupported / refuse (its layout is a sink's or omcid's own)
 *       absent        the OEM's class LACKS the attribute: a Get answers the stock ONT's undefined-attribute rule, a Set 9,
 *                     never uploaded (the validity rule, omcid_mib.c attr_valid_in — the owner's read-out too); no Create
 *                     carries it, no default is laid at it
 *       unsupported   (W1334 part M31, W1434 §1: a class's record is its layout, its support a second statement) the OEM's
 *                     record HOLDS the attribute under a support word outside its stack's defined ones — FOR THE OLT as
 *                     absent (a Get, a Set 9, the upload), HELD for the module: its storage, its default (laid like any
 *                     listed attribute's), its place in a Create's content where its word or omcid's says set by create.
 *                     In every entry form: a restatement's or a class of its own's attrs item, a bare entry's attribute of
 *                     omcid's class (never beside `absent` / `present` / `not_uploaded` of the same attribute). ONE NAME,
 *                     TWO THINGS: this list is the STOCK ONT's (attributes it holds and does not serve the OLT); the
 *                     answer policy's row `unsupported` (a model's policy word: default / refuse / success) is what the
 *                     MODULE answers for a request it cannot carry out (part M31 (1b))
 *       present       the OEM's class HAS it at every OMCC version (valid, uploaded)
 *       not_uploaded  it exists (a Get / Set reaches it) and is only left out of the MIB upload
 *       pm            a PM history class of its own (attribute 1 of 1 byte, 2 of 2 bytes, creatable, no table): the PM group
 *                     runs it, each attribute's `source` a module counter (omcid_pm.h, omcid_pm_source_word)
 *       mode          (W1344) the mode of its persona's `modes` the entry applies in (CIG's cig / alu, Nokia's table per
 *                     OLT maker): decided on the OLT the module KEPT, fixed at each MIB build (omcid_olt.h)
 *       when          {olt_version [min, max], olt_version_at}: the OLT RELEASE the entry applies to — its version's bytes
 *                     from olt_version_at, default 0 (CIG's release, libmib's table switch), read on this session's OLT-G
 *                     row of the live MIB (omcid_olt_row); version atoms only: a vendor atom is refused (the OLT's maker
 *                     is a mode). A class may have several entries, adjacent, each earlier one with `mode` or `when`, the
 *                     first in force is the class's (a `known` false one: none); the profile's keys and export take every
 *                     entry, never the one in force
 *     OEM TABLES (W1299; W1303: each its own document): top-level `oem_tables` [{id (the table document's name in the source
 *       tree), sha256 (the OEM BINARY's the table was read from — W1306 M1: libmib's for the G-010G-R, the parser's for the
 *       G-010G-D; never our file's, so a corrected transcription reaches owners), label}] is the INDEX; each table is the
 *       document OMCID_LIB_TABLES<sha256>.json {id, sha256, modes, identify, known_classes, classes} (at most
 *       OMCID_LIB_TABLE_TEXT_MAX; modes — W1344 — the OEM firmware's own, two or more, which its class entries name; identify
 *       — W1334 §5.4.1 — its rules beside them) — a stock
 *       ONT's class set and class entries generated from its OEM's own tables (src/presets/gen_oem_classes.py), library data
 *       the firmware ships, read only for the persona in force (omcid_library_attach), so the daemon's memory does not grow
 *       with the OEMs the library carries. A DEVICE names one by `oem_tables` {id, sha256, label}: it takes the table's class
 *       set (unless it states its own) and every class entry it does not state itself. A shipped device and an owner's
 *       exported profile name it the same way (an export never carries it: the copy keeps receiving the library's fixes); the
 *       table is found by that binary hash alone, and a library whose index has no table of that binary refuses the entry
 *       with one plain message ("this profile needs the LABEL tables of a newer firmware: update the module first"); a table
 *       document that does not load leaves the module with no device persona, said (omcid_cfg_log) — never a silent fallback
 *       known false   (W1299) with `mode` / `when` alone beside it: the stock ONT has no such class there — answered as an
 *                     unknown class (omcid_persona_known; policy unknown_class 4: 4). W1334 §5.3 (part M2): with `attrs` too —
 *                     the layout of the class's record, a class of its own whatever omcid models (gen_oem_classes.record_layout:
 *                     only for a class a model's ROWS state; part M4a: and its record's defaults) —, the class registered there
 *                     FOR THE MIB ALONE while that model's
 *                     rows of it are in force (omcid_persona_mib_alone: stored and uploaded, every request answered as for a
 *                     class the stock ONT does not know). W1334 part M15 (W1422 P3): of a class THE MODULE KEEPS
 *                     (omcid_module_keeps: engine-owned, module-made, a handler group's) the `attrs` (and `layout`) are the
 *                     RESTATEMENT of the module's class (gen_oem_classes.restated) — read as a known entry's, the class the
 *                     module's, its defaults laid on the module's layout for a row's instance there; never a layout of its own
 *     A class fact applies from the model, else from the family unless the profile answers by its own rule
 *     (omcid_persona_class_fact); the policy is given whole by the first layer in force (omcid_persona_policy).
 *   THE ACTION WORDS are the ledger's (omcid_asked.c omcid_asked_action_name; ../common/omng_prof_rows.h's eight for a fixed
 *     answer): create delete set get get_next get_current_data test set_table, and for refusals / ext_lengths also
 *     get_all_alarms mib_upload mib_reset start_download download_section end_download activate_image commit_image
 *     synchronize_time reboot.
 *   EVIDENCE (W1189 §1.4 R6; W1334 §5.5): every statement is loaded under ITS evidence — a family's names it (default
 *     provisional), a model's has its entry's unless it names its own (a row, a class); one layer states one row key under
 *     ONE evidence (a key under a confirmed and a provisional one is refused). The library holds no `held` flag and no twin:
 *     whether a statement is in force is the resolver's (omcid_profile.h (A): a provisional statement of a family, or of a
 *     model not chosen by name, is held unless the owner's +LAYER.KIND applies it).
 *
 * THE COMPILED ROWS — a model's own instances (W1334 §5.3 3b; written by src/presets/lib_dist.py rows_compile for a model
 * document whose `mib` HAS ROWS — classes, not_created or a not_decoded list: mib_rows.has_rows, the shape mib_rows.py's,
 * beside lib_dist.py; this text is the form's ONE description).
 *   THE INDEX. A model with rows carries "mib_rows": true (after mib_not_known in the model's member order; a model without
 *     rows is compiled byte for byte as before — a text stating configuration + builds included, W1416). Nothing else of the
 *     index differs: `mib` where the model also has a text, mib_not_known where it states a mode not known (beside a text or
 *     rows alone, W1416), router_point with a text / uni_type without, oem_tables. A local profile and an export never carry it: they carry
 *     the document itself (LOCAL PROFILES, below: mib_rows_text).
 *   THE DOCUMENT mib_rows/<model id>.json beside the index (OMCID_LIB_ROWS; build/mib_rows/), compact JSON, no provenance
 *     text, at most OMCID_LIB_ROWS_TEXT_MAX — read for the persona in force alone, as an OEM table is (omcid_library_attach),
 *     and held with its attached copy (struct omcid_persona.inst):
 *     format  "model-instances-1" · id  the model's id (the file's name)
 *     texts   {EVIDENCE: TEXT}, keys among model / provisional (the rows' evidence words), each only when it holds a line
 *             ({} is possible), each at most OMCID_LIB_TMPL_MAX. A TEXT is the template loader's own grammar
 *             (omcid_mibfile.c): lines ending \n, no comment, no blank line. A section header [common] or [mode N…] (the
 *             model's own mode names — its `modes`, else its table document's; 1-8) appears ONLY when the model has modes, and
 *             then a text begins with one; [common] = every mode. An instance line is "[? ]CLASS INSTANCE[ TOKEN…]": single
 *             blanks, CLASS and INSTANCE decimal, "? " = never uploaded (OMCID_MECREATE_HIDDEN) in that section's modes. TOKEN
 *             k is attribute k, from 1 to the LAST attribute whose image byte is not zero, none skipped: a number (omcid's format
 *             PTR / BF / SINT / UINT / ENUM, or a class omcid lacks, at size 1 / 2 / 4 / 8) is 0x + its bytes in lowercase
 *             hex, full width; a text is its bytes with \0 a NUL, \s a blank, \xHH any byte that is not printable or is # \ " ',
 *             any other byte itself, its trailing NULs dropped (the loader zero-fills) and \0 for an all-zero text. Every line
 *             is at most 1022 bytes, every decoded token at most 254; no line holds a token for a table attribute. A LIST
 *             row's instance gives one plain line in the section of the modes it is shown in and one "?" line in the section
 *             of the modes it is withheld in (not_uploaded true or naming the id; not_uploaded_in, else every mode of the
 *             row); a (class, instance) is in one line per mode across the two texts. THE IMAGE OF A LINE: the row's values,
 *             its values_by_id of that id over them; at every cell coordinate (src/presets/ident_cells.py COORDS: 256.1 / .2,
 *             257.1 / .2 / .3, 7.I.1-6) the filler; ONU-G attribute 4 = the module's TM option (2); a per_unit attribute zero;
 *             NOT the class's defaults (they are the class's initial image, laid by that one mechanism — W1334 §5.3 THE
 *             BINDING). The engine-owned classes (mib_rows.py ENGINE_OWNED) are written like any row and carry no value — but 262 / 277 / 278 (ENGINE_VALUED, W1440 S4c): no line, their values per id in the row's id_values.
 *     instances  {rows, not_created, not_decoded, ids_alone, values_not_decoded, beside_text}: rows — one per source row, in its order, at most
 *             OMCID_INST_ROWS_MAX: {"class", "evidence": model | provisional} + "ids": [id…] (a LIST row: the set, 1-
 *             OMCID_INST_IDS_MAX distinct ids) or "parents": [{"class"[, "except_ids": [id…]]}…] (a PARENT row: 1-8 parent
 *             classes, at most OMCID_INST_IDS_MAX except ids each) + "modes": [name…] where the row states it (absent = every
 *             mode); a parent row also "values": {"ATTR": hex} (decimal attribute 1-16 -> the attribute's exact bytes, 1-255;
 *             never at a cell coordinate, never on an engine-owned class); then WHAT THE ROW NAMES (W1334 §5.3 THE BINDING, "ON A
 *             ROW'S INSTANCE TOO": a stated zero and an attribute it does not name are one token in a line, and a stated zero
 *             must stand against the class's default) — "named": [attr…] ascending, the attributes its values and per_unit name
 *             (absent: none), "unit": [attr…] ascending, of those its per_unit ones (W1334 part M10, W1420 L1d: no value is
 *             stated there — a row's instance takes the class's default at them, a companion the module's own code makes keeps
 *             them; within `named`, never an attribute with a value; absent: none), and on a list row "named_by_id": {"ID":
 *             [attr…]}, ascending, what that id's values_by_id names beside them (an id of the row; absent: none) — attributes
 *             1-16; then on a parent row "not_uploaded": true and
 *             "not_uploaded_in": [name…] (within the row's modes) where stated. not_created / not_decoded [class…] (each at
 *             most OMCID_INST_ROWS_MAX); ids_alone [class…] (W1334 part M9: ascending, 1-OMCID_INST_ROWS_MAX, each a class a row
 *             states — the classes DECODED IN THEIR IDS ALONE: under values_not_decoded a row of the class leaves an attribute
 *             the class tables upload neither stated, defaulted nor per unit, src/presets/lib_dist.py ids_alone; such a class
 *             has no line in the texts, and its rows carry class, evidence, ids | parents, modes and not_uploaded /
 *             not_uploaded_in where stated — on a list row `true` alone (W1435 §3.2, part M32 (3): the template's line at each of
 *             its ids is laid hidden in those modes; a list row of any other class carries none) — nothing named; a list row
 *             "id_common": {"ATTR": hex} then "id_values": {"ID": {"ATTR": hex}} (W1441 CR: the values EQUAL AT EVERY ID of the
 *             row once in id_common, id_values per id only the others — an id with none of its own absent, a member absent when
 *             empty, never one attribute in both; an id's values are the two together, the loader expands them per id;
 *             W1440 S3: its values at that id, an id of the row, each id once — the bytes
 *             of the shown-only instance where the module does not hold the id, omcid_present.c; W1440 S4c: likewise a list row of
 *             the QoS classes 262 / 277 / 278, whose values at an id are the OLT's view of that T-CONT / queue / scheduler — and
 *             where 277's state attributes 6 (4 bytes) and 7 (2) and 278's 1 and 2 (2 each) at every id they give, THE BINDING
 *             RULE engages, omcid_present.c; W1443 SV: likewise a list row of the UNI 11 / VEIP 329, its values SHOWN over the
 *             module's own instance at an id it holds (never on its line); a list row of any other class carries none); then
 *             "id_get_common" / "id_get_values" in the same form (W1443 SV: what the OEM ANSWERS A GET where it is not what it
 *             uploads — on a list row of a class in its ids alone or of 11 / 329 alone: omcid_present.c THE SHOWN VALUES) and
 *             "get_own": [attr…] ascending (a Get answers the module's own value there, whatever the row uploads));
 *             value_unknown N (W1440 S3J: 1 or more — the bytes of its shown instances no row value or class
 *             default gives, the zeros the daemon counts: lib_dist.py shown_value_unknown; absent = none) and values_not_decoded WORDS (1-OMCID_INST_WORDS_MAX characters: what persona.base.
 *             instances.words shows), each only when the model states it; beside_text true (W1431 §1.2) where the model's
 *             own MIB text stands beside its rows — the rows are then NOT its whole statement of instances (omcid_persona.c
 *             omcid_persona_rows_whole) —, absent where they are. THE LOADER REFUSES, by name, a shipped model whose index
 *             states its text (`mib`) and whose rows do not say beside_text, or say it with no text (rows_body), and a
 *             profile document carrying its text (mib_text) beside rows that do not say it (rows_named_of); a profile
 *             document may carry rows that say it without the text — an export writes the text only where it is the shape.
 *     upload  (W1440 part S2; only where the model states mib.upload) THE UPLOAD PLAN: [{"modes": [name…] (absent = every
 *             mode), "evidence": model | provisional, "unknown": N (its records whose value is not held, 1-its count; absent =
 *             none), "records": HEX}…], 1-OMCID_UPLOAD_PLANS_MAX plans, at most one holding in a mode. HEX packs the OEM's
 *             records in its order, 1-OMCID_UPLOAD_RECS_MAX of them: class (2) id (2) mask (2) kind (1) length (1) body, numbers
 *             big-endian; kind 0 PLAIN (no body), 1 VALUES (body: attribute of the mask, its length, its bytes — ascending, at
 *             most 26 bytes of values), 2 RAW (body: the record's bytes, 0-26). Read into struct omcid_inst.plans
 *             (omcid_persona.h THE UPLOAD PLAN); walked by omcid_mib.c mib_copy_plan while in force (the plan's evidence in
 *             force for the instances kind, its modes holding the mode in force).
 *     NOT compiled (the source's evidence): per_unit words, routine / address / rule / src, configuration, builds,
 *     mib.evidence (each row carries its own), not_created's when / address.
 *   WHAT THE LOADER CAN RELY ON (checked at the compile; the loader BOUNDS it and checks what it can see alone — the members,
 *     their types, the mode names, the ids a set, named within 1-16): each class a row names and each parent class has a
 *     layout under the model; a value's width is its attribute's; a row names (values, values_by_id, per_unit) only an
 *     attribute its class PRESENTS under the model — defined in a record of the class in the table document, omcid's own
 *     where the tables hold none —, and no value is at a table attribute; one row gives an id in a mode; one evidence word a
 *     class. Sizes on the decodes that compile (W1334 parts M1a, M1b): the largest document 27 KB, its largest text 16 KB.
 *     A PROFILE DOCUMENT'S rows (mib_rows_text) were compiled once and may have been edited since, by hand or by the editor: the
 *     loader judges them itself, at the document's check (omcid_library_check_profile: the import, its plan, `omcid
 *     --check-profile` — its OEM table merged into a scratch copy) and at its attach, each refusal one sentence naming the class,
 *     the instance and the attribute (omcid_library.c rows_owned: what the loader can see of the compile's rules — for a class
 *     the original's OEM table lacks, a layout, and a value at an attribute the class has, at its width,
 *     never a table; never a value at an identity cell; no value of a class the module makes itself; one row an id in a mode;
 *     a class the original lacks listed by its ids alone or given a line). Every shipped model's rows pass the same judgement
 *     (an export of one is never refused at its import), and a class the original's table has stays the table's to lay out: a
 *     library whose transcription of that binary was corrected keeps loading the owner's copy (the round-trip gate's case).
 *   THE BUILD (W1334 §5.3 THE MECHANISM, §5.8 part M2; omcid_mibfile.c omcid_mibfile_load_x, omcid_persona.c THE MODEL'S OWN
 *     INSTANCES): the model GIVES every class it states — its own text whole where it is the shape, its texts of the evidence
 *     classes in force (sections in the model's mode, an engine-owned row's lines skipped: its ids kept for the closure) — and
 *     the template of the shape in force (the module's, or the owner's named one) gives the engine-owned classes and every class
 *     no statement in force decodes (not_decoded, held), and of a class in its ids alone (part M9) the lines whose id — read
 *     after the owner's transform — a row in force gives; the template's lines first. THE MODULE GIVES the engine-owned classes
 *     and those in their ids alone (omcid_persona_module_gives): no row, companion or image of theirs made or laid, omcid's
 *     class never replaced for them, their rows' ids kept for the closure. THE MODEL'S OWN CLASS: a table entry of a
 *     class it states (its `replaces`, its record for the MIB alone) is registered while that statement is in force (above,
 *     `classes`). THE CLOSURE (omcid_persona_instances_closed): per class and instance. THE COMPANIONS (a `parent` row, part
 *     M3a; omcid_persona.c THE COMPANIONS A ROW MAKES): made as a line is, the row's values its image, beside each parent the
 *     build leaves in the MIB and each an OLT's Create makes, the parent's id, none for an id of its except_ids; gone with the
 *     last parent that gives it; a class the module's own code makes beside a parent (MODULE_MADE) or an engine-owned one never
 *     made by them. THE MODULE'S OWN COMPANIONS (parts M3b, M6; omcid_persona.c): a MODULE_MADE instance a row in force gives
 *     holds the row's values — laid into its stored image when the module has made it and again after the module's own code
 *     rewrites what it presents, where every getter is run from (the accessor: omcid_mib.c omcid_me_data_read and the upload's
 *     me_copy; the misc group's one get-hook site), at the attributes the OLT cannot write, never handed to a handler; a row
 *     states a value there only where the OLT cannot write (the compiler refuses one it can); one no row in force gives, of a
 *     decoded class, is the module's alone (not uploaded, answered as an instance the stock ONT lacks). THE CLASS'S INITIAL IMAGE (part
 *     M4b; omcid_persona.c omcid_persona_image_lay): the class entry's defaults laid into a row's instance at the attributes the
 *     row does not name (`named`, `named_by_id`) and at its per-unit ones (`unit`, part M10) before it is made — a module-made
 *     companion keeps `unit` as its code made it —, under a companion's values (both exist only while their
 *     row is in force) — never at a cell coordinate, never on an engine-owned class; at an OLT's Create in force with the class
 *     entry itself, rows held or not decoded alike (part M4e). A document that does not load leaves the
 *     module with no device persona, said —
 *     as an OEM table that does not. The build's validator (omcid_library_check_tables) refuses a row model whose rows state a
 *     class its tables give another layout than a class the module's own code makes or drives (§5.3's STOP).
 *
 * LOCAL PROFILES: every x_<name>.json of the local directory (OMCID_LIB_LOCAL_DIR, through the caller's lister), in name
 * order, at most OMCID_LIB_LOCAL_MAX, each at most OMCID_LIB_LOCAL_TEXT_MAX: {"format": 4, "device": ENTRY, "model": MODEL}
 * — one device whose name is the file's (x_<name>), the model's id its name: ONE FILE (W1334 part O6b). Its own template is
 * INLINE as model.mib_text (never `mib`, a file's name). A model stating its instances as rows carries its compiled rows
 * document INLINE as model.mib_rows_text — the text of mib_rows/<id>.json as compiled, byte for byte, its `id` the model it was compiled for —
 * never `mib_rows`, and beside it model.rows_in_force (the evidence classes of its rows in force; W1431 §4: the two together
 * or neither — the document without the member does not load, by name); the rows are read from the file again for the persona in force alone (omcid_library_attach: checked to be
 * the text the library read), as a shipped model's are. Its evidence is forced provisional (never automatic), it names a
 * shipped family or none, it is listed after the shipped devices. AN ENTITY THE ORIGINAL DOES NOT HAVE: a profile document's list
 * row of a class it lists in ids_alone SHOWS the instance at each id the module does not hold (omcid_present.h: uploaded, a Get
 * answered from its image, an OLT Set kept in it, nothing driven); and a CLASS SUCH A ROW SHOWS IS PRESENT — its row in force and
 * uploaded in some mode puts its class in the model's class set where one is stated (the document's own known_classes, or its
 * OEM table's) and takes it out of absent_classes, at the attach (omcid_library.c shown_present): the OLT is answered for the
 * instance it is shown, one statement, never two to keep in step. A shipped model is never changed so (its rows are the
 * original's, which may show an instance withheld from the upload and answer its class unknown). A file that does
 * not load disables ONLY itself: the library loads without it and names it (struct omcid_library.local[]: file, error).
 * omcid_library_check_profile checks ONE such document — or an export document (W1189 §1.7: "kind": "export", its own
 * members beside) — by the same rules, nothing installed.
 *
 * FAILURE (one sentence each, omcid.json persona.library): a shipped library that does not load -> no persona at all (the
 * default policy answers, said); a local profile that does not load -> the library without it, said.
 * THE CACHE: a reload whose files are byte-identical gives the SAME library (the configuration copies keep pointers into
 * it). The shipped text is parsed once per content, a local profile once per content; a library that holds a local profile
 * is its own array of entries. The daemon hands the libraries its live configurations hold to omcid_library_keep after each
 * refresh: every other one but the current is freed, and with it each parsed text no library left points into — an install
 * / remove cycle repeats without a bound.
 */
#ifndef OMCID_LIBRARY_H
#define OMCID_LIBRARY_H
#include "omcid.h"
#include "omcid_persona.h"

#define OMCID_LIB_SHIPPED   "/usr/share/omci-ng/personas.json"
#define OMCID_LIB_TEMPLATES "/usr/share/omci-ng/persona/"
#define OMCID_LIB_LOCAL_DIR "/etc/omci-ng/models/"
/* the image's files under the directory above that this unit's flash replaces, where the image has it mounted: absent on a unit
 * whose library is the one the image was built with */
#define OMCID_LIB_REPLACED  "/overlay/upper/usr/share/omci-ng"
#define OMCID_LIB_DOC       "/var/run/omci-ng/library.json"   /* the picker's list (omcid_profile_library_render) */
#define OMCID_LIB_TEXT_MAX  (192u * 1024u)
#define OMCID_LIB_TABLES    "/usr/share/omci-ng/oem_tables/"   /* one document per OEM table, <sha256>.json — the
                                                 shipped file's directory + oem_tables/ */ /*@ W1303 */
#define OMCID_LIB_TABLE_TEXT_MAX (128u * 1024u)   /*@ ONE table document's text (W1303: CIG's 3FE49717AOCK38 77 KB, Nokia's
                                                 3TN00816JJLJ25 71 KB), read only for the persona in force; the cost
                                                 measured on the MIPS unit test under qemu (max RSS): W1303 §9c */
#define OMCID_LIB_TABLES_MAX 64u              /* the index's tables */
#define OMCID_LIB_ROWS      "/usr/share/omci-ng/mib_rows/"   /*@ W1334 §5.3 3b: a model's compiled rows, <model id>.json — the
                                                 shipped file's directory + mib_rows/ (THE COMPILED ROWS, above) */
#define OMCID_LIB_ROWS_TEXT_MAX (64u * 1024u) /*@ ONE rows document's text: the decodes that compile measure 4.5-28 KB (the
                                                 Skyworth GN630V 27,995 B, W1334 part M1b), read for the persona in force alone */
#define OMCID_INST_ROWS_MAX 256u              /* rows of one document, and its not_created / not_decoded classes (largest: 75) */
#define OMCID_INST_IDS_MAX  4096u             /* ids of one list row, except ids of one parent (largest: 984) */
#define OMCID_INST_WORDS_MAX 1024u            /* values_not_decoded's words (largest: 418 characters) */
#define OMCID_LIB_TMPL_MAX  (32u * 1024u)     /* one template's text (fgw6.ini: 9 KB) */
#define OMCID_LIB_DEV_MAX   516u              /*@ devices, the local ones included: 512 shipped (87 in 2026-11; W1229 raised it
                                                 from 188 so the chooser's "hundreds" is not refused here first) */
#define OMCID_LIB_STK_MAX   64u
#define OMCID_LIB_LOCAL_MAX 4u                /* local profiles loaded */
#define OMCID_LIB_LOCAL_MODEL_MAX (64u * 1024u)  /*@ a local profile's entry and model, its rows document apart (W1299: a
                                                    device built on an OEM table names it, never carries it — the G-010G-R
                                                    0.6 KB) */
#define OMCID_LIB_LOCAL_TEXT_MAX (OMCID_LIB_LOCAL_MODEL_MAX + 3u * OMCID_LIB_ROWS_TEXT_MAX + 6u * OMCID_LIB_TMPL_MAX)
                                              /*@ one local profile's text (= PF_DEVICE_MAX, W1334 part O6b): the model + its
                                                 rows document and its template as JSON strings the way omcid writes one
                                                 (omng_json_strn: printable ASCII; a control byte is a \u00XX, six bytes) —
                                                 a byte of a compiled rows document escapes to two at most (a quote, a
                                                 backslash) or, in a UTF-8 sequence, to three (a \uXXXX for two bytes): it
                                                 holds no control byte but its last newline; a template's lines end in a
                                                 newline and may hold tabs, six bytes a byte at most. Read into a buffer of
                                                 its own (locals_load, rows_text) */
#define OMCID_LIB_EXPORT_MAX (OMCID_LIB_LOCAL_TEXT_MAX + 32u * 1024u)
                                              /* an export document (= PF_FILE_MAX: the installed text + based_on, changes,
                                                 line, verdict): omcid --profile-export's buffer */
#define OMCID_LIB_LOCAL_SHOWN 8u              /* local files the library names (the loaded ones and the first refused) */
/*@ THE LISTS A DOCUMENT MAY HOLD (W1334 part O6b (0), §5.6 THE STATUS DOCUMENTS (4)): persona.json renders a model's class
 * entries (facts[].items, not_delivered[] one row a class with its name) and its class-id lists (facts[].items) whole, so each
 * has a bound here, proven at the worst an installed model document can reach (omcid_test_profile.c
 * t_persona_docs_size_installed; its table: port_scoping/a4_specs/W1334_parts/O6b.md) */
#define OMCID_LIB_CLASSES_MAX 32u             /* a model's own class entries (`classes`; the largest shipped model states 12) */
#define OMCID_LIB_TABLE_CLASSES_MAX 512u      /* an OEM table document's class entries (shipped, exact: the largest 205) */
#define OMCID_LIB_CLASS_IDS_MAX 256u           /* a list of class ids (known / success / absent classes, sinks, ME types,
                                                 a rows document's class lists): within what the MIB registers */
#define OMCID_LIB_DOC_MAX   131072u           /*@ library.json's bound, the writer's buffer (a document at most 131,071 bytes): what
                                                 can EXIST — the shipped library exact (compiled into the image) + the
                                                 OMCID_LIB_LOCAL_MAX installed documents at the loader's caps — with room for
                                                 the landings to come (W1334 §5.6 THE STATUS DOCUMENTS (4), part O6a); PROVEN
                                                 by omcid_test_profile.c t_persona_docs_size_library, a CAPACITY test that
                                                 prints the room left */

/* THE LOADER'S REASONS ARE NEVER CUT. A reason the loader gives — a document that does not load, a refusal —
 * names a label, an id or a path; every buffer one is written into is sized here from the bounds of what is formatted into it,
 * and each form is checked against them at compile time beside its snprintf (omcid_library.c WHY_FITS). The bounds are the
 * loader's own (each is the number its parser takes; lib_dist.py loader_texts_check reads them from here for every shipped
 * document): */ /*@ W1334 part M17 */
#define OMCID_LIB_PATH_MAX   128u   /* the shipped library's path, the templates' and the local profiles' directories (the daemon's
                                       are the constants above): a longer one is refused whole, never cut */
#define OMCID_LIB_LABEL_MAX  80u    /* a label (bytes): a device's, a family's, an OEM table's */
#define OMCID_LIB_ID_MAX     40u    /* a model's id, an OEM table's id (1-40 of A-Z a-z 0-9 _) */
#define OMCID_LIB_NAME_MAX   24u    /* a device's or a family's name (a-z, 0-9, _) */
#define OMCID_LIB_MIB_FILE_MAX 48u  /* a model's `mib` file name */
#define OMCID_LIB_MODE_WORD_MAX 16u /* a name of `mib_not_known` */
/* one document beside the library: <dir>oem_tables/<sha256 hex>.json (the longer: <dir>mib_rows/<model id>.json is asserted
 * shorter) */
#define OMCID_LIB_DOC_PATH_MAX (OMCID_LIB_PATH_MAX + sizeof "oem_tables/" - 1u + 64u + sizeof ".json" - 1u)
/* the fixed words of one reason's form, its NUL included (each form is asserted within it) */
#define OMCID_LIB_WHY_WORDS  96u
/* ONE REASON: the words of two forms (a parse error is where it stands and its message), a label and a document's path —
 * every form of the loader's reasons is asserted within it; the size of every buffer holding one: the library's and a local
 * profile's error, the base's table_why (omcid_profile.h) */
#define OMCID_LIB_WHY_MAX    (2u * OMCID_LIB_WHY_WORDS + OMCID_LIB_LABEL_MAX + OMCID_LIB_DOC_PATH_MAX)
/* omcid_library_check_tables' reason: the device's name and one reason, in words of its own */
#define OMCID_LIB_CHECK_WHY_MAX (OMCID_LIB_WHY_WORDS + OMCID_LIB_NAME_MAX + OMCID_LIB_WHY_MAX)

/* the reader of a file: its text into buf (at most cap - 1 bytes, NUL-terminated), the length, or -errno (-ENOENT = absent,
 * -EFBIG = larger than cap - 1) */
typedef long (*omcid_lib_read_fn)(void *user, const char *path, char *buf, u32 cap);
/* the lister of a directory: its entries' names into names, each NUL-terminated, one after the other (no order asked); the
 * bytes written, or -errno (-ENOENT = no such directory, -EFBIG = the names do not fit cap) */
typedef long (*omcid_lib_list_fn)(void *user, const char *dir, char *names, u32 cap);

/* one file of the local directory the library read (or refused to) */
struct omcid_lib_local {
	char file[OMCID_LIB_NAME_MAX + sizeof ".json"];   /*@ its name ("x_myont.json"): only a local document's name, which the
					 * loader takes (x_<name>.json); every other file of the directory is counted (local_more),
					 * never quoted (§5.6 THE STATUS DOCUMENTS (4): a text the loader did not take is in no
					 * status document) */
	char name[28];                  /* the device it holds ("" = it did not load) */
	bool loaded;
	char error[OMCID_LIB_WHY_MAX];  /* why it is not in the library ("" = it is): one reason, whole */
};

struct omcid_library {
	struct omcid_persona *p;        /* devices first (ndev of them: the shipped ones, then the local ones), then the families */
	u32 n, ndev;
	bool loaded;                    /* false: no persona (the shipped file did not load, or none was read) */
	char error[OMCID_LIB_WHY_MAX];  /* why the shipped library did not load ("" = it did): one reason, whole */
	struct omcid_lib_local local[OMCID_LIB_LOCAL_SHOWN];
	u32 nlocal;                     /* entries of local[] */
	u32 local_more;                 /* files of the local directory local[] does not name (never read): past its rows, or
					 * with a name that is no local document's */
	u8 key[32];                     /* the content key: SHA-256 over what the library was read from */
	const struct omcid_fid_ask *fasks;   /*@ W1446 FL: the shipped library's `fidelity_asks` (nfasks of them; none = NULL) */
	u32 nfasks;
};

/*@ THE loader (the daemon, its check mode and the tests — the only one, W1218): the shipped library at shipped_path and the
 * templates from tmpl_dir, read through rd; the local profiles of local_dir through ls and rd (ls or local_dir NULL = none).
 * Each text is parsed once per content (the cache), the library is reused when nothing changed, and it is made current;
 * returns the current library (the previous one when an allocation failed) */
const struct omcid_library *omcid_library_refresh(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						  omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user);
/* THE START'S READING, the daemon's first: as omcid_library_refresh, but of the shipped text only the index is read — each
 * device's name, evidence and match list, and the families whole — so the device in force costs its own reading alone.
 * omcid_library_entry reads a device whole when something asks for it (the device; NULL = it does not load, and then the
 * library holds none); omcid_library_step reads one more piece of what is left, false when nothing is. A text whose index does
 * not load is read as omcid_library_refresh reads it. For a library known to load whole: the one the image was built with */
const struct omcid_library *omcid_library_start(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user);
const struct omcid_persona *omcid_library_entry(const struct omcid_persona *d);
bool omcid_library_step(void);
bool omcid_library_unread(void);   /* a step is left */
const struct omcid_library *omcid_library_current(void);
/*@ W1462 FV2: the version an OLT's pushed image revealed as planned — its pretence record's active image, read at the last refresh
 * through the reader ("" = none): omcid_profile.c THE BUILD RULE */
const char *omcid_library_planned(void);
/*@ THE CACHE's sweep (the daemon, after each refresh and after a draft's resolve): live[0..n) = the libraries its live
 * configurations hold (struct omcid_cfg.lib of each), bases[0..nb) = their bases (struct omcid_profile.base; NULL entries
 * skipped in both). THE LIFETIME RULE (W1303, W1310 — omcid_library.c att_sweep): a library view lives while it is current,
 * one of live[] or an entry of its own array is HELD; an OEM table's merged copy (omcid_library_attach) while it is held or
 * one of bases[]; a parsed text while a live view, a live copy or a held entry needs it; a table document while a live copy
 * uses it. Everything else is freed. */
void omcid_library_keep(const struct omcid_library *const *live, u32 n, const struct omcid_persona *const *bases, u32 nb);
/* a HOLDER of a persona — the memory p lives in (a merged copy, or the view / parsed text whose array holds the entry,
 * with everything it points into) is never freed by a sweep while held. The running profile holds its base, family and
 * matched device (omcid_profile_set); the MIB holds the base its persona classes were registered from until the next build
 * (omcid_persona_mib_bind). Every hold is released once, by the same holder */ /*@ W1310 */
void omcid_library_hold(const struct omcid_persona *p);
void omcid_library_release(const struct omcid_persona *p);
/* the holds on the memory p lives in (the tests' view: a reload that changes nothing adds none) */
u32 omcid_library_holds(const struct omcid_persona *p);
/* what the cache holds now: the libraries; *texts (may be NULL) = the parsed texts (the shipped library's and each local
 * profile's) — the tests' and the daemon's view of the sweep */
u32 omcid_library_cached(u32 *texts);
/*@ ONE profile document checked by the loader's rules against lib's shipped entries, nothing kept or installed: a local
 * profile ({"format": 4, "device": ENTRY, "model": MODEL}: its template and rows inline), or an export document ("kind":
 * "export": its own members beside). true = a local profile of
 * that device would load (W1303: the OEM table document it names read too); res (may be NULL): name = the device's, error = why not. file = the name it would be installed
 * under (NULL = the device's name + ".json") */
bool omcid_library_check_profile(const struct omcid_library *lib, const char *file, const char *text, u32 len,
				 struct omcid_lib_local *res);
/* the persona of that name in the current library (a device or a family; a device with its OEM table merged:
 * omcid_library_attach), else NULL (also: its table does not load) */
const struct omcid_persona *omcid_library_find(const char *name);
/*@ W1303: THE OEM TABLE IN FORCE. A library entry naming an OEM table (`oem_tables`) only names it; this gives the entry with
 * its table merged (struct omcid_persona.oem_merged: the class set and class entries), the table document read once from
 * the library's directory (OMCID_LIB_TABLES, by the OEM binary's hash) and shared by every entry naming it. d itself when it
 * names none (or is merged already); the SAME copy for the same entry of the same parsed text, whichever library view it was
 * reached through (W1310 M1); NULL = why (cap bytes, may be NULL): the document is absent, too large, or does not load. The
 * resolver calls it for the base (omcid_profile.c); the sweep (omcid_library_keep) frees every copy no holder and no live
 * configuration names — a draft's at once. W1334 §5.3 3b (part M1b): a model stating its own instances as rows (`mib_rows`)
 * is attached the same way — its rows document (OMCID_LIB_ROWS, by the model's id) read and parsed into the copy
 * (struct omcid_persona.inst), whether or not it names an OEM table, and freed with it; a document that does not load is a
 * NULL as a table that does not. A buffer of OMCID_LIB_WHY_MAX holds every reason whole (W1334 part M17) */
const struct omcid_persona *omcid_library_attach(const struct omcid_persona *d, char *why, size_t cap);
/* THE TEXT of the compiled rows document of d's model — d a copy omcid_library_attach returned, its
 * rows attached — into buf (cap bytes, at least OMCID_LIB_ROWS_TEXT_MAX + 1), NUL-ended: the shipped file's bytes, or a local
 * profile's mib_rows_text decoded (its file read again and checked to be the text the library read). The export carries it
 * inline, byte for byte (the key hashes its SHA-256). Its length, or -1 and why (wcap bytes; OMCID_LIB_WHY_MAX holds every
 * reason whole) */ /*@ W1334 §5.6 (W1410, part O6b) */
long omcid_library_rows_text(const struct omcid_persona *d, char *buf, u32 cap, char *why, size_t wcap);
/* the merged copies held now; *docs (may be NULL) = the table documents read, *bytes (may be NULL) = the memory both hold —
 * the tests' view of the sweep and of the cost */
u32 omcid_library_tables_held(u32 *docs, u32 *bytes);
/*@ W1334 §5.3 3b (part M1b): the attached copies holding a model's compiled rows (struct omcid_persona.inst) now; *bytes (may be
 * NULL) = the memory those rows hold — the tests' view of the cost and of the sweep (a copy not held goes with its rows) */
u32 omcid_library_rows_held(u32 *bytes);
/* every device of lib naming an OEM table or stating its own instances as rows, attached (the build's validator and `omcid
 * --check-profile`: each shipped table and rows document loads); false = the first that does not, named in why (whole in
 * OMCID_LIB_CHECK_WHY_MAX) */
bool omcid_library_check_tables(const struct omcid_library *lib, char *why, size_t cap);
/* WHAT AN OWNER'S ROWS MAY STATE (omcid_library.c, the rule above rows_owned), judged on an attached device a (its rows read,
 * its OEM table merged): true, or false and the one sentence that refuses it in why. A profile document is judged so at its check
 * and at its attach; the tests judge every shipped model so (an export of one must never be refused at its import) */
bool omcid_library_rows_owned(const struct omcid_persona *a, char *why, size_t cap);
/*@ W1334 §5.5 THE POLICY VOCABULARY, read from its one home (../common/profile_fields.h PROFILE_POLICY): a slot's name
 * (OMCID_POL_*), the word of value v of a slot (NULL past its last; a static buffer, the next call's), the i-th behaviour and
 * its OMCID_PQ_* bit (NULL past the last), the word of an OMCID_UNSUP_* (an export's `unsupported`; a static buffer), and a
 * family's shown `answers` word (OMCID_ANS_*: strict, promiscuous — NULL past the last) */
const char *omcid_library_pol_name(u32 slot);
const char *omcid_library_pol_word(u32 slot, u32 v);
const char *omcid_library_behaviour_word(u32 i, u32 *bit);
const char *omcid_library_unsup_word(u8 unsup);
u8 omcid_library_unsup_of(u32 word);   /* the OMCID_UNSUP_* of `unsupported`'s word i (an owner's item `unsupported=WORD`) */
const char *omcid_library_answers_word(u32 ans);
/*@ THE POLICY'S ITEMS, in the vocabulary's order (W1334 §5.5, part O3: the policy fact's `items`, its count and its digest):
 * item i of pol — the slots, then the behaviours — as the status says it: "NAME=WORD" for a slot that does not hold the module's
 * own answer, a behaviour's name while it is on, "" otherwise; false past the last item */
bool omcid_library_policy_item(const struct omcid_policy *pol, u32 i, char *out, size_t cap);
/* the i-th word of a device's `evidence_from` (firmware, recording) and its OMCID_PEF_* bit; NULL past the last */ /*@ W1208 */
const char *omcid_library_evfrom_word(u32 i, u32 *bit);
/* THE CLASS PARSER'S SETTERS of ONE attribute n (1-16) of a class fact: what one_class lays
 * for an item of a `classes` entry, and the ONLY way an owner's attribute row is laid (omcid_persona.c omcid_prof_attr_lay). A
 * setter states its attribute WHOLE, as an entry of that form would:
 * omcid_library_attr_absent `absent` [n]: the class lacks it — in absent, and the writability a bare entry's `access`
 * item laid before it leaves (a model's statement: never an owner's row; its one caller,
 * the bare entry's `absent` list, runs before anything else of the attribute is read)
 * omcid_library_attr_unsupported `unsupported` [n]: the stock ONT's record HOLDS it and answers no
 * Get or Set of it — absent FOR THE OLT (in absent, out of the set and of not_uploaded) and HELD
 * for the module: its access masks and its default stay, and a Create's content carries it where
 * its word (or omcid's) says set by create (omcid_mib.c omcid_attr_shown) — and (part O6i) what
 * an owner's `=absent` row lays: it hides the attribute from the OLT, it never unmakes it
 * omcid_library_attr_present `present` [n], a restatement's item without a word: in the set, out of absent and of
 * unsupported; its masks as
 * they are (the word the entry states, else omcid's)
 * omcid_library_attr_word a restatement's item with access word `word` (an index of the access table): in the set, out of
 * absent, the word's three properties into the masks (model_rd: omcid's model lets the OLT read it)
 * omcid_library_attr_writable a bare entry's `access` item: the writability alone (part O6h: an owner's `r` / `rw` lays
 * omcid_library_attr_present first — the loader reads `access` before `absent`, so nothing of
 * the set is this setter's)
 * and THE ACCESS TABLE, the one vocabulary of an attribute's three properties (R RW RWS RS W - WS; `S` alone has no word):
 * omcid_library_access_index the word of (readable, writable, set by create) -> its index; -1 = no word says them
 * omcid_library_access_word an index -> its word; NULL past the table */ /*@ W1334 part O6d (W1431 §2.1, §2.5); W1334 part M31, W1434 §1.3 */
void omcid_library_attr_absent(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_unsupported(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_present(struct omcid_lib_class *lc, u8 n);
void omcid_library_attr_word(struct omcid_lib_class *lc, u8 n, u32 word, bool model_rd);
void omcid_library_attr_writable(struct omcid_lib_class *lc, u8 n, bool writable);
int omcid_library_access_index(bool readable, bool writable, bool set_by_create);
const char *omcid_library_access_word(int word);

#ifdef OMCID_LIB_TEXT_REPORT
/*@ THE TEXTS CHECK (the test build alone, W1334 part O6b (8)): the loader's one text taker (omcid_library.c vstr) reports, per
 * taker — its `what` with digits read as N, at its bound —, the longest text any document of the run handed it and the longest
 * a profile document (an installed model, an export) handed it since omcid_lib_texts_reset; over = more takers than the table */
#define OMCID_LIB_TEXTS_N 64u
struct omcid_lib_text {
	char what[48];
	u32 bound, any, prof;
	bool any_reached, prof_reached;
};
extern struct omcid_lib_text omcid_lib_texts[OMCID_LIB_TEXTS_N];
extern u32 omcid_lib_ntexts;
extern bool omcid_lib_texts_over;
void omcid_lib_texts_reset(void);
#endif

#endif
