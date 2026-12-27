# SPDX-License-Identifier: GPL-2.0-only
# src/presets/tool.mk — THE PERSONA LIBRARY (W1189 §1.2; TASKS #694 / #695 / #734): the stock ONT models and OMCI software
# families OUR omcid answers the OLT as — data, nothing compiled into a program. Included by ../../Makefile; it appends to
# TOOL_TESTS and to `release` (the image package package/gpon/omci-utils-ng builds `release`). The schema and the rules:
# src/omcid/omcid_library.h (the ONE loader), port_scoping/a4_specs/W1189_identity_build_spec.md §1.2.
#
#   models/<id>.json · devices.d/<name>.json · engines.json · labels.json      the SOURCE (W1334, W1333 §4 — lib_dist.py's
#                                                          docstring: one OEM model document per firmware, a device entry per
#                                                          stock ONT, the software families, the label devices; the identity
#                                                          by cells: ident_cells.py)
#   build/personas.json -> /usr/share/omci-ng/personas.json   the INDEX, library format 4, the provenance texts dropped
#                                                          (lib_dist.py compiles it: `make library`, `release`)
#   build/oem_tables/<sha256>.json -> /usr/share/omci-ng/oem_tables/   W1303: one document per OEM table (written with the
#                                                          index; omcid reads the persona in force's alone)
#   persona/*.ini       -> /usr/share/omci-ng/persona/     the MIB text a model document names (fgw6.ini, g010g_r.ini)
#   oem_tables/<id>.json                                   the table document a model names: its firmware front end's output
#   gen_labels.py       writes labels.json (the label devices) from the public sources it names (boa disassembly: needs
#                       python3-capstone); the sources live in the checkout LIB_SOURCES (a worktree has none: the main one)
#   quirks.json         the quirk words, the device each was added for and its task (W1189 §5 T2's KPI); not installed
#   mib_rows.py         THE ONE ROW SHAPE of a model's `mib` (W1334 §5.3 3b): lib_dist.py's first check of a model with rows
#                       and the shape every decode front end (port_scoping/scripts/*_oem_tables.py, cig_ontmib.py) writes —
#                       its home here (W1334 §5.8 part T4), so the package's own copy compiles a row model too
#   test_library.py     the data's checks: label devices' shape, OMCI widths, the unit's value grammar, NO serial / MAC / key
#                       shape anywhere, name stability, the quirk rows — each with a mutant that must be refused
#   test/lib_rows/      THE SYNTHETIC LIBRARY (W1334 §5.3 3b, part M1a): a source holding every member of a model's rows; never
#                       installed. test/compiled/ = what it compiles to (lib_dist.py --source test/lib_rows --out …): the
#                       loader's fixture, --check'ed here
#   test/lib_not_whole/ THE NOT-WHOLE TEST LIBRARY (W1334 part M20): one device on a table document whose attribute lists are
#                       not whole (attrs_whole false); never installed, never committed compiled — the real compiler lays it
#                       in build/lib_not_whole/ at build time, for the omcid unit tests (omcid_test_request.c)
#   test/lib_omcc/      THE OMCC-MASK TEST LIBRARY (W1334 part M28): one device on a table document whose attributes carry
#                       the record's OMCC mask (ONU-G 10-12 masked out at the model's version 160); never installed, never
#                       committed compiled — the real compiler lays it in build/lib_omcc/ at build time, for the omcid unit
#                       tests (omcid_test_equip.c t_eq_onu_g_omcc_absent)
#
#   make library        build/personas.json
#   make test-library   gen_labels.py --check (skipped, and SAID so, when the sources are absent) + ident_cells.py --selftest +
#                       mib_rows.py --selftest + lib_dist.py --check (the shipped library and the synthetic one's fixture) / --selftest + test_library.py; that THE loader takes the library is make test-omcid-persona's (the
#                       omcid unit tests load build/personas.json and persona/ before any test: src/omcid/tool.mk)
.DEFAULT_GOAL := all

LIB_DIR      := src/presets
LIB_DIST     := $(B)/personas.json
LIB_SOURCES  ?= $(BIG)
LIB_GPON_CFG ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/config/gpon
LIB_FRAGS    := $(sort $(wildcard $(LIB_DIR)/oem_tables/*.json)) $(LIB_DIR)/gen_oem_classes.py $(LIB_DIR)/engines.json $(LIB_DIR)/labels.json $(sort $(wildcard $(LIB_DIR)/devices.d/*.json)) \
                $(sort $(wildcard $(LIB_DIR)/models/*.json)) $(LIB_DIR)/quirks.json \
                $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py src/config_onu/co_pure.c \
                $(LIB_DIR)/fidelity.json

TOOL_TESTS += test-library

# W1446 ED1: THE PROFILE SCHEMA — the members of the profile document the editor edits, generated from the LOADER's own parse
# tables (src/omcid/omcid_library.c keys_ok lists, src/profile/pf_doc.c TOP_KEYS; profile_schema.py — its selftest fails both
# ways: a member the loader parses with no form, a member the compiler emits that the loader does not parse):
# build/profile_schema.json, for luci.gpon profile_schema
LIB_SCHEMA   := $(B)/profile_schema.json
release: $(LIB_DIST) $(LIB_SCHEMA)
.PHONY: library test-library
library: $(LIB_DIST) $(LIB_SCHEMA)
$(LIB_SCHEMA): $(LIB_DIR)/profile_schema.py $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py \
               src/common/profile_fields.h tools/profile_fields_src.py src/omcid/omcid_library.c src/profile/pf_doc.c $(LIB_DIST)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/profile_schema.py --out $@

# (the touch: lib_dist leaves an output whose bytes did not change alone, time included — so after an edit of a source that
#  changes nothing compiled (lib_dist.py itself, a comment) make called the library stale for ever, `make -q` of everything
#  built on it answered 1, and omcid_exec_diff refused its binary as "older than its sources" in six rows of two bless cycles
#  (r689). The recipe ran: the target is current. suite_stamp keys a file whose time alone moved by its bytes)
$(LIB_DIST): $(LIB_FRAGS)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/lib_dist.py --out $@
	@touch $@

# the not-whole test library, compiled afresh (no file of an earlier compile left beside it)
LIB_NW       := $(B)/lib_not_whole/personas.json
LIB_NW_SRC   := $(sort $(wildcard $(LIB_DIR)/test/lib_not_whole/*.json $(LIB_DIR)/test/lib_not_whole/*/*.json)) \
                $(LIB_DIR)/gen_oem_classes.py $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py
$(LIB_NW): $(LIB_NW_SRC)
	rm -rf $(dir $@)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/lib_dist.py --source $(LIB_DIR)/test/lib_not_whole --out $@

# the OMCC-mask test library, compiled afresh (no file of an earlier compile left beside it); the compiler reads the module's
# OMCC table from src/config_onu/co_pure.c (gen_oem_classes.omcc_rows)
LIB_OMCC     := $(B)/lib_omcc/personas.json
LIB_OMCC_SRC := $(sort $(wildcard $(LIB_DIR)/test/lib_omcc/*.json $(LIB_DIR)/test/lib_omcc/*/*.json)) \
                $(LIB_DIR)/gen_oem_classes.py $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py \
                src/config_onu/co_pure.c
$(LIB_OMCC): $(LIB_OMCC_SRC)
	rm -rf $(dir $@)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/lib_dist.py --source $(LIB_DIR)/test/lib_omcc --out $@

test-library: $(LIB_DIST)
	@python3 -B $(LIB_DIR)/gen_labels.py --top $(LIB_SOURCES) --check; rc=$$?; \
	if [ $$rc -eq 3 ]; then echo "gen_labels: the sources are absent — labels.json is NOT re-derived (not a pass of that clause)"; \
	elif [ $$rc -ne 0 ]; then exit $$rc; fi
	python3 -B $(LIB_DIR)/ident_cells.py --selftest
	python3 -B $(LIB_DIR)/mib_rows.py --selftest
	python3 -B $(LIB_DIR)/profile_schema.py --selftest
	python3 -B $(LIB_DIR)/lib_dist.py --check $(LIB_DIST)
	python3 -B $(LIB_DIR)/lib_dist.py --source $(LIB_DIR)/test/lib_rows --check $(LIB_DIR)/test/compiled/personas.json
	python3 -B $(LIB_DIR)/lib_dist.py --selftest
	python3 -B $(LIB_DIR)/gen_oem_classes.py --selftest
	python3 -B $(LIB_DIR)/test_library.py --gpon-config $(LIB_GPON_CFG)
