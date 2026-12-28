# SPDX-License-Identifier: GPL-2.0-only
# src/config_onu/tool.mk — config_onu, the libc-free /usr/sbin/config_onu (W475, 2026-09-25).
# Included by ../../Makefile (never edit that file for this tool). Design, contract, differences, test method:
# port_scoping/omci_utils/IMPL_CONFIG_ONU.md.
#
#   build/mips/config_onu      THE SHIPPED BINARY (stripped; .full = unstripped for the gates)
#   build/mips/config_onu.sbx  the SANDBOX build: identical code except (a) FIO_ONU_CLI is replaced by a recorder
#                              that writes the command into the W467 stub log and answers from its canned files, and
#                              (b) CONFIG_ONU_MTD_WRITE=0. Never ship it.
#   make test-config_onu       gates + unit tests (host ASan/UBSan and MIPS/qemu) + the stock-vs-ours differential
#                              + the MTD-rule test on the shipped build (test/guard_test.sh: char-device env, W495)
#                              + the identity rules end to end (test/ident_test.py, below)
#
# ⛔ THE SINGLE MTD-WRITE SWITCH. CONFIG_ONU_MTD_WRITE=1 lets the shipped binary erase/write the U-Boot env on the
#    real /dev/mtdN (what the stock tool's fw_setenv calls did); it is set HERE and only for build/mips/config_onu.
#    With 0 a char-device env is read-only (-EPERM, logged). Even with 1, co_sys.c writes only when the process runs
#    as an applet of exactly /usr/sbin/omng (/proc/self/exe) and /proc/mtd names that mtdN "uboot_env"; the same rule
#    gates the `sfp_i2c -s` spawns (that child writes the env itself). Tests never touch a real /dev/mtd*: file-backed
#    envs, and guard_test.sh's char device is a bind mount of /dev/null.
CONFIG_ONU_MTD_WRITE := 1

CO_DIR   := src/config_onu
# the config_onu applet's files, each named ONCE (W917, #658 F-R): its PURE part (host-testable), its SYS part — the native
# bring-up `config_onu boot` (TASKS #657 step B, W888, boot/cb.h) among them — and the applet = both, which omng links
# (src/omng/tool.mk, read after every tool.mk); CO_PURE / CO_SYS add the modules it shares (OMNG_GOI_ENGINE, OMNG_SHARED there)
CO_APPLET_PURE := $(addprefix $(CO_DIR)/,co_stall.c co_cred.c boot/cb_pure.c)
CO_BOOT        := $(addprefix $(CO_DIR)/boot/,cb_main.c cb_sys.c cb_steps.c)
CO_APPLET_SYS  := $(addprefix $(CO_DIR)/,co_sys.c co_hold.c config_onu.c co_knobs.c co_uboot_cmd.c co_stall_sys.c co_cred_sys.c) $(CO_BOOT)
OMNG_SRC_config_onu := $(CO_APPLET_SYS) $(CO_APPLET_PURE)
OMNG_FL_config_onu  := -DCONFIG_ONU_MTD_WRITE=1
CO_PURE  := $(addprefix $(CO_DIR)/,co_pure.c co_goi.c co_goirec.c co_inflate.c co_uboot.c) $(CO_APPLET_PURE) src/common/omng_cmdline.c \
            src/common/omng_board.c
# W1189 (§1.3): the owner's identity rows' ONE grammar, which the option validator (src/common/gpon_keys.c) calls per item
CO_PROWS := src/common/omng_prof_rows.c
CO_SYS   := $(CO_APPLET_SYS) src/common/omng_soe.c src/common/omng_gpio.c src/common/omng_board_sys.c src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/gpon_keys_tsv.c src/common/gpon_keys_facts.c src/common/omng_service.c $(CO_PROWS) src/common/omng_intent.c src/common/omng_reboot.c src/common/omng_line.c src/common/omng_env.c src/common/omng_status.c \
            src/common/omng_fwzone.c src/common/omng_fwzone_sys.c
# config_onu as a standalone program (the mutation harnesses' control and mutant builds, cc_test; tools/mkvars.py co_program):
# its sources, the stored-EEPROM decoder and the goi engine boot/cb_steps.c runs in process — recursive, so omng's list is read
# wherever it is defined
CO_PROG   = $(sort $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(OMNG_GOI_ENGINE))
CO_VEC   := $(SCRATCH)/config_onu_vectors
CO_SBXW  := $(abspath $(SCRATCH))/config_onu_sandbox
CO_GRDW  := $(abspath $(SCRATCH))/config_onu_guard
LIVE_ENV ?= $(BIG)/device_backup/mtd1_uboot_env.bin

# DECISIONS.md D17: config_onu reads the stored A2 EEPROM image to decide whether an identity field must be written,
# with sfp_i2c's own decoder (sfp_img.c: the codec `-d yes` loads it with).
CO_IMGSRC  := src/sfp_i2c/sfp_img.c

TOOL_BINS  += $(BM)/config_onu $(BM)/config_onu.sbx
TOOL_TESTS += test-config_onu


$(BM)/config_onu.sbx: $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(BM)/libng.a $(CO_DIR)/tool.mk
	$(CC) $(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX $(LDSTATIC) -o $@.full \
	      $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(BM)/libng.a
	$(STRIP) -o $@ $@.full

# TASKS #621 Step 4 (W798): build/mips/config_onu.vie — the sandbox build whose driver CLI is the box's own /usr/sbin/onu
# and /usr/sbin/optic programs (exec'd, stdout = the reply) and whose log lines are also appended to the box's stub log
# (/tmp/.w532cmd, `logger <-t> <TAG> <MSG>`) — for port_scoping/scripts/vendor_init_equiv.py --co-new/--co-old and
# pin_chain_equiv.py (--co), whose boxes hold logging stubs / a stateful pin model under those names. MTD switch 0. Never ship it.
# The REFERENCE side (a config_onu from before a change) is built from a git revision by vie/mkref.py.
TOOL_BINS  += $(BM)/config_onu.vie
$(BM)/config_onu.vie: $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(BM)/libng.a $(CO_DIR)/tool.mk
	$(CC) $(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX -DCONFIG_ONU_VIE $(LDSTATIC) -o $@.full \
	      $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(BM)/libng.a
	$(STRIP) -o $@ $@.full

$(BM)/co_test: $(CO_DIR)/test/co_test.c $(CO_PURE) $(CO_IMGSRC) $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) $(LDSTATIC) -o $@ $< $(CO_PURE) $(CO_IMGSRC) $(BM)/libng.a

# W1368: TEST ONLY — config_onu.sbx linked with src/common/envtest_wrap.c (ENVTEST_WRAP: a read that gives no MAC, another
# writer's change before the write's lock) for test/cred_test.py's w1368_* scenarios (factoryreset keeps a valid ethaddr).
# MTD switch 0. Never ship it.
TOOL_BINS  += $(BM)/config_onu.envtest
$(BM)/config_onu.envtest: $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) src/common/envtest_wrap.c $(BM)/libng.a $(CO_DIR)/tool.mk
	$(CC) $(STATICFL) -I$(CO_DIR) -Isrc/common -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX $(LDSTATIC) $(ENVTEST_WRAP) -o $@ \
	      $(CO_PURE) $(CO_SYS) $(CO_IMGSRC) src/common/envtest_wrap.c $(BM)/libng.a

$(BM)/co_argrec: $(CO_DIR)/test/argrec.c $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $< $(BM)/libng.a
# W523: co_sys.c's co_env_set on ONE batch from argv (sandbox build: MTD switch 0, no /dev/onu0) — run by
# src/common/envguard_test.py (make test-common-envguard): the credential guard, omng_envguard.h
$(BM)/envguard_co: $(CO_DIR)/test/envguard_co.c $(CO_DIR)/co_sys.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX $(LDSTATIC) -o $@ \
	      $(CO_DIR)/test/envguard_co.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a

# D2 (r626, W715 P6): the per-process UCI package cache against a fresh load, in every way another writer changes the files
$(BM)/uci_cache_co: $(CO_DIR)/test/uci_cache_co.c $(CO_DIR)/co_sys.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX $(LDSTATIC) -o $@ \
	      $(CO_DIR)/test/uci_cache_co.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a

# TASKS #465 (W518): the /etc/init.d/omcid.sh stand-in of ident_test.py (records the restart and its environment, and
# plays procd's new omcid process on the chroot's /proc)
$(BM)/co_omcidstub: $(CO_DIR)/test/omcidstub.c $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $< $(BM)/libng.a

$(BH)/co_test: $(CO_DIR)/test/co_test.c $(CO_PURE) $(CO_IMGSRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -o $@ $< $(CO_PURE) $(CO_IMGSRC) $(PURE_SRC)

$(CO_VEC)/goi/cases.txt: $(CO_DIR)/test/gen_vectors.py $(CO_DIR)/test/ploam_vectors.json | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(CO_VEC) -- python3 $< $(CO_VEC)

.PHONY: test-config_onu test-config_onu-host test-config_onu-mips check-config_onu test-config_onu-sandbox \
        test-config_onu-guard test-config_onu-ident
test-config_onu: check-config_onu test-config_onu-host test-config_onu-mips test-config_onu-sandbox test-config_onu-guard \
                 test-config_onu-ident test-config_onu-ucicache test-config_onu-credchange

# ---- TASKS #572 (W747): did a GPON credential CHANGE since the previous boot? (co_cred.{h,c} PURE, co_cred_sys.c SYS)
#   build/host/cc_host                      co_cred.c + co_pure.c + the runtime on the host (ASan/UBSan) — a TEST driver that
#                                           prints digests on purpose (cc_test.py holds them to python's hmac)
#   make test-config_onu-credchange         test/cc_test.py: unit (the keyed digest = python hmac, salted, per-credential domain;
#                                           serial wire form; the vendor default DECODED; the record codec; every transition
#                                           in the log line and the document, schema-validated) + e2e (the SHIPPED binary in a
#                                           qemu chroot, boots simulated: 15 scenarios — W876: a configured LOID pair read as omcid reads it, src/common/omng_loid.h —, a leak check on every step)
#   make test-config_onu-credchange-mutants each of 14 defects in a copy of the sources must fail its named case (~1-2 min)
#   make test-config_onu-credchange-json    the first boot's cred_change.json + canaries -> $(STATUS_JSON_DIR) (test-status-json)
TOOL_TESTS += test-config_onu-credchange-mutants
.PHONY: test-config_onu-credchange test-config_onu-credchange-mutants test-config_onu-credchange-json
$(BH)/cc_host: $(CO_DIR)/test/cc_host.c $(CO_DIR)/co_cred.c $(CO_DIR)/co_pure.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -o $@ $< $(CO_DIR)/co_cred.c $(CO_DIR)/co_pure.c $(PURE_SRC)
TOOL_BINS += $(BH)/cc_host
CO_CCW := $(abspath $(SCRATCH))/config_onu_credchange
test-config_onu-credchange: $(BH)/cc_host $(BM)/config_onu | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(CO_CCW) -- python3 $(CO_DIR)/test/cc_test.py --cc-host $(abspath $(BH)/cc_host) \
	        --co $(abspath $(BM)/config_onu) --work $(CO_CCW)
test-config_onu-credchange-mutants: $(BH)/cc_host $(BM)/config_onu $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(CO_CCW)_mut -- python3 $(CO_DIR)/test/cc_test.py --cc-host $(abspath $(BH)/cc_host) \
	        --co $(abspath $(BM)/config_onu) --work $(CO_CCW)_mut --mutants --top $(abspath .) --cc "$(CC)" \
	        --cflags "$(STATICFL)" --ldflags "$(LDSTATIC)" --strip "$(STRIP)" --hostcc "$(HOSTCC)" --hostfl "$(HOST_TEST_FL)" \
	        --pure "$(PURE_SRC)"
test-config_onu-credchange-json: $(BH)/cc_host $(BM)/config_onu | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(CO_CCW)_json -- python3 $(CO_DIR)/test/cc_test.py --cc-host $(abspath $(BH)/cc_host) \
	        --co $(abspath $(BM)/config_onu) --work $(CO_CCW)_json --only '^first_then_same$$' --keep-status $(STATUS_JSON_DIR)
test-status-json: test-config_onu-credchange-json

# D2 (r626): a per-run scratch dir (uci_cache.<pid>), removed afterwards
.PHONY: test-config_onu-ucicache
test-config_onu-ucicache: $(BM)/uci_cache_co | $(SCRATCH)
	d=$(abspath $(SCRATCH))/uci_cache.$$$$; rm -rf "$${d:?}"; $(QEMU) $(abspath $(BM)/uci_cache_co) "$$d"; rc=$$?; \
	  rm -rf "$${d:?}"; exit $$rc

test-config_onu-host: $(BH)/co_test $(CO_VEC)/goi/cases.txt
	$(SCRATCH_LOCK) --sh $(CO_VEC) -- $(BH)/co_test $(CO_VEC) $(SPARE_ENV) $(LIVE_ENV)

test-config_onu-mips: $(BM)/co_test $(CO_VEC)/goi/cases.txt
	$(SCRATCH_LOCK) --sh $(CO_VEC) -- $(QEMU) $(BM)/co_test $(CO_VEC) $(SPARE_ENV) $(LIVE_ENV)

# W1023: THE option validator (src/common/gpon_keys.c gk_check) over the option table's form columns (gpon_keys.h GPON_KEYS, W1280: one row per option) —
# test/keys_test.c (R every row's content, T the key table as text, F gk_flag and the default, V accept / refuse per kind incl.
# W1020's repeat 4 and W1022's uvlan banana / 99999, S no credential in a reason, D every shipped option passes and the first
# item of every def is the shipped value; W1334 §5.6: PS the custom profile's options, C the comparison behind overrides[] on
# key_vectors.json's "compare" vectors, DR the draft's section keys), host (ASan/UBSan)
# and MIPS under qemu; -mutants: test/keys_mutate.py — each mutant of the validator or the table must fail it.
KEYS_TEST_SRC := src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/gpon_keys_tsv.c src/common/omng_draft.c $(CO_PROWS) src/common/omng_intent.c $(CO_DIR)/co_pure.c src/sfp_i2c/sfp_img.c
KEYS_SHIPPED  := $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/config
$(BH)/keys_test: $(CO_DIR)/test/keys_test.c $(KEYS_TEST_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -Isrc/sfp_i2c -o $@ $< $(KEYS_TEST_SRC) $(PURE_SRC)
$(BM)/keys_test: $(CO_DIR)/test/keys_test.c $(KEYS_TEST_SRC) $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) -Isrc/sfp_i2c $(LDSTATIC) -o $@ $< $(KEYS_TEST_SRC) $(BM)/libng.a
# W1280 (TASKS #777 R3): the host build of `config_onu keys` (src/agent/ref/keys_tsv.c around gpon_keys_tsv.c gk_keys_tsv, the one
# printer) — src/agent/ref/gen_ref.py builds and runs it, so the agent reference is made from the program's own output
$(BH)/keys_tsv: src/agent/ref/keys_tsv.c $(KEYS_TEST_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -Isrc/sfp_i2c -o $@ $< $(KEYS_TEST_SRC) $(PURE_SRC)
# W1334 §5.6: the comparison behind persona.cells[].same (gk_compare) as a program, for the four fixture documents of
# tests/persona_cells/ (the renderer's own output; persona_fixtures.py check: their `same` is what it answers) — a row of
# common/tool.mk's test-status-json
$(BH)/persona_cmp: tests/persona_cells/persona_cmp.c $(KEYS_TEST_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -Isrc/sfp_i2c -Isrc/common -o $@ $< $(KEYS_TEST_SRC) $(PURE_SRC)
test-status-json: $(BH)/persona_cmp $(BH)/keys_tsv
TOOL_TESTS += test-config_onu-keys test-config_onu-keys-mutants
.PHONY: test-config_onu-keys test-config_onu-keys-mutants
test-config_onu-keys: $(BH)/keys_test $(BM)/keys_test
	$(BH)/keys_test $(KEYS_SHIPPED)
	$(QEMU) $(BM)/keys_test $(KEYS_SHIPPED)
test-config_onu-keys-mutants: | $(SCRATCH)
	python3 $(CO_DIR)/test/keys_mutate.py --top $(abspath .) --work $(abspath $(SCRATCH))/keys_mut.$$$$ \
	        --cc "$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -Isrc/sfp_i2c" --srcs "$(KEYS_TEST_SRC) $(PURE_SRC)" --shipped $(KEYS_SHIPPED) && \
	        rm -rf $(abspath $(SCRATCH))/keys_mut.$$$$

check-config_onu: $(BM)/config_onu $(BM)/config_onu.sbx $(BM)/co_test
	python3 tools/check_static.py --readelf $(READELF) $(BM)/config_onu $(BM)/config_onu.sbx
	@# the switch is where tool.mk says: shipped = 1, sandbox = 0 (read back from the objects' own strings)
	@strings $(BM)/config_onu.sbx.full | grep -q 'this build has MTD writes disabled' || \
	        { echo "check-config_onu: the sandbox build is not CONFIG_ONU_MTD_WRITE=0"; exit 1; }
	@# W812: the shipped config_onu is the omng applet (build/mips/config_onu -> omng): its unstripped image is omng.full — the
	@# old `strings config_onu.full` read a file that no longer exists and passed vacuously
	@[ -f $(BM)/omng.full ] || { echo "check-config_onu: BROKEN PROBE: no $(BM)/omng.full"; exit 2; }
	@! strings $(BM)/omng.full | grep -q 'this build has MTD writes disabled' || \
	        { echo "check-config_onu: the shipped build is not CONFIG_ONU_MTD_WRITE=1"; exit 1; }

test-config_onu-sandbox: $(BM)/config_onu.sbx $(CO_VEC)/goi/cases.txt
	$(SCRATCH_LOCK) --sh $(CO_VEC) -- bash $(CO_DIR)/sandbox/diffrun.sh $(abspath $(BM)/config_onu.sbx) $(CO_SBXW) $(abspath $(CO_DIR)) \
	     $(abspath $(CO_VEC))

test-config_onu-guard: $(BM)/omng $(BM)/config_onu.sbx $(BM)/co_argrec
	bash $(CO_DIR)/test/guard_test.sh $(abspath $(BM)/omng) $(abspath $(BM)/config_onu.sbx) \
	     $(abspath $(BM)/co_argrec) $(CO_GRDW) $(abspath $(CO_DIR))

# W1036 (R2 #1): `config_onu key_check` checks a batch whole or refuses it, rc 2 — never a silent cap (test/keycheck_test.py;
# its mutants are test-config_onu-mutate's "W1036 key_check" rows)
TOOL_TESTS += test-config_onu-keycheck
.PHONY: test-config_onu-keycheck
test-config_onu-keycheck: $(BM)/config_onu.sbx
	python3 $(CO_DIR)/test/keycheck_test.py --bin $(abspath $(BM)/config_onu.sbx) --qemu $(QEMU)

# mutation proof of the W495 regression tests (each re-introduced defect must make its test FAIL); ~1 min, not in
# `make test` (it rebuilds five mutant copies)
.PHONY: test-config_onu-mutate
test-config_onu-mutate: $(BM)/config_onu $(BM)/co_argrec $(CO_VEC)/goi/cases.txt
	CC="$(CC)" STRIP="$(STRIP)" STATICFL="$(STATICFL)" LDSTATIC="$(LDSTATIC)" HOSTCC="$(HOSTCC)" \
	    HOST_TEST_FL="$(HOST_TEST_FL)" PURE_SRC="$(PURE_SRC)" QEMU="$(QEMU)" VEC="$(abspath $(CO_VEC))" \
	    $(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_mut --sh $(CO_VEC) -- python3 $(CO_DIR)/test/mutate.py

# ---- the identity rules (D17, TASKS #462, W510) end to end, and what a Save & Apply does (TASKS #465, W518):
#   test/ident_test.py          the shipped binary in a qemu chroot (the guard_test method): the EEPROM writes
#                               (\0 decoding, padding, no nSerial / mib_customized gate, unchanged value = no write),
#                               every upgrade-migration case, the apply_rules declaration, ONE omcid restart per reload
#                               against the omcid start record, the LOID env sync before it, omcid_restart's exit codes,
#                               omcid_record (iop_hold and the recipe request went with TASKS #672); the restart's PON re-registration (TASKS #494) on config_onu.sbx
#   test/ident_mutate.py        (not in `make test`, ~2 min) each behaviour's mutant must make its named test FAIL
CO_IDW := $(abspath $(SCRATCH))/config_onu_ident
.PHONY: test-config_onu-ident-mutate
test-config_onu-ident: $(BM)/config_onu $(BM)/config_onu.sbx $(BM)/co_argrec $(BM)/co_omcidstub
	$(SCRATCH_LOCK) --ex $(CO_IDW) -- python3 $(CO_DIR)/test/ident_test.py --bin $(abspath $(BM)/config_onu) --sbx $(abspath $(BM)/config_onu.sbx) \
	        --argrec $(abspath $(BM)/co_argrec) \
	        --omcidstub $(abspath $(BM)/co_omcidstub) --work $(CO_IDW) --src $(abspath $(CO_DIR))
# W922 (TASKS #657 D2 step 4): the retired option gpon.ploam.nPassword — THE migration table files/gpon_config_migrate (installed as
#      /usr/libexec/omci-ng/gpon_config_migrate; its callers /etc/uci-defaults/96_gpon_config_migrate = files/96_gpon_config_migrate
#      and `omng unit_env restore`) RUN with the image's busybox sh + uci under qemu (tools/image_box.py; run it under
#      host_guard.sh) on a box per case: the result, no-op, idempotence, the log (no password value). -mutants: every needle of
#      the script must fail a case.
# W927 (TASKS #657 D3): the table's other rows (the renames to 7.5.1's names, the retired options, olt_remote_debug, six PEs)
#      as table cases, and — the plain target only — THE CORPUS: every tester report's `uci show` (GCM_TESTERS), the shipped
#      gpon-stack-config files and every vendor image under unpacked/ (GCM_CONFIGS: the ones present), property-checked.
# W1403 (W1334 §5.5.1): row 9 — the identity settings r684 reset, their record /etc/omci-ng/identity_reset and its reader
#      `omng config_onu notice` (the image's omng in the box, MIPS): the upgrade's run, a second run, the dismissal, a restore;
#      the reader's bounds; -mutants adds the reader's mutants (config_onu.c: omng rebuilt from $(BM)/omng.plan).
# K2 (W1334 §5.6): the step 6 rows — the eleven options, the installed profiles (/etc/omci-ng/profiles/x_*), persona while it
#      names one —, the first boot as base-files runs it (the image's uci_apply_defaults), a power cut at five points, and (the
#      plain target) every tester report's configuration through that first boot (boot:*).
# the image's rootfs the box runs (busybox sh + uci); IDMIG_ROOT until W975 deleted the rules test that defined it
GCM_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq
GCM_TESTERS ?= $(TOP)/port_scoping/tester_logs
GCM_CONFIGS ?= $(wildcard $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files $(BIG)/unpacked)
# TASKS #834 part BL6: the mutants through tools/mutlib.py — side by side in the test pool, each ending at the first case that
#      fails (the case that caught it last first: the catch file; the dearest first: the cost file — build/scratch, the order
#      only); a reader mutant's omng rebuilt from $(BM)/omng.plan (no tree copy, no make in the row)
TOOL_TESTS += test-config_onu-migrate test-config_onu-migrate-mutants
.PHONY: test-config_onu-migrate test-config_onu-migrate-mutants
test-config_onu-migrate-mutants: $(BM)/omng.plan
test-config_onu-migrate test-config_onu-migrate-mutants: $(BM)/omng | $(SCRATCH)
	d=$(abspath $(SCRATCH))/gpon_config_migrate.$$$$; python3 $(CO_DIR)/test/migrate_test.py --rootfs $(GCM_ROOT) \
	        --script $(CO_DIR)/files/gpon_config_migrate --stub $(CO_DIR)/files/96_gpon_config_migrate \
	        --say $(abspath src/common/files/omng_say.sh) --work "$$d" --omng $(abspath $(BM)/omng) \
	        $(if $(filter %-mutants,$@),--mutants --plan $(abspath $(BM)/omng.plan) \
	            --catch-file $(abspath $(SCRATCH))/gpon_config_migrate.catch.json \
	            --cost-file $(abspath $(SCRATCH))/gpon_config_migrate.cost.json,\
	            --corpus-testers $(GCM_TESTERS) $(foreach c,$(GCM_CONFIGS),--corpus-configs $(c))); \
	        rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# N3 (the r682 tester note and its second reader): THE MACs' ONE HOME — row 10 of the table (`omng config_onu mac_home`, the
#      image's MIPS omng) run through its uci-defaults caller in migrate_test.py's box on the /etc/config/network shapes an older
#      image or an owner leaves, both interfaces: the homes, the @device[N] indices, the log, a second run, an interrupted one;
#      N4: --real — the image's own first boot (board_detect + config_generate + OUR board.d 02_network and 90-gpon-network, then
#      the table) and the kept-r682 shapes in the image box, each file byte-compared with the image's `uci` doing the rule
MH_FALCON := $(BIG)/openwrt-build/openwrt/target/linux/lantiq/falcon/base-files/etc
TOOL_TESTS += test-config_onu-machome
.PHONY: test-config_onu-machome
test-config_onu-machome: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/mac_home -- python3 $(CO_DIR)/test/mac_home_test.py --rootfs $(GCM_ROOT) \
	        --script $(CO_DIR)/files/gpon_config_migrate --stub $(CO_DIR)/files/96_gpon_config_migrate \
	        --say $(abspath src/common/files/omng_say.sh) --omng $(abspath $(BM)/omng) --work $(abspath $(SCRATCH))/mac_home \
	        --real --board-d $(MH_FALCON)/board.d/02_network --u90 $(MH_FALCON)/uci-defaults/90-gpon-network
# W1403 (W1334 §5.5.1): the record's values never reach a REPORT — row 9 run in the same box, then the REAL logger (host build,
#      PON_WATCH_C) as a daemon with its pack on the state the table left, both consent modes; its two mutants (the values in the
#      table's syslog line, a value copied into omcid.json) must put a planted value in the report (test/reset_report_test.py)
# (the behaviour row runs reset_report_test.py without its mutants; test-config_onu-migrate-report-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-config_onu-migrate-report test-config_onu-migrate-report-mutants
.PHONY: test-config_onu-migrate-report test-config_onu-migrate-report-mutants
test-config_onu-migrate-report test-config_onu-migrate-report-mutants: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/reset_report$(if $(filter %-mutants,$@),.mut) -- python3 $(CO_DIR)/test/reset_report_test.py \
	        --rootfs $(GCM_ROOT) --script $(CO_DIR)/files/gpon_config_migrate --stub $(CO_DIR)/files/96_gpon_config_migrate \
	        --say $(abspath src/common/files/omng_say.sh) --omng $(abspath $(BM)/omng) --pon-watch $(PON_WATCH_C) \
	        --work $(abspath $(SCRATCH))/reset_report$(if $(filter %-mutants,$@),.mut) $(if $(filter %-mutants,$@),--mutants)

# W523: config_onu spawning the REAL sfp_i2c (its sandbox build) on a FILE-backed env and the fake EEPROM — the LuCI
# LOID set/clear sequence that deleted nPassword on the bench (r569), the next boot's init + -g, every config_onu verb and
# every env-writing sfp_i2c verb, each on a PLOAM-password unit and a LOID unit: nPassword / nSerial / goi_config / ethaddr
# never deleted, never changed except by the path whose purpose is that variable (test/cred_test.py); and the live_* scenarios
# (TASKS #465 Phase 2, W762): config_onu.sbx — its typed driver calls on a file model — with the real sfp_i2c: the driver ends
# holding exactly the next boot's serial / password bytes
TOOL_TESTS += test-config_onu-cred
.PHONY: test-config_onu-cred
test-config_onu-cred: $(BM)/config_onu $(BM)/config_onu.sbx $(BM)/config_onu.envtest $(BM)/sfp_i2c.sbx $(BM)/co_omcidstub $(BM)/co_argrec
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_cred -- python3 $(CO_DIR)/test/cred_test.py --co $(abspath $(BM)/config_onu) \
	        --sbx $(abspath $(BM)/config_onu.sbx) --envtest $(abspath $(BM)/config_onu.envtest) --sfp $(abspath $(BM)/sfp_i2c.sbx) \
	        --omcidstub $(abspath $(BM)/co_omcidstub) --argrec $(abspath $(BM)/co_argrec) --src $(abspath $(CO_DIR)) \
	        --work $(abspath $(SCRATCH))/config_onu_cred
test-config_onu-ident-mutate: $(BM)/co_argrec $(BM)/co_omcidstub $(BM)/libng.a $(BM)/sfp_i2c.sbx $(CO_VEC)/goi/cases.txt
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_ident_mut --sh $(CO_VEC) -- \
	python3 $(CO_DIR)/test/ident_mutate.py --top $(abspath .) --work $(abspath $(SCRATCH))/config_onu_ident_mut \
	        --cc "$(CC)" --strip "$(STRIP)" --cflags "$(STATICFL) -DCONFIG_ONU_MTD_WRITE=1" \
	        --ldflags "$(LDSTATIC)" --argrec $(abspath $(BM)/co_argrec) --omcidstub $(abspath $(BM)/co_omcidstub) \
	        --sfp $(abspath $(BM)/sfp_i2c.sbx) $(if $(CO_MUT_ONLY),--only $(CO_MUT_ONLY))

# ---- the U-Boot page (TASKS #497, DESIGN_UBOOT_PAGE_497.md): co_uboot.c (the model, PURE) + co_uboot_cmd.c (uboot_state /
#      uboot_set / uboot_undo). test/uboot_vectors.json is SHARED with the browser's copy of the rules (luci-app-gpon
#      tools/gpon_uboot.js, port_scoping/scripts/luci_uboot_check.py runs it on the same file):
#   test-config_onu-uboot-host / -mips  test/uboot_test.c on the vectors (host ASan/UBSan; MIPS under qemu, QEMU_CPU=34Kf):
#                                       parse · compose · expand · validate · the slot checker · the batch/allow-list rules
#   test-config_onu-uboot               test/uboot_e2e.py: the SHIPPED binary (build/mips/config_onu -> omng) in a qemu
#                                       chroot on a FILE-backed env (mkenv_ng.py) and fake slot partitions: one batch +
#                                       read-back, every refusal, the undo round trip, uboot_state's JSON, uboot_sf and
#                                       uboot_defaults (W1453 BD: one write for both defaults, every kept bootdelay)
#   test-config_onu-uboot-mutate        test/uboot_mutate.py: each write-path rule removed in a copy of the sources must
#                                       make its named e2e case FAIL (a mutant that still passes = the rule is not
#                                       load-bearing); ~2 min
CO_UBV    := $(SCRATCH)/config_onu_uboot_cases.txt
TOOL_TESTS += test-config_onu-uboot-host test-config_onu-uboot-mips test-config_onu-uboot test-config_onu-uboot-mutate \
              test-config_onu-uboot-hook
.PHONY: test-config_onu-uboot-host test-config_onu-uboot-mips test-config_onu-uboot test-config_onu-uboot-mutate \
        test-config_onu-uboot-hook

$(CO_UBV): $(CO_DIR)/test/uboot_vectors.json $(CO_DIR)/test/uboot_vec.py | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $@ -- python3 $(CO_DIR)/test/uboot_vec.py $< $@
$(BH)/uboot_test: $(CO_DIR)/test/uboot_test.c $(CO_DIR)/co_uboot.c src/common/omng_board.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -o $@ $< $(CO_DIR)/co_uboot.c src/common/omng_board.c $(PURE_SRC)
$(BM)/uboot_test: $(CO_DIR)/test/uboot_test.c $(CO_DIR)/co_uboot.c src/common/omng_board.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) $(LDSTATIC) -o $@ $< $(CO_DIR)/co_uboot.c src/common/omng_board.c $(BM)/libng.a

test-config_onu-uboot-host: $(BH)/uboot_test $(CO_UBV)
	$(SCRATCH_LOCK) --sh $(CO_UBV) -- $(BH)/uboot_test $(CO_UBV)
test-config_onu-uboot-mips: $(BM)/uboot_test $(CO_UBV)
	$(SCRATCH_LOCK) --sh $(CO_UBV) -- $(QEMU) $(BM)/uboot_test $(CO_UBV)
test-config_onu-uboot: $(BM)/config_onu | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_uboot -- python3 $(CO_DIR)/test/uboot_e2e.py --co $(abspath $(BM)/config_onu) --src $(abspath $(CO_DIR)) \
	        --work $(abspath $(SCRATCH))/config_onu_uboot
test-config_onu-uboot-mutate: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_uboot_mut -- python3 $(CO_DIR)/test/uboot_mutate.py --top $(abspath .) --work $(abspath $(SCRATCH))/config_onu_uboot_mut \
	        --cc "$(CC)" --cflags "$(STATICFL) -DCONFIG_ONU_MTD_WRITE=1" --ldflags "$(LDSTATIC)"
# W735 + W1453 BD: files/95_uboot_sf_fast, the uci-defaults script that applies `config_onu uboot_defaults` (the 100 MHz kernel
# read and the 1 s key wait, one env batch) once per image (sourced as /etc/init.d/boot does; a stub config_onu)
test-config_onu-uboot-hook: | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_uboot_hook -- python3 $(CO_DIR)/test/uboot_hook_test.py \
	        --hook $(CO_DIR)/files/95_uboot_sf_fast --say $(abspath src/common/files/omng_say.sh) \
	        --work $(abspath $(SCRATCH))/config_onu_uboot_hook

# ---- W1434 ZA: the calibration RECORD block (co_goirec.c) — config_onu boot's step R and goi_decode on a board whose sticks.json
#      row names one (src/common/omng_board.h cal_*; T&W's SECTION_EGIS)
#   build/host/gr_host                    co_goirec.c (+ the archive parsers) on the host with ASan/UBSan
#   make test-config_onu-goirec           test/goirec_test.py: synthetic records in every layout (pmg3000_sim.py: the uci form, the
#                                         vendor's commented template, with / without the archive's own APD table) == the
#                                         simulator's reference byte for byte; gd_host --record (goi_decode's document) calibrated;
#                                         every refusal (CRCs, an erased block, the boot loader's rewrite, no archive, gzip / tar,
#                                         a member missing, an unknown line, the declared differences) extracts nothing; the
#                                         normaliser against the reference's on a generated corpus. GR_REAL="FILE…" adds private
#                                         records (8 MiB dumps or 64 KiB records): verdicts and file names only
#   make test-config_onu-goirec-mutants   each of its defects in a copy of co_goirec.c / co_goi.c must make the cases FAIL
TOOL_TESTS += test-config_onu-goirec test-config_onu-goirec-mutants
TOOL_BINS  += $(BH)/gr_host
.PHONY: test-config_onu-goirec test-config_onu-goirec-mutants
GR_SRC := $(addprefix $(CO_DIR)/,co_goirec.c co_goi.c co_inflate.c co_pure.c)
$(BH)/gr_host: $(CO_DIR)/test/gr_host.c $(GR_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -o $@ $< $(GR_SRC) $(PURE_SRC)
test-config_onu-goirec test-config_onu-goirec-mutants: $(BH)/gr_host $(BH)/gd_host | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_goirec -- python3 $(CO_DIR)/test/goirec_test.py \
	        --gr $(abspath $(BH))/gr_host --gd $(abspath $(BH))/gd_host --defaults $(GD_DEFAULTS) --sim $(BIG)/port_scoping/scripts \
	        --work $(abspath $(SCRATCH))/config_onu_goirec \
	        $(if $(filter %-mutants,$@),--mutants --src $(abspath .) --hostcc "$(HOSTCC)" --hostfl "$(HOST_TEST_FL)" \
	             --pure "$(GR_SRC) $(PURE_SRC)",$(if $(GR_REAL),--real $(GR_REAL)))

# ---- TASKS #657 step B (W884 §5.1, W888): `config_onu boot`'s PURE layer (boot/cb_pure.c) — L0
#   build/host/cb_test             boot/test/cb_test.c + cb_pure.c on the host (ASan/UBSan); build/mips/cb_test under qemu
#   make test-config_onu-boot      both, on the vectors boot/test/cb_vectors.py computes with the SCRIPTS' OWN LINES in the
#                                  image's busybox (falcon_cut_f2, falcon_board_name, the sgmii / estop / olt_type reads, lct.sh's
#                                  ip= parse on vendor_init_equiv's corpus, onu.sh's SPTC serial, the onu() / optic() failure rules,
#                                  the gtcsns / gtccs / gtci / psmcs / gpei / lanpcs lines), plus: the CLI join as the boot uses it
#                                  (lib/gpon/cli_join.c, onu's and optic's own) vs a written-out model, the 10,599-byte bound, the sgmii table, the
#                                  pinned plan, the stage runner and the bounded /dev/optic0 wait (a missing node ends the wait
#                                  within the bound; the chain stage still runs N and E1, and the lan stage P L C H).
#                                  ⚠ runs qemu (the busybox, the MIPS test): wrap it in port_scoping/scripts/host_guard.sh.
#                                  CB_BUSYBOX = the busybox the vectors run (default: the staging rootfs's).
#   make test-config_onu-boot-mutants  each defect of boot/test/cb_mutate.py in a copy of cb_pure.c must make cb_test FAIL
TOOL_TESTS += test-config_onu-boot test-config_onu-boot-mutants
TOOL_BINS  += $(BH)/cb_test $(BM)/cb_test
.PHONY: test-config_onu-boot test-config_onu-boot-mutants
CB_BUSYBOX ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq/bin/busybox
CB_TEST_SRC := $(CO_DIR)/boot/test/cb_test.c $(CO_DIR)/boot/cb_pure.c src/common/omng_cmdline.c
$(BH)/cb_test: $(CB_TEST_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(CO_DIR) -I$(CO_DIR)/boot -o $@ $(CB_TEST_SRC) $(PURE_SRC)
$(BM)/cb_test: $(CB_TEST_SRC) $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) -I$(CO_DIR)/boot $(LDSTATIC) -o $@ $(CB_TEST_SRC) $(BM)/libng.a
test-config_onu-boot: $(BH)/cb_test $(BM)/cb_test | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_vec -- sh -c 'python3 $(CO_DIR)/boot/test/cb_vectors.py \
	        --busybox $(CB_BUSYBOX) --tree $(BIG)/openwrt-build/openwrt --work $(abspath $(SCRATCH))/config_onu_boot_vec/w \
	        --out $(abspath $(SCRATCH))/config_onu_boot_vec/vectors.txt && \
	        $(BH)/cb_test $(abspath $(SCRATCH))/config_onu_boot_vec/vectors.txt && \
	        $(QEMU) $(BM)/cb_test $(abspath $(SCRATCH))/config_onu_boot_vec/vectors.txt'
# D-6 (the boot's env write keeps uboot-tools' resync rule): co_env_set_sync vs co_env_set on file envs whose copies agree / differ /
# have a bad CRC (boot/test/cb_envsync_test.py; qemu in a user-namespace chroot — run it under host_guard.sh)
TOOL_TESTS += test-config_onu-boot-envsync
TOOL_BINS  += $(BM)/cb_envsync_co
.PHONY: test-config_onu-boot-envsync
$(BM)/cb_envsync_co: $(CO_DIR)/boot/test/cb_envsync_co.c $(CO_DIR)/co_sys.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX $(LDSTATIC) -o $@ \
	      $(CO_DIR)/boot/test/cb_envsync_co.c $(CO_PURE) src/common/omng_env.c $(BM)/libng.a
test-config_onu-boot-envsync: $(BM)/cb_envsync_co | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_envsync -- python3 $(CO_DIR)/boot/test/cb_envsync_test.py \
	        --prog $(abspath $(BM)/cb_envsync_co) --work $(abspath $(SCRATCH))/config_onu_boot_envsync
# TASKS #632 (b): the O7 latch's file (src/common/omng_estop.h, co_sys.c co_estop_boot) — test-config_onu-boot-envsync's estop
# cases; each defect of boot/test/cb_estop_mutate.py in a copy of co_sys.c / omng_estop.h must make them FAIL (qemu: host_guard.sh)
TOOL_TESTS += test-config_onu-boot-estop-mutants
.PHONY: test-config_onu-boot-estop-mutants
test-config_onu-boot-estop-mutants: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_estop_mut -- python3 $(CO_DIR)/boot/test/cb_estop_mutate.py \
	        --cc "$(CC)" --flags "$(STATICFL)" --ldflags "$(LDSTATIC)" --srcs "$(CO_PURE) src/common/omng_env.c $(BM)/libng.a" \
	        --co-dir $(CO_DIR) --work $(abspath $(SCRATCH))/config_onu_boot_estop_mut
# W898 F1 / F3 / F4 / F6 / F8 / N4 / N9: `config_onu boot` RUN (config_onu.vie in a user-namespace chroot with logging stubs —
# boot/test/cb_box_test.py; qemu: run it under host_guard.sh). CB_CONTROL_CO = an older config_onu.vie (vie/mkref.py) for the F1
# control (optional)
TOOL_TESTS += test-config_onu-boot-box
.PHONY: test-config_onu-boot-box
test-config_onu-boot-box: $(BM)/config_onu.vie | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_box -- python3 $(CO_DIR)/boot/test/cb_box_test.py \
	        --co $(abspath $(BM)/config_onu.vie) --busybox $(CB_BUSYBOX) --tree $(BIG)/openwrt-build/openwrt \
	        --work $(abspath $(SCRATCH))/config_onu_boot_box $(if $(CB_CONTROL_CO),--control-co $(CB_CONTROL_CO))
# W1434 ZA: step R's calibration-record path (boot/cb_steps.c recover_record) — each defect of boot/test/cb_record_mutate.py in a
# copy of cb_steps.c, built into a config_onu.vie, must make cb_box_test.py's record / record_bad / env_path cases FAIL (qemu:
# host_guard.sh)
TOOL_TESTS += test-config_onu-boot-record-mutants
.PHONY: test-config_onu-boot-record-mutants
test-config_onu-boot-record-mutants: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_record_mut -- python3 $(CO_DIR)/boot/test/cb_record_mutate.py \
	        --cc "$(CC)" --flags "$(STATICFL) -I$(CO_DIR) -DCONFIG_ONU_MTD_WRITE=0 -DCONFIG_ONU_SANDBOX -DCONFIG_ONU_VIE" \
	        --ldflags "$(LDSTATIC)" --srcs "$(CO_PURE) $(CO_SYS) $(CO_IMGSRC) $(BM)/libng.a" --src $(abspath .) \
	        --busybox $(CB_BUSYBOX) --tree $(BIG)/openwrt-build/openwrt --work $(abspath $(SCRATCH))/config_onu_boot_record_mut
# the boot.json of a complete chain (case normal) and of an incomplete one (case nooptic), each with the planted PLOAM password
# words as canaries, for common/tool.mk's test-status-json (status_check --all validates boot.json and boot.incomplete.json)
.PHONY: test-config_onu-boot-json
test-status-json: test-config_onu-boot-json
test-config_onu-boot-json: status-json-stamp $(BM)/config_onu.vie | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_json -- python3 $(CO_DIR)/boot/test/cb_box_test.py \
	        --co $(abspath $(BM)/config_onu.vie) --busybox $(CB_BUSYBOX) --tree $(BIG)/openwrt-build/openwrt \
	        --work $(abspath $(SCRATCH))/config_onu_boot_json --only normal,nooptic --keep-status $(STATUS_JSON_DIR)
test-config_onu-boot-mutants: $(BH)/cb_test | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/config_onu_boot_mut -- python3 $(CO_DIR)/boot/test/cb_mutate.py \
	        --src $(abspath $(CO_DIR)) --work $(abspath $(SCRATCH))/config_onu_boot_mut --hostcc "$(HOSTCC)" \
	        --hostfl "$(HOST_TEST_FL)" --pure "$(addprefix $(abspath .)/,$(PURE_SRC))" \
	        --busybox $(CB_BUSYBOX) --tree $(BIG)/openwrt-build/openwrt
