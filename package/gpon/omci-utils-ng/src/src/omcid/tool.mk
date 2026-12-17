# SPDX-License-Identifier: GPL-2.0-only
# src/omcid/tool.mk — TASKS #375: OUR OWN omcid, the daemon the image ships at /usr/sbin/omcid (since r651), its unit
# tests, its hook tests and the MIB-build equivalence. Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS.
# Notes: src/omcid/README.md.
#
#   build/mips/omcid        THE DAEMON (a DYNAMIC musl program since 2026-10-14: lib/ + its OMCI hook, and
#                           OpenWrt's libuci / libubus / libubox through src/omcid/sysglue/ — DECISIONS D32(b); NEEDED
#                           libuci.so.* libubus.so.* libubox.so.* libc.so, all in the image's rootfs), unstripped (the gates
#                           and the coverage ledger read its symbols). Its own program, not an omng applet.
#   build/mips/omcid.stripped  what the image installs at /usr/sbin/omcid (`make release`; package/gpon/omci-utils-ng,
#                           which must DEPEND on +libuci +libubus +libubox; stock2_payload.py REPLACED_BIN — TASKS #375's swap).
#   build/mips/omcid.sysroot/  the dynamic loader + the libraries omcid needs, copied from the toolchain / staging_dir (the
#                           qemu runs of the real daemon: crash_inproc.py, the exec-diff chroots — tools/omcid_runtime.py).
#   build/mips/omcid_test   the unit test on MIPS (qemu); build/host/omcid_test the same on x86_64 + ASan/UBSan.
#   make test-omcid         runs both (codec + MIB + dispatch in isolation; no device).
#
# PURE tier (codec/MIB/handlers/dispatch) compiles for host + mips; the SYS tier (device I/O) + the daemon main are
# MIPS-only (they issue ioctls on /dev/onu0). Mirrors the omci_ngd daemon-plus-host/mips-test pattern.
.DEFAULT_GOAL := all

OMCID_DIR      := src/omcid
OMCID_INC      := -I$(OMCID_DIR)
# WILDCARDS (2026-10-13 refactor): a new handler group adds src/omcid/omcid_<group>*.c + test/omcid_test_<group>.c and
# registers itself (OMCID_GROUP / OMCID_UTEST) — it never edits this file. The device tier (MIPS-only: dev_ctl, the 4 fds,
# RX/TX, the daemon entry) is omcid_api.c + omcid_main.c + any omcid_sys_*.c; EVERY other omcid_*.c is the PURE tier
# (host + mips: codec, MIB, registry, dispatcher, the groups' handlers and their omci_api layers, which reach the device
# only through ctx->dev_issue) — but omcid_hook.c, pure code that rides with the SYS group (OMCID_HOOK_SRC below). A harness
# of the unit test takes its sources from this file (src/omcid/test/cli_mutants.py: --srcs), never a tier list of its own.
OMCID_SYS_SRC  := $(OMCID_DIR)/omcid_api.c $(sort $(wildcard $(OMCID_DIR)/omcid_sys_*.c))
# TASKS #643 (W857): the logger memory-request client (src/common/omng_yield.c), omcid_sys_swdl.c's mem_yield seam. SYS tier.
OMCID_SYS_SRC  += src/common/omng_yield.c
# TASKS #658 (W906 F16, W907): the U-Boot env module of every omci-utils-ng program (src/common/omng_env.c: omng_uenv_open /
# uenv_getvar / omng_uenv_release) — the in-process env read that replaces omcid's fw_printenv spawns. SYS tier.
OMCID_SYS_SRC  += src/common/omng_env.c
# TASKS #608 / #632 step 3 (W830): OUR OMCI hook — omcid_hook.c (PURE: the routing, the record points, the OMCI counters in
# omcid's memory — src/common/omci_counters.h, W832), omcid_sys_hook.c (omio_init) and omcid_sys_crash.c (the crash fail-fast,
# the start-time line cycle), omcid's own since src/omci_io/ (lib_hook) was deleted. The pure half rides with the SYS group
# (TASKS #658 F19): it calls the owner's entries — omio_record —, which are SYS, so the daemon AND the harness's instrumented
# build (tools/omcid_exec_diff/xdiff.mk links $(OMCID_SYS_SRC)) carry it and the PURE unit test does not.
OMCID_HOOK_SRC := $(OMCID_DIR)/omcid_hook.c
OMCID_SYS_SRC  += $(OMCID_HOOK_SRC)
# TASKS #632 N2.7 (W828): the engine's detectors' pure machine (src/omcid/pol/pol_det.c; its SYS half is omcid_sys_detect.c)
# and the omci_ngd pure helpers omcid's counters document renders with (src/omci_ngd/ngd_pure.c: ngd_omci_json, the tally). Part
# of the SYS tier. (TASKS #672, W975: the policy stage — the rules module, pol_build / pol_eval / pol_trig / pol_runs — and the
# recipe executor (src/vlan_me/vi_*.c, omcid_sys_recipe.c, omcid_sys_trig.c, omcid_ledger.c) are deleted: omcid answers every
# message itself, G.988 first, and the VLAN placement is the compiler's, omcid_place.c)
OMCID_DET_SRC  := src/omcid/pol/pol_det.c src/omci_ngd/ngd_pure.c
OMCID_SYS_SRC  += $(OMCID_DET_SRC)
OMCID_INC      += -Isrc/omci_ngd -Isrc/common
# W1280: omcid validates options and reads flags but prints no text of the option table — its copy is built without them
# (gpon_keys.h GK_T: every text NULL; a printer of them, config_onu keys or the agent, cannot link such a table)
OMCID_INC      += -DGK_NO_TEXTS
# the unit tests' headers (src/omcid/test/omcid_test.h …): the test programs only, never the daemon's line; and the loader's
# texts report (omcid_library.h OMCID_LIB_TEXT_REPORT: the size test's texts check, W1334 part O6b (8)) — the test build alone
OMCID_TEST_INC := $(OMCID_INC) -I$(OMCID_DIR)/test -DOMCID_LIB_TEXT_REPORT
OMCID_MAIN_SRC := $(OMCID_DIR)/omcid_main.c
# TASKS #672 (W970 §2.1, W972): the Service Map (omcid_svc.c: the local intent, the document, the tick), the placement
# compiler (omcid_place.c) and the overlay store (omcid_overlay.c) — PURE tier; named here, appended after the wildcard's
# sources (they register no handler group, so the groups' order is the wildcard's as before)
OMCID_SVC_SRC  := $(OMCID_DIR)/omcid_svc.c $(OMCID_DIR)/omcid_place.c $(OMCID_DIR)/omcid_overlay.c src/common/omng_intent.c
OMCID_PURE_SRC := $(sort $(filter-out $(OMCID_SYS_SRC) $(OMCID_MAIN_SRC) $(OMCID_SVC_SRC),$(wildcard $(OMCID_DIR)/omcid_*.c)))
OMCID_PURE_SRC += $(OMCID_SVC_SRC)
# TASKS #619: the status document /var/run/omci-ng/omcid.json (omcid_config.c renders it with the common envelope / JSON
# helpers; the daemon writes it through omng_status_write) and the D17 identity decoder (a header)
OMCID_PURE_SRC += src/common/omng_status.c
# W1447 part USO: the upstream grant scheme's record, precedence and keeper (one copy, config_onu applies it at boot)
OMCID_PURE_SRC += src/common/omng_soe.c
# TASKS #620: the GPON serial / PLOAM password forms the next boot hands the driver (co_sn_boot_wire, co_pw_boot_bytes —
# W762's rules, ONE copy shared with config_onu) for the in-process re-registration's credentials
OMCID_PURE_SRC += src/config_onu/co_pure.c
# W1036 (R2 #2, R5 #3): THE option validator and its number grammar (src/common/gpon_keys.c gk_check / gk_num) — omcid's readers
# of gpon.onu.omcc_version, omci_iop_mask and pon_slot refuse what the registry refuses; its EEPROM-field kinds need sfp_img.c
OMCID_PURE_SRC += src/common/gpon_keys.c src/common/gpon_keys_table.c src/sfp_i2c/sfp_img.c
# W1189 (TASKS #734): THE row grammar of the owner's identity changes and its word tables (src/common/omng_prof_rows.c) — the
# library loader's quirk and fixed-answer words, the resolver's rows
OMCID_PURE_SRC += src/common/omng_prof_rows.c
# W1230: THE profile draft's reader (src/common/omng_draft.c) — the ubus method profile_resolve's argument; `omng profile try`
# reads the same draft
OMCID_PURE_SRC += src/common/omng_draft.c
# TASKS #672 (3) (W970 §1.3): the re-registration's leave of the line is omng_line_leave's (its pure core; the MIPS glue
# omng_line_leave_dev is unused here and dropped by --gc-sections)
OMCID_PURE_SRC += src/common/omng_line.c
# TASKS #622 follow-up (2026-10-17): the End's cramfs version reader (omcid_fwver.c) inflates /etc/sys.cfg with config_onu's
# bounded inflate — ONE copy, linked from where omng / optic / goi_decode already link it
OMCID_PURE_SRC += src/config_onu/co_inflate.c
# W1451 FWC: the OLT image stream's wire format and decoder (src/common/omng_oltimg.c) — ONE copy: omcid reads a sink's report frames
# with it (omcid_swstream.c), `omng olt_image` reads the stream with it
OMCID_PURE_SRC += src/common/omng_oltimg.c
OMCID_PURE_SRC += src/uboot_inspect/ui_hash.c
OMCID_TEST_SRC :=$(sort $(wildcard $(OMCID_DIR)/test/*.c))
# W1441 LP (TASKS #868): the boot's LAN port 0 words (config_onu boot cb_pure.c cb_lanpcs_host) — t_uni_boot_lane proves omcid's
# CFG_SET equals the record they leave; the test programs only, never the daemon's line
OMCID_TEST_SRC += src/config_onu/boot/cb_pure.c

# the libuci / libubus glue (TASKS #375, 2026-10-14; sysglue/omcid_glue.h): ordinary musl C against the target staging
# dir's headers (-isystem: libubox's headers are not -Wshadow / -Wstrict-prototypes clean) and its shared libraries. The
# daemon and the exec-diff build link the REAL glue (dynamic); the static test programs below link null_glue.c (no libubus.a
# exists in staging_dir — API_TRANSPORT_MEASUREMENT.md). TARGET_STAGING = the target staging dir: in the OpenWrt package
# build STAGING_DIR IS it; standalone, the toolchain's sibling target-mips_24kc_musl (STAGING_DIR = staging_dir/ there, and
# a git worktree's TOP has no openwrt-build/: TOOLCHAIN is what the caller passes). Recipes refuse an empty one.
OMCID_GLUE_DIR  := $(OMCID_DIR)/sysglue
OMCID_GLUE_SRC  := $(OMCID_GLUE_DIR)/uci_glue.c $(OMCID_GLUE_DIR)/ubus_glue.c
OMCID_GLUE_NULL := $(OMCID_GLUE_DIR)/null_glue.c
TARGET_STAGING  ?= $(firstword $(patsubst %/usr/include/libubus.h,%,$(wildcard $(STAGING_DIR)/usr/include/libubus.h \
                     $(abspath $(TOOLCHAIN)/../target-mips_24kc_musl)/usr/include/libubus.h \
                     $(STAGING_DIR)/target-mips_24kc_musl/usr/include/libubus.h)))
OMCID_GLUE_CHK  = @test -n "$(TARGET_STAGING)" || { echo "omcid: no target staging dir with usr/include/libubus.h (STAGING_DIR=$(STAGING_DIR) TOOLCHAIN=$(TOOLCHAIN)): set TARGET_STAGING" >&2; exit 2; }
OMCID_GLUE_FL   := -isystem $(TARGET_STAGING)/usr/include
OMCID_GLUE_LIBS := -L$(TARGET_STAGING)/usr/lib -Wl,-rpath-link,$(TARGET_STAGING)/usr/lib -luci -lubus -lubox -ldl
# a dynamic program: LDSTATIC without -static (-static-libgcc keeps the 64-bit division helpers in the binary: no
# libgcc_s.so.1 of ours, the libraries NEED their own)
LDDYN           := $(filter-out -static,$(LDSTATIC))

# the daemon (run as itself by crash_inproc.py, and by the exec-diff / api_xdiff harnesses as their instrumented twin xdiff.mk).
# W1438 (TASKS #856): ONE OBJECT PER SOURCE, then a link. The plain objects ($(BM)/omcidobj/) are what the instrumented twin
# links (xdiff.mk) and what the daemon links under LTO=0 (a mutation harness's copy: a mutant of one source rebuilds one object
# and links — mutate_hook.py, pf_mutate.py, fallback_mutants.py; until W1438 the daemon was ONE command over every source, ~24
# CPU-s per mutant); the daemon itself, a release program, links the LTO objects ($(BL)/omcidobj/: the same compile + LTO_FL)
# with LTO (the top Makefile's switch). An object is named by its source's path (sysglue/, pol/, src/common/ … keep apart);
# its dependency file is the compiler's (tools/depcc.sh). OMCID_SRC is the link's order (the one command's until W1438).
OMCID_SRC   := $(OMCID_MAIN_SRC) $(OMCID_SYS_SRC) $(OMCID_PURE_SRC) $(OMCID_GLUE_SRC)
OMCID_OBJS  := $(patsubst %.c,$(BM)/omcidobj/%.o,$(OMCID_SRC))
OMCID_CC     = $(CC) $(STATICFL) $(2) $(OMCID_INC) $(OMCID_GLUE_FL) -c $(1) -o $@
$(BM)/omcidobj/%.o: %.c
	$(OMCID_GLUE_CHK)
	@mkdir -p $(dir $@)
	$(call OMCID_CC,$<)
$(BL)/omcidobj/%.o: %.c
	$(OMCID_GLUE_CHK)
	@mkdir -p $(dir $@)
	$(call OMCID_CC,$<,$(LTO_FL))
$(BM)/omcid: $(patsubst $(BM)/%,$(REL)/%,$(OMCID_OBJS)) $(REL)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(LDDYN) $(LTO_LD) -o $@ $(patsubst $(BM)/%,$(REL)/%,$(OMCID_OBJS)) $(REL)/libng.a $(OMCID_GLUE_LIBS)

# the loader + NEEDED closure for qemu runs of the dynamic daemon (lib/ and usr/lib/ of a sysroot; tools/omcid_runtime.py)
$(BM)/omcid.sysroot/.stamp: $(BM)/omcid tools/omcid_runtime.py
	python3 tools/omcid_runtime.py --elf $(BM)/omcid --toolchain $(TOOLCHAIN) --staging $(TARGET_STAGING) \
	        --out $(BM)/omcid.sysroot
	touch $@

$(BM)/omcid.stripped: $(BM)/omcid
	$(STRIP) -o $@ $<

# the unit test (MIPS, under qemu) — PURE tier only, no device I/O, no daemon main; every test/*.c (omcid_test.c holds
# main + the shared helpers, each test/omcid_test_<group>.c registers its tests with OMCID_UTEST)
$(BM)/omcid_test: $(OMCID_TEST_SRC) $(OMCID_PURE_SRC) $(BM)/libng.a
	$(CC) $(STATICFL) $(OMCID_TEST_INC) $(LDSTATIC) -o $@ $(OMCID_TEST_SRC) $(OMCID_PURE_SRC) $(BM)/libng.a

# the unit test (host, ASan/UBSan) — PURE tier + the lib/ PURE sources compiled for the host
$(BH)/omcid_test: $(OMCID_TEST_SRC) $(OMCID_PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(OMCID_TEST_INC) -o $@ $(OMCID_TEST_SRC) $(OMCID_PURE_SRC) $(PURE_SRC)

# W1189 (the library, format 4 since W1334 §5.5): the unit tests load THE library the package installs — build/personas.json (`make library`,
# src/presets/tool.mk: the source of src/presets — models, devices, engines, labels — compiled by lib_dist.py, no provenance text) and the templates of src/presets/persona/ — before any test
# (test/omcid_test.c: omcid_test_lib_file / omcid_test_lib_tmpl; OMCID_TEST_LIBRARY and OMCID_TEST_TEMPLATES name others). Whoever
# needs a test program gets the library made first — and whoever needs the instrumented daemon (tools/omcid_exec_diff/xdiff.mk:
# the exec-diff and corpus harnesses install build/personas.json into their box, and refuse a tree without it)
$(BH)/omcid_test $(BM)/omcid_test $(BM)/omcid_xdiff: | $(B)/personas.json
# (W1334 part M20: the not-whole test library — src/presets/tool.mk — read by omcid_test_request.c, compiled with the tests)
$(BH)/omcid_test $(BM)/omcid_test: | $(B)/lib_not_whole/personas.json
# (W1334 part M28: the OMCC-mask test library — src/presets/tool.mk — read by omcid_test_equip.c, compiled with the tests)
$(BH)/omcid_test $(BM)/omcid_test: | $(B)/lib_omcc/personas.json

TOOL_BINS  += $(BM)/omcid $(BM)/omcid_test $(BH)/omcid_test
TOOL_TESTS += test-omcid test-omcid-fixes test-omcid-mutants

# ---- TASKS #619: omcid configures itself from UCI and builds its MIB in code (omcid_config.c + the transform stage of
# omcid_mibfile.c). `make test-mib_build_equiv` (src/omcid/mibequiv/mib_build_equiv.py) proves the MIB the same as the r653
# init script's (src/omcid/mibequiv/omcid.sh.r653, run under qemu in vendor_init_equiv.py's box) for every case of
# port_scoping/scripts/mib_slot_check.py and every omcid.sh case of vendor_init_equiv.py, with its mutants. It needs the main
# checkout's staging rootfs (VIE_ROOTFS) and the openwrt tree's templates (VIE_TREE) — found through git's common dir from a
# worktree. Not in TOOL_TESTS (it needs the build tree; gating it is the orchestrator's call). Run it under host_guard.sh.
OMCID_MBE_DIR := $(OMCID_DIR)/mibequiv
# (TASKS #632 N2.7: + the engine's detectors' pure machine, for the document's detect; TASKS #672: the recipe triggers' went)
OMCID_MBE_TRIG := $(OMCID_DET_SRC)
$(BH)/omcid_mibdump: $(OMCID_MBE_DIR)/mibdump.c $(OMCID_PURE_SRC) $(OMCID_MBE_TRIG) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(OMCID_INC) -Wl,--wrap=mib_me_create_ex -o $@ $< $(OMCID_PURE_SRC) $(OMCID_MBE_TRIG) $(PURE_SRC)
TOOL_BINS  += $(BH)/omcid_mibdump
# the status documents /var/run/omci-ng/omcid.json, persona.json and owner.json (STATUS_SCHEMA.md §24, §24.1, §24.3; W1408,
# W1419) of a fixture start
# (mibequiv/docfix: VEIP prx126,
# identity, env + uci IOP masks; canaries planted in the credentials: the configured LOID pair IN CLEAR in its `secret` field
# identity.presented.logical — D38, W815 — and nowhere else; the serial / PLOAM password nowhere) for common/tool.mk's test-status-json
.PHONY: test-omcid-json
test-status-json: test-omcid-json
TOOL_TESTS += test-omcid-json
test-omcid-json: status-json-stamp $(BH)/omcid_mibdump | $(SCRATCH)
	d=$(abspath $(SCRATCH))/omcid_json.$$$$; rm -rf "$${d:?}"; mkdir -p "$$d" $(STATUS_JSON_DIR)/omcid $(STATUS_JSON_DIR)/persona \
	        $(STATUS_JSON_DIR)/owner && \
	cp -a $(OMCID_MBE_DIR)/docfix/. "$$d/" && ln -s $(abspath $(OMCID_DIR)/test/fixtures/mibs) "$$d/etc/mibs" && \
	$(BH)/omcid_mibdump --root "$$d" --doc $(STATUS_JSON_DIR)/omcid/omcid.json \
	        --persona $(STATUS_JSON_DIR)/persona/persona.json --owner $(STATUS_JSON_DIR)/owner/owner.json > "$$d/dump.txt" && \
	cp $(OMCID_MBE_DIR)/docfix.canaries $(STATUS_JSON_DIR)/omcid/omcid.canaries && \
	cp $(OMCID_MBE_DIR)/docfix.canaries $(STATUS_JSON_DIR)/persona/persona.canaries && \
	cp $(OMCID_MBE_DIR)/docfix.canaries $(STATUS_JSON_DIR)/owner/owner.canaries && \
	python3 src/common/status_check.py --tool owner --canaries-file $(STATUS_JSON_DIR)/owner/owner.canaries \
	        $(STATUS_JSON_DIR)/owner/owner.json && \
	python3 src/common/status_check.py --tool omcid --canaries-file $(STATUS_JSON_DIR)/omcid/omcid.canaries \
	        $(STATUS_JSON_DIR)/omcid/omcid.json && \
	python3 src/common/status_check.py --tool persona --canaries-file $(STATUS_JSON_DIR)/persona/persona.canaries \
	        $(STATUS_JSON_DIR)/persona/persona.json; rc=$$?; \
	for h in 43414e4152594c4f4944363139 43414e4152594c5057443631; do grep -q "\"$$h" $(STATUS_JSON_DIR)/omcid/omcid.json || \
	        { echo "test-omcid-json: D38: the configured LOID pair is not in clear in omcid.json (identity.presented.logical)"; rc=1; }; \
	done; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
.PHONY: test-mib_build_equiv
MBE_ONLY ?=
test-mib_build_equiv: $(BH)/omcid_mibdump | $(SCRATCH)
	d=$(abspath $(SCRATCH))/mib_build_equiv.$$$$; python3 $(OMCID_MBE_DIR)/mib_build_equiv.py \
	        --dump $(abspath $(BH)/omcid_mibdump) --work $$d $(if $(MBE_ONLY),--only $(MBE_ONLY),--mutants) \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(OMCID_INC)" --pure "$(OMCID_PURE_SRC) $(OMCID_MBE_TRIG) $(PURE_SRC)"; rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# W1400: the control that omcid_mibdump builds a MODEL's MIB (the persona library loaded, the running profile set, the
# "persona:<name>" text read — as the daemon's start): every model with a text by name, distinct from each other and from the
# module's MIB, its pinned OEM-only instance present; the same roots without the library must fail (mibdump_persona.py)
.PHONY: test-mibdump-persona
TOOL_TESTS += test-mibdump-persona
test-mibdump-persona: $(BH)/omcid_mibdump $(B)/personas.json
	python3 $(OMCID_MBE_DIR)/mibdump_persona.py --dump $(abspath $(BH)/omcid_mibdump) --library $(abspath $(B)/personas.json)
# W1334 §5.8 part M2: THE MIB OF A MODEL WITH ROWS — omcid_mibdump on the synthetic library (src/presets/test/compiled) against what
# the rows say, derived from its SOURCE (src/presets/test/lib_rows) and the rules of W1334 §5.3, never from the code under test
# (mibdump_rows.py; --selftest first: its reading of a class in its ids alone on planted documents, and that reading's mutant)
.PHONY: test-mibdump-rows
TOOL_TESTS += test-mibdump-rows
test-mibdump-rows: $(BH)/omcid_mibdump
	python3 $(OMCID_MBE_DIR)/mibdump_rows.py --selftest
	python3 $(OMCID_MBE_DIR)/mibdump_rows.py --dump $(abspath $(BH)/omcid_mibdump)

# ---- TASKS #621 (DESIGN_NATIVE_CONFIG §5 Step 3): ONE identity mechanism. `make test-ident-matrix` builds omcid_identdump
# (src/omcid/identequiv/identdump.c: omcid's start + the answer-rule bank, the Get / MIB-upload answers as the OLT gets them)
# from r657's tree (IDENT_BASE_REV, a `git archive` of omci-utils-ng — the identity from config_onu's EEPROM write, omcid.sh 7b
# and the shipped identity rules) and from this one (the identity from UCI, no identity rule), and compares the wire of every
# identity configuration x template x OMCC x A2 x boot / reload (+ restart: omcid started on a LOID pair no config_onu run wrote,
# W1165) — the LOID pair on each side's own config_onu + sfp_i2c chain
# (D37, W804: the pair configured beside a PLOAM password EXPECTED, equal to r657 with the pair in the env), and the uci-defaults
# migration's mappings (mig_*: r657 with the omci_rules switch vs ours with the options it leaves) (ident_matrix.py; a control
# first). Host only, no qemu. Not in TOOL_TESTS (it needs git and the r657 commit): test-ident-matrix is ORPHAN_BEHAVIOUR_TESTS,
# test-ident-matrix-mutants (the matrix, then each MUTANT must make a run FAIL; ~10-15 min) ORPHAN_MUTANT_TESTS — W1165, TASKS
# #747: until then the mutants ran by hand only (`IDENT_MUT=1`, kept as the same run) and five rotted unseen.
IDENT_BASE_REV ?= 74bffd32
IDENT_MUT ?=
define ident_matrix_run
	d=$(abspath $(SCRATCH))/ident_matrix.$$$$; mkdir -p "$$d/base" && \
	git -C $(TOP) archive $(IDENT_BASE_REV) omci-utils-ng | tar -x -C "$$d/base" && \
	python3 $(OMCID_DIR)/identequiv/ident_matrix.py --base "$$d/base/omci-utils-ng" --work "$$d/work" \
	        $(1); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
endef
.PHONY: test-ident-matrix test-ident-matrix-mutants
test-ident-matrix: | $(SCRATCH)
	$(call ident_matrix_run,$(if $(IDENT_MUT),--mutants))
test-ident-matrix-mutants: | $(SCRATCH)
	$(call ident_matrix_run,--mutants)

.PHONY: test-omcid test-omcid-fixes test-omcid-mutants
# (TASKS #636 / W832: + tools/mem_budget_check.py — src/common/omng_mem.h's memory floor / step / back and omng_yield.h's door ==
# pon_watch.c's copies, W857; PON_WATCH_SRC=<pon_watch.c> names the logger's source — an inner worktree's — instead of the one in
# the checkout that holds openwrt-build/)
PON_WATCH_SRC ?=
test-omcid: $(BH)/omcid_test $(BM)/omcid_test
	$(BH)/omcid_test
	ulimit -c 0; $(QEMU) $(BM)/omcid_test   # (W1310 M3: qemu-user writes a guest's core into the working directory — the tree)
	python3 tools/omcid_fix_ledger.py
	python3 tools/attr_shown_lint.py --selftest > /dev/null || python3 tools/attr_shown_lint.py --selftest   # W1342 (TASKS #782)
	python3 tools/attr_shown_lint.py
	python3 tools/present_ptr_check.py --selftest > /dev/null || python3 tools/present_ptr_check.py --selftest   # W1440 S4b
	python3 tools/present_ptr_check.py
	python3 tools/mem_budget_check.py $(if $(PON_WATCH_SRC),--pon-watch $(PON_WATCH_SRC)) --selftest > /dev/null || \
	        python3 tools/mem_budget_check.py $(if $(PON_WATCH_SRC),--pon-watch $(PON_WATCH_SRC)) --selftest
	python3 tools/mem_budget_check.py $(if $(PON_WATCH_SRC),--pon-watch $(PON_WATCH_SRC))
	python3 $(OMCID_DIR)/gen_cli_text.py --check \
	        $(if $(wildcard $(STOCK2_ROOT)/opt/lantiq/bin/omcid),--binary $(STOCK2_ROOT)/opt/lantiq/bin/omcid)
	python3 $(OMCID_DIR)/test/cli_xdiff.py --selftest
	python3 $(OMCID_DIR)/gen_selfdesc.py --check --skip-missing
	python3 $(OMCID_DIR)/gen_validate.py --check --skip-missing
	python3 $(OMCID_DIR)/gen_model.py --check

# W850 (OMCID-FIX(swdl stream version)): the stashed OLT pushes and vendor images ($(BIG)/firmware_stash, gitignored) through a whole
# ME 7 download + End + Activate + a power cycle, as themselves and as an unknown format, with the capture admitted / refused at
# the Start / dropped mid-way (test/omcid_test_swdl.c t_swdl_real): the OLT's answers and ME 7's values must not depend on the
# memory rule; `=VERSION` = the version ME 7 must then report, `=none` = no version (stock2's refusal). A missing image is BROKEN
# PROBE (rc 2), never a pass; the table is in $(SCRATCH)/swdl_real.log.
SWDL_STASH := $(BIG)/firmware_stash
SWDL_REAL_IMAGES := \
	realtek/cig_nokia_sfu_rtl9601/3FE49717AOCK38_olt_push_COMPLETE_our_capture_2026-10-21.bin=3FE49717AOCK38 \
	realtek/cig_nokia_sfu_rtl9601/3FE49717AOCK38_olt_push_PARTIAL.cramfs=3FE49717AOCK38 \
	falcon/community_rightcomcn_new_busybox/huawei-ma5671a_new_busybox-squashfs-rel250925.image \
	falcon/huawei_ma5671a_official/ma5671a-root-mtd5.img \
	falcon/ziza_op151s/3FE45464AOCK21.upf=3FE45464AOCK21 \
	zte/f601/F601_V6.0.10P1T12_UPGRADE_BOOTLDR.bin=V6.0.10P1T12
TOOL_TESTS += test-omcid-swdl-real
.PHONY: test-omcid-swdl-real
test-omcid-swdl-real: $(BH)/omcid_test | $(SCRATCH)
	@l=; for e in $(SWDL_REAL_IMAGES); do f="$(SWDL_STASH)/$${e%%=*}"; \
	  [ -f "$$f" ] || { echo "BROKEN PROBE: $$f missing (test-omcid-swdl-real needs the firmware stash)"; exit 2; }; \
	  l="$$l$${l:+:}$(SWDL_STASH)/$$e"; done; \
	OMCID_SWDL_BIG=1 OMCID_SWDL_IMAGES="$$l" $(BH)/omcid_test > $(SCRATCH)/swdl_real.log 2>&1; rc=$$?; \
	grep -E '^(swdl real|swdl fwb big|FAIL)' $(SCRATCH)/swdl_real.log; tail -n 1 $(SCRATCH)/swdl_real.log; \
	n=$$(grep -c '^swdl real | .* | admitted |' $(SCRATCH)/swdl_real.log); \
	[ "$$n" -eq 12 ] || { echo "BROKEN PROBE: $$n admitted pushes in the table, want 12 (6 images x 2 variants)"; exit 2; }; \
	exit $$rc

# W868 (sudo's CIG / Nokia-family OLT, 2026-10-22): the activate LOOP on the recorded sessions — the scrubbed B and C traces
# (port_scoping/tester_logs/2026-10-22_sudo_cig/, tracked; no identity value in them). test/omcid_test_swdl.c t_swdl_loop_recorded
# reads every ME 7 read the OLT made and what it did next (the OLT's rule, from the recording), checks the harness starts where the
# recording did, then plays as many OLT generations through OUR ME 7 + re-registration: the recording activated after every
# upload; ours must activate ONCE. A missing trace or a table without both rows is BROKEN PROBE (rc 2), never a pass.
SWDL_LOOP_DIR := $(TOP)/port_scoping/tester_logs/2026-10-22_sudo_cig
SWDL_LOOP_TRACES := $(SWDL_LOOP_DIR)/B_run-omci_trace.scrubbed.txt $(SWDL_LOOP_DIR)/C_run-omci_trace.scrubbed.txt
TOOL_TESTS += test-omcid-swdl-loop
.PHONY: test-omcid-swdl-loop
test-omcid-swdl-loop: $(BH)/omcid_test | $(SCRATCH)
	@l=; for f in $(SWDL_LOOP_TRACES); do \
	  [ -f "$$f" ] || { echo "BROKEN PROBE: $$f missing (test-omcid-swdl-loop reads sudo's recorded sessions)"; exit 2; }; \
	  l="$$l$${l:+:}$$f"; done; \
	OMCID_SWDL_LOOP_RECORDINGS="$$l" $(BH)/omcid_test > $(SCRATCH)/swdl_loop.$$$$.log 2>&1; rc=$$?; \
	grep -E '^(swdl loop recorded|FAIL)' $(SCRATCH)/swdl_loop.$$$$.log; tail -n 1 $(SCRATCH)/swdl_loop.$$$$.log; \
	n=$$(grep -c '^swdl loop recorded | [A-Z]_run-omci_trace' $(SCRATCH)/swdl_loop.$$$$.log); rm -f $(SCRATCH)/swdl_loop.$$$$.log; \
	[ "$$n" -eq 2 ] || { echo "BROKEN PROBE: $$n recorded sessions played, want 2 (B and C)"; exit 2; }; \
	exit $$rc

# W871 (TASKS #648 (2)): the ME 309 DACL rows of sudo's recorded session — the scrubbed B trace (446 rows; the unit's 64-node pool
# refused 382 with 3). test/omcid_test_mcast.c t_mc_309_recorded pairs every attribute-7 Set with its recorded answer, checks the
# recording's refusals are exactly the keys past the 64th, then plays the rows through OUR ME 309: every row accepted and read back.
# A missing trace or a table without its row is BROKEN PROBE (rc 2), never a pass. (Row 65 and the memory floor without a
# recording: t_mc_309_rows in every test-omcid run.)
MOP_ROWS_TRACES := $(SWDL_LOOP_DIR)/B_run-omci_trace.scrubbed.txt
TOOL_TESTS += test-omcid-mop-rows
.PHONY: test-omcid-mop-rows
test-omcid-mop-rows: $(BH)/omcid_test | $(SCRATCH)
	@l=; for f in $(MOP_ROWS_TRACES); do \
	  [ -f "$$f" ] || { echo "BROKEN PROBE: $$f missing (test-omcid-mop-rows reads sudo's recorded session)"; exit 2; }; \
	  l="$$l$${l:+:}$$f"; done; \
	OMCID_MOP_RECORDINGS="$$l" $(BH)/omcid_test > $(SCRATCH)/mop_rows.$$$$.log 2>&1; rc=$$?; \
	grep -E '^(309 recorded|FAIL)' $(SCRATCH)/mop_rows.$$$$.log; tail -n 1 $(SCRATCH)/mop_rows.$$$$.log; \
	n=$$(grep -c '^309 recorded | [A-Z]_run-omci_trace' $(SCRATCH)/mop_rows.$$$$.log); rm -f $(SCRATCH)/mop_rows.$$$$.log; \
	[ "$$n" -eq 1 ] || { echo "BROKEN PROBE: $$n recorded sessions played, want 1 (B)"; exit 2; }; \
	exit $$rc

# W936 (TASKS #664): sudo's OLT (ALCL) reads ONU3-G (ME 441) attribute 2 after every software-image read; the operator's own ONT
# (CIG's 3FE49717AOCK38) refuses it — result 4, mask 0, every content byte 0 (MecMgr's receive path, W936 §2). test/omcid_test_onu3g.c
# t_onu3g_recorded plays every Get of class 441 of his 53.6-h session (the scrubbed C trace, tracked) through OUR msg_handle: the
# recording's answers must be 4 + mask 0 and ours the OEM frame byte for byte (t_persona_onu3g_oem runs one in every test-omcid). A missing
# trace or a table without its row is BROKEN PROBE (rc 2), never a pass.
ONU3G_TRACES := $(TOP)/port_scoping/tester_logs/2026-10-26_r660_sudo_c/run-omci_trace.scrubbed.txt
TOOL_TESTS += test-omcid-onu3g
.PHONY: test-omcid-onu3g
test-omcid-onu3g: $(BH)/omcid_test | $(SCRATCH)
	@l=; for f in $(ONU3G_TRACES); do \
	  [ -f "$$f" ] || { echo "BROKEN PROBE: $$f missing (test-omcid-onu3g reads sudo's recorded session)"; exit 2; }; \
	  l="$$l$${l:+:}$$f"; done; \
	OMCID_ONU3G_RECORDINGS="$$l" $(BH)/omcid_test > $(SCRATCH)/onu3g.$$$$.log 2>&1; rc=$$?; \
	grep -E '^(onu3g recorded|FAIL)' $(SCRATCH)/onu3g.$$$$.log; tail -n 1 $(SCRATCH)/onu3g.$$$$.log; \
	n=$$(grep -c '^onu3g recorded | run-omci_trace' $(SCRATCH)/onu3g.$$$$.log); rm -f $(SCRATCH)/onu3g.$$$$.log; \
	[ "$$n" -eq 1 ] || { echo "BROKEN PROBE: $$n recorded sessions played, want 1 (sudo's C)"; exit 2; }; \
	exit $$rc

# TASKS #666 (W945 Q1, OMCID-FIX(omcc 80 and 81)): every OMCC version something offers the user — the `omcc` values the
# persona library presents (build/personas.json: a device's, a stack's) and THE option registry's (W1029: `config_onu keys` column 7, the predicate co_omcc_known enumerated — the assistant's
# validator since W1026 and LuCI's since W1025) — plus the 18 omcid knows, x every shipped MIB template (gpon-stack-config's
# etc/mibs, in the checkout that holds openwrt-build/): the MIB builds and ONU2-G attribute 2 answers the configured version
# (test/omcid_test_mib.c t_fw_omcc_80; test/omcc_values.py collects the values, and fails rc 1 when the registry's words or
# LuCI's refusal text name another set than the predicate). A missing directory / file, fewer than 30 templates or no table
# line is BROKEN PROBE (rc 2), never a pass. The same run checks TASKS #690 (W1284, test/omcid_test_mib.c t_tod_template): every
# shipped template's MIB build hands FIO_GPE_TOD_SYNC_SET the zero time (stock2's OLT-G token 0x0000… reached the driver as text).
OMCC_MIBS_DIR ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/mibs
OMCC_LUCI_JS  ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/htdocs/luci-static/resources/tools/gpon.js
TOOL_TESTS += test-omcid-omcc
.PHONY: test-omcid-omcc
test-omcid-omcc: $(BH)/omcid_test $(BM)/config_onu $(B)/personas.json | $(SCRATCH)
	@[ -d "$(OMCC_MIBS_DIR)" ] || { echo "BROKEN PROBE: $(OMCC_MIBS_DIR) missing (test-omcid-omcc reads the shipped templates)"; exit 2; }; \
	t=$$(ls $(OMCC_MIBS_DIR)/*.ini | tr '\n' ':'); n=$$(ls $(OMCC_MIBS_DIR)/*.ini | wc -l); \
	[ "$$n" -ge 30 ] || { echo "BROKEN PROBE: $$n templates in $(OMCC_MIBS_DIR), want >= 30"; exit 2; }; \
	k=$(SCRATCH)/omcc_keys.$$$$; $(QEMU) -cpu 34Kf $(BM)/config_onu keys > $$k || { rm -f $$k; echo "BROKEN PROBE: config_onu keys failed"; exit 2; }; \
	v=$$(python3 $(OMCID_DIR)/test/omcc_values.py --library $(B)/personas.json --keys $$k --luci $(OMCC_LUCI_JS)); r=$$?; \
	rm -f $$k; [ "$$r" -eq 0 ] || exit $$r; echo "test-omcid-omcc: $$n templates; offered versions $$v"; \
	OMCID_OMCC_TEMPLATES="$$t" OMCID_OMCC_VALUES="$$v" $(BH)/omcid_test > $(SCRATCH)/omcc.$$$$.log 2>&1; rc=$$?; \
	grep -E '^(  omcc 80 and 81|omcc 80 and 81|  tod: |tod: |FAIL)' $(SCRATCH)/omcc.$$$$.log | head -40; tail -n 1 $(SCRATCH)/omcc.$$$$.log; \
	l=$$(grep -c "^omcc 80 and 81: $$n template(s) (" $(SCRATCH)/omcc.$$$$.log); \
	d=$$(grep -c "^tod: $$n template(s) (" $(SCRATCH)/omcc.$$$$.log); rm -f $(SCRATCH)/omcc.$$$$.log; \
	[ "$$l" -eq 1 ] || { echo "BROKEN PROBE: the table line for $$n templates is missing"; exit 2; }; \
	[ "$$d" -eq 1 ] || { echo "BROKEN PROBE: the time-of-day table line for $$n templates is missing"; exit 2; }; \
	exit $$rc

# TASKS #666 (W945 Q2, OMCID-FIX(mib build fallback)): a MIB that cannot be built from the configuration never costs the
# module its host link — on the REAL (instrumented) daemon: tools/omcid_exec_diff/omcid_exec_diff.py --fallback (the hand feed,
# data_1g_8q.ini; a template whose ONU-G line is refused, at the start and at a reload — the checks are the harness docstring's
# THE MIB BUILD FALLBACK) and its mutants (tools/omcid_exec_diff/fallback_mutants.py: each property of omcid_main.c's fallback
# removed in a copy of the tree must fail its named check; the configuration / document / MIB halves are omcid_test's
# t_cfg_fallback / t_fallback_rebuild and cli_mutants.py's). qemu + the image box: run inside port_scoping/scripts/host_guard.sh.
TOOL_TESTS += test-omcid-fallback
.PHONY: test-omcid-fallback test-omcid-fallback-mutants
# W1303: these harnesses install build/personas.json + build/oem_tables/ into their box — the library is built BEFORE they run,
# never rebuilt under them (suite_stamp refused four rows whose tables `make library` rewrote mid-run, r683)
test-omcid-fallback: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_fallback -- python3 tools/omcid_exec_diff/omcid_exec_diff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --hand --mib data_1g_8q.ini --ours $(abspath $(BM)/omcid_xdiff) --fallback \
	        --work $(abspath $(SCRATCH))/omcid_fallback
test-omcid-fallback-mutants: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_fallback_mut -- python3 tools/omcid_exec_diff/fallback_mutants.py \
	        --top $(abspath .) --work $(abspath $(SCRATCH))/omcid_fallback_mut --stock2 $(STOCK2_ROOT) \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR)"

# W1011: gpon.onu.omci_record is OBEYED by the REAL (instrumented) daemon — read at the start and at every reload (omcid_main.c
# record_apply): tools/omcid_exec_diff/omcid_exec_diff.py --record-setting (the hand feed; off from the start records nothing, a
# reload that switches it off stops the recording — the harness docstring's THE RECORDING SETTING) and its mutants
# (fallback_mutants.py --set record: each read removed or bent in a copy of the tree must fail its named check). Until W975 the
# policy stage's test (test-omcid-hook-equiv) was the only one that saw the option. qemu + the image box: host_guard.sh.
TOOL_TESTS += test-omcid-record
.PHONY: test-omcid-record test-omcid-record-mutants
test-omcid-record: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_record -- python3 tools/omcid_exec_diff/omcid_exec_diff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --hand --mib data_1g_8q.ini --ours $(abspath $(BM)/omcid_xdiff) --record-setting \
	        --work $(abspath $(SCRATCH))/omcid_record
test-omcid-record-mutants: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_record_mut -- python3 tools/omcid_exec_diff/fallback_mutants.py --set record \
	        --top $(abspath .) --work $(abspath $(SCRATCH))/omcid_record_mut --stock2 $(STOCK2_ROOT) \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR)"

# OMCID-FIX(log target fallback): omcid's service never depends on its log target — the REAL (instrumented) daemon with an
# unopenable -l target (gpon.onu.omci_log_to_console 1, the box's dev/console a directory) at the start and at a reload runs on,
# writes the default file and says so once; a later reload onto an openable target switches to it (omcid_main.c
# log_target_open): tools/omcid_exec_diff/omcid_exec_diff.py --log-target (the harness docstring's THE LOG TARGET) and its
# mutants (fallback_mutants.py --set logtarget: stock2's exit restored, the reload's old handling, no default, no line, the
# file re-opened, the document naming the requested target). qemu + the image box: host_guard.sh.
TOOL_TESTS += test-omcid-logtarget
.PHONY: test-omcid-logtarget test-omcid-logtarget-mutants
test-omcid-logtarget: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_logtarget -- python3 tools/omcid_exec_diff/omcid_exec_diff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --hand --mib data_1g_8q.ini --ours $(abspath $(BM)/omcid_xdiff) --log-target \
	        --work $(abspath $(SCRATCH))/omcid_logtarget
test-omcid-logtarget-mutants: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_logtarget_mut -- python3 tools/omcid_exec_diff/fallback_mutants.py --set logtarget \
	        --top $(abspath .) --work $(abspath $(SCRATCH))/omcid_logtarget_mut --stock2 $(STOCK2_ROOT) \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR)"

# TASKS #732 (W1147): OUR omcid reads its U-Boot variables from ONE env open (one lock acquisition) per phase — the start, a
# reload's plan, a re-registration's build (omcid_main.c env_phase_begin): tools/omcid_exec_diff/omcid_exec_diff.py --env-opens
# on the config-change step (the hand feed; qemu's strace counts the lock file's opens — the harness docstring's THE ENV OPENS)
# and its mutants (fallback_mutants.py --set envopen: each phase removed in a copy of the tree must fail its count). Until W1147
# every variable opened the env (10 opens at the hand start). The lock wait's notice: test-common-envlock. qemu: host_guard.sh.
TOOL_TESTS += test-omcid-envopen
.PHONY: test-omcid-envopen test-omcid-envopen-mutants
test-omcid-envopen: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_envopen -- python3 tools/omcid_exec_diff/omcid_exec_diff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --hand --mib data_1g_8q.ini --ours $(abspath $(BM)/omcid_xdiff) \
	        --reload gpon.onu.omcc_version=162 --reload-only --env-opens --work $(abspath $(SCRATCH))/omcid_envopen
test-omcid-envopen-mutants: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_envopen_mut -- python3 tools/omcid_exec_diff/fallback_mutants.py --set envopen \
	        --top $(abspath .) --work $(abspath $(SCRATCH))/omcid_envopen_mut --stock2 $(STOCK2_ROOT) \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR)"

# W986: ME 135 (IP host PM) on the REAL (instrumented) daemon vs stock2's: tools/omcid_exec_diff/hand_iphost_pm.txt (Create, Get
# current data, Get, Delete) with the harness's /proc/net/snmp + /proc/net/netstat fixtures. Every reply equal to stock2's but the
# creation interval's (ledgered: OMCID-FIX(pm baseline at create)). Until W986 the daemon wired no counter source and answered
# every read 9 (attribute failed): a build without omcid_main.c's omcid_pm_set_iphost_source fails "every reply agrees" on 4 of
# 7 frames (measured, W986). The parser's own cases: omcid_test t_pm_iphost_proc. qemu + the image box: host_guard.sh.
TOOL_TESTS += test-omcid-iphost
.PHONY: test-omcid-iphost
test-omcid-iphost: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_iphost -- python3 tools/omcid_exec_diff/omcid_exec_diff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --hand-file tools/omcid_exec_diff/hand_iphost_pm.txt \
	        --ours $(abspath $(BM)/omcid_xdiff) --work $(abspath $(SCRATCH))/omcid_iphost

# OMCID-FIX(host mac follows the netdev) (N5) on the REAL (instrumented) daemon: src/omcid/test/iphost_follow_xdiff.py runs OUR
# omcid in cli_xdiff's chroot on script_iphost_follow.txt — the OLT's ME 45 + ME 47 TP 4 (rmr), `ip link set host address` in the
# daemon's network namespace and netifd's network.interface {ifup, host} event: the filter follows the netdev's MAC at host's
# ifup (ADD new, DELETE old, the moved list re-pointed, one syslog line), not for another interface, not for a MAC the kernel
# refused; a MIB reset deletes the MAC the list holds. --selftest first (its checks on planted records and their mutants).
# The follow's logic and the delete's answers: omcid_test t_iphost_follow / t_mac_filter_delete_reply. qemu: host_guard.sh.
TOOL_TESTS += test-omcid-iphost-follow
.PHONY: test-omcid-iphost-follow
test-omcid-iphost-follow: $(BM)/omcid_xdiff $(B)/personas.json | $(SCRATCH)
	python3 $(OMCID_DIR)/test/iphost_follow_xdiff.py --selftest
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_iphost_follow -- python3 $(OMCID_DIR)/test/iphost_follow_xdiff.py \
	        --stock2 $(STOCK2_ROOT) --cc $(CC) --ours $(abspath $(BM)/omcid_xdiff) --work $(abspath $(SCRATCH))/omcid_iphost_follow

# r684 part IH3: the IP host's requests as the IMAGE's own netifd reads them. src/omcid/test/netifd_box/netifd_box.py —
# --policy: omcid_net_ops.h's option table (every option omcid hands netifd, its type, its protos) against netifd's own policy
# tables in the source of the netifd the image ships + the image's proto scripts; then the box: the image's ubusd + logd +
# netifd (its dhcp.sh, its busybox udhcpc) under qemu in an image box with its own network namespace, and the harness
# (test/netifd_box/harness.c: omcid's builders, omcid_net_cfg.c, + its libubus glue, sysglue/ubus_glue.c) sending ME 134 static,
# ME 134 DHCP with a text ONT identifier, ME 347 static — the address / route / prefix / DNS netifd reports, and the client id on
# udhcpc's command line. -mutants: a string ipaddr, a text client id, no type byte — each built from a copy (NETBOX_SRC) and run
# through the box, each must fail. Needs the build tree (NETBOX_ROOT, its netifd source); qemu: host_guard.sh.
NETBOX_DIR  := $(OMCID_DIR)/test/netifd_box
NETBOX_SRC  ?= $(OMCID_DIR)
NETBOX_BIN  ?= $(BM)/netifd_box_harness
NETBOX_ROOT ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq
$(NETBOX_BIN): $(NETBOX_DIR)/harness.c $(NETBOX_SRC)/omcid_net_cfg.c \
               $(NETBOX_SRC)/sysglue/ubus_glue.c $(BM)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) -I$(NETBOX_SRC) $(OMCID_INC) $(OMCID_GLUE_FL) $(LDDYN) -o $@ $(NETBOX_DIR)/harness.c \
	    $(NETBOX_SRC)/omcid_net_cfg.c $(NETBOX_SRC)/sysglue/ubus_glue.c $(BM)/libng.a $(OMCID_GLUE_LIBS)
TOOL_TESTS += test-omcid-netifd test-omcid-netifd-mutants
.PHONY: test-omcid-netifd test-omcid-netifd-mutants
test-omcid-netifd: $(BM)/netifd_box_harness | $(SCRATCH)
	python3 $(NETBOX_DIR)/netifd_box.py --selftest
	python3 $(NETBOX_DIR)/netifd_box.py --policy --root $(NETBOX_ROOT)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_netifd -- python3 $(NETBOX_DIR)/netifd_box.py --root $(NETBOX_ROOT) \
	        --harness $(abspath $(BM)/netifd_box_harness) --work $(abspath $(SCRATCH))/omcid_netifd
test-omcid-netifd-mutants: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_netifd_mut -- python3 $(NETBOX_DIR)/netifd_box.py --mutants \
	        --root $(NETBOX_ROOT) --work $(abspath $(SCRATCH))/omcid_netifd_mut \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR)"

# TASKS #622: omcid's status document /var/run/omci-ng/olt_requests.json (STATUS_SCHEMA §24) — the host unit test's
# t_swdl_document renders it after a whole download + Activate + Commit + an ME 158 command, with a canary planted in the image
# body, into the status-json fixtures (common/tool.mk's `test-status-json` validates it with every other tool's; the strip
# tests strip it)
.PHONY: test-omcid-status
test-status-json: test-omcid-status
test-omcid-status: status-json-stamp $(BH)/omcid_test
	OMCID_STATUS_JSON=$(STATUS_JSON_DIR) $(BH)/omcid_test > /dev/null
	test -s $(STATUS_JSON_DIR)/olt_requests/olt_requests.json
	test -s $(STATUS_JSON_DIR)/olt_asked/olt_asked.json
	test -s $(STATUS_JSON_DIR)/library/library.json
	test -s $(STATUS_JSON_DIR)/library/library.synthetic.json

# every OMCID-FIX(<name>) site <-> one row of port_scoping/omcid_build/OMCID_FIXES.md (a DEVIATIONS §G row when ours ships);
# the plain check also runs at the end of test-omcid, so a group that adds a marker without a row fails its own test run
test-omcid-fixes:
	python3 tools/omcid_fix_ledger.py --selftest
	python3 tools/omcid_fix_ledger.py

# (in MUTANT_TESTS) the command pipe's and the ubus listener's tests can FAIL: each mutant of test/cli_mutants.py (one needle of
# omcid_cli.c / omcid_ifevent.c / omcid_mib.c replaced) must fail its NAMED checks of the host unit test (the stock2 golden
# replies, the cli: / ubus: / ifevent: checks); a PER-RUN work dir, removed when every mutant was caught. --srcs = the unit
# test's own sources, in its rule's order ($(BH)/omcid_test above: the harness lists no tier of its own). TASKS #834 part BL5:
# the mutants side by side through tools/mutlib.py, the dearest first (the cost file in build/scratch), each run ending at its
# first failing check naming the mutant's group (OMCID_TEST_STOP), a run past its time limit TIMEOUT (a cost file per OMCID_TEST_ONLY:
# the targeted rows below run fewer tests per mutant)
OMCID_WORK ?= $(abspath $(SCRATCH))/omcid_mut
OMCID_MUT_ONLY ?=
# ---- TASKS #687 / #672 (1) (W1064); TASKS #694 / #695 (W1091): THE PERSONAS (src/omcid/omcid_persona.h) — DATA read at run time
#      by ONE loader (src/omcid/omcid_library.h: build/personas.json + src/presets/persona/<template> + the owner's local
#      profiles). test-omcid-persona: THE LOADER is the build's validator — omcid_test loads the built library before any test (a
#      file it refuses fails every target: "library: the shipped persona library loads"); the OEM-answer diff's classifier bites
#      (tools/corpus/oem_answer_diff.py selftest), the firmware-evidence diff's comparison bites (tools/corpus/persona_evidence.py
#      selftest — the run against the git-ignored evidence files is the tool's own, TOOLS row), and omcid_test_persona.c
#      (OMCID_TEST_ONLY=t_persona: the selection, the configuration, the loader / the local profiles / the fence / the cache,
#      the row grammar, the FGW6 MIB, the FGW6's answers to the PTIN OLT and omcid's own with the persona off).
#      test-omcid-persona-mutants: every rule of the mechanism off in turn must fail a "persona" check (cli_mutants.py PE rows).
OMCID_PERSONA_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                          awk '$$1 ~ /^persona_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-persona test-omcid-persona-mutants
.PHONY: test-omcid-persona test-omcid-persona-mutants
test-omcid-persona: $(BH)/omcid_test
	python3 tools/corpus/oem_answer_diff.py selftest
	python3 -I tools/corpus/persona_evidence.py selftest
	OMCID_TEST_ONLY=t_persona $(BH)/omcid_test
test-omcid-persona-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_persona $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_PERSONA_MUTANTS)

# ---- TASKS #689 "Added" (W1066): THE DEFAULT POLICY - every OLT with no persona (src/omcid/omcid_persona.h; omcid_accept.c).
#      test-omcid-accept: omcid_test_accept.c (OMCID_TEST_ONLY=t_accept: an unknown class, a refused Create, an absent instance,
#      a held value, the exceptions, the owner's record) and the persona tests' "persona off" half (the PTIN requests with no
#      persona). test-omcid-accept-mutants: each rule off in turn must fail an "accept" check (cli_mutants.py AC rows).
OMCID_ACCEPT_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                         awk '$$1 ~ /^accept_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-accept test-omcid-accept-mutants
.PHONY: test-omcid-accept test-omcid-accept-mutants
test-omcid-accept: $(BH)/omcid_test
	OMCID_TEST_ONLY=t_accept $(BH)/omcid_test
	OMCID_TEST_ONLY=t_persona_answers $(BH)/omcid_test
test-omcid-accept-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_accept $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_ACCEPT_MUTANTS)

# ---- W1079 (user 2026-11-03, Q1 / Q2 / Q3): WHICH ANSWER RULE an identity gets (omcid_persona.h "TWO KINDS": a device by
#      its identity or by name (gpon.onu.persona) — the strict ma5671a_own only so since TASKS #707 —, the serial maker's stack and its
#      presented OMCC; a typed identity no persona names gets the default policy), the default policy's coherence (a Set answered done reads back) and THE RESOURCE REFUSAL (a write the module
#      drives and cannot fit is refused, recorded in persona.refused[]). test-omcid-mode: omcid_test_mode.c (OMCID_TEST_ONLY=
#      t_mode). test-omcid-mode-mutants: each rule off in turn must fail a "mode" check (cli_mutants.py MD rows).
OMCID_MODE_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                       awk '$$1 ~ /^mode_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-mode test-omcid-mode-mutants
.PHONY: test-omcid-mode test-omcid-mode-mutants
test-omcid-mode: $(BH)/omcid_test
	OMCID_TEST_ONLY=t_mode $(BH)/omcid_test
test-omcid-mode-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_mode $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_MODE_MUTANTS)

# ---- W1344 (W1334 step 4): THE ONE NAMED-MODE MECHANISM (src/omcid/omcid_olt.h) — the kept OLT, the modes it fixes at each MIB
#      build, the change of OLT (one re-registration), this session's OLT-G row read from the MIB, the MIB text's mode sections.
#      test-omcid-olt: omcid_test_olt.c (OMCID_TEST_ONLY=t_olt). test-omcid-olt-mutants: each rule off in turn must fail an
#      "olt mode" check (cli_mutants.py OLT rows)
OMCID_OLT_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                      awk '$$1 ~ /^olt_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-olt test-omcid-olt-mutants
.PHONY: test-omcid-olt test-omcid-olt-mutants
test-omcid-olt: $(BH)/omcid_test
	OMCID_TEST_ONLY=t_olt $(BH)/omcid_test
test-omcid-olt-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_olt $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_OLT_MUTANTS)

# ---- W1334 line C (TASKS #804): THE OLT'S REQUEST READ BY THE MODEL'S CLASS TABLE — an OEM ONT reads a request by ITS class
#      table. C1, the Create's layout: every reader of which attributes a Create's content carries takes the ONE accessor's
#      set_by_create (omcid_me_datapath.c dp_sbc_layout; tools/attr_shown_lint.py P5). test-omcid-request: omcid_test_request.c
#      (OMCID_TEST_ONLY=t_request). test-omcid-request-mutants: each rule off in turn must fail a "request layout" check
#      (cli_mutants.py REQ rows)
OMCID_REQUEST_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                          awk '$$1 ~ /^request_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-request test-omcid-request-mutants
.PHONY: test-omcid-request test-omcid-request-mutants
test-omcid-request: $(BH)/omcid_test
	OMCID_TEST_ONLY=t_request $(BH)/omcid_test
test-omcid-request-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_request $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_REQUEST_MUTANTS)

# ---- W1158 (TASKS #738 / #737 item 3): WHAT THE OLT ASKED (src/omcid/omcid_asked.h) — every OLT request and its answer
#      (carried out · kept · as the operator's device · refused and why), what the OLT did after a refusal, its expectations per
#      class, the bounds; /var/run/omci-ng/olt_asked.json and `ubus call omcid olt_asked`.
#      test-omcid-asked: omcid_test_asked.c (OMCID_TEST_ONLY=t_asked). test-omcid-asked-mutants: each observation / reason / bound
#      off in turn must fail an "asked" check (cli_mutants.py AS rows).
OMCID_ASKED_MUTANTS = $(shell python3 $(OMCID_DIR)/test/cli_mutants.py --list | \
                        awk '$$1 ~ /^asked_/ { printf "%s%s", s, $$1; s = "," }')
TOOL_TESTS += test-omcid-asked test-omcid-asked-mutants
.PHONY: test-omcid-asked test-omcid-asked-mutants
test-omcid-asked: $(BH)/omcid_test
	OMCID_TEST_ONLY=t_asked $(BH)/omcid_test
test-omcid-asked-mutants: $(BH)/omcid_test | $(SCRATCH)
	OMCID_TEST_ONLY=t_asked $(MAKE) --no-print-directory test-omcid-mutants OMCID_MUT_ONLY=$(OMCID_ASKED_MUTANTS)

# (-Isrc/config_onu, W1334 part M28: a mutant of co_pure.c — the OMCC table — is compiled from its copy, whose own header is beside
#  the original only)
test-omcid-mutants: $(BH)/omcid_test | $(SCRATCH)
	d=$(OMCID_WORK).$$$$; python3 $(OMCID_DIR)/test/cli_mutants.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(OMCID_TEST_INC) -Isrc/config_onu" \
	        --srcs "$(OMCID_TEST_SRC) $(OMCID_PURE_SRC) $(PURE_SRC)" --cost-file $(abspath $(SCRATCH))/omcid_mut$(if $(OMCID_TEST_ONLY),.$(OMCID_TEST_ONLY)).cost.json \
	        $(if $(OMCID_MUT_ONLY),--only $(OMCID_MUT_ONLY)); rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# ---- TASKS #608: OUR OMCI hook (src/omcid/hooktest/README.md; omcid's own code since TASKS #632 step 3). Every test links the
#      DAEMON's own objects.
#   make test-omcid-hook          hook_test: omio_init installs; omci_tx / omci_rx_event go through the hook (count, record);
#                                 every other id (the optic FIFO, reads, writes) bypasses it
#   make test-omcid-hook-crash    W756 in-process (crash_inproc.py): a static fake on the hook's crash code (segv/fpe/abrt/
#                                 early/respawn/restart) AND the REAL build/mips/omcid (its handler installed before the options
#                                 are parsed; the start-time line cycle after them — a crash's respawn or, TASKS #620, any start
#                                 after an omcid ran in this boot — and the marker consumed there)
#   (test-omcid-hook-equiv and test-omcid-pol-load — the policy stage against the pinned lib_hook.so, and its load machine —
#    are retired with the policy stage, TASKS #672 W975: no rule rewrites a message, nothing loads rule files)
#   make test-omcid-hook-mutants  the routing and the init are load-bearing (mutate_hook.py): each mutant fails a named check
OMCID_HOOKT     := $(OMCID_DIR)/hooktest
OMCID_HOOKT_INC := $(OMCID_INC)
OMCID_HOOK_LINK := $(OMCID_SYS_SRC) $(OMCID_PURE_SRC) $(OMCID_GLUE_NULL) $(BM)/libng.a   # null glue: static, no libubus

$(BM)/omcid_hook_test: $(OMCID_HOOKT)/hook_test.c $(OMCID_SYS_SRC) $(OMCID_PURE_SRC) $(OMCID_GLUE_NULL) $(BM)/libng.a
	$(CC) $(STATICFL) $(OMCID_HOOKT_INC) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=open \
	      -Wl,--wrap=rename -Wl,--wrap=unlink -Wl,--wrap=mkdir -Wl,--wrap=__stat_time64 -o $@ $< $(OMCID_HOOK_LINK)

# the crash fake: the hook's crash code in a static program that faults on demand (--wrap=ioctl = the driver's CLI)
$(BM)/omcid_crash_fake: $(OMCID_HOOKT)/crash_fake_inproc.c $(OMCID_SYS_SRC) $(OMCID_PURE_SRC) $(BM)/libng.a
	$(CC) $(STATICFL) $(OMCID_HOOKT_INC) $(LDSTATIC) -Wl,--wrap=ioctl -o $@ $< $(OMCID_HOOK_LINK)

TOOL_BINS  += $(BM)/omcid_hook_test $(BM)/omcid_crash_fake
TOOL_TESTS += test-omcid-hook test-omcid-hook-crash test-omcid-hook-mutants
.PHONY: test-omcid-hook test-omcid-hook-crash test-omcid-hook-mutants

test-omcid-hook: $(BM)/omcid_hook_test
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_hook -- $(QEMU) $(BM)/omcid_hook_test $(abspath $(SCRATCH))/omcid_hook

OMCID_CRASH_ONLY ?=
test-omcid-hook-crash: $(BM)/omcid_crash_fake $(BM)/omcid
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_hook_crash -- python3 $(OMCID_HOOKT)/crash_inproc.py \
	        --work $(abspath $(SCRATCH))/omcid_hook_crash --fake $(abspath $(BM)/omcid_crash_fake) \
	        --omcid $(abspath $(BM)/omcid) --readelf $(READELF) $(if $(OMCID_CRASH_ONLY),--only $(OMCID_CRASH_ONLY))

OMCID_HOOK_MUT_ONLY ?=
test-omcid-hook-mutants: $(BM)/omcid_hook_test $(BM)/omcid_crash_fake $(BM)/omcid
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/omcid_hook_mut -- \
	python3 $(OMCID_HOOKT)/mutate_hook.py --top $(abspath .) --work $(abspath $(SCRATCH))/omcid_hook_mut \
	        --only "$(OMCID_HOOK_MUT_ONLY)" \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR) STOCK2_ROOT=$(STOCK2_ROOT)"
