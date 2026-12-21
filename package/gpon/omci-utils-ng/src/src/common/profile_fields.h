/* SPDX-License-Identifier: GPL-2.0-only */
/*@ profile_fields.h — PROFILE_FIELDS: every value of the ONT identity ("persona") the module can present, ONE ROW PER FIELD
 * (TASKS #734; the build spec port_scoping/a4_specs/W1189_identity_build_spec.md §1.1, §1.6). PURE: a table, no code but one
 * lookup.
 *
 * WHY ONE TABLE. A value the OLT reads has ONE class and ONE writable home (W1189 §1.1). The same list is read by omcid's
 * status document (omcid_profile.c: one `cells[]` row per row with a `cell` and per `shape` row, in this order — the settings
 * card_identity / iop_mask its policy rows, the padding persona.base.ident_pad; a change's `field` is a row's id),
 * by the export writer (the rows with `exported` are its allow-list), by the agent's reference (`help profile`) and by the
 * gate port_scoping/scripts/profile_fields_check.py, which proves the table against the library loader's field lists, the
 * option registry (gpon_keys.h GK_OLT) and a document omcid prints.
 *
 * (profile_field_find gives a row by its id — the one lookup a reader needs: a field's home, class and kind are the row's.)
 *
 * COLUMNS
 *   id          the field's name: with a `cell`, a `cells[]` row's (kind value), a `cells[]` row's
 *               `shape.<member>` (kind shape), a `facts[]` kind or a `cells[]` policy row (kind fact: `accept` is the row
 *               `unsupported`, `dying_gasp` the row `dying_gasp`), and the name a change's `field` carries
 *   pclass      the field's class (W1189 §1.1): label · model · family · change · router-advice — the classes a profile holds —
 *               and delivery · credential · hardware — NEVER in a profile, an export or a base (listed so that the rule is a row,
 *               not a remark)
 *   me          where the OLT reads it (ME class.attribute, instance in brackets), plain words where it is no one attribute;
 *               NULL = the OLT reads it nowhere
 *   uci         the owner's ONE writable home ON THE UNIT, the full option path; NULL = no option of the unit: the row's home is
 *               an item of the custom profile (W1334 §5.6, step 6: a cell row's `list cell`, a policy row's `list policy`, a
 *               row list's `list class` / `attr` / `answer`, the switches' `list fact` — the tables print each home,
 *               gpon_keys_tsv.c), or the owner cannot change it (import only, or not changeable at all)
 *   lib_device  the field(s) of a library DEVICE that give it (omcid_library.h, format 4: its ENTRY's or its MODEL's members),
 *               blank-separated, each a path whose first component is the member's key; NULL = never in a device
 *   lib_stack   the same for a FAMILY (format 4's `families`); NULL = never in a family
 *   module      the module's own value, in plain words (what applies when the owner, the device and the stack give none)
 *   kind        where the document carries it: value (a `cells[]` row where it has a `cell`; the settings their policy rows,
 *               ident_pad persona.base.ident_pad) · shape (a
 *               `cells[]` shape row) · fact (answer behaviour: a `facts[]` kind, or the `cells[]` policy rows `unsupported` /
 *               `dying_gasp`; part O9 removed the members `shape`, `accept` and `dying_gasp`) · meta (not a value the OLT
 *               reads from the profile: the base choice, the fact switches, the stack choice, the router advice, and every row
 *               of a class that is never in a profile)
 *   exported    true = part of an export document (label after the credential scan; model folded; family as the family's name
 *               and its rows; change as based_on + changes; router-advice) — false = never (delivery, credential, hardware)
 *   report      the value's class in a REPORT (a status document's stripper, the PON Logger — D12/D38/D40): "diagnostic" (in
 *               every report) or "personal" (only with the owner's consent). The halves of persona.json's `cells[]` rows and
 *               owner.json's `changes[]` rows carry it as their `class`, and the logger learns a "personal" value from its
 *               UCI home to mask it in every text (pon_watch.c personal_home). The label texts are personal but the vendor id (DECISIONS D40, user 2026-11-17: a
 *               4-letter maker code identifies no user, and the engine picks the identity and its OLT behaviour from it — it is
 *               for whoever reads a log). NULL = the column does not class the value: a row never exported that no report
 *               carries by this table, or a credential (D38's tier strips it from every report, consent or not). A row never
 *               exported carries no class but "personal", and only with a `uci` home (the readers learn the value from it):
 *               hardware.iphost_mac, the IP host's MAC address (r684 part IM1). ⚠ NOT the
 *               export's rule: a shared profile and its import go by `pclass` (a label value is never shared — pf_doc.c),
 *               whatever this column says; profile_fields_check.py clause D checks both
 *   (W1334 §5.5, THE CELL LOOP's columns:)
 *   cell        THE COORDINATE the OLT reads, in ONE spelling — CLASS.ATTR for an ME's one instance (257.2), CLASS.INSTANCE.ATTR
 *               for ME 7 (7.0.1) — for the cell loop (omcid_config.c), the model documents' `cells` (the loader takes no other
 *               coordinate) and the status; NULL = no cell (a setting, a shape, a fact, a meta row)
 *   form        the VALUE's form in gk_form_spec's grammar (gpon_keys.h: what `key_forms` gives an option); NULL = the form of the
 *               row's option (`uci`) — the loader reads a cell's value (and a setting row's model member: ident_pad) by it
 *   (W1334 §5.5 "THE TABLES": the static half the pages and the agent read — `config_onu keys`, layout `omng-keys 5`)
 *   name        the row's title (English, a msgid); NULL = a row no page lists. THE TABLES print a row with a coordinate, a
 *               shape row, and a row never in a profile that has a name (profile_field_tabled: a value the OLT reads whose one
 *               home is an option outside the identity's, which a page shows read-only — hardware.iphost_mac)
 *   group       the PROFILE_GROUPS id the row sits in; NULL = none
 *   common      true = one of the six COMMON cells: the identity every model presents and the owner sets on the unit itself
 *               (§5.6: `store: unit`)
 *   help        the row's help (English, a msgid); NULL where the row's home is an option with its GPON_KEY_GUIDE text, or
 *               a row no page lists
 *   (W1334 §5.6, step 6: a cell row's STORE is `unit` for a common row, a shape row and a tabled row never in a profile (its
 *   value is this unit's), `profile` for every other — and its
 *   printed HOME the store's: the option `uci` for a unit row, the custom profile's item `cell:COORD` (`list cell`) for a
 *   profile row (gpon_keys_tsv.c). THE CELL LOOP (omcid_config.c) reads a common row from its `uci`, a profile row from the
 *   `list cell` of the section gpon.onu.persona names — a profile row has no `uci` (part O2))
 *
 * ⚠ Adding, renaming or removing a row: the gate's ledgers (profile_fields_check.py) and STATUS_SCHEMA.md §24 in the same
 *   change. The table is W1189 §1.6's list; a row is not added to make a check pass.
 */
#ifndef PROFILE_FIELDS_H
#define PROFILE_FIELDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/*@ ONE COPY of each table below (found by the outside review of 2026-11-30: as `static` tables of this header they were one copy
 * per translation unit that used them — six of PROFILE_FIELDS in omcid, five in omng). They are DEFINED in ONE file,
 * src/common/omng_prof_rows.c (`#define PROFILE_FIELDS_DEF` before its includes; every program that reads a table links it) and
 * declared everywhere else. Each table's row count stays a constant every file can size an array with (PROFILE_FIELDS_N ...):
 * written beside the table and checked against its rows where it is defined, so a row added or removed without it fails that
 * file's compilation. */
#ifdef PROFILE_FIELDS_DEF
#define PROFILE_TABLE(type, name, n) _Static_assert(sizeof name / sizeof name[0] == (n), #n ": the rows of " #name)
#else
#define PROFILE_TABLE(type, name, n) extern const type name[n]
#endif

struct profile_field {
	const char *id, *pclass, *me, *uci, *lib_device, *lib_stack, *module, *kind;
	bool exported;
	const char *report;
	const char *cell, *form;
	const char *name, *group;
	bool common;
	const char *help;
};

#ifdef PROFILE_FIELDS_DEF
const struct profile_field PROFILE_FIELDS[] = {
	/* ==== label: the identity texts the OLT reads; the base gives a sample used while the option is empty ==== */
	{ "vendor_id", "label", "256.1, 6.5", "gpon.onu.vendor_id", "cells.256.1", NULL, "the EEPROM's, else SPGA", "value", true, "diagnostic", "256.1", NULL, "Vendor ID", "values", true, NULL },
	{ "equipment_id", "label", "257.1", "gpon.onu.equipment_id", "cells.257.1", NULL, "the EEPROM's, else SPGMAC", "value", true, "personal", "257.1", NULL, "Equipment ID", "values", true, NULL },
	{ "ont_version", "label", "256.2", "gpon.onu.ont_version", "cells.256.2", NULL, "the EEPROM's", "value", true, "personal", "256.2", NULL, "ONT version", "values", true, NULL },
	/*@ (W1334 §5.5: the model's `cells` are THE carrier of the identity — the software images' versions and, with all three flags
	 * of both images, an ME 7 picture) */
	{ "sw_version_0", "label", "7.0.1", "gpon.onu.omcid_version", "cells.7.0.1", NULL, "the boot loader's image0_version", "value", true, "personal", "7.0.1", NULL, "Software version", "values", true, NULL },
	{ "sw_version_1", "label", "7.1.1", "gpon.onu.omcid_version2", "cells.7.1.1", NULL, "the boot loader's image1_version", "value", true, "personal", "7.1.1", NULL, "Software version (image 1)", "values", true, NULL },
	/* ==== model: what the stock ONT model is — scalars the OLT reads ==== */
	{ "omcc", "model", "257.2", "gpon.onu.omcc_version", "cells.257.2", "cells.257.2", "160", "value", true, "diagnostic", "257.2", NULL, "OMCC version", "values", true, NULL },
	{ "tm_option", "model", "256.4", NULL, "cells.256.4", NULL, "the template's", "value", true, "diagnostic", "256.4", "enum:0|1|2", "Traffic management option", "values", false, "The OLT reads this number to decide how to set up the module's upload queues. 0: each queue in priority order. 1: each queue gets a fixed share of the upload speed. 2: both. By default this module reports 2. A wrong value can leave uploads slow or not working. Change it only if a setup guide for this line names a value, or if uploads fail while everything else works. Known values: T&W firmware reports 2 to Huawei OLTs and 0 to others; Vivo and Movistar lines use 1." },
	/*@ (W1334 §5.6 step 6, part O2: no option — an owner's value is typed with its own padding, \0 or blanks; the MODEL's padding
	 * applies to what a value leaves unfilled. The form is the model member's, which the loader reads by it) */
	{ "ident_pad", "model", "the padding of the label values", NULL, "ident_pad", NULL, "nul", "value", true, "diagnostic", NULL, "enum:nul|space", "Padding of the identity texts", "values", false, NULL },
	{ "card_identity", "model", "6.4, 6.5, 6.9", NULL, "cp_hw_ver_sync", NULL, "0", "value", true, "diagnostic", NULL, NULL, "Card identity", "values", false, NULL },
	{ "iop_mask", "model", NULL, NULL, "iop_mask", NULL, "0", "value", true, "diagnostic", NULL, NULL, "Compatibility switches", "iop", false, NULL },
	/* the cells no option sets (until step 6's custom profile: home cell:COORD) */ /*@ W1334 §5.5 */
	{ "product_code", "model", "257.3", NULL, "cells.257.3", NULL, "the template's", "value", true, "diagnostic", "257.3", "num:0:65535", "Vendor product code", "values", false, "The product code the OLT reads in ONU2-G. Where the model states none, the MIB's own value is sent." },
	{ "sw_committed_0", "model", "7.0.2", NULL, "cells.7.0.2", NULL, "the unit's", "value", true, "diagnostic", "7.0.2", "enum:0|1", "Image 0 committed", "values", false, "Whether software image 0 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_active_0", "model", "7.0.3", NULL, "cells.7.0.3", NULL, "the unit's", "value", true, "diagnostic", "7.0.3", "enum:0|1", "Image 0 active", "values", false, "Whether software image 0 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_valid_0", "model", "7.0.4", NULL, "cells.7.0.4", NULL, "the unit's", "value", true, "diagnostic", "7.0.4", "enum:0|1", "Image 0 valid", "values", false, "Whether software image 0 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_product_0", "model", "7.0.5", NULL, "cells.7.0.5", NULL, "none", "value", true, "diagnostic", "7.0.5", "ident:25", "Image 0 product code", "values", false, "The product code of software image 0 the OLT reads. None unless the model states it." },
	{ "sw_hash_0", "model", "7.0.6", NULL, "cells.7.0.6", NULL, "none", "value", true, "diagnostic", "7.0.6", "hex:16", "Image 0 hash", "values", false, "The 16-byte hash of software image 0 the OLT reads. None unless the model states it." },
	{ "sw_committed_1", "model", "7.1.2", NULL, "cells.7.1.2", NULL, "the unit's", "value", true, "diagnostic", "7.1.2", "enum:0|1", "Image 1 committed", "values", false, "Whether software image 1 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_active_1", "model", "7.1.3", NULL, "cells.7.1.3", NULL, "the unit's", "value", true, "diagnostic", "7.1.3", "enum:0|1", "Image 1 active", "values", false, "Whether software image 1 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_valid_1", "model", "7.1.4", NULL, "cells.7.1.4", NULL, "the unit's", "value", true, "diagnostic", "7.1.4", "enum:0|1", "Image 1 valid", "values", false, "Whether software image 1 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_product_1", "model", "7.1.5", NULL, "cells.7.1.5", NULL, "none", "value", true, "diagnostic", "7.1.5", "ident:25", "Image 1 product code", "values", false, "The product code of software image 1 the OLT reads. None unless the model states it." },
	{ "sw_hash_1", "model", "7.1.6", NULL, "cells.7.1.6", NULL, "none", "value", true, "diagnostic", "7.1.6", "hex:16", "Image 1 hash", "values", false, "The 16-byte hash of software image 1 the OLT reads. None unless the model states it." },
	{ "sw_image_state", "model", "7.2-7.4", NULL, "cells", NULL, "the unit's", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== model: the shape (the MIB the OLT uploads) — ONE group with one source ==== */
	{ "shape.template", "model", "the MIB upload", "gpon.onu.mib_file", "mib module_mib", NULL, "automatic", "shape", true, "diagnostic", NULL, NULL, "MIB template", "ports", false, NULL },
	{ "shape.uni_type", "model", "the MIB upload", "gpon.onu.uni_type", "uni_type", NULL, "pptp", "shape", true, "diagnostic", NULL, NULL, "UNI type", "ports", false, NULL },
	{ "shape.veip_layout", "model", "the MIB upload", "gpon.onu.veip_layout", "veip_layout", NULL, "stock", "shape", true, "diagnostic", NULL, NULL, "VEIP layout", "ports", false, NULL },
	{ "shape.pon_slot", "model", "the MIB upload", "gpon.onu.pon_slot", "pon_slot", NULL, "the template's", "shape", true, "diagnostic", NULL, NULL, "PON slot", "ports", false, NULL },
	{ "shape.ip_hosts", "model", "the MIB upload", "gpon.onu.ip_hosts", "ip_hosts", NULL, "1", "shape", true, "diagnostic", NULL, NULL, "IP hosts", "ports", false, NULL },
	/* ==== model: the answer facts ==== */
	{ "sink_classes", "model", "the answers", NULL, "sink_classes", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "router_point", "model", "the answers", NULL, "router_point", NULL, "the placement's own rule", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "me_types", "model", "287.1", NULL, "me_types", NULL, "omcid's own list", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "test_readings", "model", "the ANI-G test result", NULL, "test_readings", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "ext_lengths", "model", "the answers", NULL, "ext_lengths", "ext_lengths", "G.988's lengths", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "refusals", "model", "the answers", NULL, "refusals", "refusals", "the default policy", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/*@ (W1334 §5.5: a model's `unsupported` — never a family's; the policy's slots and behaviours, a model's or a family's. W1334
	 * §5.6, step 6 (part O3): the owner states each in the custom profile — `unsupported`, the slots, the behaviours, the card
	 * identity, the IOP mask and Dying Gasp as items of its `list policy` (PROFILE_POLICY's rows), the class set, the class
	 * facts and the fixed answers as its `list class` / `attr` / `answer`, the switches as its `list fact`) */
	{ "accept", "model", "the answers", NULL, "unsupported", NULL, "default", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "policy", "model", "the answers", NULL, "policy", "policy", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "class_set", "model", "the answers", NULL, "known_classes success_classes absent_classes", "known_classes success_classes absent_classes", "every class assumed present", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "class_facts", "model", "the answers, the MIB upload", NULL, "classes", "classes", "omcid's model", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* the OEM table a base is built on — named (id + content sha256), resolved from the module's library on import */ /*@ W1299 */
	{ "oem_tables", "model", "the answers, the MIB upload", NULL, "oem_tables", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "fixed_answers", "model", "the answers", NULL, "fixed_answers", "fixed_answers", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "dying_gasp", "model", "PLOAM", NULL, "dying_gasp", NULL, "true", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/*@ W1344 (W1334 step 4): what the stock ONT does per OLT maker — its named modes (a model's own, or its OEM table's:
	 * travels with the table), the rules that identify the OLT they are decided on (`identify`, W1334 §5.4.1: stated beside
	 * the modes, hashed and exported with them — part I2), and the modes whose MIB the model does not know */
	{ "modes", "model", "the answers, the MIB upload", NULL, "modes identify mib_not_known", "modes identify", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/*@ (W1334 §5.6, part O6b; W1422 L9: the model's `leaves` — the facts of its family its own evidence sets aside. No value the
	 * OLT reads and no option: an export carries it, so the importing unit sets the same statements aside) */
	{ "leaves", "model", NULL, NULL, "leaves", NULL, "none", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== family · change · router-advice ==== */
	/*@ (W1334 §5.5: the family is a LAYER the resolver walks — the model's own, else the serial's maker code's — never the
	 * owner's choice: no option) */
	{ "family", "family", NULL, NULL, "family", NULL, "by the serial's maker code", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "base", "change", NULL, "gpon.onu.persona", NULL, NULL, "automatic", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "fact_switches", "change", NULL, NULL, NULL, NULL, "by each fact's evidence", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "router_advice", "router-advice", NULL, NULL, "router_advice", NULL, "none", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: delivery (the Connection lanes write it) ==== */
	{ "delivery.uvlan", "delivery", NULL, "gpon.onu.uvlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.tvlan", "delivery", NULL, "gpon.onu.tvlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.mc_vlan", "delivery", NULL, "gpon.onu.mc_vlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.mgmt_vlan", "delivery", NULL, "gpon.onu.mgmt_vlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: the credentials ==== */
	{ "credential.serial", "credential", "PLOAM", "gpon.onu.nSerial", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.ploam_password", "credential", "PLOAM", "gpon.onu.ploam_password", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.ploam_password_fmt", "credential", "PLOAM", "gpon.onu.ploam_password_fmt", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.loid", "credential", "256.10", "gpon.onu.omci_loid", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.loid_password", "credential", "256.11", "gpon.onu.omci_lpwd", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: the hardware (not changeable; a template keeps the module's rows) ==== */
	{ "hardware.mib_data", "hardware", "2", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.tconts", "hardware", "262", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.queues", "hardware", "277", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.schedulers", "hardware", "278", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.firmware_slots", "hardware", "7 (the real slots)", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.measurements", "hardware", "the measured values", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	/*@ (r684 part IM1, TASKS #824: the ONE MAC address the OLT reads — attribute 2 of the module's IP host (ME 134: the instance
	 * bound to the host interface, omcid_me_uni.c THE IP HOST — 0 under the module's MIB, 1 under the PTIN-family models; r684
	 * part IH1) and of ME 347 — is the host interface's own, read when the OLT reads it (omcid_me_uni.c omcid_iphost_netdev_mac); its home is that interface's
	 * device section (N3), never an identity option. ONU Configuration › What the OLT sees shows it read-only by this row's name,
	 * with a link to its home (rpcd luci.gpon iphost). The module's other MAC addresses (the LCT's) are no value the OLT reads.
	 * Until IM1 the row hardware.macs said the OLT read none and no option set one) */
	{ "hardware.iphost_mac", "hardware", "134.2 (the IP host), 347.2", "network.host_dev.macaddr", NULL, NULL, "the host interface's own", "meta", false, "personal", NULL, NULL, "IP host MAC address", NULL, false, NULL },
	{ "hardware.eeprom_a0", "hardware", NULL, NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
};
#endif
#define PROFILE_FIELDS_N 63u
PROFILE_TABLE(struct profile_field, PROFILE_FIELDS, PROFILE_FIELDS_N);

/*@ THE DOCUMENT FORMAT this firmware reads — the shipped library, an installed local profile, an export: library format 4
 * (W1334 §5.5) — and the ONE plain reason a document of an older format is refused with wherever it arrives (the loader,
 * omcid_library.c; the applet's import and local read, src/profile/pf_doc.c), read before any other member: r681-r683 wrote
 * format 3, either form of its software versions. No converter (the user, 2026-11-17: a beta re-enters what changed) */
#define PROFILE_FORMAT 4
#define PROFILE_FORMAT_EARLIER "made by an earlier firmware: make it again on this one"

/*@ PROFILE_GROUPS (W1334 §5.5 "THE TABLES") — the groups the pages list the rows in, in page order: id · title · lead (English,
 * msgids). A group no row sits in names a place of the ONT Profile page all the same — `profiles`, its list of the custom
 * profiles: the place a first-boot notice row names (gpon_config_migrate IDENTITY_RESET, `group:profiles`); the page draws it as
 * that section, never as a section of rows */
struct profile_group { const char *id, *title, *lead; };
#ifdef PROFILE_FIELDS_DEF
const struct profile_group PROFILE_GROUPS[] = {
	{ "profiles", "Custom profiles", "A custom profile changes values of a model without changing the model. The profile in use is "
	  "the one the module answers with." },
	{ "values", "Presented values", "Values the OLT reads besides the label values. Each one here replaces the model's." },
	{ "ports", "Ports and cards", "How the MIB the OLT uploads is laid out." },
	{ "answers", "Answers", "How the module answers what the OLT requests." },
	{ "iop", "Compatibility switches", "Workarounds for particular OLTs, each off unless the chosen model sets it. Switch one on only "
	  "for the symptom it names under \"What each switch does\", or when a setup guide for this line names it." },
	{ "leave", "Leaving the line", "What the module tells the OLT before it goes off the line." },
};
#endif
#define PROFILE_GROUPS_N 6u
PROFILE_TABLE(struct profile_group, PROFILE_GROUPS, PROFILE_GROUPS_N);

/*@ PROFILE_FACTS (W1334 §5.5 "The fact kinds", W1410) — THE VOCABULARY OF THE FACT KINDS and its ONE home: ONE ROW PER KIND of the
 * resolver's units table (omcid_profile.c UNIT), in the order of omcid_persona.h's enum OMCID_PF_* — THE ROW INDEX IS THE KIND
 * (omcid_persona.h asserts the count; omcid_test_profile.c t_persona_fact_kinds that each OMCID_PF_* names its row). Its readers
 * keep no list of their own: the custom profile's switch grammar (omng_prof_rows.c: a KIND of `list fact` is a `sw` row's kind),
 * the status document's facts[].kind (omcid_persona_fact_name), the tables `config_onu keys` prints (gpon_keys_tsv.c: the `sw`
 * rows as the layout's `fact` rows, in this order) and, on the host, tools/profile_fields_src.py facts().
 * COLUMNS
 *   kind     the kind's word: persona.facts[].kind, and the KIND of a switch (+model.KIND, -family.KIND)
 *   name     its title (English, a msgid); NULL = a row no page lists (a model's plain field)
 *   help     its help (English, a msgid); NULL likewise
 *   sw       true = an owner's switch may name it — a statement whose evidence decides whether it is in force (§5.5 (A)); false =
 *            a model's PLAIN field (its sinks, router point, ME 7 picture, test readings, ME types: in force with the model,
 *            omcid_prof_model_on), which no switch names
 * (r683's fact words were this list with `quirks` for `policy`, `omcc` beside them: a cell's row, which a switch names by the
 * row's id — PROFILE_FIELDS — and no kind) */
struct profile_fact { const char *kind, *name, *help; bool sw; };
#ifdef PROFILE_FIELDS_DEF
const struct profile_fact PROFILE_FACTS[] = {
	{ "policy", "Answer policy", "How the stock ONT answers what it does not have or cannot do, and its own behaviours.", true },
	{ "known_classes", "Known classes", "The classes the stock ONT has.", true },
	{ "absent_classes", "Absent classes", "Classes the stock ONT does not have.", true },
	{ "success_classes", "Success classes", "Classes the stock ONT answers with success although it does not have them.", true },
	{ "refusals", "Refusals", "Requests the stock ONT refuses, each with the result it gives.", true },
	{ "fixed_answers", "Fixed answers", "Requests the stock ONT always answers with one result.", true },
	{ "classes", "Class facts", "How the stock ONT lays out a class's attributes and which of them it lets the OLT read or set.", true },
	{ "ext_lengths", "Extended lengths", "The lengths of the stock ONT's extended answers.", true },
	{ "sink_classes", NULL, NULL, false },
	{ "router_point", NULL, NULL, false },
	{ "sw_images", NULL, NULL, false },
	{ "test_readings", NULL, NULL, false },
	{ "me_types", NULL, NULL, false },
	{ "instances", "Instances", "The instances the stock ONT makes by itself, and their values.", true },
};
#endif
#define PROFILE_FACTS_N 14u
PROFILE_TABLE(struct profile_fact, PROFILE_FACTS, PROFILE_FACTS_N);

/*@ PROFILE_POLICY (W1334 §5.5 "THE TABLES", §5.5.2 F1) — THE VOCABULARY of the answer policy and its ONE HOME: the slots of a
 * model's or a family's `policy` and their words, the behaviours, a model's `unsupported`, and the settings the pages show
 * beside them. The library loader (omcid_library.c) and the compiler (presets/lib_dist.py, through tools/profile_fields_src.py,
 * the one reader of this source) read it; neither keeps a list of its own — nor does the owner's grammar: an item of the
 * custom profile's `list policy` is NAME=WORD of these rows (omng_prof_rows.c, W1334 §5.6 step 6), each replacing ONE slot,
 * behaviour or setting of the layer it is laid over.
 * One row per name, in page order, at its index of enum profile_policy_row (designated: the C index and the name cannot drift).
 * COLUMNS
 *   name     the row's word in a document and in an owner's item (`unknown_class=4`); a behaviour's name is its item
 *   role     slot (a member of `policy`; word 0 is what the slot holds where no layer states it: the module's own answer —
 *            create_unknown_class's: the answer unknown_class gives, so a policy stating unknown_class alone answers every
 *            request of such a class alike) · behaviour (listed in `policy.behaviours` when on) ·
 *            rule (a model's `unsupported`: never a family's) · setting (a member the module keeps an option for)
 *   group    the PROFILE_GROUPS id the row sits in
 *   words    the row's words, '|'-separated, in order (profile_list_item); NULL = a row with a form
 *   form     the value's form in gk_form_spec's grammar where the row has no words; NULL = words
 *   title    the row's title (English, a msgid: the layout's `name`)
 *   labels   one label per word, '|'-separated, in the words' order (English, msgids); NULL = a row with a form
 *   help     the row's help (English, a msgid); iop_mask's bits carry their own texts besides (gpon_keys.h GK_IOP_BITS)
 * Every row's home is its item of the custom profile's `list policy` (`policy:NAME` in the tables, gpon_keys_tsv.c) */
enum profile_policy_row {
	PP_UNKNOWN_CLASS = 0, PP_CREATE_UNKNOWN_CLASS, PP_ABSENT_INSTANCE, PP_ABSENT_ACTION, PP_GET_UNDEFINED,   /* the slots */
	PP_TABLE_WITH_OTHERS,                     /* (omcid_persona.h OMCID_POL_*) */
	PP_UNSUPPORTED,
	PP_EXT_VLAN_TPID_8100, PP_CP_VENDOR_FROM_MIB, PP_CP_TYPE_ANY, PP_DYN_PWR_LATER, PP_ANI_G_TEST_ANY_SELECT,   /* behaviours */
	PP_ACTIVATE_KEEPS_COMMIT, PP_EXT_PM_ANY_PARENT, PP_VLAN_TAG_ANY_MODE,
	PP_CARD_IDENTITY, PP_IOP_MASK, PP_DYING_GASP,
	PP__N
};
#define PP_SLOT_N PP_UNSUPPORTED                          /* the slots are the first rows */
#define PP_BEH0   PP_EXT_VLAN_TPID_8100                   /* the behaviours: bit (1 << (row - PP_BEH0)), omcid_persona.h OMCID_PQ_* */
#define PP_BEH_N  (PP_CARD_IDENTITY - PP_EXT_VLAN_TPID_8100)

struct profile_policy { const char *name, *role, *group, *words, *form, *title, *labels, *help; };

#ifdef PROFILE_FIELDS_DEF
const struct profile_policy PROFILE_POLICY[PP__N] = {
	[PP_UNKNOWN_CLASS] = { "unknown_class", "slot", "answers", "default|4|0", NULL, "Unknown class", "The module's own answer|Unknown entity (result 4)|Done, with nothing (result 0)", "What the module answers when the OLT asks about a class the stock ONT does not have. Done, with nothing: the module answers success, keeps nothing, carries nothing out and returns no values." },
	[PP_CREATE_UNKNOWN_CLASS] = { "create_unknown_class", "slot", "answers", "unknown_class|default|4|0", NULL, "Create of an unknown class", "As for an unknown class|The module's own answer|Unknown entity (result 4)|Done, with nothing (result 0)", "What the module answers when the OLT creates an entity of a class the stock ONT does not have. As for an unknown class: the same answer as for any other request about that class." },
	[PP_ABSENT_INSTANCE] = { "absent_instance", "slot", "answers", "default|5", NULL, "Absent instance", "The module's own answer|Unknown instance (result 5)", "What the module answers when the OLT asks about an instance the stock ONT does not have." },
	[PP_ABSENT_ACTION] = { "absent_action", "slot", "answers", "default|2", NULL, "Request the class does not take", "The module's own answer|Command not supported (result 2)", "What the module answers when the OLT creates or sets an entity whose class, in the stock ONT, does not take that request." },
	[PP_GET_UNDEFINED] = { "get_undefined", "slot", "answers", "default|1|3|9_bare|9_masks", NULL, "Undefined attribute", "The module's own answer|Processing error (result 1)|Parameter error (result 3)|Attribute failed (result 9) without masks|Attribute failed (result 9) with masks", "What the module answers when the OLT reads a value the entity does not have." },
	[PP_TABLE_WITH_OTHERS] = { "table_with_others", "slot", "answers", "stock|all", NULL, "Table with other values", "As the stock ONT|All of them", "A read of a table together with other values answers all of them at once." },
	[PP_UNSUPPORTED] = { "unsupported", "rule", "answers", "default|refuse|success", NULL, "What the module cannot carry out", "Accept and store|Refuse|Accept without storing", "What the module answers when the OLT requests something it cannot carry out. Accept and store: the module answers done and keeps the request; the Connection page lists it. Refuse: the module answers that it cannot do it. As the model: the rule of the operator's ONT model above." },
	[PP_EXT_VLAN_TPID_8100] = { "ext_vlan_tpid_8100", "behaviour", "answers", "off|on", NULL, "VLAN rule tag type read as 0x8100", "Off|On", "The OLT reads the tag type 0x8100 in a new VLAN rule table, as this model reports it. Traffic uses 0x8100 either way until the OLT sets one." },
	[PP_CP_VENDOR_FROM_MIB] = { "cp_vendor_from_mib", "behaviour", "answers", "off|on", NULL, "Card vendor code from the MIB", "Off|On", "The cards report the vendor code of the MIB template, not the module's." },
	[PP_CP_TYPE_ANY] = { "cp_type_any", "behaviour", "answers", "off|on", NULL, "Card of any type", "Off|On", "A cardholder or circuit pack of any plug-in type is accepted." },
	[PP_DYN_PWR_LATER] = { "dyn_pwr_later", "behaviour", "answers", "off|on", NULL, "Power saving, newer layout", "Off|On", "Power saving is reported in the newer layout; the module itself never sleeps." },
	[PP_ANI_G_TEST_ANY_SELECT] = { "ani_g_test_any_select", "behaviour", "answers", "off|on", NULL, "Optical test of any kind", "Off|On", "Any optical test the OLT asks for runs the self test." },
	[PP_ACTIVATE_KEEPS_COMMIT] = { "activate_keeps_commit", "behaviour", "answers", "off|on", NULL, "Activation keeps the commit", "Off|On", "When the OLT activates the other software image, the module reports it running and keeps the committed one, as this model does. Until the OLT commits it, a restart of the module comes back on the committed image." },
	[PP_EXT_PM_ANY_PARENT] = { "ext_pm_any_parent", "behaviour", "answers", "off|on", NULL, "Extended PM parent classes", "Off|On", "The OLT's extended performance monitoring accepts PPTP Ethernet, xDSL, bridge, bridge port, ANI-G, GEM and VEIP parents, and answers an unknown parent with a parameter error, as this model does." },
	[PP_VLAN_TAG_ANY_MODE] = { "vlan_tag_any_mode", "behaviour", "answers", "off|on", NULL, "VLAN tagging operation modes", "Off|On", "The OLT's VLAN tagging operation accepts every operation mode, including native VLAN, and checks an association only for PPTP Ethernet and xDSL UNIs, as this model does. A mode the module cannot drive is kept with the entity." },
	[PP_CARD_IDENTITY] = { "card_identity", "setting", "values", "0|1|all", NULL, "Card identity", "Off|The ONT version on every card|The ONT version, vendor ID and equipment ID on every card", "The OLT reads a hardware version for the module and again for each of its cards. Some OLTs refuse the module when the two differ after the ONT Version was copied from the operator's ONT. \"Version = ONT Version\" copies the ONT Version to every card; the third choice also copies the vendor and equipment ID, when all three are set. Use it only if the OLT refuses the module after the identity was copied. It does nothing while the ONT Version is empty." },
	[PP_IOP_MASK] = { "iop_mask", "setting", "iop", NULL, "num:0:4294967295", "Compatibility switches", NULL, "One switch per bit of the compatibility mask the GPON service starts with; each switch shows its bit value." },
	[PP_DYING_GASP] = { "dying_gasp", "setting", "leave", "on|off", NULL, "Dying Gasp", "Announce it|Do not announce it", "A Dying Gasp tells the OLT that the module is about to go off the line, so the OLT does not report a fault." },
};
#endif
PROFILE_TABLE(struct profile_policy, PROFILE_POLICY, PP__N);

/* the index of word w among row r's words, -1 = not one of them */
static inline int profile_policy_word(const struct profile_policy *r, const char *w)
{
	size_t n = w ? strlen(w) : 0;
	const char *p = r ? r->words : NULL;
	for (int i = 0; p && w; i++) {
		size_t k = strcspn(p, "|");
		if (k == n && !strncmp(p, w, n))
			return i;
		p = p[k] ? p + k + 1 : NULL;
	}
	return -1;
}

/* field i (0-based) of a '|'-separated list into out (cap bytes, cut to fit); false = no such field */
static inline bool profile_list_item(const char *list, unsigned i, char *out, size_t cap)
{
	const char *p = list;
	if (!list || !cap)
		return false;
	for (; i && p; i--) {
		p = strchr(p, '|');
		p = p ? p + 1 : NULL;
	}
	if (!p)
		return false;
	size_t n = strcspn(p, "|");
	if (n >= cap)
		n = cap - 1;
	memcpy(out, p, n);
	out[n] = 0;
	return true;
}

/* the PROFILE_FIELDS row whose cell is CLASS / INSTANCE / ATTR, else NULL (an ME's one instance is instance 0) */
static inline const struct profile_field *profile_field_cell(unsigned cls, unsigned inst, unsigned attr)
{
	char want[24];
	if (cls == 7)
		snprintf(want, sizeof want, "%u.%u.%u", cls, inst, attr);
	else if (!inst)
		snprintf(want, sizeof want, "%u.%u", cls, attr);
	else
		return NULL;
	for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
		if (PROFILE_FIELDS[i].cell && !strcmp(PROFILE_FIELDS[i].cell, want))
			return &PROFILE_FIELDS[i];
	return NULL;
}

/* a cell's coordinate text -> CLASS / INSTANCE / ATTR (true = one of the table's cells) */
static inline bool profile_cell_parse(const char *coord, unsigned *cls, unsigned *inst, unsigned *attr)
{
	for (size_t i = 0; coord && i < PROFILE_FIELDS_N; i++) {
		unsigned a = 0, b = 0, c = 0;
		int n;
		if (!PROFILE_FIELDS[i].cell || strcmp(PROFILE_FIELDS[i].cell, coord))
			continue;
		n = sscanf(coord, "%u.%u.%u", &a, &b, &c);
		*cls = a;
		*inst = n == 3 ? b : 0u;
		*attr = n == 3 ? c : b;
		return true;
	}
	return false;
}

/* the row of that id, else NULL */
static inline const struct profile_field *profile_field_find(const char *id)
{
	for (size_t i = 0; id && i < PROFILE_FIELDS_N; i++)
		if (!strcmp(PROFILE_FIELDS[i].id, id))
			return &PROFILE_FIELDS[i];
	return NULL;
}

/* a row THE TABLES print (`config_onu keys`, gpon_keys_tsv.c, the `cell` rows): a row with a coordinate, a shape row, or a row
 * never in a profile that has a name — a value the OLT reads whose one home is an option outside the identity's, which a page
 * shows read-only by that name (r684 part IM1: hardware.iphost_mac) */
static inline bool profile_field_tabled(const struct profile_field *f)
{
	return f->cell || !strncmp(f->id, "shape.", 6) || (f->name && !f->exported && f->uci);
}

#endif
